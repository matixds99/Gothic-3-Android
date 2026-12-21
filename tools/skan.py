#!/usr/bin/env python3
"""One pass over all archives of Gothic 3: a report of what the game holds, for planning the port (Termux).

  python skan.py [--data FOLDER] [--only REGEX] [--out FILE]

Writes Download/skan.txt (or --out). Only names, types, counts and numbers go into it: no texts of the game, no
pictures, sounds or models. Strings that are not names (they hold spaces: lines, descriptions) are written as <text>.

Sections:
  1. archives: files by extension in each .pak
  2. classes (*_PS) of the GENOMFLE files (templates .tple, entities .lrentdat, materials .xshmat, ...), by kind of
     file: how often each class occurs, its properties with their types and the values met (most common ones,
     smallest / largest), the enums with all their values
  3. classes by region of the world (entities of G3_World_01/<region>)
  4. materials: BlendMode / MaskReference and the materials with each value
  5. motions (.xmot): by actor (first word of the name) its states and actions
  6. other files: the first bytes (kind of header) by extension, with names of the rare ones

--only REGEX: only the files whose path matches (a quick test, e.g. --only "Templates/Objects").
--files PROP,PROP...: also section 7, file by file (of those --only lets through): the values of these properties
  (e.g. --files Level,LevelMax,TreasureSet1,TreasureSet2,Species,HitPointsMax,DamageAmount,Mesh).
--dir FOLDER: loose files (taken out of the archives, e.g. an unpacked probki_*.zip) instead of the archives.
Termux: termux-setup-storage once, pkg install python. Takes a few minutes for the whole game.
"""
import collections, os, re, struct, sys, time, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import g3pak
from probki import find_data

STORAGE = "/storage/emulated/0"
MAXKEYS = 3000            # distinct values kept per property (positions and the like have endless values)
NAMEISH = re.compile(r"^[\w.\-/\\:{}()\[\]#+,&'%]*$")   # (% in the names of motions)
OBJ = b"\xde\xc0\xad\xde"   # each archived object of Genome begins with 0xDEADC0DE
CLASSMARK = b"\x01\x00\x01\x01\x00\x01"   # ... and then (in a few bytes) this, followed by the index of its class


def strings(d):
    if d[:8] != b"GENOMFLE":
        return None
    off = struct.unpack_from("<I", d, 10)[0]
    if off + 9 > len(d):
        return None
    magic, _ver, n = struct.unpack_from("<IBI", d, off)
    if magic != 0xDEADBEEF:
        return None
    p, S = off + 9, []
    for _ in range(n):
        if p + 2 > len(d):
            return None
        ln = struct.unpack_from("<H", d, p)[0]
        S.append(d[p + 2:p + 2 + ln].decode("cp1252", "replace"))
        p += 2 + ln
    return off, S


def props_at(d, S, p, end):
    """A property block at p: [(name, type, raw)], end; or None."""
    if p + 6 > end or d[p] != 0x1E or d[p + 1] != 0:
        return None
    cnt = struct.unpack_from("<I", d, p + 2)[0]
    if not 0 < cnt < 500:
        return None
    q, out = p + 6, []
    for _ in range(cnt):
        if q + 10 > end:
            return None
        nm, tp, v, sz = struct.unpack_from("<HHHI", d, q)
        if nm >= len(S) or tp >= len(S) or v != 0x1E or q + 10 + sz > end:
            return None
        out.append((S[nm], S[tp], d[q + 10:q + 10 + sz]))
        q += 10 + sz
    return out, q


def blocks(d, S, end):
    """(class, props) of every property block; the class from the object header before it ('?' when none)."""
    p = 14
    while True:
        p = d.find(b"\x1e\x00", p, end)
        if p < 0:
            return
        r = props_at(d, S, p, end)
        if not r:
            p += 1
            continue
        cls = "?"
        m = d.rfind(OBJ, max(14, p - 64), p)
        if m >= 0:
            k = d.find(CLASSMARK, m, p)
            if k >= 0 and k + 8 <= p:
                ci = struct.unpack_from("<H", d, k + 6)[0]
                if ci < len(S):
                    cls = S[ci]
        yield cls, r[0]
        p = r[1]


