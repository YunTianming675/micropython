"""Run MicroPython's single-board tests on DNRA8P1 (requires pyserial and openpyxl).

    python run_official_test.py --list
    python run_official_test.py COM15
    python run_official_test.py COM15 -d basics float -o reports/result.xlsx

Start at an idle REPL. The official runner soft-resets the board. Some tests
need unittest, wiring, network access or files on the board, and may write
to its filesystem. Missing prerequisites can cause failures.
Reports are saved after each group. An explicit .xlsx filename is overwritten.
Exit codes: 0 success, 1 failed tests, 2 incomplete run or invalid arguments.
"""

import argparse
from collections import Counter
from datetime import datetime
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

from openpyxl import Workbook
from openpyxl.cell.cell import ILLEGAL_CHARACTERS_RE
from openpyxl.styles import Font, PatternFill


TESTS = Path(__file__).resolve().parents[3] / "tests"
# Fixtures, host-only tests and suites with a different runner or pass criterion.
EXCLUDED = {
    "assets", "feature_check", "target_wiring", "tools",
    "cmdline", "jni", "cpydiff", "internal_bench", "perf_bench",
}


def discover_groups():
    groups = {}
    for directory in sorted(TESTS.iterdir()):
        name = directory.name
        if not directory.is_dir() or name in EXCLUDED or name.startswith((".", "_", "multi_")):
            continue
        if name == "inlineasm":
            directory /= "thumb"
        elif name == "ports":
            directory /= "renesas-ra8"
        if any(directory.glob("*.py")):
            groups[name] = directory.relative_to(TESTS).as_posix()
    return groups


def run_board_tests():
    """Run the official runner with DNRA8P1 reset handling in this child only."""
    sys.path.insert(0, str(TESTS))
    import test_utils
    from test_utils import base_path, normalize_newlines, pyboard

    class DNRA8P1Board(pyboard.Pyboard):
        def _enter_raw_repl_unprotected(self, soft_reset, timeout_overall):
            # Let pyboard enter raw mode, leaving the '>' prompt unread.
            super()._enter_raw_repl_unprotected(False, timeout_overall)
            if not soft_reset:
                return

            self.in_raw_repl = False
            if self.read_until(1, b">", timeout_overall=timeout_overall) != b">":
                raise pyboard.PyboardError("could not enter raw repl: missing prompt")
            self.serial.write(b"\x04")
            # DNRA8P1 restarts the VM without printing "MPY: soft reboot".
            # Require the fresh banner, leaving its '>' for exec_raw_no_follow().
            banner = b"raw REPL; CTRL-B to exit\r\n"
            data = self.read_until(1, banner, timeout_overall=timeout_overall)
            if data != b"OK\r\n" + banner and not (
                b"soft reboot\r\n" in data and data.endswith(banner)
            ):
                raise pyboard.PyboardError(f"could not enter raw repl after soft reset: {data!r}")
            self.in_raw_repl = True

        def exec_(self, command, timeout=10, data_consumer=None):
            if data_consumer is None:
                return super().exec_(command, timeout)

            # test_utils checks this prefix before normalising newlines. DNRA8P1
            # prints LF. Translate just the marker, even when read byte by byte.
            remaining = b"START TEST\n"

            def consume(data):
                nonlocal remaining
                if remaining:
                    if data.startswith(remaining):
                        data = data.replace(b"\n", b"\r\n", 1)
                        remaining = b""
                    elif remaining.startswith(data):
                        remaining = remaining[len(data):]
                    else:
                        remaining = b""
                data_consumer(data)

            return super().exec_(command, timeout, consume)

    # run-tests.py normalizes only the board's byteorder output before comparing
    # it with CPython's output, which ends in CRLF on Windows.
    byteorder_check = base_path("feature_check/byteorder.py")
    attrtuple_test = base_path("basics/attrtuple2.py")
    check_output = subprocess.check_output

    def host_check_output(*args, **kwargs):
        output = check_output(*args, **kwargs)
        command = args[0] if args else kwargs.get("args")
        if not isinstance(command, (list, tuple)) or not command:
            return output
        if command[-1] == byteorder_check:
            return normalize_newlines(output)
        # Windows CPython skips the three os.uname() checks. Supply their
        # expected results so the runner still compares every board output line.
        if (
            command[-1] == attrtuple_test
            and sys.platform == "win32"
            and not hasattr(os, "uname")
            and normalize_newlines(output) == b"SKIP\n"
        ):
            return b"True\nTrue\nTrue\n"
        return output

    # Raw REPL reports <stdin> for source sent over serial. Restore the known
    # filename only in this test's callback frames before the official .exp check.
    weakref_test = "basics/weakref_callback_exception.py"
    run_remote = test_utils.run_script_on_remote_target

    def run_board_script(pyb, args, test_file, is_special, requires_target_wiring):
        had_crash, output = run_remote(pyb, args, test_file, is_special, requires_target_wiring)
        if not had_crash and test_file == base_path(weakref_test):
            output = re.sub(
                rb'(?m)^  File "<stdin>"(?=, line \d+, in callback\r?$)',
                b'  File "' + weakref_test.encode() + b'"',
                output,
            )
        return had_crash, output

    original_board = pyboard.Pyboard
    pyboard.Pyboard = DNRA8P1Board
    test_utils.run_script_on_remote_target = run_board_script
    subprocess.check_output = host_check_output
    try:
        runpy.run_path(str(TESTS / "run-tests.py"), run_name="__main__")
    finally:
        subprocess.check_output = check_output
        test_utils.run_script_on_remote_target = run_remote
        pyboard.Pyboard = original_board


