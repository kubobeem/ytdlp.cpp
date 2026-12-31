#!/usr/bin/env python3
"""Tests for scripts/update_public_suffix_list.py input validation.

Run with: python3 -m unittest tests.test_update_public_suffix_list
or directly: python3 tests/test_update_public_suffix_list.py
"""

import datetime
import importlib.util
import pathlib
import unittest

SCRIPT = (pathlib.Path(__file__).resolve().parent.parent
          / "scripts" / "update_public_suffix_list.py")
spec = importlib.util.spec_from_file_location(
    "update_public_suffix_list", SCRIPT)
psl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(psl)


def make_list(icann_extra=(), private_extra=()):
    """A synthetic list that passes validate_rules, plus extras."""
    # Every pinned known rule/exception, plus the wildcard
    # parents the pinned city exceptions hang off (*.ck is
    # already a known rule, for !www.ck).
    icann = list(psl.KNOWN_RULES) + sorted(psl.KNOWN_EXCEPTIONS)
    icann += ["*.kawasaki.jp", "*.kitakyushu.jp", "*.kobe.jp",
              "*.nagoya.jp", "*.sapporo.jp", "*.sendai.jp",
              "*.yokohama.jp"]
    # Filler plain rules and wildcards with no parent/child
    # relationship to each other or to the known rules. The
    # counts clear the anchored BASELINE_* floors, like the
    # real list the synthetic one stands in for.
    icann += ["r%d.example" % i for i in range(6800)]
    icann += ["*.w%d.example" % i for i in range(320)]
    icann += list(icann_extra)
    private = ["p%d.example.net" % i for i in range(3700)]
    private += list(private_extra)
    return icann, private


def validate(icann, private, previous_rules=None,
             allow_large_delta=False, previous_churn=0):
    psl.validate_rules(
        icann, private,
        [psl.to_alabel(r) for r in icann],
        [psl.to_alabel(r) for r in private],
        previous_rules=previous_rules,
        allow_large_delta=allow_large_delta,
        previous_churn=previous_churn)


def make_text(icann_lines, private_lines):
    return ("// VERSION: 2026-01-01_00-00-00_UTC\n"
            "// ===BEGIN ICANN DOMAINS===\n"
            + "\n".join(icann_lines)
            + "\n// ===END ICANN DOMAINS===\n"
            "// ===BEGIN PRIVATE DOMAINS===\n"
            + "\n".join(private_lines)
            + "\n// ===END PRIVATE DOMAINS===\n")


