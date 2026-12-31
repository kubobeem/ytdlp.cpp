#!/usr/bin/env python3
"""Regenerate the embedded public suffix list in src/cookies_jar.cpp.

Downloads https://publicsuffix.org/list/public_suffix_list.dat (or
reads a local copy with --input), converts every rule to punycode
(A-label) form, and rewrites the kPublicSuffixRules blob plus the
counts/version/hash in its comment. Run from anywhere; paths are
resolved relative to this script. Use --check to verify the embedded
list matches the downloaded one without writing: the rule blob and
the recorded counts, VERSION stamp and SHA256 must all agree with
the input (only the retrieval date may differ), so a hand-edited
blob or a stale provenance comment is reported, not passed over.

The input is not trusted just because it parses. Deleting rules
makes the deleted suffixes registrable again, and an exception
rule (!city.kawasaki.jp) does the same for its target, so both
directions are checked against the currently embedded list:
exception rules are pinned to the known set below, wildcard
deletions and mass deletions are rejected, and a legitimate
update that trips a delta check needs an explicit
--allow-large-delta after eyeballing the diff. Adding a genuinely
new exception rule means adding it to KNOWN_EXCEPTIONS in the
same commit. --expect-sha256 pins the input hash when it was
obtained out of band.

The embedded list is not trusted either: it is the baseline
every delta is measured against, so a hand-edited blob could
otherwise legitimise its own contents (an exception planted in
the blob used to exempt the same exception in the input, and a
blob already cut down made the next cut look small). The
baseline is therefore validated against the same pins, its
recorded counts must match the blob, the input VERSION must
not roll back, and anchored count floors below stop the
deletion budget being spent a little at a time over many
updates. Raising a floor after a reviewed upstream cleanup
means editing the baseline constants here in the same commit.
"""

import argparse
import datetime
import hashlib
import pathlib
import re
import sys
import unicodedata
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


def _is_rule_line(line):
    """RULE_RE, plus IDN labels carrying combining marks.

    Python's \\w excludes Mn/Mc marks, so a legitimate rule
    whose label needs one (the Balinese rule under .id in
    the current upstream list) failed RULE_RE and made the
    whole update unusable. Accept a label structurally
    instead: it starts with a letter/digit, continues with
    letters, marks, digits or interior hyphens, and must
    IDNA-encode (to_alabel re-validates the A-label form).
    Punctuation, quotes, whitespace and a leading mark
    stay rejected.
    """
    if RULE_RE.match(line):
        return True
    body = line[1:] if line.startswith("!") else line
    if body.startswith("*."):
        body = body[2:]
    if not body or body.startswith((".", "-")):
        return False
    for label in body.split("."):
        if not label or label.startswith("-") or label.endswith("-"):
            return False
        if unicodedata.category(label[0])[0] not in "LN":
            return False
        for ch in label:
            if ch == "-":
                continue
            if unicodedata.category(ch)[0] not in "LMN":
                return False
        try:
            label.encode("idna")
        except UnicodeError:
            return False
    return True

# Rules whose absence would mean the input is not the real list
# (or has been cut down): common suffixes across regions plus
# the private-section anchors the cookie code relies on.
# 80 rules; tests/test_update_public_suffix_list.py pins the
# count so this comment cannot drift from the tuple again.
KNOWN_RULES = (
    "com", "org", "net", "edu", "gov", "mil", "int", "info",
    "biz", "io", "uk", "co.uk", "ac.uk", "gov.uk", "*.sch.uk",
    "jp", "co.jp", "ac.jp", "ne.jp", "or.jp", "*.ck", "de",
    "au", "com.au", "nz", "co.nz", "ca", "fr", "it", "es",
    "nl", "se", "ch", "at", "be", "dk", "no", "fi", "pl",
    "br", "com.br", "cn", "com.cn", "tw", "com.tw", "hk",
    "com.hk", "kr", "co.kr", "in", "co.in", "sg", "com.sg",
    "my", "com.my", "id", "co.id", "th", "co.th", "vn",
    "com.vn", "ph", "com.ph", "co.za", "mx", "com.mx",
    "ar", "com.ar", "cl", "pe", "ru", "su", "ua", "tr",
    "com.tr", "il", "co.il", "github.io", "appspot.com",
    "s3.amazonaws.com",
)
# The complete exception set of the real list. An exception
# makes its target registrable again, so a new one is never
# accepted from the input alone -- not even a single one under
# an existing wildcard (!evil.sch.uk under *.sch.uk): it must
# be pinned here first, in a reviewed commit. The cap is a
# backstop at twice the current count.
KNOWN_EXCEPTIONS = frozenset((
    "!www.ck",
    "!city.kawasaki.jp",
    "!city.kitakyushu.jp",
    "!city.kobe.jp",
    "!city.nagoya.jp",
    "!city.sapporo.jp",
    "!city.sendai.jp",
    "!city.yokohama.jp",
))
MAX_EXCEPTIONS = 16

