"""Test Ctrl+C on an idle DNRA8P1 friendly REPL with pyserial.

    python ctrl_c.py COM5
    python ctrl_c.py COM5 --mode sleep_ms --repeat 10 --delay-ms 150

Latency runs from the host's Ctrl+C write to receipt of the next >>> prompt.
It includes the traceback, UART and USB transit. No reset or board files needed.
"""

import argparse
import sys
import time

import serial


PROMPT = b">>> "
START = b"START!"
CASES = {
    "loop": "t=time.ticks_ms()\nwhile time.ticks_diff(time.ticks_ms(),t)<2000: pass",
    "input": "input()",
    "sleep_ms": "time.sleep_ms(1200)",
    "sleep": "time.sleep(2)",
}
clock = time.perf_counter


def receive(port, suffix, timeout=3):
    data = bytearray()
    deadline = clock() + timeout
    while clock() < deadline:
        data.extend(port.read(port.in_waiting or 1))
        if data.endswith(suffix):
            return bytes(data[:-len(suffix)])
        if data.endswith(PROMPT):
            raise RuntimeError(f"unexpected REPL prompt: {bytes(data[-160:])!r}")
    raise TimeoutError(f"waiting for {suffix!r}, received tail {bytes(data[-160:])!r}")


def execute(port, source):
    # Check the entire echoed command before submitting it. This also keeps
    # marker strings in the echoed source out of the measured response.
    command = f"exec({source!r},{{}})".encode()
    port.write(command)
    try:
        if receive(port, command):
            raise RuntimeError("unexpected data before command echo")
    except (RuntimeError, TimeoutError, KeyboardInterrupt):
        port.write(b"\x03")
        raise
    port.write(b"\r")


def check_recovery(port):
    # A notification left over from Ctrl+C must not shorten the next sleep.
    execute(port, "import time\nt=time.ticks_ms()\ntime.sleep_ms(50)\n"
                  "print(time.ticks_diff(time.ticks_ms(),t))")
    reply = receive(port, PROMPT).strip()
    return int(reply) if reply.isdigit() else -1


def trial(port, mode, args):
    source = f"import time\nprint('START!',end='')\n{CASES[mode]}\nprint('COMPLETED')"
    execute(port, source)
    try:
        receive(port, START)
        time.sleep(args.delay_ms / 1000)
    finally:
        # Also interrupt input() if the host cancels before the scheduled send.
        sent = clock()
        port.write(b"\x03")
    try:
        reply = receive(port, PROMPT)
    except TimeoutError:
        if mode != "input":
            raise
        # Release input() if the board treated Ctrl+C as ordinary input.
        port.write(b"\r")
        receive(port, PROMPT)
        return False, "Ctrl+C timed out, released input() with CR"
    latency = (clock() - sent) * 1000
    interrupted = b"KeyboardInterrupt" in reply
    completed = b"COMPLETED" in reply
    recovery_ms = check_recovery(port)
    ok = interrupted and not completed and latency <= args.limit_ms and recovery_ms >= 50
    detail = (f"latency={latency:.1f}ms interrupt={int(interrupted)} "
              f"completed={int(completed)} recovery_sleep={recovery_ms}ms")
    if not interrupted:
        detail += f" reply={reply[-120:]!r}"
    return ok, detail


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--mode", choices=["all", *CASES], default="all")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--delay-ms", type=int, default=150, help="delay after the board's start marker")
    parser.add_argument("--limit-ms", type=int, default=250, help="maximum Ctrl+C to prompt latency")
    args = parser.parse_args()
    if min(args.baud, args.repeat, args.delay_ms, args.limit_ms) < 1:
        parser.error("baud, repeat, delay and limit must be positive")
    duration = 1200 if args.mode in ("all", "sleep_ms") else 2000
    if args.mode != "input" and args.delay_ms + args.limit_ms >= duration:
        parser.error(f"delay plus latency limit must be shorter than {duration} ms")

    failures = total = 0
    with serial.Serial(port=None, baudrate=args.baud, timeout=0.01, write_timeout=2) as port:
        port.dtr = port.rts = False
        port.port = args.port
        port.open()
        port.reset_input_buffer()
        port.write(b"\x02")
        banner = receive(port, PROMPT)
        if b"MicroPython" not in banner:
            raise RuntimeError(f"expected an idle MicroPython friendly REPL: {banner[-120:]!r}")
        print(banner.decode(errors="replace").strip().splitlines()[0])
        print(f"{args.port} {args.baud} 8N1  delay={args.delay_ms}ms limit={args.limit_ms}ms")
        for mode in CASES if args.mode == "all" else [args.mode]:
            for _ in range(args.repeat):
                ok, detail = trial(port, mode, args)
                total += 1
                failures += not ok
                print(f"{mode:9} {'PASS' if ok else 'FAIL'}  {detail}", flush=True)
    print(f"{total - failures}/{total} passed, {failures} failed")
    return int(bool(failures))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (serial.SerialException, RuntimeError, TimeoutError) as exc:
        sys.exit(f"Test interrupted: {exc}")
