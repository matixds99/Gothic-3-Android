#!/usr/bin/env python3
"""Pulls sample files out of the Gothic 3 archives straight into one zip (works in Termux on the phone).

  python probki.py NAME REGEX [REGEX...] [--data FOLDER] [--list]

With --list only the names (and sizes, the archive used and every archive with a copy) are written, to
Download/lista_NAME.txt: no game data in it.
Searches every .pak (and the .p00.. patches, which override) of the Data folder for files whose path matches
any of the regular expressions (case ignored) and writes them to Download/probki_NAME.zip.

Example:
  python probki.py drzewa "Speedtrees/.*Pine" "G3_Speedtree_Misc_Composite"

Termux: once run "termux-setup-storage" (access to the phone's storage) and "pkg install python".
Only for your own analysis: the files of the game must not be published.
"""
import os, re, sys, zipfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import g3pak

STORAGE = "/storage/emulated/0"
CANDIDATES = [
    STORAGE + "/Download/Gry/steamapps/common/Gothic 3/Data",
    STORAGE + "/Download/Gothic 3/Data",
    STORAGE + "/Gothic 3/Data",
    STORAGE + "/Android/data/org.gothic3.android/files/Data",
]


def find_data(explicit):
    if explicit:
        return explicit
    cfg = STORAGE + "/Android/data/org.gothic3.android/files/g3path.txt"
    try:
        p = open(cfg, encoding="utf-8").read().strip()
        if os.path.isdir(p):
            return p
    except OSError:
        pass  # newer Android: Termux cannot read the folders of other apps
    for c in CANDIDATES:
        if os.path.isdir(c):
            return c
    sys.exit("Data folder of Gothic 3 not found, give it with --data \"/storage/emulated/0/.../Gothic 3/Data\"")


def main():
    args = sys.argv[1:]
    data_dir = None
    only_list = "--list" in args
    if only_list:
        args.remove("--list")
    if "--data" in args:
        i = args.index("--data")
        data_dir = args[i + 1]
        del args[i:i + 2]
    if len(args) < 2:
        sys.exit(__doc__)
    name, patterns = args[0], [re.compile(p, re.I) for p in args[1:]]
    data_dir = find_data(data_dir)
    archives = sorted(f for f in os.listdir(data_dir) if re.search(r"\.(pak|p\d\d|mod|m\d\d)$", f, re.I))
    # .pak first, then the patches .p00, .p01..., then the mods .mod, .m00... (Fix 1116): a later archive replaces a file of
    # an earlier one
    is_mod = lambda f: bool(re.search(r"\.(mod|m\d\d)$", f, re.I))
    archives.sort(key=lambda f: (is_mod(f), os.path.splitext(f)[0].lower(), not f.lower().endswith((".pak", ".mod")), f.lower()))
    found = {}
    copies = {}     # every archive that holds the file, in the order of loading (the last one is used)
    for a in archives:
        try:
            pak, files = g3pak.open_pak(os.path.join(data_dir, a))
        except Exception as e:
            print(f"  {a}: skipped ({e})")
            continue
        n = 0
        for e in files:
            if any(p.search(e["name"]) for p in patterns):
                found[e["name"].lower()] = (a, e, pak)
                copies.setdefault(e["name"].lower(), []).append(f"{a}:{e.get('size', '')}")
                n += 1
        if n:
            print(f"  {a}: {n} files")
    if not found:
        sys.exit("nothing matched")
    out_dir = STORAGE + "/Download" if os.path.isdir(STORAGE + "/Download") else "."
    if only_list:
        out = os.path.join(out_dir, f"lista_{name}.txt")
        with open(out, "w", encoding="utf-8") as f:
            for key, (a_, e, pak) in sorted(found.items()):
                # the size, the archive used and every archive with a copy (a patch replaces the file of an earlier one)
                f.write(f"{e['name']}\t{e.get('size', '')}\t{a_}\t{' '.join(copies.get(key, []))}\n")
        print(f"{len(found)} names -> {out}")
        return
    out = os.path.join(out_dir, f"probki_{name}.zip")
    total = 0
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for key, (a, e, pak) in sorted(found.items()):
            blob = g3pak.extract(pak, e)
            total += len(blob)
            z.writestr(os.path.splitext(a)[0] + "/" + e["name"], blob)
    print(f"{len(found)} files ({total / 1e6:.1f} MB) -> {out}")


if __name__ == "__main__":
    main()
