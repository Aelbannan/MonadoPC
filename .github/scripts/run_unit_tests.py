#!/usr/bin/env python3
"""Builds and runs the unit tests of a build directory, and shows what failed where it is easy to read:
in the summary of the run on GitHub, as annotations, and in <build>/unit-tests.log, which build.yml
keeps as a small artifact. The log of the whole job is far too long for that."""

import os
import subprocess
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

# GitHub shows summaries up to 1 MB, for all tests together
MAX_LINES = 80
MAX_LINE_LENGTH = 500


def run(command: list, log) -> int:
    """Shows the output and also writes it to the log."""
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    for line in process.stdout:
        sys.stdout.buffer.write(line)
        sys.stdout.buffer.flush()
        log.write(line)
    return process.wait()


def last_lines(text: str) -> str:
    lines = [line[:MAX_LINE_LENGTH] for line in text.strip().splitlines()]
    skipped = len(lines) - MAX_LINES
    if skipped > 0:
        lines = [f"... {skipped} more lines, see the artifact"] + lines[-MAX_LINES:]
    return "\n".join(lines)


def failed_tests(junit: Path) -> list:
    """Name, reason and output of each. A test that could not start or crashed counts as well."""
    failed = []
    for case in ElementTree.parse(junit).getroot().iter("testcase"):
        failure = case.find("failure")
        if case.get("status") == "fail" or failure is not None:
            reason = failure.get("message", "") if failure is not None else ""
            failed.append((case.get("name"), reason or "Failed", case.findtext("system-out") or ""))
    return failed


def annotation(title: str, message: str) -> str:
    message = message.replace("%", "%25").replace("\r", "").replace("\n", "%0A")
    return f"::error title={title}::{message}"


def report(problems: list) -> None:
    summary = []
    for name, reason, output in problems:
        output = last_lines(output)
        # After the output, so that a long one does not hide it. Annotations are cut off after 4 KB.
        print(annotation(name, f"{reason}\n{output[-3000:]}"))
        fence = "````"
        summary.append(f"### {name}: {reason}\n\n{fence}\n{output or '(no output)'}\n{fence}\n")
    path = os.environ.get("GITHUB_STEP_SUMMARY")
    if path:
        with open(path, "a", encoding="utf-8") as file:
            file.write("## Unit tests that failed\n\n" + "\n".join(summary))


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")  # Windows has another one
    build = Path(sys.argv[1]).resolve()
    log_path = build / "unit-tests.log"
    junit = build / "unit-tests.xml"
    junit.unlink(missing_ok=True)
    with open(log_path, "wb") as log:
        result = run(["cmake", "--build", str(build), "--target", "monado_unit_tests"], log)
        if result == 0:
            result = run(["ctest", "--test-dir", str(build), "--output-on-failure", "--no-tests=error",
                          "--output-junit", str(junit)], log)
    if result == 0:
        return 0
    try:
        problems = failed_tests(junit) if junit.exists() else []
    except ElementTree.ParseError:  # Such as control characters that a test printed
        problems = []
    if not problems:
        problems = [("Unit tests", f"Did not build or run (exit code {result})",
                     log_path.read_text(encoding="utf-8", errors="replace"))]
    sys.stdout.flush()
    report(problems)
    return result


if __name__ == "__main__":
    sys.exit(main())