# Anchored count floors, from the embedded list this script
# last wrote (6953 ICANN + 3684 private, 326 wildcards). The
# per-update deletion budget alone is spendable gradually:
# deleting just under 2% per update walks the list down to the
# plausibility floors in a few dozen updates, each step looking
# small against the previous one. These floors are cumulative
# instead -- a list (input or embedded baseline) below them is
# refused without --allow-large-delta, however small the last
# step was. The allowances cover ordinary upstream churn
# between updates; a bigger reviewed cleanup lowers the
# baseline here in the same commit that embeds it.
BASELINE_ICANN = 6953
BASELINE_PRIVATE = 3684
BASELINE_WILDCARDS = 326
BASELINE_ALLOWANCE = 50
# Cumulative churn (deletions + additions) since the anchor,
# recorded in the embedded comment and carried across
# updates. Count floors alone are spendable by substitution:
# delete 212 private rules, pad 212 junk, repeat 17 times
# and the private list is 80 real rules at a healthy count.
# The churn counter makes that cumulative too; a reviewed
# re-anchor (--allow-large-delta, with BASELINE_* updated in
# the same commit) resets it.
BASELINE_CHURN_LIMIT = 1000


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
            if len(line) > 253 or not _is_rule_line(line):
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


def validate_rules(icann, private, icann_rules, private_rules,
                   previous_rules=None, allow_large_delta=False,
                   previous_churn=0):
    """Sanity-check counts and shape before anything is written.

    An empty file, an HTML error page, or a truncated download
    must fail here instead of overwriting the embedded list
    with a handful of rules. Thresholds are well below the
    current list (6953 ICANN + 3684 private, 326 wildcards,
    8 exceptions) so legitimate updates pass; the upper bounds
    and the structural checks below are what a crafted list
    runs into. icann/private are the raw rules (for counts),
    icann_rules/private_rules their punycode forms.
    previous_rules is the currently embedded list, when known:
    deletions against it are budgeted (see below), because a
    deleted suffix becomes registrable again. Without a
    previous list the pinned known rules/exceptions and the
    count floors are the only guard, which is why main()
    always passes the embedded list.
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
    exception_rules = {r for r in rules if r.startswith("!")}
    if not 100 <= wildcards <= 2000:
        raise ValueError("implausible wildcard rule count: %d" % wildcards)
    if not 1 <= len(exception_rules) <= MAX_EXCEPTIONS:
        raise ValueError("implausible exception rule count: %d"
                         % len(exception_rules))
    # Pinned exceptions: every known one must still be there,
    # and no other exception is accepted at all. The embedded
    # list used to exempt exceptions it already carried, which
    # made the baseline self-certifying: plant !evil.sch.uk in
    # the blob once and every later input carrying it passed.
    # A genuinely new exception is pinned in KNOWN_EXCEPTIONS
    # first, in a reviewed commit. One planted exception is
    # already a registrable-domain hole, so there is no
    # small-delta allowance here.
    missing = KNOWN_EXCEPTIONS - exception_rules
    if missing:
        raise ValueError("known exception rule missing: %s"
                         % ", ".join(sorted(missing)))
    previous = set(previous_rules) if previous_rules else set()
    unpinned = exception_rules - KNOWN_EXCEPTIONS
    if unpinned:
        raise ValueError("unpinned exception rule: %s"
                         % ", ".join(sorted(unpinned)))
    for rule in rules:
        if len(rule) > 253 or not ALABEL_RE.match(rule):
            raise ValueError("invalid rule after punycode: %r" % rule[:80])
        labels = rule.lstrip("!").removeprefix("*.").split(".")
        if any(len(label) > 63 for label in labels):
            raise ValueError("label too long after punycode: %r"
                             % rule[:80])
        if labels[-1].isdigit() or len(labels[-1]) < 2:
            raise ValueError("invalid final label: %r" % rule[:80])
    for known in KNOWN_RULES:
        if known not in rules:
            raise ValueError("expected rule missing: %s" % known)
    # Anchored floors (see BASELINE_* above): cumulative, so
    # the per-update deletion budget below cannot be spent a
    # little at a time. Wildcards get no allowance at all --
    # dropping one reopens every name under it.
    if not allow_large_delta:
        if len(icann) < BASELINE_ICANN - BASELINE_ALLOWANCE:
            raise ValueError(
                "ICANN rule count %d is below the anchored "
                "floor %d; refusing a gradual deletion "
                "without --allow-large-delta"
                % (len(icann),
                   BASELINE_ICANN - BASELINE_ALLOWANCE))
        if len(private) < BASELINE_PRIVATE - BASELINE_ALLOWANCE:
            raise ValueError(
                "private rule count %d is below the anchored "
                "floor %d; refusing a gradual deletion "
                "without --allow-large-delta"
                % (len(private),
                   BASELINE_PRIVATE - BASELINE_ALLOWANCE))
        if wildcards < BASELINE_WILDCARDS:
            raise ValueError(
                "wildcard rule count %d is below the anchored "
                "floor %d; refusing a gradual deletion "
                "without --allow-large-delta"
                % (wildcards, BASELINE_WILDCARDS))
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
    # Delta against the embedded list. Additions make
    # scoping stricter, but unbounded additions are the
    # padding half of a substitution attack: delete rules
    # inside the deletion budget, pad with thousands of
    # junk rules (and wildcards) so the count floors look
    # healthy, stamp a far-future VERSION, and every later
    # genuine update is refused as a rollback / mass
    # deletion of the padding. Additions are therefore
    # budgeted like deletions, wildcards tighter still.
    # Every deletion makes a suffix
    # registrable again, so deletions are budgeted: at most
    # 2% of the previous list (and never more than the count
    # floors above would already catch), and no wildcard
    # deletion at all -- dropping *.sch.uk alone reopens
    # every school domain under it. A genuine upstream
    # cleanup that exceeds this is a maintainer decision
    # (--allow-large-delta), not something a download gets
    # to decide on its own. Exception deletions need no
    # budget: the pinned set above must survive, and losing
    # an unpinned one only makes scoping stricter.
    if previous and not allow_large_delta:
        deleted = previous - set(rules)
        deleted_wild = sorted(r for r in deleted
                              if r.startswith("*."))
        if deleted_wild:
            raise ValueError(
                "wildcard rule deleted: %s (use "
                "--allow-large-delta if this is a reviewed "
                "upstream removal)" % ", ".join(deleted_wild[:5]))
        limit = max(100, len(previous) // 50)
        if len(deleted) > limit:
            raise ValueError(
                "%d rules deleted vs the embedded list "
                "(limit %d); refusing a mass deletion "
                "without --allow-large-delta"
                % (len(deleted), limit))
        added = set(rules) - previous
        if len(added) > limit:
            raise ValueError(
                "%d rules added vs the embedded list "
                "(limit %d); refusing padding without "
                "--allow-large-delta" % (len(added), limit))
        added_wild = sorted(r for r in added
                            if r.startswith("*."))
        if len(added_wild) > 10:
            raise ValueError(
                "%d wildcard rules added vs the embedded "
                "list (limit 10); refusing padding without "
                "--allow-large-delta" % len(added_wild))
        churn = previous_churn + len(deleted) + len(added)
        if churn > BASELINE_CHURN_LIMIT:
            raise ValueError(
                "cumulative churn since the anchored "
                "baseline would reach %d (limit %d); "
                "refusing gradual substitution without "
                "--allow-large-delta" % (churn,
                                         BASELINE_CHURN_LIMIT))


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


BLOB_RE = re.compile(
    r"const char kPublicSuffixRules\[\] =\n(?:    R\"PSL\(.*?\)PSL\"\n?)+;",
    re.S)
COMMENT_RE = re.compile(
    r"// Embedded public suffix list:.*?// itself is still allowed by the callers \(host-only\)\.",
    re.S)
METADATA_RE = re.compile(
    r"// sections, (\d+) rules: (\d+) ICANN \+ (\d+) private, "
    r"including (\d+)\n// wildcard rules and (\d+) exception "
    r"rules\) from\n"
    r"// https://publicsuffix\.org/list/public_suffix_list\.dat\n"
    r"// \(VERSION: ([^,]+), retrieved [^,]+,\n"
    r"// SHA256 of the \.dat file: ([0-9a-f]{64})"
    r"(?:, anchored churn (\d+))?\)\.")


def embedded_rules(src):
    """Rules in the embedded blob, or None if there is no blob."""
    blob = BLOB_RE.search(src)
    if not blob:
        return None
    rules = []
    for chunk in re.findall(r'R"PSL\((.*?)\)PSL"', blob.group(0), re.S):
        rules.extend(chunk.splitlines())
    return rules


def embedded_metadata(src):
    """Counts/version/hash recorded in the blob comment, or None."""
    m = METADATA_RE.search(src)
    if not m:
        return None
    total, icann, private, wildcards, exceptions = (
        int(m.group(i)) for i in range(1, 6))
    return {
        "total": total, "icann": icann, "private": private,
        "wildcards": wildcards, "exceptions": exceptions,
        "version": m.group(6), "sha256": m.group(7),
        "churn": int(m.group(8)) if m.group(8) else 0,
    }


def validate_previous(previous_rules, metadata,
                      allow_large_delta=False):
    """Validate the embedded baseline before diffing against it.

    previous_rules is the blob in cookies_jar.cpp and metadata
    its recorded counts/version/hash (embedded_metadata). The
    delta checks are only as honest as this baseline: a blob
    hand-edited to carry an unpinned exception, to drop rules
    a little at a time, or to disagree with its own recorded
    counts must be refused here instead of certifying the next
    input. The recorded hash cannot be re-derived without the
    original .dat file, so a blob and comment edited together
    to match each other are caught by the pins and floors
    below, not by the hash.
    """
    if metadata is None:
        raise ValueError(
            "embedded PSL comment not found or malformed; "
            "refusing to diff against an unrecorded baseline")
    rules = list(previous_rules)
    if len(set(rules)) != len(rules):
        raise ValueError("embedded PSL blob has duplicate rules")
    wildcards = sum(r.startswith("*.") for r in rules)
    exceptions = {r for r in rules if r.startswith("!")}
    recorded = {
        "total": len(rules),
        "wildcards": wildcards,
        "exceptions": len(exceptions),
    }
    for key, value in recorded.items():
        if metadata[key] != value:
            raise ValueError(
                "embedded PSL %s %r does not match the blob "
                "(%r); the baseline was hand-edited or its "
                "metadata is stale" % (key, metadata[key], value))
    if metadata["icann"] + metadata["private"] != len(rules):
        raise ValueError(
            "embedded PSL section counts %d + %d do not add "
            "up to the blob's %d rules"
            % (metadata["icann"], metadata["private"], len(rules)))
    try:
        parse_version(metadata["version"])
    except ValueError:
        raise ValueError("embedded PSL VERSION is malformed: %r"
                         % metadata["version"])
    for rule in rules:
        if len(rule) > 253 or not ALABEL_RE.match(rule):
            raise ValueError(
                "embedded PSL rule is not a valid A-label rule: "
                "%r" % rule[:80])
    missing = [k for k in KNOWN_RULES if k not in rules]
    if missing:
        raise ValueError(
            "embedded PSL is missing known rules: %s"
            % ", ".join(missing[:5]))
    # The exception pin applies to the baseline exactly as to
    # the input, with no --allow-large-delta override: a new
    # exception is reviewed by pinning it in KNOWN_EXCEPTIONS,
    # not by embedding it first.
    if exceptions != KNOWN_EXCEPTIONS:
        raise ValueError(
            "embedded PSL exception set %s is not the pinned "
            "set %s; refusing a self-certifying baseline"
            % (", ".join(sorted(exceptions)),
               ", ".join(sorted(KNOWN_EXCEPTIONS))))
    if not allow_large_delta:
        if metadata["icann"] < BASELINE_ICANN - BASELINE_ALLOWANCE:
            raise ValueError(
                "embedded ICANN rule count %d is below the "
                "anchored floor %d; the baseline has already "
                "been cut down gradually"
                % (metadata["icann"],
                   BASELINE_ICANN - BASELINE_ALLOWANCE))
        if (metadata["private"]
                < BASELINE_PRIVATE - BASELINE_ALLOWANCE):
            raise ValueError(
                "embedded private rule count %d is below the "
                "anchored floor %d; the baseline has already "
                "been cut down gradually"
                % (metadata["private"],
                   BASELINE_PRIVATE - BASELINE_ALLOWANCE))
        if wildcards < BASELINE_WILDCARDS:
            raise ValueError(
                "embedded wildcard rule count %d is below the "
                "anchored floor %d; the baseline has already "
                "been cut down gradually"
                % (wildcards, BASELINE_WILDCARDS))
        if metadata.get("churn", 0) > BASELINE_CHURN_LIMIT:
            raise ValueError(
                "embedded anchored churn %d exceeds the "
                "limit %d; the baseline has already been "
                "substituted gradually"
                % (metadata["churn"], BASELINE_CHURN_LIMIT))


# How far ahead of the local clock an input VERSION may be
# (upstream clock / timezone skew) before it counts as a
# future stamp planted to lock out later genuine updates.
VERSION_FUTURE_SKEW = datetime.timedelta(hours=48)


def parse_version(version):
    """VERSION stamp as an aware datetime, or ValueError.

    The regex alone accepted 9999-99-99_99-99-99_UTC; a
    stamp that is not a real calendar time is malformed,
    not merely new.
    """
    if not VERSION_RE.match(version or ""):
        raise ValueError("VERSION is malformed: %r" % version)
    try:
        return datetime.datetime.strptime(
            version, "%Y-%m-%d_%H-%M-%S_UTC").replace(
                tzinfo=datetime.timezone.utc)
    except ValueError:
        raise ValueError(
            "VERSION is not a real date/time: %r" % version)


def check_version(version, previous_version,
                  allow_large_delta=False, now=None):
    """Refuse a rollback, and refuse a future VERSION.

    VERSION stamps sort lexicographically (date_time_UTC), so
    a plain string compare is the monotonicity check. Rolling
    back reinstates whatever the newer list removed, which is
    a deletion by another name; a reviewed rollback uses
    --allow-large-delta like any other large delta. Equal is
    the same list again (a --check or a re-run) and passes.

    A stamp far in the future is refused unconditionally,
    override included: one accepted future stamp makes every
    later genuine list a "rollback", locking the embedded
    list to the planted one. The one recovery path is the
    mirror image -- the embedded stamp is already future
    (lock-in already happened) and the input is present-day:
    that rollback is allowed only with the explicit override,
    so recovery stays possible but never silent.
    """
    stamp = parse_version(version)
    previous_stamp = parse_version(previous_version)
    if now is None:
        now = datetime.datetime.now(datetime.timezone.utc)
    horizon = now + VERSION_FUTURE_SKEW
    if stamp > horizon:
        raise ValueError(
            "input VERSION %s is in the future; refusing a "
            "stamp that would lock out later genuine updates"
            % version)
    if version < previous_version and not allow_large_delta:
        if previous_stamp > horizon:
            raise ValueError(
                "embedded VERSION %s is in the future and "
                "input %s is older; refusing without "
                "--allow-large-delta (reviewed recovery from "
                "a future-stamp lock-in)"
                % (previous_version, version))
        raise ValueError(
            "input VERSION %s is older than the embedded %s; "
            "refusing a rollback without --allow-large-delta"
            % (version, previous_version))


def check_problems(src, rules, icann_count, private_count,
                   version, digest):
    """Ways the embedded list disagrees with a validated input.

    The blob, the recorded counts and the recorded VERSION /
    SHA256 must all match the input; the retrieval date is
    the one field allowed to differ. A matching blob with a
    mismatched hash means the comment's provenance is stale
    or the blob was hand-edited, and either way --check must
    not call the embedded list current.
    """
    problems = []
    blob = BLOB_RE.search(src)
    if not blob:
        return ["kPublicSuffixRules blob not found"]
    if blob.group(0) != render_blob(rules):
        problems.append("embedded rule blob differs from input")
    meta = embedded_metadata(src)
    if meta is None:
        problems.append("embedded PSL comment not found or "
                        "malformed")
        return problems
    expected = {
        "total": len(rules), "icann": icann_count,
        "private": private_count,
        "wildcards": sum(r.startswith("*.") for r in rules),
        "exceptions": sum(r.startswith("!") for r in rules),
        "version": version, "sha256": digest,
    }
    for key in ("total", "icann", "private", "wildcards",
                "exceptions", "version", "sha256"):
        if meta[key] != expected[key]:
            problems.append(
                "embedded %s %r does not match input %r"
                % (key, meta[key], expected[key]))
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--input", help="local public_suffix_list.dat copy")
    ap.add_argument("--check", action="store_true",
                    help="exit non-zero if the embedded list is stale")
    ap.add_argument("--allow-large-delta", action="store_true",
                    help="accept wildcard/mass deletions vs the "
                         "embedded list (reviewed upstream removal)")
    ap.add_argument("--expect-sha256", metavar="HEX",
                    help="refuse the input unless its SHA256 "
                         "matches this out-of-band hash")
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
    if args.expect_sha256 is not None:
        expected = args.expect_sha256.strip().lower()
        if not re.fullmatch(r"[0-9a-f]{64}", expected):
            sys.exit("--expect-sha256 is not a SHA256 hex digest")
        if digest != expected:
            sys.exit("input SHA256 %s does not match "
                     "--expect-sha256 %s; refusing it"
                     % (digest, expected))
    # The embedded list is the baseline for the deletion
    # budget; without it there is nothing to diff against, so
    # refuse rather than validate the input in isolation.
    src = TARGET.read_text(encoding="utf-8")
    previous_rules = embedded_rules(src)
    if previous_rules is None:
        sys.exit("kPublicSuffixRules blob not found in %s" % TARGET)
    previous_metadata = embedded_metadata(src)
    try:
        validate_previous(previous_rules, previous_metadata,
                          allow_large_delta=args.allow_large_delta)
    except ValueError as e:
        sys.exit("embedded public suffix list is not a valid "
                 "baseline: %s" % e)
    # Validate everything before touching TARGET: on any error
    # the embedded list stays exactly as it was.
    try:
        version, icann, private = parse_rules(raw.decode("utf-8"))
        icann_rules = [to_alabel(r) for r in icann]
        private_rules = [to_alabel(r) for r in private]
        check_version(version, previous_metadata["version"],
                      allow_large_delta=args.allow_large_delta)
        validate_rules(icann, private, icann_rules, private_rules,
                       previous_rules=previous_rules,
                       allow_large_delta=args.allow_large_delta,
                       previous_churn=previous_metadata.get(
                           "churn", 0))
        rules = icann_rules + private_rules
    except (ValueError, UnicodeError) as e:
        sys.exit("invalid public suffix list input: %s" % e)
    wildcards = sum(r.startswith("*.") for r in rules)
    exceptions = sum(r.startswith("!") for r in rules)
    non_ascii = sum(any(ord(c) > 127 for c in r) for r in icann + private)
    today = datetime.date.today().isoformat()

    previous_set = set(previous_rules)
    churn = (previous_metadata.get("churn", 0)
             + len(previous_set - set(rules))
             + len(set(rules) - previous_set))
    if args.allow_large_delta and churn > BASELINE_CHURN_LIMIT:
        # Reviewed re-anchor, only when the cumulative
        # churn actually exceeds the limit: passing the
        # flag on an ordinary update must not silently
        # reset a partially-spent churn counter (424 of
        # 1000 reset for free, repeatable).
        churn = 0
    if args.allow_large_delta and (
            len(icann_rules) < BASELINE_ICANN - BASELINE_ALLOWANCE
            or len(private_rules)
            < BASELINE_PRIVATE - BASELINE_ALLOWANCE
            or wildcards
            < BASELINE_WILDCARDS - BASELINE_ALLOWANCE):
        print("warning: embedding below the BASELINE_* "
              "floors; update the constants in this "
              "script in the same commit or the next "
              "update will be refused as a broken "
              "baseline", file=sys.stderr)
    new_src = BLOB_RE.sub(lambda m: render_blob(rules), src, count=1)
    comment = (
        "// Embedded public suffix list: the complete list (ICANN + private\n"
        "// sections, %d rules: %d ICANN + %d private, including %d\n"
        "// wildcard rules and %d exception rules) from\n"
        "// https://publicsuffix.org/list/public_suffix_list.dat\n"
        "// (VERSION: %s, retrieved %s,\n"
        "// SHA256 of the .dat file: %s, anchored churn %d).\n"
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
           version, today, digest, churn, non_ascii))
    if not COMMENT_RE.search(new_src):
        sys.exit("PSL comment block not found in %s" % TARGET)
    new_src = COMMENT_RE.sub(lambda m: comment, new_src, count=1)

    if args.check:
        problems = check_problems(src, rules, len(icann),
                                  len(private), version, digest)
        if problems:
            for problem in problems:
                print("embedded PSL is stale: %s" % problem)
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
