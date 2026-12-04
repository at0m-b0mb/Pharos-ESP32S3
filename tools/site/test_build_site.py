#!/usr/bin/env python3
"""Tests for the site generator. No network: the releases are made up here.

    python3 tools/site/test_build_site.py
"""
import hashlib
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_site as bs  # noqa: E402


def image(seed, size=300000, header=True, table=True):
    """A file shaped like a whole flash image, different for each seed."""
    b = bytearray((seed * 7 + i) & 0xFF for i in range(size))
    b[0] = 0xE9 if header else 0x00
    b[0x8000:0x8002] = b"\xaa\x50" if table else b"\x00\x00"
    return bytes(b)


def release(tag, name=None, extra=(), draft=False, prerelease=False,
            with_image=True, with_sums=True):
    assets = [{"name": n, "size": 1} for n in extra]
    if with_image:
        assets.append({"name": bs.image_name(tag), "size": 300000})
    if with_sums:
        assets.append({"name": bs.SUMS_NAME, "size": 100})
    return {"tag_name": tag, "name": name or "Pharos " + tag,
            "published_at": "2026-01-01T00:00:00Z", "draft": draft,
            "prerelease": prerelease, "assets": assets}


class Fake:
    """Stands where Gh stands: a release list and files by (tag, name)."""

    def __init__(self, releases, files):
        self._releases, self._files = releases, files

    def releases(self):
        return self._releases

    def fetch(self, tag, name, size=None):
        return self._files.get((tag, name))


def sums_for(tag, data, prefix=""):
    return ("%s  %s%s\n" % (hashlib.sha256(data).hexdigest(), prefix,
                            bs.image_name(tag))).encode()


class Pieces(unittest.TestCase):
    def test_tags(self):
        self.assertEqual(bs.parse_tag("v4.6.1"), (4, 6, 1))
        self.assertEqual(bs.parse_tag("v1.13.0"), (1, 13, 0))
        for bad in ("4.6.1", "v4.6", "v4.6.1-rc1", "v2.0.0-watch", "", None):
            self.assertIsNone(bs.parse_tag(bad), bad)

    def test_titles(self):
        t = bs.title_of
        self.assertEqual(t("Pharos v1.6.0 — tell a jam from a crowd",
                           "v1.6.0"), "tell a jam from a crowd")
        self.assertEqual(t("v4.6.0 - read against the attack", "v4.6.0"),
                         "read against the attack")
        self.assertEqual(t("Pharos v4.5.0", "v4.5.0"), "")
        self.assertEqual(t(None, "v4.5.0"), "")

    def test_changelog_titles(self):
        got = bs.changelog_titles(
            "# Changelog\n\n## v4.6.1 - the page swap, as it was\ntext\n"
            "## v3.2.0 — 2026-08-25\n## v2.0.0-watch — 2026-08-18\n"
            "### v9.9.9 - not a release heading\n")
        self.assertEqual(got, {"v4.6.1": "the page swap, as it was"})

    def test_image_faults(self):
        self.assertEqual(bs.image_faults(image(1)), [])
        self.assertTrue(bs.image_faults(image(1, size=1000)))
        # An app-only image starts with the same header and has no table.
        self.assertEqual(bs.image_faults(image(1, table=False)),
                         ["no partition table at 0x8000"])
        self.assertEqual(bs.image_faults(image(1, header=False)),
                         ["no ESP image header at address 0"])

    def test_published_sum(self):
        h = "ab" * 32
        name = "pharos-v4.4.0-esp32s3.bin"
        self.assertEqual(bs.published_sum("%s  %s\n" % (h, name), name), h)
        # Older releases wrote the build machine's dist/ in front.
        self.assertEqual(bs.published_sum(
            "%s  dist/pharos-esp32s3.bin\n%s  dist/%s\n"
            % ("cd" * 32, h, name), name), h)
        self.assertIsNone(bs.published_sum("%s  other.bin\n" % h, name))
        self.assertIsNone(bs.published_sum("nothex  %s\n" % name, name))
        self.assertIsNone(bs.published_sum("", name))

    def test_candidates(self):
        got = bs.candidates([
            release("v1.9.0"), release("v1.13.0"), release("v4.6.1"),
            release("v4.7.0", draft=True), release("v5.0.0", prerelease=True),
            release("v1.0.0", with_image=False), release("nightly"),
        ])
        # By version, not by text: 1.13 is newer than 1.9.
        self.assertEqual([c["tag"] for c in got],
                         ["v4.6.1", "v1.13.0", "v1.9.0"])
        self.assertEqual(len(bs.candidates(
            [release("v1.%d.0" % i) for i in range(9)], limit=4)), 4)

    def test_manifest(self):
        m = bs.manifest_for("v4.6.1")
        self.assertEqual(m["version"], "4.6.1")
        self.assertTrue(m["new_install_prompt_erase"])
        part = m["builds"][0]["parts"][0]
        self.assertEqual(part, {"path": "pharos-v4.6.1-esp32s3.bin",
                                "offset": 0})
        self.assertEqual(m["builds"][0]["chipFamily"], "ESP32-S3")