class ValidateRulesTest(unittest.TestCase):
    def test_synthetic_list_passes(self):
        validate(*make_list())

    def test_exception_for_plain_suffix_rejected(self):
        # !co.uk would make co.uk registrable again.
        with self.assertRaises(ValueError):
            validate(*make_list(icann_extra=["!co.uk"]))

    def test_exception_without_wildcard_parent_rejected(self):
        with self.assertRaises(ValueError):
            validate(*make_list(private_extra=["!github.io"]))
        # A wildcard in the other section does not count.
        with self.assertRaises(ValueError):
            validate(*make_list(private_extra=["!foo.sch.uk"]))

    def test_wildcard_parent_plain_rejected(self):
        with self.assertRaises(ValueError):
            validate(*make_list(private_extra=["*.github.io"]))

    def test_plain_rule_under_wildcard_rejected(self):
        with self.assertRaises(ValueError):
            validate(*make_list(icann_extra=["foo.sch.uk"]))

    def test_duplicate_after_punycode_rejected(self):
        with self.assertRaises(ValueError):
            validate(*make_list(private_extra=["github.io"]))

    def test_too_many_exceptions_rejected(self):
        extra = []
        for i in range(100):
            extra += ["*.e%d.example" % i, "!x.e%d.example" % i]
        with self.assertRaises(ValueError):
            validate(*make_list(icann_extra=extra))

    def test_exception_cap_is_sixteen(self):
        # 8 pinned + 9 planted = 17, one over the cap.
        extra = []
        for i in range(9):
            extra += ["*.e%d.example" % i, "!x.e%d.example" % i]
        with self.assertRaisesRegex(ValueError,
                                    "exception rule count"):
            validate(*make_list(icann_extra=extra))
        # The audit case: 56 planted exceptions on top of the
        # real 8 (the old cap of 64 let exactly that through).
        extra = []
        for i in range(56):
            extra += ["*.e%d.example" % i, "!x.e%d.example" % i]
        with self.assertRaises(ValueError):
            validate(*make_list(icann_extra=extra))

    def test_planted_exception_under_existing_wildcard_rejected(self):
        # !evil.sch.uk is structurally consistent (*.sch.uk
        # exists) and would make evil.sch.uk registrable; only
        # the pin rejects it. One planted exception is enough.
        with self.assertRaisesRegex(ValueError,
                                    "unpinned exception"):
            validate(*make_list(icann_extra=["!evil.sch.uk"]))
        # Also when diffed against a previous list that does
        # not carry it.
        icann, private = make_list()
        previous = icann + private
        icann, private = make_list(icann_extra=["!evil.sch.uk"])
        with self.assertRaisesRegex(ValueError,
                                    "unpinned exception"):
            validate(icann, private, previous_rules=previous)

    def test_known_exception_missing_rejected(self):
        icann, private = make_list()
        icann.remove("!www.ck")
        with self.assertRaisesRegex(ValueError,
                                    "known exception"):
            validate(icann, private)

    def test_mass_deletion_rejected(self):
        # The audit case: thousands of rules deleted at once
        # while the count floors still pass.
        icann, private = make_list()
        previous = (icann + private
                    + ["old%d.example.org" % i
                       for i in range(4500)])
        with self.assertRaisesRegex(ValueError, "mass deletion"):
            validate(icann, private, previous_rules=previous)
        # A reviewed upstream cleanup can override explicitly.
        validate(icann, private, previous_rules=previous,
                 allow_large_delta=True)

    def test_mass_addition_padding_rejected(self):
        # Padding half of a substitution: thousands of junk
        # additions against the embedded list.
        icann, private = make_list(
            private_extra=["pad%d.example.org" % i
                           for i in range(1000)])
        base_icann, base_private = make_list()
        previous = base_icann + base_private
        with self.assertRaisesRegex(ValueError, "padding"):
            validate(icann, private, previous_rules=previous)
        validate(icann, private, previous_rules=previous,
                 allow_large_delta=True)

    def test_wildcard_padding_rejected(self):
        icann, private = make_list(
            icann_extra=["*.pad%d.example" % i
                         for i in range(11)])
        base_icann, base_private = make_list()
        previous = base_icann + base_private
        with self.assertRaisesRegex(ValueError,
                                    "wildcard rules added"):
            validate(icann, private, previous_rules=previous)

    def test_gradual_substitution_hits_anchored_churn(self):
        # Delete 212 private rules, pad 212 junk, repeat:
        # counts stay healthy while the real list drains.
        # Cumulative churn since the anchor refuses it.
        icann, private = make_list()
        previous = icann + private
        churn = 0
        for step in range(17):
            private = (private[212:]
                       + ["junk%d-%d.example.net" % (step, i)
                          for i in range(212)])
            if churn + 424 > psl.BASELINE_CHURN_LIMIT:
                with self.assertRaisesRegex(
                        ValueError, "cumulative churn"):
                    validate(icann, private,
                             previous_rules=previous,
                             previous_churn=churn)
                break
            validate(icann, private, previous_rules=previous,
                     previous_churn=churn)
            churn += 424
            previous = icann + private
        else:
            self.fail("substitution never hit the churn limit")

    def test_small_deletion_passes(self):
        icann, private = make_list()
        previous = (icann + private
                    + ["old%d.example.org" % i for i in range(10)])
        validate(icann, private, previous_rules=previous)

    def test_known_rules_count_is_eighty(self):
        # The script comment says 80; pin it so the two cannot
        # drift apart again (it once read 73).
        self.assertEqual(len(psl.KNOWN_RULES), 80)
        self.assertEqual(len(set(psl.KNOWN_RULES)), 80)

    def test_exception_in_previous_does_not_exempt_input(self):
        # Self-certifying baseline: !evil.sch.uk planted in
        # the embedded blob used to exempt the same exception
        # in the input. The pin has no previous exemption now.
        icann, private = make_list(icann_extra=["!evil.sch.uk"])
        previous = icann + private
        with self.assertRaisesRegex(ValueError,
                                    "unpinned exception"):
            validate(icann, private, previous_rules=previous)

    def test_gradual_deletion_hits_anchored_floor(self):
        # Each step deletes only a handful of rules against
        # its predecessor, well inside the per-update budget;
        # the cumulative anchored floor is what stops the
        # walk down. Build a list just under the ICANN floor
        # and diff it against a predecessor 10 rules larger.
        icann, private = make_list()
        floor = psl.BASELINE_ICANN - psl.BASELINE_ALLOWANCE
        # Drop plain filler only, keeping every pinned rule
        # and wildcard, until just under the floor.
        drop = len(icann) - (floor - 1)
        icann = [r for r in icann
                 if not r.startswith("r") or not r[1:2].isdigit()]
        icann += ["r%d.example" % i
                  for i in range(6800 - drop)]
        self.assertEqual(len(icann), floor - 1)
        previous = icann + private + [
            "old%d.example.org" % i for i in range(10)]
        with self.assertRaisesRegex(ValueError,
                                    "anchored floor"):
            validate(icann, private, previous_rules=previous)
        # A reviewed cleanup can still override explicitly.
        validate(icann, private, previous_rules=previous,
                 allow_large_delta=True)

    def test_wildcard_deletion_rejected(self):
        # Dropping one wildcard reopens every name under it,
        # however small the total delta is.
        icann, private = make_list()
        previous = icann + private + ["*.gone.example"]
        with self.assertRaisesRegex(ValueError,
                                    "wildcard rule deleted"):
            validate(icann, private, previous_rules=previous)
        validate(icann, private, previous_rules=previous,
                 allow_large_delta=True)


