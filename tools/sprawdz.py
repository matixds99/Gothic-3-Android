#!/usr/bin/env python3
"""Check the content of the world in the port against the game files (Fix 1355), in Termux.

  python sprawdz.py [--data FOLDER] [--content content.txt] [--out FILE] [--only REGEX]

1. In the game: console "test content" (it runs on a thread, a minute or two). The port reads every static cell file
   (G3_World_01_x..._CStat.node) exactly as it loads cells and writes Gothic3Android/content.txt: per file and mesh the
   number of objects and plants (eCVegetation_PS) and the sum of their positions.
2. Here: this script reads the same files from the archives with its own parser and compares. Without content.txt it
   still checks its own reading (records of plants the port's search would pass over).

Writes Download/sprawdz.txt (or --out): only file names, mesh names and numbers, no data of the game.

What it names:
  - plants: the records of each eCVegetation_PS read in a row (44 bytes each), against those the port accepts (it looks
    for single records: u16 0, mesh index, unit quaternion, scales 0.05..20, last byte 0xff); records it would skip,
    and whether the u32 before the first record is their number (the layout confirmed);
  - per file and mesh: different counts, or the same count at other places (sum of positions differs);
  - static objects: the meshes of entities (matrix pair + eCVisualMeshStatic/Dynamic_PS) the port does not place;
  - meshes no archive holds.
"""
import collections, math, os, re, struct, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import g3pak, genomfle, g3node
from probki import find_data

STORAGE = "/storage/emulated/0"
REC = 44                        # u16 0, u16 mesh, float3 position, float4 quaternion, float scale xz, float scale y, u32 colour
LIMIT = 150                     # lines per kind of difference


def archives_of(data_dir):
    names = sorted(f for f in os.listdir(data_dir) if re.search(r"\.(pak|p\d\d|mod|m\d\d)$", f, re.I))
    is_mod = lambda f: bool(re.search(r"\.(mod|m\d\d)$", f, re.I))
    names.sort(key=lambda f: (is_mod(f), f.rsplit(".", 1)[0].lower(), not f.lower().endswith((".pak", ".mod")), f.lower()))
    files = {}
    for a in names:
        try:
            data, entries = g3pak.open_pak(os.path.join(data_dir, a))
        except Exception as e:      # noqa: BLE001 - a broken archive is reported, not fatal
            print(f"{a}: not read ({e})")
            continue
        for e in entries:
            files[os.path.basename(e["name"].replace("\\", "/")).lower()] = (data, e)
    return files


def record(d, q, nmesh):
    """A plant record at q: (mesh, x, y, z, strict) or None. strict: the port's own test passes too."""
    if q + REC > len(d):
        return None
    zero, mi = struct.unpack_from("<HH", d, q)
    if zero != 0 or mi >= nmesh:
        return None
    f = struct.unpack_from("<9f", d, q + 4)
    if not all(math.isfinite(v) for v in f):
        return None
    ql = f[3] * f[3] + f[4] * f[4] + f[5] * f[5] + f[6] * f[6]
    if abs(ql - 1.0) > 1e-2 or f[7] <= 0 or f[8] <= 0 or abs(f[0]) > 1e7 or abs(f[2]) > 1e7:
        return None
    strict = (abs(ql - 1.0) < 1e-3 and 0.05 < f[7] < 20 and 0.05 < f[8] < 20 and abs(f[0]) < 5e5 and abs(f[2]) < 5e5
              and d[q + 43] == 0xFF)
    return mi, f[0], f[1], f[2], strict


W15 = re.compile(rb"[\x7f\x80]\x3f")


def prop_blocks(d, S, end):
    """(Fix 1359) every property block of the file (genomfle.try_props), found at the places where its version u16
    0x1E stands, by bytes.find instead of a try at every byte: [(start, props, after)]"""
    out, p = [], 14
    while True:
        p = d.find(b"\x1e\x00", p, end - 6)
        if p < 0:
            return out
        r = genomfle.try_props(d, S, p, end)
        if r:
            out.append((p, r[0], r[1]))
            p = r[1]
        else:
            p += 1