def run_group(args, directory, result_dir):
    # run-tests.py exits before writing JSON if the device lacks unittest.
    # Keep its completed results in that case and resume after the affected test.
    files = sorted(p.relative_to(TESTS).as_posix() for p in (TESTS / directory).glob("*.py"))
    results = {}
    env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONDONTWRITEBYTECODE="1")
    env.setdefault("MICROPY_CPYTHON3", sys.executable)
    command = [
        sys.executable, "-u", str(Path(__file__).resolve()), "--runner",
        "-t", args.port, "-b", str(args.baud), "-r", str(result_dir),
    ]
    report = result_dir / "_results.json"
    selection = ["-d", directory]
    while selection:
        missing = None
        with subprocess.Popen(
            command + selection,
            cwd=TESTS,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            encoding="utf-8",
            errors="replace",
        ) as runner:
            for line in runner.stdout:
                print(line, end="", flush=True)
                match = re.match(r"(pass|FAIL|skip|lrge)\s+(\S+\.py)\s*(.*)", line)
                if match:
                    status, path, reason = match.groups()
                    if status == "lrge":
                        status, reason = "skip", "too large"
                    results[path] = status.lower(), reason
                elif match := re.match(r"error: test (.+) requires unittest", line):
                    missing = match[1]

        if report.exists():
            with report.open(encoding="utf-8") as stream:
                for path, status, reason in json.load(stream)["results"]:
                    results[path] = status, reason
            break
        if missing not in files or missing in results:
            if not results:
                raise RuntimeError(f"{directory}: run-tests.py exited without results ({runner.returncode})")
            break
        results[missing] = "error", "requires unittest on the board"
        selection = files[files.index(missing) + 1:]

    incomplete = ("not run", "Official runner stopped early")
    return [(path, *results.get(path, incomplete)) for path in files]


def read_output(path):
    if not path.is_file():
        return ""
    text = path.read_text(encoding="utf-8", errors="backslashreplace")
    text = ILLEGAL_CHARACTERS_RE.sub(lambda m: repr(m[0])[1:-1], text)
    return text if len(text) <= 32767 else text[:32750] + "\n[truncated]"


def add_sheet(book, name, results, result_dir):
    sheet = book.create_sheet(name)
    counts = Counter(status for _, status, _ in results)
    summary = "    ".join(f"{status.upper()} {n}" for status, n in sorted(counts.items()))
    sheet.append([f"{name}    {len(results)} scripts    {summary}"])
    sheet.merge_cells("A1:E1")
    sheet.append(["Test script", "Result", "Reason", "Expected output", "Actual output"])
    sheet.freeze_panes = "A3"
    for column, width in zip("ABCDE", (55, 13, 38, 55, 55)):
        sheet.column_dimensions[column].width = width
    for row in sheet["A1:E2"]:
        for cell in row:
            cell.fill = PatternFill("solid", fgColor="194763")
            cell.font = Font(bold=True, color="FFFFFF")

    colors = {"pass": "13745A", "fail": "B42318", "error": "B42318", "ignored": "995500"}
    for row, (path, status, reason) in enumerate(results, 3):
        expected = actual = ""
        if status in ("fail", "ignored"):
            base = path.replace("/", "_")
            expected = read_output(result_dir / (base + ".exp"))
            actual = read_output(result_dir / (base + ".out"))
        # Test output can begin with '=' or look like an Excel error.
        for col, value in enumerate((path, status.upper(), reason, expected, actual), 1):
            sheet.cell(row, col, value).data_type = "s"
        sheet.cell(row, 2).font = Font(bold=True, color=colors.get(status, "526576"))
    sheet.auto_filter.ref = f"A2:E{sheet.max_row}"
    return counts


def main():
    groups = discover_groups()
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("port", nargs="?", help="serial port, e.g. COM15")
    parser.add_argument("-b", "--baud", type=int, default=115200, help="baud rate (default: 115200)")
    parser.add_argument(
        "-d", "--test-dirs", nargs="+", choices=groups, metavar="GROUP",
        help="groups from --list (default: all)",
    )
    parser.add_argument(
        "-o", "--output", type=Path, help="xlsx file or directory (default: current directory)"
    )
    parser.add_argument("--list", action="store_true", help="list test groups without connecting")
    args = parser.parse_args()
    if args.list:
        for name, directory in groups.items():
            print(f"{name:18} tests/{directory}")
        return 0
    if not args.port or args.baud <= 0:
        parser.error("a serial port and positive baud rate are required")

    output = args.output or Path.cwd()
    if output.is_dir() or not output.suffix:
        output /= datetime.now().strftime("%Y_%m_%d_%H-%M.xlsx")
        if output.exists():
            parser.error(f"{output} already exists, use -o to specify another filename")
    if output.suffix.lower() != ".xlsx":
        parser.error("output file must end in .xlsx")
    output.parent.mkdir(parents=True, exist_ok=True)

    book = Workbook()
    book.remove(book.active)
    total = Counter()
    for name in dict.fromkeys(args.test_dirs or groups):
        print(f"\nRunning tests/{groups[name]} on {args.port}", flush=True)
        with TemporaryDirectory(prefix="micropython-tests-") as tmp:
            results = run_group(args, groups[name], Path(tmp))
            total.update(add_sheet(book, name, results, Path(tmp)))
        book.save(output)
        print(f"Saved {output.resolve()}", flush=True)
        if total["not run"]:
            print("Official runner stopped early. Saved partial results.", file=sys.stderr)
            return 2
    return 2 if total["error"] else int(bool(total["fail"]))


if __name__ == "__main__":
    if sys.argv[1:2] == ["--runner"]:
        del sys.argv[1]
        run_board_tests()
        sys.exit(0)
    try:
        sys.exit(main())
    except (OSError, RuntimeError) as exc:
        print(f"Test interrupted: {exc}", file=sys.stderr)
        sys.exit(2)
