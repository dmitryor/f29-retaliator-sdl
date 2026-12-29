#!/usr/bin/env python3
"""Formats the C source with clang-format, or checks that it is formatted.

  python3 tools/format.py            rewrite the files that need it
  python3 tools/format.py --check    name them, and change nothing

The style is .clang-format. Two things keep the layout they were written in, because clang-format
has no option that does them justice: the initializers of arrays, and any other of several lines (a
palette, a table with one row to a weapon, a menu script), with the macros that make a row, and
#pragma lines, whose Watcom syntax it does not know. Two tables of `case` lines have
`// clang-format off` for the same reason. Everything else has one layout, whoever wrote it.

Even patch releases of clang-format lay some lines out differently, so only VERSION will do. It is
the one of Ubuntu 24.04, and pip has it for the rest. With another, or none, --check says that it
was skipped."""

import argparse
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
VERSION = "18.1.3"
NAMES = ("clang-format-18", "clang-format")

# Comments, strings and characters, whose text must not be taken for code.
OPAQUE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
# The value of a declared array, or any that starts with a brace.
INITIALIZER = re.compile(r"(\w[\s*]+\w+\s*(?:\[[^\]]*\]\s*)+=\s*(?=[A-Z]{2}|[{\"]))|"
                         r"(?<![=!<>+\-*/%&|^])=\s*\{")
# A #pragma, or a macro whose text starts with a brace, to the end of its last line.
DIRECTIVE = re.compile(r"^[ \t]*#[ \t]*(?:pragma\b|"
                       r"define[ \t]+\w+(?:\([^)]*\))?[ \t]*(?:\\\n)?[ \t]*\{)"
                       r"(?:[^\n]*\\\n)*[^\n]*", re.M)


def find_formatter():
    for name in NAMES:
        path = shutil.which(name)
        if path:
            text = subprocess.run([path, "--version"], capture_output=True, text=True).stdout
            if re.search(r"version %s\b" % re.escape(VERSION), text):
                return path
    return None


def blank(match):
    """The same length and lines, with the quotes of a string kept."""
    text = match.group(0)
    if text[0] == '"':
        return '"' + " " * (len(text) - 2) + '"'
    return re.sub(r"[^\n]", " ", text)


def kept_lines(text):
    """(first, last) of each statement or directive that keeps its layout, in order, from 1."""
    code = OPAQUE.sub(blank, text)
    spans = [(text.count("\n", 0, match.start()) + 1, text.count("\n", 0, match.end()) + 1)
             for match in DIRECTIVE.finditer(text)]
    position = 0
    while True:
        match = INITIALIZER.search(code, position)
        if not match:
            return sorted(spans)
        depth, end = 0, match.start()
        while end < len(code) and not (code[end] == ";" and depth == 0):
            depth += (code[end] in "{(") - (code[end] in "})")
            end += 1
        start = max(code.rfind(mark, 0, match.start()) for mark in ";{}") + 1
        start += len(code[start:]) - len(code[start:].lstrip())
        first, last = code.count("\n", 0, start) + 1, code.count("\n", 0, end) + 1
        if match.group(1) or code.count("\n", match.start(), end):
            spans.append((first, last))
        position = end


def format_once(tool, path, text):
    ranges, line = [], 1
    for first, last in kept_lines(text):
        if line < first:
            ranges.append((line, first - 1))
        line = max(line, last + 1)
    total = text.count("\n")
    if line <= total:
        ranges.append((line, total))
    command = [tool, "--style=file", "--assume-filename=%s" % path]
    command += ["--lines=%d:%d" % span for span in ranges]
    result = subprocess.run(command, input=text, capture_output=True, text=True, cwd=ROOT,
                            encoding="utf-8")
    if result.returncode:
        sys.exit("%s: %s" % (path, result.stderr.strip()))
    return result.stdout


def format_text(tool, path, text):
    """The text laid out as the file `path`, repeated until it stands still."""
    for _ in range(5):
        new = format_once(tool, path, text)
        if new == text:
            return new
        text = new
    sys.exit("%s: clang-format does not settle on a layout" % path)


def formatted(tool, path):
    """The text of a file, as it is and laid out."""
    old = path.read_text(encoding="utf-8")
    return old, format_text(tool, path, old)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true", help="change nothing; fail if a file would")
    parser.add_argument("paths", nargs="*", type=Path, help="default: every .c and .h in git")
    args = parser.parse_args()
    tool = find_formatter()
    if tool is None:
        need = "needs clang-format {0}: pip install clang-format=={0}".format(VERSION)
        message = "format: %s (" + need + ")"
        if not args.check:
            sys.exit(message % "cannot run")
        print(message % "skipped")
        return 0
    paths = [path.resolve() for path in args.paths]
    if not paths:
        listing = subprocess.run(["git", "ls-files", "-co", "--exclude-standard", "*.c", "*.h"],
                                 cwd=ROOT, capture_output=True, text=True, check=True).stdout
        paths = [ROOT / name for name in listing.split("\n") if name and (ROOT / name).exists()]
    with ThreadPoolExecutor() as pool:
        results = list(pool.map(lambda path: formatted(tool, path), paths))
    changed = [(path, new) for path, (old, new) in zip(paths, results) if new != old]
    for path, new in changed:
        if not args.check:
            path.write_text(new, encoding="utf-8")
        print("format: %s %s" % ("run tools/format.py on" if args.check else "rewrote",
                                 path.relative_to(ROOT)))
    if args.check and changed:
        return 1
    print("format: %d files, %s" % (len(paths), "%d rewritten" % len(changed) if changed else "OK"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
