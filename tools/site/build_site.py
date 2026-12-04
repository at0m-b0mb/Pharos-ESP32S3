#!/usr/bin/env python3
"""Assemble the website: the installer page and every release it can install.

    python3 tools/site/build_site.py --repo OWNER/NAME --out _site
                                     [--latest vX.Y.Z] [--cache DIR] [--max N]

The page lets the reader pick which release to put on the board. A browser
can only install an image served from the page's own origin, so the site
carries a copy of each release's image, and this script is what puts them
there. Nothing binary is committed to git: every image is downloaded from the
release the release workflow built and audited.

For each release it writes

    firmware/<tag>/pharos-<tag>-esp32s3.bin   the image, as released
    firmware/<tag>/manifest.json              what the installer is told

and for the site as a whole

    releases.json                 the list the page's picker is built from
    manifest.json                 the newest release (the page's fallback)
    firmware/pharos-esp32s3.bin   the newest image at its old stable address

WHAT IS REFUSED

An image goes on the site only if it is what the release says it is:

  - it is a whole flash image: an ESP image header at 0 and a partition
    table at 0x8000. The page writes it from address 0, and an app-only
    image written there leaves a board that does not start;
  - it is not truncated;
  - where the release published a checksum for it, it matches.

A release that fails is left off the picker with a warning. If the NEWEST
release fails, nothing is built and the script exits non-zero: the worst
thing this site can do is look fine and offer the wrong firmware, so it
keeps serving what it had.

Standard library only, plus the `gh` command for the downloads.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))

TAG_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")
MIN_IMAGE = 200000          # bytes; the smallest real image was 700 KB
PART_TABLE_AT = 0x8000      # where ESP-IDF puts the partition table
SUMS_NAME = "SHA256SUMS.txt"


def parse_tag(tag):
    """(major, minor, patch) for a release tag, or None if it is not one."""
    m = TAG_RE.match(tag or "")
    return tuple(int(x) for x in m.groups()) if m else None


def image_name(tag):
    return "pharos-%s-esp32s3.bin" % tag


def title_of(name, tag):
    """The words a release was given, without the product and the number.

    "Pharos v1.6.0 — tell a jam from a crowd" and "v4.6.0 - read against the
    attack" both carry a title; "Pharos v4.5.0" carries none.
    """
    s = (name or "").strip()
    if s.lower().startswith("pharos"):
        s = s[len("pharos"):].strip()
    if s.startswith(tag):
        s = s[len(tag):].strip()
    return s.lstrip("-–—:").strip()


def changelog_titles(text):
    """What CHANGELOG.md calls each release: {"v4.6.0": "read against..."}.

    Its headings are "## v4.6.0 - read against the attack". The oldest carry
    a date where the title would be; those are not titles.
    """
    out = {}
    for line in (text or "").splitlines():
        m = re.match(r"^## (v\d+\.\d+\.\d+)\s+[-\u2013\u2014]\s+(.+?)\s*$", line)
        if m and not re.fullmatch(r"\d{4}-\d{2}-\d{2}", m.group(2)):
            out.setdefault(m.group(1), m.group(2))
    return out


def image_faults(data):
    """Why this is not a whole flash image; empty when it is one."""
    faults = []
    if len(data) < MIN_IMAGE:
        faults.append("only %d bytes" % len(data))
    if data[:1] != b"\xe9":
        faults.append("no ESP image header at address 0")
    if data[PART_TABLE_AT:PART_TABLE_AT + 2] != b"\xaa\x50":
        faults.append("no partition table at 0x%X" % PART_TABLE_AT)
    return faults


def published_sum(sums_text, filename):
    """The checksum a release's SHA256SUMS.txt gives for `filename`.

    Releases up to v4.4.0 wrote the names with the build machine's `dist/`
    in front of them, so the file is matched by its last component.
    """
    for line in (sums_text or "").splitlines():
        parts = line.split()
        if len(parts) == 2 \
                and parts[1].lstrip("*").split("/")[-1] == filename \
                and re.fullmatch(r"[0-9a-fA-F]{64}", parts[0]):
            return parts[0].lower()
    return None


def candidates(api_releases, limit=None, titles=None):
    """The releases that could go on the picker, newest version first.

    A release is called what the changelog calls it; one the changelog only
    dates is called what its GitHub release was named.
    """
    titles = titles or {}
    out = []
    for r in api_releases:
        tag = r.get("tag_name", "")
        ver = parse_tag(tag)
        if ver is None or r.get("draft") or r.get("prerelease"):
            continue
        assets = {a["name"]: a for a in r.get("assets", [])}
        if image_name(tag) not in assets:
            continue
        out.append({
            "tag": tag, "ver": ver,
            "title": titles.get(tag) or title_of(r.get("name"), tag),
            "published": r.get("published_at") or "",
            "size": assets[image_name(tag)].get("size", 0),
            "has_sums": SUMS_NAME in assets,
        })
    out.sort(key=lambda c: c["ver"], reverse=True)
    return out[:limit] if limit else out


def manifest_for(tag):
    return {
        "name": "Pharos",
        "version": tag[1:],
        "new_install_prompt_erase": True,
        "builds": [{
            "chipFamily": "ESP32-S3",
            "parts": [{"path": image_name(tag), "offset": 0}],
        }],
    }


class Gh:
    """The release list and the files, through the `gh` command."""

    def __init__(self, repo, cache=None):
        self.repo = repo
        self.cache = cache

    def releases(self):
        out, page = [], 1
        while True:
            txt = subprocess.run(
                ["gh", "api", "repos/%s/releases?per_page=100&page=%d"
                 % (self.repo, page)],
                check=True, capture_output=True, text=True).stdout
            batch = json.loads(txt)
            out += batch
            if len(batch) < 100:
                return out
            page += 1

    def fetch(self, tag, name, size=None):
        """The bytes of one release file, or None if it cannot be had."""
        if self.cache:
            d = os.path.join(self.cache, tag)
            path = os.path.join(d, name)
            if os.path.isfile(path) and (size is None
                                         or os.path.getsize(path) == size):
                with open(path, "rb") as f:
                    return f.read()
        else:
            d = os.path.join(".site-download", tag)
            path = os.path.join(d, name)
        os.makedirs(d, exist_ok=True)
        got = subprocess.run(
            ["gh", "release", "download", tag, "--repo", self.repo,
             "--pattern", name, "--dir", d, "--clobber"],
            capture_output=True, text=True)
        if got.returncode != 0 or not os.path.isfile(path):
            return None
        with open(path, "rb") as f:
            data = f.read()
        if not self.cache:
            shutil.rmtree(d, ignore_errors=True)
        return data


def build(source, out_dir, repo, latest=None, limit=None, src_dir=None,
          log=print):
    """Write the site into out_dir. Returns the releases.json document."""
    try:
        with open(os.path.join(ROOT, "CHANGELOG.md"), encoding="utf-8") as f:
            titles = changelog_titles(f.read())
    except OSError:
        titles = {}
    cands = candidates(source.releases(), limit, titles)
    if not cands:
        raise SystemExit("no release carries an image; nothing to publish")
    if latest is None:
        latest = cands[0]["tag"]
    if latest not in [c["tag"] for c in cands]:
        raise SystemExit("%s has no %s; refusing to publish without the "
                         "newest image" % (latest, image_name(latest)))
    # Naming an older release rolls the site back to it: what came after is
    # left off, so the page cannot offer the release being stepped away from.
    cands = [c for c in cands if c["ver"] <= parse_tag(latest)]

    fw = os.path.join(out_dir, "firmware")
    os.makedirs(fw, exist_ok=True)
    listed = []
    for c in cands:
        tag = c["tag"]
        name = image_name(tag)
        data = source.fetch(tag, name, c["size"])
        faults = ["could not be downloaded"] if data is None \
            else image_faults(data)
        digest = hashlib.sha256(data).hexdigest() if data is not None else ""
        said = None
        if not faults and c["has_sums"]:
            sums = source.fetch(tag, SUMS_NAME)
            said = published_sum(sums.decode("utf-8", "replace"), name) \
                if sums is not None else None
            if said is not None and said != digest:
                faults.append("checksum %s is not the %s the release "
                              "published" % (digest[:12], said[:12]))
        if faults:
            msg = "%s: %s" % (tag, "; ".join(faults))
            if tag == latest:
                raise SystemExit("newest release refused - " + msg)
            log("::warning::left off the picker - " + msg)
            continue

        d = os.path.join(fw, tag)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, name), "wb") as f:
            f.write(data)
        with open(os.path.join(d, "manifest.json"), "w") as f:
            json.dump(manifest_for(tag), f, indent=2)
            f.write("\n")
        listed.append({
            "tag": tag,
            "title": c["title"],
            "published": c["published"],
            "size": len(data),
            "sha256": digest,
            # "release": the release's own SHA256SUMS.txt says the same.
            # "site": the release published none for this file, so the only
            # checksum there is the one computed here.
            "sum_from": "release" if said is not None else "site",
            "image": "firmware/%s/%s" % (tag, name),
            "manifest": "firmware/%s/manifest.json" % tag,
        })
        log("%-8s %8d bytes  %s  %s" % (tag, len(data), digest[:16],
                                        "sum published" if said else
                                        "sum computed here"))

    # The newest, at the two addresses that have always worked.
    newest = next(r for r in listed if r["tag"] == latest)
    shutil.copyfile(os.path.join(out_dir, newest["image"]),
                    os.path.join(fw, "pharos-esp32s3.bin"))
    root_manifest = manifest_for(latest)
    root_manifest["builds"][0]["parts"][0]["path"] = newest["image"]
    with open(os.path.join(out_dir, "manifest.json"), "w") as f:
        json.dump(root_manifest, f, indent=2)
        f.write("\n")

    doc = {
        "repo": repo,
        "latest": latest,
        "built": datetime.datetime.now(datetime.timezone.utc)
                 .strftime("%Y-%m-%dT%H:%M:%SZ"),
        "releases": listed,
    }
    with open(os.path.join(out_dir, "releases.json"), "w") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")

    # The page and what it draws with.
    src_dir = src_dir or os.path.join(ROOT, "docs", "flasher")
    for name in ("index.html", "keeper.webp", "keeper.json"):
        shutil.copyfile(os.path.join(src_dir, name),
                        os.path.join(out_dir, name))
    logo = os.path.join(ROOT, "assets", "branding", "logo.png")
    if os.path.isfile(logo):
        shutil.copyfile(logo, os.path.join(out_dir, "logo.png"))

    log("site: %d releases, newest %s, %d MB of images" % (
        len(listed), latest, sum(r["size"] for r in listed) // (1 << 20)))
    return doc


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--repo", required=True, help="OWNER/NAME on GitHub")
    ap.add_argument("--out", required=True, help="directory to write")
    ap.add_argument("--latest", help="the tag that must be newest on the site")
    ap.add_argument("--cache", help="keep downloads here between runs")
    ap.add_argument("--max", type=int, default=80,
                    help="newest N releases at most (default 80)")
    a = ap.parse_args(argv)
    build(Gh(a.repo, a.cache), a.out, a.repo, a.latest, a.max)
    return 0


if __name__ == "__main__":
    sys.exit(main())