def entities(d, end):
    """(Fix 1359, 1360) the matrix pairs of tools/g3node.find_entities, looked for only where a matrix can begin: its
    [15] lies within 1e-3 of 1.0 (is_matrix), so its two high bytes are 7F 3F or 80 3F, 62 bytes after its start.
    (Fix 1359 looked for the exact float 1.0 and missed the world matrices whose [15] is 0.9999...)"""
    out, p = [], 14
    unpack = struct.unpack_from
    while True:
        m = W15.search(d, p + 62, end)
        if not m:
            return out
        c = m.start() - 62
        if c + 128 <= end and abs(unpack("<f", d, c + 12)[0]) <= 1e-5 and abs(unpack("<f", d, c + 76)[0]) <= 1e-5:
            a = unpack("<16f", d, c)
            if g3node.is_matrix(a):
                b = unpack("<16f", d, c + 64)
                if g3node.is_matrix(b):
                    out.append((c, b))
                    p = c + 128
                    continue
        p = c + 1


def mesh_blocks(blocks, S):
    """the mesh blocks of tools/g3node.find_meshes (ResourceFileName with StaticLightingType) from prop_blocks"""
    res = []
    for p, props, q in blocks:
        names = {n: raw for n, t, raw in props}
        if "ResourceFileName" in names and "StaticLightingType" in names:
            res.append((p, S[struct.unpack("<H", names["ResourceFileName"])[0]]))
    return res


def vegetation(d, S, end, blocks):
    """The plants of a cell file read as a table: the mesh list (MeshFilePath), then records one after another."""
    meshes, after = [], 0
    for _p, props, q in blocks:
        for name, typ, raw in props:
            if name == "MeshFilePath" and len(raw) == 2:
                idx = struct.unpack("<H", raw)[0]
                if idx < len(S):
                    meshes.append(re.split(r"[/\\]", S[idx])[-1].lower())
                    after = q
    info = dict(meshes=len(meshes), rows=0, strict=0, skipped=0, counted=None, sums=collections.defaultdict(lambda: [0, 0.0, 0.0, 0.0]),
                why=collections.Counter(), blocks=0, gaps=0, loose=0, tail=0)
    if not meshes:
        return info
    # (Fix 1356) the plants are not one table: they come in blocks (grid nodes of eCVegetation_PS), each a u32 count
    # and that many records. Every block after the mesh list is read: a u32 N followed by N records in a row
    q = after
    nm = len(meshes)
    # (Fix 1358) the search jumps from one pair of zero bytes to the next (each record begins with u16 0): a scan byte
    # by byte in Python took too long on the phone with a million plants
    floor = q                       # a block header may lie before q (the bytes of its count were zero pairs too)
    while True:
        p0 = d.find(b"\0\0", q, end)
        if p0 < 0 or p0 + REC > end:
            break
        h = p0 - 4
        if h >= floor:
            n = struct.unpack_from("<I", d, h)[0]
            if 0 < n <= (end - h - 4) // REC and record(d, h + 4, nm) and all(record(d, h + 4 + k * REC, nm) for k in (n - 1, n // 2)):
                rows = [record(d, h + 4 + k * REC, nm) for k in range(n)]
                if all(rows):
                    if info["counted"] is None: info["counted"] = n
                    info["blocks"] += 1
                    for k, (mi, x, y, z, strict) in enumerate(rows):
                        info["rows"] += 1
                        if strict:
                            info["strict"] += 1
                            s = info["sums"][meshes[mi]]
                            s[0] += 1; s[1] += x; s[2] += y; s[3] += z
                        else:
                            info["skipped"] += 1
                            at = h + 4 + k * REC
                            f = struct.unpack_from("<9f", d, at + 4)
                            if d[at + 43] != 0xFF: info["why"]["colour alpha not 0xff"] += 1
                            if not (0.05 < f[7] < 20 and 0.05 < f[8] < 20): info["why"]["scale outside 0.05..20"] += 1
                            if abs(f[0]) >= 5e5 or abs(f[2]) >= 5e5: info["why"]["position beyond 5000 m"] += 1
                    q = floor = h + 4 + n * REC
                    continue
        # a record outside a block (the port's search would take it, if it passes its test)
        r = record(d, p0, nm)
        if r and r[4]:
            info["loose"] += 1
        q = p0 + 1
    info["tail"] = 0
    return info


