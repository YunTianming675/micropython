"""Exercise the DNRA8P1 MicroPython console from a PC with pyserial.

    python console.py COM15
    python3 console.py /dev/serial/by-id/usb-1a86_USB_Single_Serial_*-if00
    python console.py COM15 --mode tx --sizes 3968,3969,4096 --repeat 3
    python console.py COM15 --mode stream --block 128 --gap-ms 12

Start at an idle friendly REPL. The tool uses raw REPL without a soft reset
or filesystem writes. Directions are relative to the board. Rates include
host/USB latency. A failing size is a measurement, not a protocol error.
On Linux, check "ls -l /dev/serial/by-id/" for the board's USB Single Serial
port. Its ttyACM number can swap with the J-Link port after reconnecting.
"""

import argparse
import sys
import time

import serial


CASES = {
    "rx": (128, 512, 4096, 16384),
    "pause": (127, 128, 129, 511, 512, 513, 1024),
    "tx": (127, 128, 129, 512, 1024, 2048, 3968, 3969, 4096, 8192),
    "small": (31, 32, 64, 128),
    "stream": (8192,),
    "echo": (4096, 16384),
}
END = b"\x04\x04>"
clock = time.perf_counter


def payload(n):
    # The same numbered ASCII words are generated on the board.
    return "".join("%08x" % (12345678 + 10007 * i) for i in range((n + 7) // 8))[:n].encode()


def receive(port, suffix, timeout):
    data = bytearray()
    deadline = clock() + timeout
    while clock() < deadline:
        data.extend(port.read(port.in_waiting or 1))
        if data.endswith(suffix):
            return bytes(data[:-len(suffix)])
        if data.endswith(b"\x04>"):
            raise RuntimeError(f"board error: {bytes(data[-230:])!r}")
    raise TimeoutError(f"expected {suffix!r}, received tail {bytes(data[-180:])!r}")


def program(mode, n, block, gap, pause):
    lines = ["import sys,time,gc", "gc.collect()",
             "r=sys.stdin.buffer", "w=sys.stdout.buffer.write"]
    if mode != "echo":
        lines.append(f"d=''.join('%08x'%(12345678+10007*i) for i in range({(n + 7) // 8}))[:{n}].encode()")
    lines += [f"w(b'@{mode}{n}!')", "r.read(1)"]
    if mode in ("rx", "pause"):
        if mode == "pause":
            lines.append(f"time.sleep_ms({pause})")
        lines += ["a=r.readline()[:-1]", "w(('%d,%d'%(len(a),int(a==d))).encode())"]
    elif mode == "echo":
        lines += ["while True:", " d=r.readline()", " if d==b'~\\n': break",
                  " if len(d)>1: w(d[:-1])"]
    elif mode == "tx":
        lines.append("w(d)")
    else:
        step = 1 if mode == "small" else block
        lines += [f"for i in range(0,len(d),{step}):", f" w(d[i:i+{step}])"]
        if mode == "stream" and gap:
            lines.append(f" time.sleep_ms({gap})")
    # Keep the raw-REPL EOF bytes out of the output queue under test.
    if mode not in ("rx", "pause"):
        lines.append("r.read(1)")
    return "|".join(lines)


def start(port, code, ready):
    # Corruption of e.g. a size literal could silently change a test. Have
    # the board echo the source before executing it in a private namespace.
    wrapper = ("import sys\n"
               f"s={code!r}\n"
               "sys.stdout.write(s+'#')\n"
               "if sys.stdin.read(1)=='+': exec(s.replace('|','\\n'),{})")
    command = f"exec({wrapper!r},{{}})".encode()
    for attempt in range(1, 7):
        for i in range(0, len(command), 32):
            port.write(command[i:i + 32])
            time.sleep(0.005)
        port.write(b"\x04")
        try:
            echoed = receive(port, b"#", 3)
        except RuntimeError as exc:
            if attempt == 6:
                raise
            print(f"control retry {attempt}: REPL error before test", flush=True)
            continue
        if echoed != b"OK" + code.encode():
            port.write(b"-")
            receive(port, END, 2)
            print(f"control retry {attempt}: source mismatch", flush=True)
            continue
        port.write(b"+")
        receive(port, ready, 3)
        return
    raise RuntimeError("could not transfer verified test code")


def trial(port, args, mode, n):
    expected = payload(n)
    start(port, program(mode, n, args.block, args.gap_ms, args.pause_ms), f"@{mode}{n}!".encode())
    start_time = clock()
    port.write(b"!")
    wire = args.baud / 10
    if mode in ("rx", "pause"):
        port.write(expected)
        if mode == "pause":
            # Send the delimiter separately so it needs no space in the full queue.
            time.sleep(args.pause_ms / 1000 + n / wire + 0.04)
        port.write(b"\n")
        try:
            response = receive(port, END, n / wire + 1.5)
        except TimeoutError:
            # A dropped LF must not leave readline waiting indefinitely.
            port.write(b"\n")
            response = receive(port, END, 1)
            return False, f"lost delimiter or late response {response!r}"
        elapsed = clock() - start_time
        count, match = response.split(b",")
        ok = int(count) == n and match == b"1"
        rate = f"{n / elapsed:.0f} B/s" if ok and mode == "rx" else ""
        return ok, f"received={int(count)} match={match.decode()} {rate}"

    actual = bytearray()
    if mode == "echo":
        # Drain the host RX queue while transmitting, even with blocking
        # Windows serial writes. Only the payload is echoed, without the LF.
        for i in range(0, n, args.block):
            port.write(expected[i:i + args.block] + b"\n")
            actual.extend(port.read(port.in_waiting))
    gap = args.gap_ms / 1000 if mode == "stream" else 0
    deadline = start_time + 2 + 2 * n / wire + (n // args.block + 1) * gap
    last = clock()
    while clock() < deadline:
        data = port.read(port.in_waiting or 1)
        if data:
            actual.extend(data)
            last = clock()
        elif len(actual) >= n or clock() - last > max(0.5, gap + 0.3):
            break
    if mode == "echo":
        port.write(b"\n~\n")
    port.write(b"!")
    tail = receive(port, END, 2)
    if tail:
        actual.extend(tail)
        last = clock()
    if actual == expected:
        return True, f"received={n} {n / (last - start_time):.0f} B/s"
    offset = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b),
                  min(n, len(actual)))
    return False, f"received={len(actual)} first_difference={offset}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--mode", choices=["all", *CASES], default="all")
    parser.add_argument("--sizes", help="comma-separated payload lengths in bytes")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--pause-ms", type=int, default=150, help="CPU0 read delay in pause mode")
    parser.add_argument("--block", type=int, default=128, help="stream and echo payload block size")
    parser.add_argument("--gap-ms", type=int, default=12, help="delay between writes in stream mode")
    args = parser.parse_args()
    try:
        sizes = [int(x) for x in args.sizes.split(",")] if args.sizes else None
    except ValueError:
        parser.error("invalid --sizes")
    if min(args.baud, args.block, args.repeat) < 1 or min(args.gap_ms, args.pause_ms) < 0:
        parser.error("invalid test parameters")
    if sizes and not all(1 <= n <= 32768 for n in sizes):
        parser.error("use sizes from 1 to 32768")
    failures = total = 0
    with serial.Serial(port=None, baudrate=args.baud, timeout=0.02, write_timeout=10) as port:
        port.dtr = port.rts = False
        port.port = args.port
        port.open()
        if hasattr(port, "set_buffer_size"):
            port.set_buffer_size(rx_size=65536, tx_size=65536)
        port.reset_input_buffer()
        # Ctrl-A only enters raw REPL on an empty line. Cancel pending input
        # without executing it, then skip the friendly ">>> " from Ctrl-C.
        port.write(b"\x03\x01")
        try:
            banner = receive(port, b"\n>", 3)
        except TimeoutError as exc:
            if not sys.platform.startswith("linux"):
                raise
            raise TimeoutError(
                f"{args.port}: {exc}\nCheck 'ls -l /dev/serial/by-id/' for the board's "
                "USB Single Serial port. The ttyACM number may have changed."
            ) from exc
        if b"raw REPL" not in banner:
            raise RuntimeError(f"raw REPL not detected: {banner[-100:]!r}")
        print(f"{args.port} {args.baud} 8N1  block={args.block} gap={args.gap_ms}ms pause={args.pause_ms}ms")
        try:
            for mode in CASES if args.mode == "all" else [args.mode]:
                for n in sizes or CASES[mode]:
                    for _ in range(args.repeat):
                        ok, detail = trial(port, args, mode, n)
                        total += 1
                        failures += not ok
                        print(f"{mode:6} {n:6} B  {'PASS' if ok else 'FAIL'}  {detail}", flush=True)
        finally:
            port.write(b"\x02")
        receive(port, b">>> ", 3)
    print(f"{total - failures}/{total} passed, {failures} mismatches, friendly REPL restored")
    return int(bool(failures))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (serial.SerialException, RuntimeError, TimeoutError, ValueError) as exc:
        sys.exit(f"Test interrupted: {exc}")
