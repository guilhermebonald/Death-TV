"""Builds src/ir_brasil.inc and rewrites src/ir_regions.inc.

usage: python -I gen_br.py PROJECT BRDIR FLIPPERDIR

BRDIR: <Brand>/<file>.ir plus SOURCES.md (confidence per file).
FLIPPERDIR: Flipper-IRDB TV files named <Brand>__<file>.ir.

Rules
- One catalog entry per (brand, power code). Files are taken best source
  first; later files of the same group only fill buttons still missing.
- Brazilian brands keep a new power code per brand even if another brand
  already has it (an AOC set that is Philips RC6 is still listed as AOC).
- Flipper-IRDB extras of global brands are added only when their power code
  is not in the catalog at all.
- Existing entries are never moved: saved TVs point at catalog indexes.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ir2cat  # noqa: E402  (reads argv only under __main__? no: guard below)

PRJ, BR, FL = sys.argv[1], sys.argv[2], sys.argv[3]
SRC = os.path.join(PRJ, "src")


def read(p):
    return open(p, encoding="utf-8").read()


# ---- existing catalog ----
def expand(text):
    def inc(m):
        name = m.group(1)
        if name in ("ir_regions.inc", "ir_brasil.inc"):
            return ""
        return expand(read(os.path.join(SRC, name)))
    return re.sub(r'#include "(ir_\w+\.inc)"', inc, text)


head = read(os.path.join(SRC, "ir_database.h"))
body = expand(head.split("kBrands[] PROGMEM = {", 1)[1].split("static constexpr int kBrandCount", 1)[0])
entries = re.findall(r'\{"([^"]+)",\s*"[^"]*",\s*\{(.*?)\}\},', body, re.S)
old_names = [e[0] for e in entries]
KEYRE = re.compile(r"\{(PROTO_\w+|0),\s*(\d+),\s*(0x[0-9A-Fa-f]+|\d+),\s*(0x[0-9A-Fa-f]+|\d+)\}")


def keytuple(m):
    p, b, a, c = m
    if p == "0":
        return None
    return (p, int(b), int(a, 0), int(c, 0))


old_power = set()
for name, keys in entries:
    ks = [keytuple(m) for m in KEYRE.findall(keys)]
    if len(ks) >= 4 and ks[3]:
        old_power.add(ks[3])
print("catalogo atual:", len(entries), "marcas,", len(old_power), "codigos de liga", file=sys.stderr)

regions_txt = read(os.path.join(SRC, "ir_regions.inc"))
old_regions = [int(x) for x in re.findall(r"\d+", regions_txt.split("kRegion[] = {", 1)[1].split("};", 1)[0])]
assert len(old_regions) == len(entries), (len(old_regions), len(entries))


def norm_power(k):
    """Power keys compare like the firmware's same_power()."""
    if not k:
        return None
    p, b, a, c = k
    if p in ("PROTO_KASEIKYO", "PROTO_PIONEER", "PROTO_NECEXT"):
        return (p, b, a, c)
    return (p, b, a, c & 0xFF)


old_power_n = {norm_power(k) for k in old_power}

# ---- confidence of the Brazilian files ----
RANK = {"high": 0, "medium": 1, "medium-high": 1, "medium-low": 2, "low-medium": 2, "low": 3}
conf = {}
for line in read(os.path.join(BR, "SOURCES.md")).splitlines():
    m = re.match(r"\|\s*`([^`]+)`\s*\|(.*)", line)
    if not m:
        continue
    cells = [c.strip() for c in line.strip("|").split("|")]
    word = cells[-1].split(":")[0].strip().lower()
    conf[m.group(1)] = RANK.get(word, 1)

# Brazilian Philco family NEC 0x50 first, as the sources agree on it.
BR_BRANDS = ["Philco", "AOC", "Semp", "Multilaser", "Gradiente", "CCE", "Aiwa", "Lenoxx", "Cineral"]


def br_files(brand):
    d = os.path.join(BR, brand)
    if not os.path.isdir(d):
        return []
    fs = sorted(f for f in os.listdir(d) if f.endswith(".ir"))
    fs.sort(key=lambda f: (conf.get("%s/%s" % (brand, f), 1), f))
    return [os.path.join(d, f) for f in fs]


def groups(files, brand_power_seen, global_only):
    """(power, keys, sources) per distinct power code, best file first."""
    out = []
    by_power = {}
    for path in files:
        keys, _ = ir2cat.read_ir(path)
        pw = norm_power(keys[3])
        if not pw:
            continue
        if global_only and (pw in old_power_n or pw in brand_power_seen):
            continue
        if pw in by_power:
            g = by_power[pw]
            for i, k in enumerate(keys):
                if k and not g[1][i]:
                    g[1][i] = k
            g[2].append(path)
            continue
        g = [pw, list(keys), [path]]
        by_power[pw] = g
        out.append(g)
        brand_power_seen.add(pw)
    return out


used = set(old_names)


def next_name(brand):
    if brand not in used:
        used.add(brand)
        return brand
    n = 2
    while "%s %d" % (brand, n) in used:
        n += 1
    name = "%s %d" % (brand, n)
    used.add(name)
    return name


new = []  # (name, keys, sources, region, kind)
for brand in BR_BRANDS:
    seen = set()
    for g in groups(br_files(brand), seen, False):
        region = 31 if brand in ("AOC", "Aiwa") else 4
        new.append([next_name(brand), g[1], g[2], region, "br"])