def read_content(path):
    files, rows, missing = {}, {}, {}
    for line in open(path, encoding="utf-8", errors="replace"):
        w = line.split()
        if not w or w[0].startswith("#"):
            continue
        if w[0] == "F":
            files[w[1]] = w[2:]
        elif w[0] in ("S", "V") and len(w) >= 7:
            rows[(w[0], w[1], w[2])] = (int(w[3]), float(w[4]), float(w[5]), float(w[6]))
        elif w[0] == "M" and len(w) >= 3:
            missing[w[1]] = int(w[2])
    return files, rows, missing


def find_content(data_dir, explicit):
    if explicit:
        return explicit
    for c in (os.path.join(data_dir, "..", "Gothic3Android", "content.txt"), os.path.join(data_dir, "..", "Gothic3Android", "saves", "content.txt"), STORAGE + "/Download/content.txt", "content.txt"):
        if os.path.isfile(c):
            return c
    return None


def main():
    args = sys.argv[1:]
    def opt(name):
        if name in args:
            i = args.index(name); v = args[i + 1]; del args[i:i + 2]; return v
        return None
    data_dir = find_data(opt("--data"))
    content = find_content(data_dir, opt("--content"))
    only = opt("--only")
    only = re.compile(only, re.I) if only else None
    out = opt("--out") or (STORAGE + "/Download/sprawdz.txt" if os.path.isdir(STORAGE + "/Download") else "sprawdz.txt")
    t0 = time.time()
    arch = archives_of(data_dir)
    cells = sorted(k for k in arch if re.fullmatch(r"g3_world_01_x-?\d+y-?\d+z-?\d+_cstat\.node", k) and (not only or only.search(k)))
    port_files, port_rows, port_missing = read_content(content) if content else ({}, {}, {})

    L = [f"Gothic 3 Android: sprawdzenie zawartości świata (Fix 1355-1360), {time.strftime('%Y-%m-%d %H:%M')}",
         f"Data: {data_dir}", f"content.txt: {content or 'brak (tylko własny odczyt plików)'}", f"plików komórek: {len(cells)}", ""]
    diff = collections.defaultdict(list)
    tot = collections.Counter()
    why = collections.Counter()
    counted_ok = counted_bad = 0
    own_rows = {}
    for ci, k in enumerate(cells):
        # (Fix 1358) progress on the screen, so that a long run is seen working
        if ci % 100 == 0:
            print(f"{ci}/{len(cells)} plików, {time.time() - t0:.0f} s", flush=True)
        data, e = arch[k]
        try:
            d = g3pak.extract(data, e)
            end, S = genomfle.strings(d)
            pblocks = prop_blocks(d, S, end)
            v = vegetation(d, S, end, pblocks)
        except Exception as ex:      # noqa: BLE001 - one bad file is named, the others go on
            diff["nieczytelne"].append(f"{k}: {type(ex).__name__} {ex}")
            continue
        tot["rows"] += v["rows"]; tot["strict"] += v["strict"]; tot["skipped"] += v["skipped"]
        why.update(v["why"])
        if v["meshes"]:
            tot["vegfiles"] += 1
            tot["blocks"] += v["blocks"]
            if v["rows"]: counted_ok += 1
            else:
                counted_bad += 1        # (Fix 1360) a list of meshes with no plants: empty, the port has none there either
        if v["loose"]:
            tot["loose"] += v["loose"]
            diff["roślin: rekordy poza blokami (port je weźmie, gdy przejdą jego test)"].append(f"{k}: {v['loose']}")
        if v["skipped"]:
            diff["roślin pominiętych przez port (rekord w tabeli, test portu nie przechodzi)"].append(
                f"{k}: {v['skipped']} z {v['rows']} ({', '.join(f'{a} {b}' for a, b in v['why'].items())})")
        for mesh, s in v["sums"].items():
            own_rows[("V", k, mesh)] = tuple(s)
        # static objects: entity matrices with the first mesh block after them (tools/g3node.py)
        ents = entities(d, end)
        blocks = mesh_blocks(pblocks, S)
        st = collections.defaultdict(lambda: [0, 0.0, 0.0, 0.0])
        bi = 0
        for i, (p, m) in enumerate(ents):
            nxt = ents[i + 1][0] if i + 1 < len(ents) else end
            while bi < len(blocks) and blocks[bi][0] < p:
                bi += 1
            if bi < len(blocks) and blocks[bi][0] < nxt:
                s = st[blocks[bi][1].lower()]
                s[0] += 1; s[1] += m[12]; s[2] += m[13]; s[3] += m[14]
        for mesh, s in st.items():
            own_rows[("S", k, mesh)] = tuple(s)
        tot["static"] += sum(s[0] for s in st.values())
        tot["meshblocks"] += len(blocks)
        if k not in port_files and content:
            diff["plik komórki nie w content.txt"].append(k)

    L.append(f"Rośliny (eCVegetation_PS): rekordów w tabelach {tot['rows']}, z nich port przyjmuje {tot['strict']}, pomija {tot['skipped']}"
             + (f" ({', '.join(f'{a}: {b}' for a, b in why.items())})" if why else ""))
    L.append(f"  plików z roślinami {tot['vegfiles']}, bloków (u32 N + N rekordów) {tot['blocks']}; pliki z blokami {counted_ok}, bez {counted_bad}; "
             f"rekordów poza blokami {tot['loose']}")
    L.append(f"Obiekty stałe (macierz encji + eCVisualMesh*_PS z ResourceFileName i StaticLightingType): {tot['static']}, bloków siatek {tot['meshblocks']}")

    if content:
        cmp = collections.Counter()
        for key, own in own_rows.items():
            t, f, mesh = key
            if f not in port_files:
                continue
            got = port_rows.get(key)
            kind = "roślin" if t == "V" else "obiektów"
            if got is None:
                diff[f"{kind}: w pliku są, port ich nie ma"].append(f"{f} {mesh}: {own[0]}")
                cmp["brak"] += own[0]
                continue
            if got[0] != own[0]:
                diff[f"{kind}: inna liczba"].append(f"{f} {mesh}: plik {own[0]}, port {got[0]}")
                cmp["liczba"] += 1
                continue
            tol = 2 + own[0] * 0.05
            if max(abs(got[1] - own[1]), abs(got[2] - own[2]), abs(got[3] - own[3])) > tol:
                n = own[0]
                diff[f"{kind}: ta sama liczba, inne miejsca (średnie położenie, cm)"].append(
                    f"{f} {mesh}: plik {own[1]/n:.0f},{own[2]/n:.0f},{own[3]/n:.0f}  port {got[1]/n:.0f},{got[2]/n:.0f},{got[3]/n:.0f}")
                cmp["miejsce"] += 1
            else:
                cmp["zgodne"] += 1
        # the port's own rows the file reading does not have: static meshes of trees (.spt) and animated objects (.xact)
        # are taken by the port from other blocks, so only plants and .xcmsh/.xlmsh are compared this way
        for key, got in port_rows.items():
            t, f, mesh = key
            if key in own_rows or (t == "S" and not mesh.endswith((".xcmsh", ".xlmsh"))):
                continue
            if only and not only.search(f):
                continue
            kind = "roślin" if t == "V" else "obiektów"
            diff[f"{kind}: port ma, w odczycie pliku ich nie ma"].append(f"{f} {mesh}: {got[0]}")
        for mesh, n in sorted(port_missing.items()):
            diff["siatki bez pliku w archiwach (z content.txt)"].append(f"{mesh}: {n} obiektów")
        L.append(f"Porównanie z portem: zgodnych (plik, siatka) {cmp['zgodne']}, inna liczba {cmp['liczba']}, inne miejsca {cmp['miejsce']}, "
                 f"brakujących w porcie sztuk {cmp['brak']}; siatek bez pliku {len(port_missing)}")
    L.append(f"Czas: {time.time() - t0:.0f} s")
    L.append("")
    for kind, lines in diff.items():
        L.append(f"== {kind}: {len(lines)}")
        L.extend("  " + x for x in lines[:LIMIT])
        if len(lines) > LIMIT:
            L.append(f"  ... jeszcze {len(lines) - LIMIT}")
        L.append("")
    if not diff:
        L.append("Różnic nie znaleziono.")
    open(out, "w", encoding="utf-8").write("\n".join(L) + "\n")
    print("\n".join(L[:12]))
    print(f"-> {out}")


if __name__ == "__main__":
    main()