class Values:
    __slots__ = ("count", "types", "vals", "lo", "hi", "texts", "sizes")

    def __init__(self):
        self.count, self.types, self.vals = 0, collections.Counter(), collections.Counter()
        self.lo, self.hi, self.texts, self.sizes = None, None, 0, collections.Counter()

    def add(self, typ, raw, S):
        self.count += 1
        self.types[typ] += 1
        v = decode(typ, raw, S)
        if v is None:
            self.sizes[len(raw)] += 1
            return
        if isinstance(v, (int, float)):
            self.lo = v if self.lo is None else min(self.lo, v)
            self.hi = v if self.hi is None else max(self.hi, v)
        elif isinstance(v, str) and not NAMEISH.match(v):
            self.texts += 1
            v = "<text>"
        if v in self.vals or len(self.vals) < MAXKEYS:
            self.vals[v] += 1


def decode(t, raw, S):
    n = len(raw)
    try:
        if t == "float" and n == 4:
            return round(struct.unpack("<f", raw)[0], 3)
        if t in ("long", "int", "unsigned long", "unsigned int") and n == 4:
            return struct.unpack("<i", raw)[0]
        if t in ("short", "unsigned short") and n == 2:
            return struct.unpack("<h", raw)[0]
        if t in ("bool", "char", "unsigned char") and n == 1:
            return raw[0]
        if (t == "bCString" or t.endswith("ResourceString") or t == "bCImageResourceString") and n == 2:
            i = struct.unpack("<H", raw)[0]
            return S[i] if i < len(S) else None
        if t.startswith("bTPropertyContainer<enum") and n == 6:
            return struct.unpack_from("<I", raw, 2)[0]
    except struct.error:
        pass
    return None


def fmt(v):
    return f"{v:g}" if isinstance(v, float) else str(v)