# Britânia makes Philco's TVs in Brazil; Semp TCL is TCL. No public capture
# exists for either name, so they reuse those codes under their own name.
philco_main = next(e for e in new if e[0] == "Philco")
new.append([next_name("Britânia"), list(philco_main[1]), ["mesmos códigos da Philco (mesmo fabricante)"], 4, "alias"])
tcl_keys = [keytuple(m) for m in KEYRE.findall(dict(entries)["TCL"])]
new.append([next_name("Semp TCL"), tcl_keys, ["mesmos códigos da TCL (mesma empresa)"], 4, "alias"])

FL_BRANDS = ["Samsung", "LG", "TCL", "Philips", "Sony", "Panasonic", "Toshiba", "Hisense", "Sharp", "Hitachi",
             "JVC", "Xiaomi", "Roku", "Haier", "Daewoo", "Pioneer", "Sanyo", "CCE", "BGH", "Android", "Ffalcon",
             "Onn", "Amazon"]
seen_fl = set()
for brand in FL_BRANDS:
    files = sorted(os.path.join(FL, f) for f in os.listdir(FL) if f.startswith(brand + "__") and f.endswith(".ir"))
    for g in groups(files, seen_fl, True):
        new.append([next_name(brand), g[1], g[2], 31, "flipper"])

base = len(entries)
print("novas entradas:", len(new), file=sys.stderr)
for i, e in enumerate(new):
    got = sum(1 for k in e[1] if k)
    print("  %3d %-14s %2d botoes  %s" % (base + i, e[0], got, os.path.basename(e[2][0])), file=sys.stderr)

# ---- write ir_brasil.inc ----
LABEL = ir2cat.LABEL
LABEL["PROTO_JVC"] = "JVC"
LABEL["PROTO_RCA"] = "RCA"
LABEL["PROTO_SHARP"] = "Sharp"
LABEL["PROTO_PIONEER"] = "Pioneer"
lines = [
    "    // Brazilian brands, then more Flipper-IRDB sets of brands sold in Brazil.",
    "    // Generated by a script from Flipper .ir files. Sources and licenses are",
    "    // listed in README (Créditos dos códigos). Do not edit by hand.",
]
for name, keys, sources, region, kind in new:
    protos = sorted({k[0] for k in keys if k})
    label = "+".join(LABEL.get(p, p.replace("PROTO_", "")) for p in protos)[:15]
    src = ", ".join(s.replace("\\", "/").split("/")[-1].replace("__", "/") for s in sources[:4])
    if len(sources) > 4:
        src += ", +%d" % (len(sources) - 4)
    lines.append("    // %s  <- %s" % (name, src))
    lines.append('    {"%s", "%s",' % (name, label))
    lines.append("     {")
    for i, k in enumerate(keys):
        if k:
            lines.append("        {%s, %d, 0x%X, 0x%X}, // %s" % (k[0], k[1], k[2], k[3], ir2cat.KEYS[i]))
        else:
            lines.append("        {0, 0, 0, 0}, // %s missing" % ir2cat.KEYS[i])
    lines.append("     }},")
with open(os.path.join(SRC, "ir_brasil.inc"), "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(lines) + "\n")

# ---- rewrite ir_regions.inc ----
idx = {n: i for i, n in enumerate(old_names)}
for i, e in enumerate(new):
    idx[e[0]] = base + i


def br_list():
    order = []

    def add(name, note=None):
        if name in idx and idx[name] not in [o[0] for o in order]:
            order.append((idx[name], note or name))

    def add_brand(brand):
        for n in [x for x in idx if x == brand or re.fullmatch(re.escape(brand) + r" \d+", x)]:
            if idx[n] >= base and new[idx[n] - base][4] == "flipper":
                continue
            add(n)

    for b in ["Samsung", "LG", "TCL", "Semp TCL", "Philco", "Britânia", "AOC", "Philips", "Sony", "Multilaser",
              "Semp", "Panasonic", "Toshiba", "Hisense", "Gradiente", "CCE", "Android", "Aiwa", "Lenoxx", "Cineral",
              "Sharp", "Hitachi", "JVC", "Sanyo", "Daewoo", "BGH", "Pioneer", "Toshiba CT"]:
        add_brand(b)
    for i, e in enumerate(new):
        if e[4] == "flipper":
            add(e[0])
    return order


order = br_list()
regions = old_regions + [e[3] for e in new]
out = []
out.append("// 1 Europe, 2 Asia, 4 Americas, 8 Japan, 16 Oceania. 31 = every region.")
out.append("// Brasil is not a bit of this map: the Brasil region is the kBrazil list below.")
out.append("static const uint8_t kRegion[] = {")
for i in range(0, len(regions), 16):
    out.append("    " + ", ".join(str(r) for r in regions[i:i + 16]) + ",")
out.append("};")
out.append("")
out.append("static constexpr uint8_t kRegionBrazil = 32;")
out.append("static constexpr uint8_t kRegionAll = 63;")
out.append("")
out.append("// TVs sold in Brazil, most common first. The Brasil region shows only these;")
out.append("// every other region and Todas show them first. Indexes into kBrands.")
out.append("// Generated with ir_brasil.inc.")
out.append("static const int16_t kBrazil[] = {")
for i, note in order:
    out.append("    %d,  // %s" % (i, note))
out.append("};")
out.append("static constexpr int kBrazilCount = (int)(sizeof(kBrazil) / sizeof(kBrazil[0]));")
with open(os.path.join(SRC, "ir_regions.inc"), "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(out) + "\n")
print("kBrazil:", len(order), "total de marcas:", len(regions), file=sys.stderr)
