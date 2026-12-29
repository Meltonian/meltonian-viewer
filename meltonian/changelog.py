#!/usr/bin/env python3
"""Release notes from CHANGELOG.md, for release.bat.

  changelog.py notes <out-file>          write the "Unreleased" section's text to out-file
                                         (exit 1 when it's empty, so the caller can fall back)
  changelog.py stamp <tag> <label>       turn "## Unreleased" into "## <tag> <label>" and start
                                         a new, empty Unreleased section above it
  changelog.py latest <out-file>         write the newest released section's text to out-file and
                                         print its tag (for a stable release of a tested build)
  changelog.py promote <tag> <label> <from-tag>
                                         add "## <tag> <label>" saying <from-tag> is now the main download
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CHANGELOG = ROOT / "CHANGELOG.md"
UNRELEASED = "## Unreleased"


def read():
    return CHANGELOG.read_text(encoding="utf-8") if CHANGELOG.exists() else ""


def unreleased_body(text):
    start = text.find(UNRELEASED)
    if start < 0:
        return ""
    body_start = start + len(UNRELEASED)
    m = re.search(r"^## ", text[body_start:], re.M)
    body = text[body_start:body_start + m.start()] if m else text[body_start:]
    return body.strip()


def drop_empty_headings(body):
    """Remove "### Heading" lines that have nothing under them."""
    parts = re.split(r"(?m)^(### .*)$", body)
    out = parts[0].strip()
    for i in range(1, len(parts), 2):
        content = parts[i + 1].strip() if i + 1 < len(parts) else ""
        if content:
            out += ("\n\n" if out else "") + parts[i] + "\n" + content
    return out.strip()


def released_sections(text):
    """(heading line, body) for each section after Unreleased, newest first."""
    out = []
    for m in re.finditer(r"(?m)^## (.*)$", text):
        if m.group(0).strip() == UNRELEASED:
            continue
        nxt = re.search(r"(?m)^## ", text[m.end():])
        body = text[m.end():m.end() + nxt.start()] if nxt else text[m.end():]
        out.append((m.group(1).strip(), body.strip()))
    return out


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "notes":
        body = drop_empty_headings(unreleased_body(read()))
        if not re.search(r"^\s*[-*] ", body, re.M):
            return 1
        pathlib.Path(sys.argv[2]).write_text(body + "\n", encoding="utf-8")
        return 0
    if len(sys.argv) >= 4 and sys.argv[1] == "stamp":
        text = read()
        if UNRELEASED not in text:
            return 1
        heading = "## %s %s" % (sys.argv[2], " ".join(sys.argv[3:]))
        body = drop_empty_headings(unreleased_body(text))
        start = text.find(UNRELEASED)
        rest = text[start + len(UNRELEASED):]
        m = re.search(r"^## ", rest, re.M)
        after = rest[m.start():] if m else ""
        fresh = UNRELEASED + "\n\n### New\n\n### Changed\n\n### Fixed\n\n" + heading + "\n\n" + body + "\n\n"
        CHANGELOG.write_text(text[:start] + fresh + after, encoding="utf-8")
        return 0
    if len(sys.argv) >= 3 and sys.argv[1] == "latest":
        sections = released_sections(read())
        if not sections:
            return 1
        heading, body = sections[0]
        pathlib.Path(sys.argv[2]).write_text(body + "\n", encoding="utf-8")
        print(heading.split()[0])
        return 0
    if len(sys.argv) >= 5 and sys.argv[1] == "promote":
        text = read()
        start = text.find(UNRELEASED)
        if start < 0:
            return 1
        rest = text[start:]
        m = re.search(r"(?m)^## ", rest[len(UNRELEASED):])
        at = start + len(UNRELEASED) + (m.start() if m else len(rest) - len(UNRELEASED))
        section = "## %s %s\n\nThe test build %s is now the main download, with no other changes: see below.\n\n" % (
            sys.argv[2], sys.argv[3], sys.argv[4])
        CHANGELOG.write_text(text[:at] + section + text[at:], encoding="utf-8")
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
