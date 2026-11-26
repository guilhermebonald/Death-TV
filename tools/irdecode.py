"""Recognises common TV protocols in raw on/off timings (microseconds).

decode(pairs) -> (proto, bits, value) or None
  proto uses the firmware's Proto ids. For pulse-distance protocols value is
  the frame in air order (first bit on air = most significant), which is how
  IRremoteESP8266 holds NEC, Samsung, Sony, JVC and Panasonic frames.
  For RC5 and RC6 value is address << 16 | command.
"""

NEC, SAMSUNG, SONY, RC5, RC6, KASEIKYO, RCA, JVC = 1, 2, 3, 4, 5, 6, 7, 8


def near(v, want, tol=0.3):
    return abs(v - want) <= want * tol


def pulse_distance(pairs, start):
    """Bits after a header: short marks, space length gives the bit."""
    bits = []
    for mark, space in pairs[start:]:
        if mark > 900:
            break
        if space > 2600 or space == 0:
            # last bit is followed by the frame gap: the stop mark
            break
        bits.append(space)
    if not bits:
        return None
    lo, hi = min(bits), max(bits)
    if hi < lo * 1.6:
        return None
    cut = (lo + hi) / 2
    val = 0
    for s in bits:
        val = val << 1 | (1 if s > cut else 0)
    return len(bits), val


def sony(pairs):
    if not (near(pairs[0][0], 2400) and near(pairs[0][1], 600)):
        return None
    bits = []
    for mark, space in pairs[1:]:
        bits.append(1 if mark > 900 else 0)
        if space > 2000 or space == 0:
            break
    if len(bits) not in (12, 15, 20):
        return None
    val = 0
    for b in bits:
        val = val << 1 | b
    return SONY, len(bits), val


def halves(pairs, unit, skip_first=False):
    seq = []
    for i, (mark, space) in enumerate(pairs):
        n = round(mark / unit)
        seq += [1] * n
        if space > unit * 8 or space == 0:
            break
        seq += [0] * round(space / unit)
    return seq


def rc5(pairs):
    T = 889
    if not (near(pairs[0][0], T, 0.35) or near(pairs[0][0], 2 * T, 0.35)):
        return None
    seq = [0] + halves(pairs, T)
    if len(seq) % 2:
        seq.append(0)
    bits = []
    for i in range(0, len(seq), 2):
        a, b = seq[i], seq[i + 1]
        if (a, b) == (0, 1):
            bits.append(1)
        elif (a, b) == (1, 0):
            bits.append(0)
        else:
            return None
    if len(bits) < 14:
        return None
    bits = bits[:14]
    if bits[0] != 1:
        return None
    field = bits[1]
    addr = int("".join(map(str, bits[3:8])), 2)
    cmd = int("".join(map(str, bits[8:14])), 2) | ((0 if field else 1) << 6)
    return RC5, 13, addr << 16 | cmd


def rc6(pairs):
    T = 444
    if not (near(pairs[0][0], 6 * T, 0.2) and near(pairs[0][1], 2 * T, 0.35)):
        return None
    seq = halves(pairs[1:], T)
    bits = []
    i = 0
    n = 0
    while i + 1 < len(seq) and n < 21:
        w = 2 if n == 4 else 1  # trailer bit is twice as long
        a = seq[i]
        b = seq[i + w] if i + w < len(seq) else 0
        if a == 1 and b == 0:
            bits.append(1)
        elif a == 0 and b == 1:
            bits.append(0)
        else:
            return None
        i += 2 * w
        n += 1
    if len(bits) < 21 or bits[0] != 1:
        return None
    mode = int("".join(map(str, bits[1:4])), 2)
    if mode != 0:
        return None
    addr = int("".join(map(str, bits[5:13])), 2)
    cmd = int("".join(map(str, bits[13:21])), 2)
    return RC6, 20, addr << 16 | cmd


def decode(pairs):
    if not pairs:
        return None
    m0, s0 = pairs[0]
    for fn in (sony, rc6, rc5):
        try:
            r = fn(pairs)
        except (IndexError, ValueError):
            r = None
        if r:
            return r
    headers = [
        (NEC, 9000, 4500, (32,)),
        (SAMSUNG, 4500, 4500, (32,)),
        (JVC, 8400, 4200, (16,)),
        (KASEIKYO, 3500, 1750, (48,)),
        (RCA, 4000, 4000, (24,)),
    ]
    for proto, hm, hs, sizes in headers:
        if near(m0, hm, 0.2) and near(s0, hs, 0.2):
            r = pulse_distance(pairs, 1)
            if r and r[0] in sizes:
                return proto, r[0], r[1]
    return None


if __name__ == "__main__":
    # NEC LG power: address 0x04, command 0x08 -> on air LSB first per byte.
    def nec_pairs(a, c):
        bytes_ = [a, a ^ 0xFF, c, c ^ 0xFF]
        p = [(9000, 4500)]
        for byte in bytes_:
            for i in range(8):
                p.append((560, 1690 if byte >> i & 1 else 560))
        p.append((560, 40000))
        return p

    print(decode(nec_pairs(0x04, 0x08)))
