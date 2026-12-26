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


# A rule is an optional "!" (exception) or "*." (wildcard)
# prefix plus dot-separated labels of letters/digits/hyphens
# (Unicode labels are punycode-encoded later). Anything else --
# whitespace, quotes, parentheses, semicolons, the raw-string
# terminator )PSL", HTML markup -- is not a PSL rule and must
# never reach the generated C++ blob.
RULE_RE = re.compile(
    r"^(!|\*\.)?[^\W_](?:[^\W_-]|-(?=[^\W_]))*"
    r"(?:\.[^\W_](?:[^\W_-]|-(?=[^\W_]))*)*$",
    re.UNICODE)
# After punycode conversion every rule is plain ASCII.
ALABEL_RE = re.compile(
    r"^(!|\*\.)?[a-z0-9](?:[a-z0-9-]*[a-z0-9])?"
    r"(?:\.[a-z0-9](?:[a-z0-9-]*[a-z0-9])?)*$")
VERSION_RE = re.compile(r"^\d{4}-\d{2}-\d{2}_\d{2}-\d{2}-\d{2}_UTC$")


def parse_rules(text):
    """Return (version, icann_rules, private_rules) in file order.

    Raises ValueError on anything that is not a well-formed PSL
    file: exactly one ICANN and one PRIVATE section, in order,
    each properly closed, a VERSION stamp of the expected
    shape, and rule lines matching RULE_RE. Callers must not
    write anything when this raises.
    """
    version = None
    section = None
    seen = []
    icann, private = [], []
    markers = {
        "// ===BEGIN ICANN DOMAINS===": ("icann", icann),
        "// ===BEGIN PRIVATE DOMAINS===": ("private", private),
    }
    ends = {
        "// ===END ICANN DOMAINS===": "icann",
        "// ===END PRIVATE DOMAINS===": "private",
    }
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if line.startswith("// VERSION:"):
            if version is not None:
                raise ValueError("duplicate VERSION line")
            version = line.split(":", 1)[1].strip()
        elif line in markers:
            name, section = markers[line]
            if name in seen:
                raise ValueError("duplicate %s section" % name)
            seen.append(name)
        elif line in ends:
            if section is None or ends[line] != seen[-1]:
                raise ValueError("section end out of order: %s" % line)
            section = None
        elif section is not None and line and not line.startswith("//"):
            if len(line) > 253 or not RULE_RE.match(line):
                raise ValueError("invalid PSL rule line: %r" % line[:80])
            section.append(line)
    if version is None or not VERSION_RE.match(version):
        raise ValueError("missing or malformed VERSION stamp")
    if seen != ["icann", "private"] or section is not None:
        raise ValueError("ICANN/PRIVATE sections missing or unclosed")
    return version, icann, private


def validate_rules(icann, private, rules):
    """Sanity-check counts and shape before anything is written.

    An empty file, an HTML error page, or a truncated download
    must fail here instead of overwriting the embedded list
    with a handful of rules. Thresholds are well below the
    current list (6953 ICANN + 3684 private, 326 wildcards,
    8 exceptions) so legitimate updates pass.
    """
    if len(icann) < 5000:
        raise ValueError("too few ICANN rules: %d" % len(icann))
    if len(private) < 1000:
        raise ValueError("too few private rules: %d" % len(private))
    wildcards = sum(r.startswith("*.") for r in rules)
    exceptions = sum(r.startswith("!") for r in rules)
    if wildcards < 100:
        raise ValueError("too few wildcard rules: %d" % wildcards)
    if exceptions < 1:
        raise ValueError("no exception rules")
    for rule in rules:
        if not ALABEL_RE.match(rule):
            raise ValueError("invalid rule after punycode: %r" % rule[:80])
    for known in ("co.uk", "github.io", "*.sch.uk"):
        if known not in rules:
            raise ValueError("expected rule missing: %s" % known)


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
    # Validate everything before touching TARGET: on any error
    # the embedded list stays exactly as it was.
    try:
        version, icann, private = parse_rules(raw.decode("utf-8"))
        rules = [to_alabel(r) for r in icann + private]
        validate_rules(icann, private, rules)
    except (ValueError, UnicodeError) as e:
        sys.exit("invalid public suffix list input: %s" % e)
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