def make_metadata(rules, icann_count, version="2026-01-01_00-00-00_UTC"):
    return {
        "total": len(rules),
        "icann": icann_count,
        "private": len(rules) - icann_count,
        "wildcards": sum(r.startswith("*.") for r in rules),
        "exceptions": sum(r.startswith("!") for r in rules),
        "version": version,
        "sha256": "a" * 64,
    }


class ValidatePreviousTest(unittest.TestCase):
    def test_synthetic_baseline_passes(self):
        icann, private = make_list()
        rules = icann + private
        psl.validate_previous(rules, make_metadata(rules, len(icann)))

    def test_planted_exception_in_baseline_rejected(self):
        icann, private = make_list(icann_extra=["!evil.sch.uk"])
        rules = icann + private
        with self.assertRaisesRegex(ValueError,
                                    "self-certifying"):
            psl.validate_previous(
                rules, make_metadata(rules, len(icann)))
        # Not even the large-delta override exempts it: a new
        # exception is pinned in KNOWN_EXCEPTIONS first.
        with self.assertRaisesRegex(ValueError,
                                    "self-certifying"):
            psl.validate_previous(
                rules, make_metadata(rules, len(icann)),
                allow_large_delta=True)

    def test_stale_metadata_rejected(self):
        # Blob hand-edited (a rule dropped) while the recorded
        # counts still describe the old blob.
        icann, private = make_list()
        rules = icann + private
        metadata = make_metadata(rules, len(icann))
        with self.assertRaisesRegex(ValueError, "hand-edited"):
            psl.validate_previous(rules[:-1], metadata)
        # And a missing comment is no baseline at all.
        with self.assertRaisesRegex(ValueError, "unrecorded"):
            psl.validate_previous(rules, None)

    def test_cut_down_baseline_rejected(self):
        # The baseline itself already walked below the floor
        # a little at a time; diffing against it would make
        # the next cut look small.
        icann, private = make_list()
        floor = psl.BASELINE_ICANN - psl.BASELINE_ALLOWANCE
        drop = len(icann) - (floor - 1)
        icann = [r for r in icann
                 if not r.startswith("r") or not r[1:2].isdigit()]
        icann += ["r%d.example" % i
                  for i in range(6800 - drop)]
        rules = icann + private
        with self.assertRaisesRegex(ValueError,
                                    "anchored floor"):
            psl.validate_previous(
                rules, make_metadata(rules, len(icann)))

    def test_version_rollback_rejected(self):
        with self.assertRaisesRegex(ValueError, "rollback"):
            psl.check_version("2025-12-31_23-59-59_UTC",
                              "2026-01-01_00-00-00_UTC")
        # Equal (re-run / --check) and newer both pass, and a
        # reviewed rollback can override explicitly.
        psl.check_version("2026-01-01_00-00-00_UTC",
                          "2026-01-01_00-00-00_UTC")
        psl.check_version("2026-01-02_00-00-00_UTC",
                          "2026-01-01_00-00-00_UTC")
        psl.check_version("2025-12-31_23-59-59_UTC",
                          "2026-01-01_00-00-00_UTC",
                          allow_large_delta=True)

    def test_future_version_rejected_even_with_override(self):
        now = datetime.datetime(2026, 1, 1,
                                tzinfo=datetime.timezone.utc)
        with self.assertRaisesRegex(ValueError, "future"):
            psl.check_version("9999-12-31_00-00-00_UTC",
                              "2026-01-01_00-00-00_UTC",
                              now=now)
        with self.assertRaisesRegex(ValueError, "future"):
            psl.check_version("9999-12-31_00-00-00_UTC",
                              "2026-01-01_00-00-00_UTC",
                              allow_large_delta=True, now=now)
        # Inside the 48h skew allowance passes.
        psl.check_version("2026-01-02_00-00-00_UTC",
                          "2026-01-01_00-00-00_UTC", now=now)

    def test_calendar_invalid_version_rejected(self):
        with self.assertRaisesRegex(ValueError, "real date"):
            psl.check_version("2026-02-30_00-00-00_UTC",
                              "2026-01-01_00-00-00_UTC")

    def test_future_baseline_recovery_needs_override(self):
        now = datetime.datetime(2026, 1, 1,
                                tzinfo=datetime.timezone.utc)
        with self.assertRaisesRegex(ValueError, "lock-in"):
            psl.check_version("2026-01-01_00-00-00_UTC",
                              "9999-12-31_00-00-00_UTC", now=now)
        psl.check_version("2026-01-01_00-00-00_UTC",
                          "9999-12-31_00-00-00_UTC",
                          allow_large_delta=True, now=now)


