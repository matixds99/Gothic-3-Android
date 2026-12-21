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
KINDS = {"S": "obiektów", "V": "roślin", "E": "efektów", "L": "świateł", "U": "rzeczy do użycia (UseType)",
         "K": "zamków (stan/trudność)", "D": "drzwi (stan)", "T": "zestawów skarbów", "O": "przedmiotów It_*",
         "N": "postaci w plikach"}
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


def norm(name):
    """(Fix 1364) a file name without its letters outside ASCII: the port writes kapdun_präsentation as UTF-8, the
    archive gives it as cp1252"""
    return "".join(c for c in name if ord(c) < 128)


def read_content(path):
    files, rows, missing, people = {}, {}, {}, {}
    for line in open(path, encoding="utf-8", errors="replace"):
        w = line.split()
        if not w or w[0].startswith("#"):
            continue
        if w[0] == "F":
            files[norm(w[1])] = w[2:]
        elif w[0] in KINDS and len(w) >= 7:
            # (Fix 1365) two names that differ only by a space at the end (ts_weaponry_ass_1h_1h ) are one key: summed
            key = (w[0], norm(w[1]), w[2])
            a = rows.get(key, (0, 0.0, 0.0, 0.0))
            rows[key] = (a[0] + int(w[3]), a[1] + float(w[4]), a[2] + float(w[5]), a[3] + float(w[6]))
        elif w[0] == "M" and len(w) >= 3:
            missing[w[1]] = int(w[2])
        elif w[0] == "P" and len(w) >= 3:
            people[w[1]] = int(w[2])
    return files, rows, missing, people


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
    cell_rx = re.compile(r"g3_world_01_x-?\d+y-?\d+z-?\d+_cstat\.node")
    # (Fix 1361) the cells and the layers of the locations (every _shyb.node and .lrentdat), as the port's test content
    files = sorted(k for k in arch if (cell_rx.fullmatch(k) or k.endswith(("_shyb.node", ".lrentdat"))) and (not only or only.search(k)))
    port_files, port_rows, port_missing, port_people = read_content(content) if content else ({}, {}, {}, {})

    L = [f"Gothic 3 Android: sprawdzenie zawartości świata (Fix 1355-1365), {time.strftime('%Y-%m-%d %H:%M')}",
         f"Data: {data_dir}", f"content.txt: {content or 'brak (tylko własny odczyt plików)'}",
         f"plików: {len(files)} (komórek {sum(1 for k in files if cell_rx.fullmatch(k))})", ""]
    diff = collections.defaultdict(list)
    tot = collections.Counter()
    why = collections.Counter()
    counted_ok = counted_bad = 0
    own_rows = {}
    own_read = collections.Counter()           # people (name) found in their files
    for ci, k in enumerate(files):
        # (Fix 1358) progress on the screen, so that a long run is seen working
        if ci % 200 == 0:
            print(f"{ci}/{len(files)} plików, {time.time() - t0:.0f} s", flush=True)
        data, e = arch[k]
        k = norm(k)
        try:
            d = g3pak.extract(data, e)
            if not d.startswith(b"GENOMFLE"):
                diff["informacja: pliki nie w formacie GENOMFLE (port też ich nie czyta)"].append(f"{k}: {len(d)} B, początek {d[:8]!r}")
                continue
            end, S = genomfle.strings(d)
            pblocks = prop_blocks(d, S, end)
            v = vegetation(d, S, end, pblocks)
        except Exception as ex:      # noqa: BLE001 - one bad file is named, the others go on
            diff["informacja: nieczytelne dla skryptu (zła tablica napisów albo archiwum)"].append(f"{k}: {type(ex).__name__} {str(ex)[:90]}")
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
        # the entities (matrix pairs, tools/g3node.py) and what their records hold: the property blocks from the start
        # of one entity to the start of the next; the mesh is the first mesh block among them
        ents = entities(d, end)
        rows = collections.defaultdict(lambda: collections.defaultdict(lambda: [0, 0.0, 0.0, 0.0]))
        def add(kind, key, m):
            r = rows[kind][key]; r[0] += 1; r[1] += m[12]; r[2] += m[13]; r[3] += m[14]
        bi = 0
        npc_file = k.endswith(".lrentdat") and not k.startswith("{") and (
            "_npc_" in k or k.startswith("sysdyn_") or
            not any(w in k for w in ("dynamic_objects", "_lights_", "_vfx", "levelmesh", "_border_", "_map", "maps", "firemagecups", "chronicles")))
        for i, (p, m) in enumerate(ents):
            nxt = ents[i + 1][0] if i + 1 < len(ents) else end
            while bi < len(pblocks) and pblocks[bi][0] < p:
                bi += 1
            mesh = effect = None
            light = False
            use = lock = door = None
            diffic = 0
            sets = []
            species = False
            anim = False
            j = bi
            while j < len(pblocks) and pblocks[j][0] < nxt:
                props = pblocks[j][1]
                names = {n for n, t, raw in props}
                if "ResourceFilePath" in names or ("ResourceFileName" in names and "StaticLightingType" in names):
                    anim = True         # (Fix 1364) a model of any kind (bows, crossbows: animated .fxa) for It_*
                if mesh is None and "ResourceFileName" in names and "StaticLightingType" in names:
                    for n, t, raw in props:
                        if n == "ResourceFileName" and len(raw) == 2:
                            mesh = S[struct.unpack("<H", raw)[0]].lower()
                for n, t, raw in props:
                    if n == "Effect" and len(raw) == 2:
                        x = struct.unpack("<H", raw)[0]
                        if x < len(S) and S[x]: effect = S[x].lower()
                    elif n == "Color" and t == "bCFloatColor" and len(raw) >= 12: light = True
                    elif n == "UseType" and len(raw) == 6: use = struct.unpack_from("<I", raw, 2)[0]
                    elif n == "Status" and len(raw) == 6 and "gELockStatus" in t: lock = struct.unpack_from("<I", raw, 2)[0]
                    elif n == "Status" and len(raw) == 6 and "gEDoorStatus" in t: door = struct.unpack_from("<I", raw, 2)[0]
                    elif n == "Difficulty" and len(raw) == 4:
                        v = struct.unpack("<i", raw)[0]
                        if v >= 0: diffic = v       # (Fix 1364) as the port: -1 leaves it 0
                    elif len(n) == 12 and n.startswith("TreasureSet") and t == "bCString" and len(raw) == 2:
                        x = struct.unpack("<H", raw)[0]
                        if x < len(S) and S[x].strip(): sets.append(S[x].strip().lower())   # (Fix 1364) "ts_... " with a space
                    elif n == "Species": species = True
                j += 1
            x = struct.unpack_from("<H", d, p - 2)[0] if p >= 2 else 0xFFFF
            name = S[x].lower() if x < len(S) else ""
            if mesh: add("S", mesh, m)
            if effect: add("E", effect, m)
            if light: add("L", "light", m)
            if use is not None: add("U", str(use), m)
            if lock is not None: add("K", f"{lock}/{diffic}", m)
            if door is not None: add("D", str(door), m)
            for t in sets: add("T", t, m)
            if name.startswith("it_") and anim: add("O", name, m)
            # a person: an entity away from the origin (its parts are kept near 0,0,0) with gCNPC_PS (Species)
            part = abs(m[12]) < 300 and abs(m[13]) < 300 and abs(m[14]) < 300
            if npc_file and species and not part:
                add("N", name, m)
                own_read[name] += 1
        for kind, r in rows.items():
            for key, s in r.items():
                own_rows[(kind, k, key)] = tuple(s)
        tot["static"] += sum(s[0] for s in rows["S"].values())
        tot["meshblocks"] += len(mesh_blocks(pblocks, S))
        for kind in "ELUKDTON":
            tot["n" + kind] += sum(s[0] for s in rows[kind].values()) if kind in rows else 0
        if k not in port_files and content:
            diff["plik nie w content.txt"].append(k)

    L.append(f"Rośliny (eCVegetation_PS): rekordów w tabelach {tot['rows']}, z nich port przyjmuje {tot['strict']}, pomija {tot['skipped']}"
             + (f" ({', '.join(f'{a}: {b}' for a, b in why.items())})" if why else ""))
    L.append(f"  plików z roślinami {tot['vegfiles']}, bloków (u32 N + N rekordów) {tot['blocks']}; pliki z blokami {counted_ok}, bez {counted_bad}; "
             f"rekordów poza blokami {tot['loose']}")
    L.append(f"Obiekty stałe (macierz encji + eCVisualMesh*_PS z ResourceFileName i StaticLightingType): {tot['static']}, bloków siatek {tot['meshblocks']}")
    L.append(f"W plikach: efektów {tot['nE']}, świateł {tot['nL']}, rzeczy do użycia (UseType) {tot['nU']}, zamków {tot['nK']}, drzwi {tot['nD']}, "
             f"zestawów skarbów {tot['nT']}, przedmiotów It_* {tot['nO']}, postaci (gCNPC_PS) {tot['nN']}")

    if content:
        cmp = collections.defaultdict(collections.Counter)
        for key, own in own_rows.items():
            t, f, item = key
            if f not in port_files:
                continue
            got = port_rows.get(key)
            kind = KINDS[t]
            if got is None:
                diff[f"{kind}: w pliku są, port ich nie ma"].append(f"{f} {item}: {own[0]}")
                cmp[t]["brak"] += own[0]
                continue
            if got[0] != own[0]:
                diff[f"{kind}: inna liczba"].append(f"{f} {item}: plik {own[0]}, port {got[0]}")
                cmp[t]["liczba"] += 1
                continue
            tol = 2 + own[0] * 0.05
            if max(abs(got[1] - own[1]), abs(got[2] - own[2]), abs(got[3] - own[3])) > tol:
                n = own[0]
                diff[f"{kind}: ta sama liczba, inne miejsca (średnie położenie, cm)"].append(
                    f"{f} {item}: plik {own[1]/n:.0f},{own[2]/n:.0f},{own[3]/n:.0f}  port {got[1]/n:.0f},{got[2]/n:.0f},{got[3]/n:.0f}")
                cmp[t]["miejsce"] += 1
            else:
                cmp[t]["zgodne"] += 1
        # the port's own rows the file reading does not have: static meshes of trees (.spt), animated objects (.xact) and
        # the models of chests are taken by the port from other blocks, so of S only .xcmsh/.xlmsh are compared this way
        for key, got in port_rows.items():
            t, f, item = key
            if key in own_rows or (t == "S" and not item.endswith((".xcmsh", ".xlmsh"))):
                continue
            if f not in port_files or (only and not only.search(f)):
                continue
            if t == "N":
                # (Fix 1365) entities the port's parser takes for people with no gCNPC_PS: World::loadNpcs leaves them
                # out (Fix 1362), so they are only counted - unless the world holds them after all
                if port_people.get(item, 0) == 0 or item in ("gotha_hang", "gotha_patrol_down"):
                    tot["nNoNpc"] += got[0]
                    continue
            diff[f"{KINDS[t]}: port ma, w odczycie pliku ich nie ma"].append(f"{f} {item}: {got[0]}")
        for mesh, n in sorted(port_missing.items()):
            diff["siatki bez pliku w archiwach (z content.txt)"].append(f"{mesh}: {n} obiektów")
        # (Fix 1361) the people: read by the port from their files, and held by the world
        if port_people:
            port_read = collections.Counter()
            for (t, f, item), got in port_rows.items():
                if t == "N": port_read[item] += got[0]
            dropped = 0
            for name, n in sorted(port_read.items()):
                w = port_people.get(name, 0)
                if w < n and name != "pc_hero":
                    # (Fix 1364) only characters (gCNPC_PS in the files) count as lost; the others are things the port
                    # read as people and left out on purpose (Fix 1362)
                    # (Fix 1365) the statues of Innos and Beliar (things to pray at) and the testers have gCNPC_PS
                    # but are no people: left out by the port on purpose
                    if name.startswith("g3_object_") or name.endswith("_tester"):
                        tot["nStatues"] += own_read.get(name, 0) - w
                    elif own_read.get(name, 0) > w:
                        diff["postaci: z gCNPC_PS w plikach, w świecie ich nie ma (albo mniej)"].append(
                            f"{name}: w plikach {own_read[name]}, port przeczytał {n}, w świecie {w}")
                    else:
                        dropped += n - w
            if tot["nNoNpc"] or tot["nStatues"]:
                L.append(f"Encje bez gCNPC_PS czytane przez parser postaci portu (odrzucane przez świat, Fix 1362): {tot['nNoNpc']}; "
                         f"posągi i testery z gCNPC_PS (nie postacie): {tot['nStatues']}")
            if dropped:
                L.append(f"Port odczytał jako postacie i odrzucił {dropped} encji bez gCNPC_PS (punkty, kotwice, przedmioty, efekty)")
            for name, w in sorted(port_people.items()):
                if port_read.get(name, 0) == 0:
                    diff["postaci: w świecie, nie z plików postaci (inne źródło)"].append(f"{name}: {w}")
        L.append("Porównanie z portem (zgodne / inna liczba / inne miejsca / brakujących w porcie sztuk):")
        for t in KINDS:
            c = cmp.get(t)
            if c:
                L.append(f"  {KINDS[t]}: {c['zgodne']} / {c['liczba']} / {c['miejsce']} / {c['brak']}")
        L.append(f"  siatek bez pliku {len(port_missing)}; postaci w świecie: {sum(port_people.values())} ({len(port_people)} imion)")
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
