#!/usr/bin/env python3
"""Regenerate the embedded public suffix list in src/cookies_jar.cpp.

Downloads https://publicsuffix.org/list/public_suffix_list.dat (or
reads a local copy with --input), converts every rule to punycode
(A-label) form, and rewrites the kPublicSuffixRules blob plus the
counts/version/hash in its comment. Run from anywhere; paths are
resolved relative to this script. Use --check to verify the embedded
list matches the downloaded one without writing.
"""

import argparse
import datetime
import hashlib
import pathlib
import re
import sys
import urllib.request

URL = "https://publicsuffix.org/list/public_suffix_list.dat"
ROOT = pathlib.Path(__file__).resolve().parent.parent
TARGET = ROOT / "src" / "cookies_jar.cpp"


def parse_rules(text):
    """Return (version, icann_rules, private_rules) in file order."""
    version = "unknown"
    section = None
    icann, private = [], []
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("// VERSION:"):
            version = line.split(":", 1)[1].strip()
        elif "===BEGIN ICANN DOMAINS===" in line:
            section = icann
        elif "===BEGIN PRIVATE DOMAINS===" in line:
            section = private
        elif "===END" in line:
            section = None
        elif section is not None and line and not line.startswith("//"):
            section.append(line)
    return version, icann, private


def to_alabel(rule):
    prefix = ""
    if rule.startswith("!"):
        prefix, rule = "!", rule[1:]
    labels = []
    for label in rule.split("."):
        if label == "*":
            labels.append(label)
        else:
            labels.append(label.encode("idna").decode("ascii"))
    return prefix + ".".join(labels)


def render_blob(rules):
    """Adjacent raw-string literals, each under 8 KiB."""
    chunks, cur = [], ""
    for rule in rules:
        piece = rule + "\n"
        if cur and len(cur) + len(piece) > 8000:
            chunks.append(cur)
            cur = ""
        cur += piece
    if cur:
        chunks.append(cur)
    body = "\n".join('    R"PSL(%s)PSL"' % chunk for chunk in chunks)
    return "const char kPublicSuffixRules[] =\n" + body + ";"


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--input", help="local public_suffix_list.dat copy")
    ap.add_argument("--check", action="store_true",
                    help="exit non-zero if the embedded list is stale")
    args = ap.parse_args()

    if args.input:
        raw = pathlib.Path(args.input).read_bytes()
    else:
        with urllib.request.urlopen(URL, timeout=30) as resp:
            raw = resp.read()
    digest = hashlib.sha256(raw).hexdigest()
    version, icann, private = parse_rules(raw.decode("utf-8"))
    rules = [to_alabel(r) for r in icann + private]
    if len(set(rules)) != len(rules):
        sys.exit("duplicate rules after punycode conversion")
    wildcards = sum(r.startswith("*.") for r in rules)
    exceptions = sum(r.startswith("!") for r in rules)
    non_ascii = sum(any(ord(c) > 127 for c in r) for r in icann + private)
    today = datetime.date.today().isoformat()

    src = TARGET.read_text(encoding="utf-8")
    blob_re = re.compile(
        r"const char kPublicSuffixRules\[\] =\n(?:    R\"PSL\(.*?\)PSL\"\n?)+;",
        re.S)
    if not blob_re.search(src):
        sys.exit("kPublicSuffixRules blob not found in %s" % TARGET)
    new_src = blob_re.sub(lambda m: render_blob(rules), src, count=1)

    comment_re = re.compile(
        r"// Embedded public suffix list:.*?// itself is still allowed by the callers \(host-only\)\.",
        re.S)
    comment = (
        "// Embedded public suffix list: the complete list (ICANN + private\n"
        "// sections, %d rules: %d ICANN + %d private, including %d\n"
        "// wildcard rules and %d exception rules) from\n"
        "// https://publicsuffix.org/list/public_suffix_list.dat\n"
        "// (VERSION: %s, retrieved %s,\n"
        "// SHA256 of the .dat file: %s).\n"
        "// Regenerate with scripts/update_public_suffix_list.py.\n"
        "// Non-ASCII rules (%d) are stored in punycode (A-label) form,\n"
        "// matching the IDNA-encoded request host; a Unicode domain is\n"
        "// IDNA-encoded before lookup below. One rule per line\n"
        "// (split into adjacent literals under 8 KiB each for\n"
        "// compilers with a string-literal size limit); wildcard\n"
        "// rules keep their \"*.\" prefix and exception rules their \"!\".\n"
        "// A cookie must never be scoped to a public suffix (Domain=co.uk\n"
        "// would reach every *.co.uk); a domain equal to the request host\n"
        "// itself is still allowed by the callers (host-only)."
        % (len(rules), len(icann), len(private), wildcards, exceptions,
           version, today, digest, non_ascii))
    if not comment_re.search(new_src):
        sys.exit("PSL comment block not found in %s" % TARGET)
    new_src = comment_re.sub(lambda m: comment, new_src, count=1)

    if args.check:
        # The retrieved date and hash legitimately differ between
        # runs; compare the rule blob only.
        old_blob = blob_re.search(src).group(0)
        if old_blob != render_blob(rules):
            print("embedded PSL is stale (version %s)" % version)
            return 1
        print("embedded PSL is current (version %s, %d rules)"
              % (version, len(rules)))
        return 0
    TARGET.write_text(new_src, encoding="utf-8")
    print("wrote %d rules (version %s, sha256 %s) to %s"
          % (len(rules), version, digest, TARGET))
    return 0


if __name__ == "__main__":
    sys.exit(main())