class ParseRulesTest(unittest.TestCase):
    def parse(self, icann_lines, private_lines=("github.io",)):
        return psl.parse_rules(make_text(icann_lines, private_lines))

    def test_well_formed(self):
        version, icann, private = self.parse(["co.uk", "*.sch.uk"])
        self.assertEqual(icann, ["co.uk", "*.sch.uk"])
        self.assertEqual(private, ["github.io"])

    def test_empty_label_rejected(self):
        for rule in ("co..uk", ".co.uk", "co.uk.", "!.uk", "*..uk",
                     "!", "*."):
            with self.assertRaises(ValueError, msg=rule):
                self.parse([rule])

    def test_control_character_rejected(self):
        for rule in ("co\x00.uk", "co\x07.uk", "co\x7f.uk",
                     "// comment\x01", "co.uk\x0b"):
            with self.assertRaises(ValueError, msg=repr(rule)):
                self.parse([rule])

    def test_numeric_final_label_rejected(self):
        with self.assertRaises(ValueError):
            self.parse(["example.123"])

    def test_single_label_exception_rejected(self):
        with self.assertRaises(ValueError):
            self.parse(["!uk"])

    def test_combining_mark_label_accepted(self):
        # Balinese label from the current upstream list: the
        # final character is a combining mark (Mn), which
        # Python's \w excludes, so RULE_RE alone rejected a
        # legitimate rule and the whole update with it.
        rule = "ᬩᬮᬶ.id"
        version, icann, private = self.parse([rule])
        self.assertEqual(icann, [rule])
        self.assertEqual(psl.to_alabel(rule), "xn--9tfky.id")
        # A leading mark, or punctuation after one, is not
        # a label.
        for bad in ("ᬶabc.id", "ᬩᬮᬶ!.id", "-ᬩᬮᬶ.id"):
            with self.assertRaises(ValueError, msg=bad):
                self.parse([bad])

    def test_markup_and_quotes_rejected(self):
        for rule in ('co.uk")PSL"', "<script>.uk", "co uk",
                     "co_uk.example"):
            with self.assertRaises(ValueError, msg=rule):
                self.parse([rule])


