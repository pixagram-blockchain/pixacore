#!/usr/bin/env python3
"""Summary of the unit test results (the JUnit files of chain_test and plugin_test), as Markdown.

Usage: unit_test_summary.py <directory with chain_test_results.xml and plugin_test_results.xml>

Prints the number of cases that ran and every case that failed, with its first message. Exits with 1
when a case failed or when no result file could be read, so it can also be used as a check.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

# Boost.Test writes one <testcase> per case; a failed one holds <failure>, <error> or both.
CASE = re.compile(r'<testcase\b([^>]*?)(/>|>(.*?)</testcase>)', re.S)
ATTRIBUTE = re.compile(r'(\w+)="([^"]*)"')
# The detail of a failure: "- file   : x.cpp", "- line   : 12", "- message: ..." inside a CDATA block.
DETAIL = re.compile(r"<(?:failure|error)\b[^>]*>\s*<!\[CDATA\[(.*?)\]\]>", re.S)
FIELD = re.compile(r"^- (file|line|message)\s*: ?(.*)$", re.M)


def read(path: Path) -> tuple[int, list[tuple[str, str]]]:
    """Cases that ran and the failed ones of a merged JUnit file."""
    text = path.read_text(errors="replace")
    ran = 0
    failed = []
    for attributes, _, body in CASE.findall(text):
        fields = dict(ATTRIBUTE.findall(attributes))
        if body and "<skipped" in body:
            continue
        ran += 1
        if body and ("<failure" in body or "<error" in body):
            found = DETAIL.search(body)
            detail = dict(FIELD.findall(found.group(1))) if found else {}
            where = f'{detail.get("file", "")}:{detail.get("line", "")}'.strip(":")
            message = " ".join(detail.get("message", "").split())
            first = f"{where}: {message}" if where and message else where or message or "failed without a message"
            failed.append((f'{fields.get("classname", "")}/{fields.get("name", "")}', first[:240]))
    return ran, failed


def main() -> int:
    directory = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    status = 0
    seen = False
    for binary in ("chain_test", "plugin_test"):
        path = directory / f"{binary}_results.xml"
        if not path.is_file():
            print(f"### {binary}\n\nNo results: `{path.name}` was not written.\n")
            status = 1
            continue
        seen = True
        ran, failed = read(path)
        print(f"### {binary}\n\n{ran} cases ran, {len(failed)} failed.\n")
        if failed:
            status = 1
            print("| Case | First message |\n|---|---|")
            for name, message in failed:
                print(f"| `{name}` | {message.replace('|', '/')} |")
            print()
    return status if seen else 1


if __name__ == "__main__":
    sys.exit(main())
