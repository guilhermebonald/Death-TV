"""Turns Flipper .ir files into catalog entries for src/ir_database.h.

usage: python -I ir2cat.py out.inc "Display name=path/to/file.ir" ...

Parsed signals are read the way the firmware's SD reader reads them (bytes
little-endian, same protocol names, same button aliases). Raw signals are run
through irdecode.py and kept only when they decode to a known protocol.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import irdecode  # noqa: E402

KEYS = ["MUTE", "VOL_UP", "VOL_DOWN", "POWER", "CH_UP", "CH_DOWN", "SOURCE", "OK", "UP", "DOWN", "LEFT", "RIGHT", "BACK", "MENU"]
ALIAS = {
    "mute": 0, "vol_up": 1, "volume_up": 1, "vol_dn": 2, "vol_down": 2, "volume_down": 2,
    "power": 3, "standby": 3, "ch_next": 4, "ch_up": 4, "channel_up": 4,
    "ch_prev": 5, "ch_down": 5, "channel_down": 5, "source": 6, "sources": 6, "input": 6,
    "ok": 7, "enter": 7, "select": 7, "up": 8, "down": 9, "left": 10, "right": 11,
    "back": 12, "return": 12, "exit": 12, "menu": 13, "home": 13,
}
PROTO = {
    "NEC": ("PROTO_NEC", 32), "NECext": ("PROTO_NECEXT", 32), "Samsung32": ("PROTO_SAMSUNG", 32),
    "SIRC": ("PROTO_SONY", 12), "SIRC15": ("PROTO_SONY", 15), "SIRC20": ("PROTO_SONY", 20),
    "RC5": ("PROTO_RC5", 13), "RC5X": ("PROTO_RC5", 13), "RC6": ("PROTO_RC6", 20), "Kaseikyo": ("PROTO_KASEIKYO", 48),
}
LABEL = {"PROTO_NEC": "NEC", "PROTO_NECEXT": "NECext", "PROTO_SAMSUNG": "SAMSUNG", "PROTO_SONY": "SIRC",
         "PROTO_RC5": "RC5", "PROTO_RC6": "RC6", "PROTO_KASEIKYO": "Kaseikyo"}


def hex_le(text):
    b = [int(x, 16) for x in text.split()[:4]]
    b += [0] * (4 - len(b))
    return b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24


def rev(v, n):
    out = 0
    for i in range(n):
        if v >> i & 1:
            out |= 1 << (n - 1 - i)
    return out


def from_raw(data, freq):
    vals = [int(x) for x in data.split()]
    pairs = list(zip(vals[0::2], vals[1::2] + [0] * (len(vals) % 2)))
    r = irdecode.decode(pairs)
    if not r:
        return None
    proto, bits, v = r
    if proto in (irdecode.NEC, irdecode.SAMSUNG) and bits == 32:
        lsb = rev(v, 32)
        a0, a1, c0, c1 = lsb & 0xFF, lsb >> 8 & 0xFF, lsb >> 16 & 0xFF, lsb >> 24 & 0xFF
        if proto == irdecode.SAMSUNG:
            if a0 == a1 and c1 == c0 ^ 0xFF:
                return ("PROTO_SAMSUNG", 32, a0, c0)
            return None
        if c1 == c0 ^ 0xFF:
            addr = a0 if a1 == a0 ^ 0xFF else a0 | a1 << 8
            return ("PROTO_NEC", 32, addr, c0)
        return ("PROTO_NECEXT", 32, a0 | a1 << 8, c0 | c1 << 8)
    if proto == irdecode.SONY:
        lsb = rev(v, bits)
        return ("PROTO_SONY", bits, lsb >> 7, lsb & 0x7F)
    if proto == irdecode.JVC and bits == 16:
        lsb = rev(v, 16)
        return ("PROTO_JVC", 16, lsb & 0xFF, lsb >> 8)
    if proto == irdecode.RC5:
        return ("PROTO_RC5", 13, v >> 16, v & 0xFFFF)
    if proto == irdecode.RC6:
        return ("PROTO_RC6", 20, v >> 16, v & 0xFFFF)
    return None


def read_ir(path):
    keys = [None] * len(KEYS)
    sig = {}
    stats = {"parsed": 0, "raw_ok": 0, "raw_bad": 0}

    def flush():
        name = sig.get("name", "").strip().lower().replace(" ", "_")
        slot = ALIAS.get(name)
        if slot is None or keys[slot]:
            return
        if sig.get("type") == "parsed" and sig.get("protocol") in PROTO:
            p, bits = PROTO[sig["protocol"]]
            keys[slot] = (p, bits, hex_le(sig.get("address", "0")), hex_le(sig.get("command", "0")) & 0xFFFF)
            stats["parsed"] += 1
        elif sig.get("type") == "raw" and sig.get("data"):
            k = from_raw(sig["data"], sig.get("frequency"))
            if k:
                keys[slot] = k
                stats["raw_ok"] += 1
            else:
                stats["raw_bad"] += 1

    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.strip()
        if line.startswith("#") or ":" not in line:
            continue
        k, v = line.split(":", 1)
        v = v.strip()
        if k == "name":
            flush()
            sig = {"name": v}
        else:
            sig[k] = v
    flush()
    return keys, stats


if __name__ == "__main__":
    out = sys.argv[1]
    chunks = []
    for arg in sys.argv[2:]:
        display, path = arg.split("=", 1)
        keys, stats = read_ir(path)
        got = [k for k in keys if k]
        if not keys[3] and len(got) < 3:
            print("PULADO %s: sem Power e poucos botões (%s)" % (display, stats), file=sys.stderr)
            continue
        protos = sorted({k[0] for k in got})
        label = "+".join(LABEL[p] for p in protos)
        rel = path.replace("\\", "/").split("/br/")[-1]
        lines = ["    // %s  <- %s" % (display, rel), '    {"%s", "%s",' % (display, label), "     {"]
        for i, k in enumerate(keys):
            if k:
                lines.append("        {%s, %d, 0x%X, 0x%X}, // %s" % (k[0], k[1], k[2], k[3], KEYS[i]))
            else:
                lines.append("        {0, 0, 0, 0}, // %s missing" % KEYS[i])
        lines.append("     }},")
        chunks.append("\n".join(lines))
        print("%-16s %2d botões %s %s" % (display, len(got), label, stats), file=sys.stderr)

    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("    // Brazilian brands. Generated by a script from Flipper .ir files; the\n")
        f.write("    // sources are listed in README (Créditos dos códigos). Do not edit by hand.\n")
        f.write("\n".join(chunks) + "\n")