class CheckProblemsTest(unittest.TestCase):
    def make_src(self, rules, version="2026-01-01_00-00-00_UTC",
                 digest="a" * 64):
        wildcards = sum(r.startswith("*.") for r in rules)
        exceptions = sum(r.startswith("!") for r in rules)
        comment = (
            "// Embedded public suffix list: the complete list "
            "(ICANN + private\n"
            "// sections, %d rules: %d ICANN + %d private, "
            "including %d\n"
            "// wildcard rules and %d exception rules) from\n"
            "// https://publicsuffix.org/list/"
            "public_suffix_list.dat\n"
            "// (VERSION: %s, retrieved 2026-01-02,\n"
            "// SHA256 of the .dat file: %s).\n"
            "// itself is still allowed by the callers "
            "(host-only)."
            % (len(rules), len(rules) - 1, 1, wildcards,
               exceptions, version, digest))
        return comment + "\n" + psl.render_blob(rules) + "\n"

    def test_matching_embedded_list_has_no_problems(self):
        rules = ["com", "*.sch.uk", "!city.kawasaki.jp"]
        src = self.make_src(rules)
        self.assertEqual(psl.embedded_rules(src), rules)
        self.assertEqual(
            psl.check_problems(src, rules, 2, 1,
                               "2026-01-01_00-00-00_UTC",
                               "a" * 64),
            [])

    def test_hash_mismatch_reported_even_if_blob_matches(self):
        rules = ["com", "*.sch.uk", "!city.kawasaki.jp"]
        src = self.make_src(rules)
        problems = psl.check_problems(
            src, rules, 2, 1, "2026-01-01_00-00-00_UTC",
            "b" * 64)
        self.assertEqual(len(problems), 1)
        self.assertIn("sha256", problems[0])

    def test_version_and_count_mismatch_reported(self):
        rules = ["com", "*.sch.uk", "!city.kawasaki.jp"]
        src = self.make_src(rules)
        problems = psl.check_problems(
            src, rules, 3, 0, "2026-02-01_00-00-00_UTC",
            "a" * 64)
        joined = "\n".join(problems)
        self.assertIn("version", joined)
        self.assertIn("icann", joined)


class ToAlabelTest(unittest.TestCase):
    def test_unicode_rule(self):
        self.assertEqual(psl.to_alabel("bücher.de"),
                         "xn--bcher-kva.de")

    def test_valid_punycode_kept(self):
        self.assertEqual(psl.to_alabel("xn--bcher-kva.de"),
                         "xn--bcher-kva.de")

    def test_invalid_punycode_rejected(self):
        with self.assertRaises((ValueError, UnicodeError)):
            psl.to_alabel("xn--a.de")


if __name__ == "__main__":
    unittest.main()
