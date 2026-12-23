#!/usr/bin/env python3
"""Check every prefix in the surveillance catalogue against the IEEE registry.

A row in pharos_catalogue.c puts a name on the glass - "Axon body camera" -
on the strength of three bytes. Each row carries the registrant exactly as
the IEEE registry spells it, so this does not have to trust the file: it
looks the prefix up and compares the two strings.

The header of that file has cited this tool since it was written, and the
tool did not exist. tools/check_ouis.py does the same job for Roster's vendor
table, which names makers and needs aliases; this table names registrants
and needs none.

    python3 tools/check_catalogue.py                 # fetches the registry
    python3 tools/check_catalogue.py oui.csv mam.csv oui36.csv

Exit status 1 if any row is not what it says.
"""
import csv, io, os, re, sys, tempfile, urllib.request

REGISTRIES = [
    "https://standards-oui.ieee.org/oui/oui.csv",
    "https://standards-oui.ieee.org/oui28/mam.csv",
    "https://standards-oui.ieee.org/oui36/oui36.csv",
]
CATALOGUE = os.path.join(os.path.dirname(__file__), "..", "components",
                         "pharos_engine", "pharos_catalogue.c")


def load_registry(paths):
    reg = {}
    for path in paths:
        with io.open(path, encoding="utf-8", errors="replace", newline="") as f:
            for row in csv.DictReader(f):
                a = (row.get("Assignment") or "").strip().upper()
                if len(a) == 6:  # the 24-bit blocks; this table has no others
                    reg.setdefault(a, []).append(
                        (row.get("Organization Name") or "").strip())
    return reg


def rows(path):
    src = io.open(path, encoding="utf-8").read()
    blk = src[src.index("k_sig[] = {"):]
    blk = blk[:blk.index("\n};")]
    return re.findall(
        r"S\(\"([^\"]+)\",\s*([0-9A-Fa-f]{2}),\s*([0-9A-Fa-f]{2}),"
        r"\s*([0-9A-Fa-f]{2}),\s*(\w+),\s*(\w+),\s*(\w+),\s*\"([^\"]*)\"\)",
        blk)


def squash(s):
    return " ".join(s.split()).lower()


def main():
    if len(sys.argv) > 1:
        paths = sys.argv[1:]
    else:
        paths = []
        tmp = tempfile.mkdtemp(prefix="pharos-oui-")
        for url in REGISTRIES:
            dest = os.path.join(tmp, os.path.basename(url))
            sys.stderr.write("fetching %s\n" % url)
            # The registry answers "418" to Python's default User-Agent and
            # 200 to any other, so this says plainly what it is.
            req = urllib.request.Request(
                url, headers={"User-Agent": "oui-registry-check/1"})
            with urllib.request.urlopen(req, timeout=120) as r, \
                    open(dest, "wb") as f:
                f.write(r.read())
            paths.append(dest)

    reg = load_registry(paths)
    table = rows(CATALOGUE)
    if not table:
        print("no rows found in %s - has the table changed shape?" % CATALOGUE)
        return 1
    bad = []
    seen = {}
    for name, a, b, c, _cat, _conf, _src, registrant in table:
        oui = (a + b + c).upper()
        if oui in seen:
            bad.append((oui, name, "listed twice (also as %s)" % seen[oui]))
        seen[oui] = name
        if int(a, 16) & 0x02:
            bad.append((oui, name, "locally-administered bit set: a "
                        "randomised address, never an assignment"))
            continue
        real = reg.get(oui)
        if not real:
            bad.append((oui, name, "not in the IEEE registry"))
        elif squash(registrant) not in [squash(r) for r in real]:
            bad.append((oui, name, "file says \"%s\", IEEE says: %s"
                        % (registrant, " / ".join(real))))

    print("%d rows checked, %d confirmed, %d to look at"
          % (len(table), len(table) - len(bad), len(bad)))
    for oui, name, why in bad:
        print("  %s  %-26s %s" % (oui, name, why))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