class Build(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.out = os.path.join(self.tmp.name, "_site")
        os.makedirs(self.out)
        self.log = []

    def tearDown(self):
        self.tmp.cleanup()

    def build(self, fake, **kw):
        return bs.build(fake, self.out, "o/r", log=self.log.append, **kw)

    def test_whole_site(self):
        a, b, c = image(1), image(2), image(3)
        fake = Fake(
            [release("v4.5.0"), release("v4.6.1"), release("v1.2.0",
                                                           with_sums=False)],
            {("v4.6.1", bs.image_name("v4.6.1")): a,
             ("v4.6.1", bs.SUMS_NAME): sums_for("v4.6.1", a),
             ("v4.5.0", bs.image_name("v4.5.0")): b,
             ("v4.5.0", bs.SUMS_NAME): sums_for("v4.5.0", b, "dist/"),
             ("v1.2.0", bs.image_name("v1.2.0")): c})
        doc = self.build(fake)
        self.assertEqual(doc["latest"], "v4.6.1")
        self.assertEqual([r["tag"] for r in doc["releases"]],
                         ["v4.6.1", "v4.5.0", "v1.2.0"])
        self.assertEqual([r["sum_from"] for r in doc["releases"]],
                         ["release", "release", "site"])
        for r, data in zip(doc["releases"], (a, b, c)):
            with open(os.path.join(self.out, r["image"]), "rb") as f:
                self.assertEqual(f.read(), data)
            self.assertEqual(r["sha256"], hashlib.sha256(data).hexdigest())
            self.assertEqual(r["size"], len(data))
            with open(os.path.join(self.out, r["manifest"])) as f:
                m = json.load(f)
            # The installer resolves the path against the manifest's own
            # address, so it must name the file sitting next to it.
            path = m["builds"][0]["parts"][0]["path"]
            self.assertTrue(os.path.isfile(os.path.join(
                os.path.dirname(os.path.join(self.out, r["manifest"])), path)))
        # The two addresses that have always worked carry the newest.
        with open(os.path.join(self.out, "firmware",
                               "pharos-esp32s3.bin"), "rb") as f:
            self.assertEqual(f.read(), a)
        with open(os.path.join(self.out, "manifest.json")) as f:
            m = json.load(f)
        self.assertEqual(m["version"], "4.6.1")
        self.assertTrue(os.path.isfile(os.path.join(
            self.out, m["builds"][0]["parts"][0]["path"])))
        with open(os.path.join(self.out, "releases.json")) as f:
            self.assertEqual(json.load(f), doc)
        for name in ("index.html", "keeper.webp", "keeper.json"):
            self.assertTrue(os.path.isfile(os.path.join(self.out, name)), name)

    def test_a_bad_old_release_is_left_off(self):
        a = image(1)
        fake = Fake(
            [release("v4.6.1"), release("v4.5.0"), release("v4.4.0"),
             release("v4.3.0")],
            {("v4.6.1", bs.image_name("v4.6.1")): a,
             ("v4.6.1", bs.SUMS_NAME): sums_for("v4.6.1", a),
             # app-only image
             ("v4.5.0", bs.image_name("v4.5.0")): image(2, table=False),
             # checksum the release published is for another file
             ("v4.4.0", bs.image_name("v4.4.0")): image(3),
             ("v4.4.0", bs.SUMS_NAME): sums_for("v4.4.0", image(4)),
             # v4.3.0: the download fails
             })
        doc = self.build(fake)
        self.assertEqual([r["tag"] for r in doc["releases"]], ["v4.6.1"])
        warned = [m for m in self.log if m.startswith("::warning::")]
        self.assertEqual(len(warned), 3)
        for tag in ("v4.5.0", "v4.4.0", "v4.3.0"):
            self.assertFalse(os.path.exists(
                os.path.join(self.out, "firmware", tag)), tag)

    def test_a_bad_newest_release_stops_the_build(self):
        good = image(2)
        files = {("v4.5.0", bs.image_name("v4.5.0")): good,
                 ("v4.5.0", bs.SUMS_NAME): sums_for("v4.5.0", good)}
        rels = [release("v4.6.1"), release("v4.5.0")]
        for bad in (image(1, table=False), image(1, size=5000), None):
            f = dict(files)
            if bad is not None:
                f[("v4.6.1", bs.image_name("v4.6.1"))] = bad
            with self.assertRaises(SystemExit):
                self.build(Fake(rels, f))
        # ...and so does a checksum that is not the one published.
        f = dict(files)
        f[("v4.6.1", bs.image_name("v4.6.1"))] = image(1)
        f[("v4.6.1", bs.SUMS_NAME)] = sums_for("v4.6.1", image(9))
        with self.assertRaises(SystemExit):
            self.build(Fake(rels, f))
        self.assertFalse(os.path.exists(
            os.path.join(self.out, "releases.json")))

    def test_naming_an_older_release_rolls_back(self):
        a, b, c = image(1), image(2), image(3)
        fake = Fake(
            [release("v4.6.1", with_sums=False),
             release("v4.6.0", with_sums=False),
             release("v4.5.0", with_sums=False)],
            {("v4.6.1", bs.image_name("v4.6.1")): a,
             ("v4.6.0", bs.image_name("v4.6.0")): b,
             ("v4.5.0", bs.image_name("v4.5.0")): c})
        doc = self.build(fake, latest="v4.6.0")
        self.assertEqual(doc["latest"], "v4.6.0")
        self.assertEqual([r["tag"] for r in doc["releases"]],
                         ["v4.6.0", "v4.5.0"])
        with open(os.path.join(self.out, "firmware",
                               "pharos-esp32s3.bin"), "rb") as f:
            self.assertEqual(f.read(), b)

    def test_the_named_newest_must_be_there(self):
        a = image(1)
        fake = Fake([release("v4.5.0"), release("v4.6.1", with_image=False)],
                    {("v4.5.0", bs.image_name("v4.5.0")): a})
        # Asked to publish v4.6.1 while its image is not on the release yet:
        # refuse, rather than quietly call v4.5.0 the newest.
        with self.assertRaises(SystemExit):
            self.build(fake, latest="v4.6.1")
        with self.assertRaises(SystemExit):
            self.build(Fake([], {}))


if __name__ == "__main__":
    unittest.main()