def main():
    args = sys.argv[1:]
    data_dir = out = only = None
    if "--data" in args:
        i = args.index("--data"); data_dir = args[i + 1]; del args[i:i + 2]
    if "--out" in args:
        i = args.index("--out"); out = args[i + 1]; del args[i:i + 2]
    if "--only" in args:
        i = args.index("--only"); only = re.compile(args[i + 1], re.I); del args[i:i + 2]
    perfile = None
    if "--files" in args:
        i = args.index("--files"); perfile = [x.strip() for x in args[i + 1].split(",") if x.strip()]; del args[i:i + 2]
    perfileRows = []
    loose = None
    if "--dir" in args:
        i = args.index("--dir"); loose = args[i + 1]; del args[i:i + 2]
    if loose is None:
        data_dir = find_data(data_dir)
    out = out or (STORAGE + "/Download/skan.txt" if os.path.isdir(STORAGE + "/Download") else "skan.txt")
    t0 = time.time()

    # the game's archives (.pak, then its patches .p00...), then the mods' (.mod, then .m00...: Quest Pack, Content Pack),
    # in the order of the port (Fix 1116): a later archive replaces a file of an earlier one
    archives = [] if loose else sorted(f for f in os.listdir(data_dir) if re.search(r"\.(pak|p\d\d|mod|m\d\d)$", f, re.I))
    is_mod = lambda f: bool(re.search(r"\.(mod|m\d\d)$", f, re.I))
    archives.sort(key=lambda f: (is_mod(f), f.rsplit(".", 1)[0].lower(), not f.lower().endswith((".pak", ".mod")), f.lower()))
    files = {}                                       # name -> (archive, data, entry): a later archive replaces
    inventory = collections.OrderedDict()
    mods = collections.OrderedDict()                 # mod archive -> [replaced Counter by ext, new Counter by ext, new names]
    for a in archives:
        try:
            data, entries = g3pak.open_pak(os.path.join(data_dir, a))
        except Exception as e:                       # noqa: BLE001 - a broken archive is reported, not fatal
            inventory[a] = f"not read: {e}"
            continue
        exts = collections.Counter(os.path.splitext(e["name"])[1].lower() or "(none)" for e in entries)
        inventory[a] = (len(entries), exts)
        for e in entries:
            key = e["name"].replace("\\", "/").lower()
            if is_mod(a):
                m = mods.setdefault(a, [collections.Counter(), collections.Counter(), []])
                x = os.path.splitext(key)[1] or "(none)"
                if key in files:
                    m[0][x] += 1
                else:
                    m[1][x] += 1
                    m[2].append(os.path.basename(key))
            files[key] = (a, data, e)
    if loose:
        for root, _dirs, names in os.walk(loose):
            for nm in names:
                full = os.path.join(root, nm)
                rel = os.path.relpath(full, loose).replace("\\", "/")
                files[rel.lower()] = ("(dir)", full, dict(name=rel, enc=0, comp=0, raw=os.path.getsize(full)))
    print(f"{len(files)} files in {len(archives)} archives", flush=True)

    # per kind of file: class -> [objects, {property -> Values}]
    classes = collections.defaultdict(lambda: collections.defaultdict(lambda: [0, collections.defaultdict(Values)]))
    regions = collections.defaultdict(collections.Counter)
    materials = collections.defaultdict(list)        # (BlendMode, MaskReference) -> names
    motions = collections.defaultdict(lambda: [0, collections.Counter(), collections.Counter()])
    heads = collections.defaultdict(collections.Counter)
    headNames = collections.defaultdict(lambda: collections.defaultdict(list))
    genom = notRead = 0
    n = 0
    for name, (a, data, e) in sorted(files.items()):
        n += 1
        if n % 5000 == 0:
            print(f"  {n}/{len(files)}  {time.time() - t0:.0f} s", flush=True)
        if only and not only.search(name):
            continue
        ext = os.path.splitext(name)[1]
        base = os.path.basename(name)
        if ext == ".xmot":
            w = os.path.splitext(base)[0].split("_")
            m = motions[w[0]]
            m[0] += 1
            if len(w) > 1:
                m[1][w[1]] += 1
            if len(w) > 5:
                m[2][w[5]] += 1
            continue
        if ext in (".ogg", ".wav", ".bik", ".ximg", ".dds", ".tga", ".ttf", ".mp3"):
            continue                                 # pictures and sounds: nothing to learn from inside
        if e["enc"] or e["comp"] not in (0, 2) or e["raw"] > 64 << 20:
            notRead += 1
            continue
        try:
            if isinstance(data, str):
                with open(data, "rb") as fh:
                    d = fh.read()
            else:
                d = g3pak.extract(data, e)
        except Exception:                            # noqa: BLE001
            notRead += 1
            continue
        st = strings(d)
        if st is None:
            sig = d[:8]
            key = sig.decode("ascii") if all(32 <= c < 127 for c in sig) else sig[:4].hex(" ")
            heads[ext][key] += 1
            if len(headNames[ext][key]) < 6:
                headNames[ext][key].append(base)
            continue
        genom += 1
        end, S = st
        heads[ext]["GENOMFLE"] += 1
        kind = classes[ext]
        parts = name.split("/")
        wi = parts.index("g3_world_01") if "g3_world_01" in parts else -1
        region = parts[wi + 1] if 0 <= wi < len(parts) - 2 else None
        blend = mask = None
        row = {} if perfile else None
        for cls, props in blocks(d, S, end):
            if row is not None:
                for pn, pt, raw in props:
                    if pn in perfile and pn not in row:
                        v = decode(pt, raw, S)
                        row[pn] = "?" if v is None else ("<text>" if isinstance(v, str) and not NAMEISH.match(v) else fmt(v))
            c = kind[cls]
            c[0] += 1
            if region and ext == ".lrentdat":
                regions[region][cls] += 1
            for pn, pt, raw in props:
                c[1][pn].add(pt, raw, S)
                if ext == ".xshmat":
                    if pn == "BlendMode" and len(raw) == 6:
                        blend = struct.unpack_from("<I", raw, 2)[0]
                    elif pn == "MaskReference" and len(raw) == 1:
                        mask = raw[0]
        if ext == ".xshmat":
            materials[(blend, mask)].append(os.path.splitext(base)[0])
        if row:
            perfileRows.append((base, row))

    with open(out, "w", encoding="utf-8") as f:
        w = f.write
        w(f"skan.py: {len(files)} files, {genom} GENOMFLE read, {notRead} not read, {time.time() - t0:.0f} s"
          + (f", only {only.pattern}" if only else "") + "\n\n")
        w("== 1. archives\n")
        for a, v in inventory.items():
            if isinstance(v, str):
                w(f"{a}: {v}\n")
            else:
                w(f"{a}: {v[0]} files: " + ", ".join(f"{x} {c}" for x, c in v[1].most_common()) + "\n")
        # the mods: what each replaced of the game's and what it brought new (names only)
        if mods:
            w("\n== 1b. mods (.mod / .m00...): replaced files and new files by extension\n")
            for a, (rep, new, names) in mods.items():
                w(f"{a}: replaced " + (", ".join(f"{x} {c}" for x, c in rep.most_common()) or "none") +
                  "; new " + (", ".join(f"{x} {c}" for x, c in new.most_common()) or "none") + "\n")
                for x in sorted(set(os.path.splitext(nm)[1] for nm in names)):
                    sel = sorted(nm for nm in names if os.path.splitext(nm)[1] == x)
                    w(f"  new {x or '(none)'} ({len(sel)}): " + " ".join(sel[:60]) + (" ..." if len(sel) > 60 else "") + "\n")
        else:
            w("\n== 1b. mods: no .mod archives in the Data folder\n")
        w("\n== 2. classes by kind of file (objects; property: types, count, values)\n")
        enums = collections.defaultdict(collections.Counter)
        for ext in sorted(classes):
            w(f"\n#### {ext}\n")
            for cls, (cnt, props) in sorted(classes[ext].items(), key=lambda x: -x[1][0]):
                w(f"{cls}: {cnt}\n")
                for pn, v in sorted(props.items()):
                    types = "/".join(t for t, _ in v.types.most_common())
                    line = f"  {pn} [{types}] x{v.count}"
                    if v.lo is not None:
                        line += f" min {fmt(v.lo)} max {fmt(v.hi)}"
                    if v.vals:
                        line += f", {len(v.vals)}{'+' if len(v.vals) >= MAXKEYS else ''} distinct: " + \
                                ", ".join(f"{fmt(k)}({c})" for k, c in v.vals.most_common(8))
                    if v.texts:
                        line += f", texts {v.texts}"
                    if v.sizes:
                        line += ", sizes " + ", ".join(f"{s}B({c})" for s, c in v.sizes.most_common(4))
                    w(line + "\n")
                    for t in v.types:
                        if t.startswith("bTPropertyContainer<enum"):
                            enums[t[len("bTPropertyContainer<enum "):-1]].update(
                                {k: c for k, c in v.vals.items() if isinstance(k, int)})
        w("\n== 2b. enums: all values met\n")
        for en in sorted(enums):
            w(f"{en}: " + ", ".join(f"{k}({c})" for k, c in sorted(enums[en].items())) + "\n")
        w("\n== 3. entity classes by region (G3_World_01/<region>, .lrentdat)\n")
        for r in sorted(regions):
            w(f"{r}: " + ", ".join(f"{c} {k}" for c, k in regions[r].most_common()) + "\n")
        w("\n== 4. materials by (BlendMode, MaskReference)\n")
        for k in sorted(materials, key=lambda k: (str(k[0]), str(k[1]))):
            names = sorted(materials[k])
            w(f"blend {k[0]} mask {k[1]}: {len(names)}: " + " ".join(names[:40]) +
              (" ..." if len(names) > 40 else "") + "\n")
        w("\n== 5. motions by actor (files; states; actions)\n")
        for actor, (cnt, states, acts) in sorted(motions.items(), key=lambda x: -x[1][0]):
            w(f"{actor}: {cnt}\n  states: " + ", ".join(f"{s}({c})" for s, c in states.most_common()) +
              "\n  actions: " + ", ".join(f"{s}({c})" for s, c in acts.most_common()) + "\n")
        w("\n== 6. headers of the files by extension (first bytes; names of up to 6)\n")
        for ext in sorted(heads):
            w(f"{ext or '(none)'}: " + "; ".join(
                f"{k} {c}" + ("" if k == "GENOMFLE" or c > 50 else " [" + " ".join(headNames[ext][k]) + "]")
                for k, c in heads[ext].most_common()) + "\n")
        if perfile:
            w("\n== 7. file by file: " + ", ".join(perfile) + "\n")
            for base, row in perfileRows:
                w(base + ": " + ", ".join(f"{k} {row[k]}" for k in perfile if k in row) + "\n")
    print(f"done in {time.time() - t0:.0f} s: {out}")


if __name__ == "__main__":
    main()
