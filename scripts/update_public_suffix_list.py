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
# (Unicode labels are punycode-encoded later; an already-
# punycode xn-- label is accepted and validated in to_alabel).
# Anything else -- whitespace, quotes, parentheses,
# semicolons, the raw-string terminator )PSL", HTML markup --
# is not a PSL rule and must never reach the generated C++
# blob.
_LABEL = r"(?:(?i:xn--)[a-z0-9]+(?:-[a-z0-9]+)*" \
         r"|[^\W_](?:[^\W_-]|-(?=[^\W_]))*)"
RULE_RE = re.compile(
    r"^(!|\*\.)?" + _LABEL + r"(?:\." + _LABEL + r")*$",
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
    # The real file is a few hundred KiB of plain text. A huge
    # or control-character-laden download is not a PSL file,
    # whatever its rule lines look like.
    if len(text) > 4 * 1024 * 1024:
        raise ValueError("input too large: %d chars" % len(text))
    for ch in text:
        if (ord(ch) < 0x20 and ch not in "\n\r\t") or ord(ch) == 0x7F:
            raise ValueError("control character in input: %r" % ch)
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
        if len(raw_line) > 1024:
            raise ValueError("line too long: %d chars" % len(raw_line))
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
            labels = line.lstrip("!").removeprefix("*.").split(".")
            # RULE_RE already excludes these; check explicitly so
            # the invariants survive a regex edit: no empty or
            # over-long labels, no all-numeric final label (an
            # IP-like rule is never a public suffix), and an
            # exception needs a parent to be an exception to.
            if any(not label or len(label) > 63 for label in labels):
                raise ValueError("invalid PSL rule line: %r" % line[:80])
            if labels[-1].isdigit():
                raise ValueError("numeric final label: %r" % line[:80])
            if line.startswith("!") and len(labels) < 2:
                raise ValueError("exception without parent: %r" % line[:80])
            section.append(line)
    if version is None or not VERSION_RE.match(version):
        raise ValueError("missing or malformed VERSION stamp")
    if seen != ["icann", "private"] or section is not None:
        raise ValueError("ICANN/PRIVATE sections missing or unclosed")
    return version, icann, private


def validate_rules(icann, private, icann_rules, private_rules):
    """Sanity-check counts and shape before anything is written.

    An empty file, an HTML error page, or a truncated download
    must fail here instead of overwriting the embedded list
    with a handful of rules. Thresholds are well below the
    current list (6953 ICANN + 3684 private, 326 wildcards,
    8 exceptions) so legitimate updates pass; the upper bounds
    and the structural checks below are what a crafted list
    runs into. icann/private are the raw rules (for counts),
    icann_rules/private_rules their punycode forms.
    """
    if not 5000 <= len(icann) <= 20000:
        raise ValueError("implausible ICANN rule count: %d" % len(icann))
    if not 1000 <= len(private) <= 20000:
        raise ValueError("implausible private rule count: %d"
                         % len(private))
    rules = icann_rules + private_rules
    if len(set(rules)) != len(rules):
        raise ValueError("duplicate rules after punycode conversion")
    wildcards = sum(r.startswith("*.") for r in rules)
    exceptions = sum(r.startswith("!") for r in rules)
    if not 100 <= wildcards <= 2000:
        raise ValueError("implausible wildcard rule count: %d" % wildcards)
    if not 1 <= exceptions <= 64:
        raise ValueError("implausible exception rule count: %d"
                         % exceptions)
    for rule in rules:
        if len(rule) > 253 or not ALABEL_RE.match(rule):
            raise ValueError("invalid rule after punycode: %r" % rule[:80])
        labels = rule.lstrip("!").removeprefix("*.").split(".")
        if any(len(label) > 63 for label in labels):
            raise ValueError("label too long after punycode: %r"
                             % rule[:80])
        if labels[-1].isdigit() or len(labels[-1]) < 2:
            raise ValueError("invalid final label: %r" % rule[:80])
    for known in ("com", "org", "net", "uk", "co.uk", "ac.uk",
                  "jp", "co.jp", "de", "au", "com.au", "io",
                  "github.io", "appspot.com", "s3.amazonaws.com",
                  "*.sch.uk", "!city.kawasaki.jp"):
        if known not in rules:
            raise ValueError("expected rule missing: %s" % known)
    # Structural consistency, the part a crafted list abuses:
    # an exception rule (!co.uk) makes its target registrable
    # again, so it is only meaningful -- and only accepted --
    # against a wildcard covering its siblings (*.kawasaki.jp
    # for !city.kawasaki.jp) in the same section, and never
    # for a domain that is itself a plain suffix rule. A
    # wildcard parent is likewise never a plain rule, and no
    # plain rule sits directly under one (it would already be
    # covered); the real list satisfies all of this.
    plain = {r for r in rules if not r.startswith(("!", "*."))}
    wild_parents = {r[2:] for r in rules if r.startswith("*.")}
    for section_rules in (icann_rules, private_rules):
        section_wild = {r[2:] for r in section_rules
                        if r.startswith("*.")}
        for rule in section_rules:
            if rule.startswith("!"):
                target = rule[1:]
                parent = target.split(".", 1)[1]
                if target in plain:
                    raise ValueError(
                        "exception for a plain suffix rule: %r" % rule)
                if parent not in section_wild:
                    raise ValueError(
                        "exception without wildcard parent: %r" % rule)
    for parent in wild_parents:
        if parent in plain:
            raise ValueError("wildcard parent is a plain rule: %r"
                             % parent)
    for rule in plain:
        if "." in rule and rule.split(".", 1)[1] in wild_parents:
            raise ValueError("plain rule under a wildcard: %r" % rule)


def to_alabel(rule):
    prefix = ""
    if rule.startswith("!"):
        prefix, rule = "!", rule[1:]
    labels = []
    for label in rule.split("."):
        if label == "*":
            labels.append(label)
        elif label.lower().startswith("xn--"):
            # Already an A-label: it must decode and re-encode
            # to itself, or it is a broken rule no host lookup
            # will ever produce.
            decoded = label.encode("ascii").decode("idna")
            if decoded.encode("idna").decode("ascii") != label.lower():
                raise ValueError("invalid punycode label: %r" % label)
            labels.append(label.lower())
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

    # Read at most the size parse_rules accepts, plus one byte
    # so an oversized input is detected rather than truncated.
    if args.input:
        with open(args.input, "rb") as f:
            raw = f.read(4 * 1024 * 1024 + 1)
    else:
        with urllib.request.urlopen(URL, timeout=30) as resp:
            raw = resp.read(4 * 1024 * 1024 + 1)
    digest = hashlib.sha256(raw).hexdigest()
    # Validate everything before touching TARGET: on any error
    # the embedded list stays exactly as it was.
    try:
        version, icann, private = parse_rules(raw.decode("utf-8"))
        icann_rules = [to_alabel(r) for r in icann]
        private_rules = [to_alabel(r) for r in private]
        validate_rules(icann, private, icann_rules, private_rules)
        rules = icann_rules + private_rules
    except (ValueError, UnicodeError) as e:
        sys.exit("invalid public suffix list input: %s" % e)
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
