#!/usr/bin/env python3
"""Tests for scripts/update_public_suffix_list.py input validation.

Run with: python3 -m unittest tests.test_update_public_suffix_list
or directly: python3 tests/test_update_public_suffix_list.py
"""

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
    icann = ["com", "org", "net", "uk", "co.uk", "ac.uk", "jp",
             "co.jp", "de", "au", "com.au", "io", "*.sch.uk",
             "*.kawasaki.jp", "!city.kawasaki.jp"]
    # Filler plain rules and wildcards with no parent/child
    # relationship to each other or to the known rules.
    icann += ["r%d.example" % i for i in range(5000)]
    icann += ["*.w%d.example" % i for i in range(100)]
    icann += list(icann_extra)
    private = ["github.io", "appspot.com", "s3.amazonaws.com"]
    private += ["p%d.example.net" % i for i in range(1000)]
    private += list(private_extra)
    return icann, private


def validate(icann, private):
    psl.validate_rules(
        icann, private,
        [psl.to_alabel(r) for r in icann],
        [psl.to_alabel(r) for r in private])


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

    def test_markup_and_quotes_rejected(self):
        for rule in ('co.uk")PSL"', "<script>.uk", "co uk",
                     "co_uk.example"):
            with self.assertRaises(ValueError, msg=rule):
                self.parse([rule])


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
