// 1 Europe, 2 Asia, 4 Americas, 8 Japan, 16 Oceania. 31 = every region.
// Brasil is not a bit of this map: the Brasil region is the kBrazil list below.
static const uint8_t kRegion[] = {
    31, 31, 31, 31, 31, 31, 31, 31, 31, 1, 31, 31, 31, 1, 1, 31,
    31, 31, 16, 3, 1, 1, 1, 4, 4, 1, 4, 12, 1, 1, 4, 31,
    4, 3, 4, 1, 3, 31, 31, 31, 4, 1, 1, 1, 1, 31, 31, 31,
    31, 31, 1, 16, 16, 31, 1, 1, 4, 31, 1, 1, 4, 16, 31, 4,
    31, 4, 31, 31, 31, 31, 31, 9, 9, 31, 31, 4, 4, 4, 4, 4,
    4, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 31, 31, 4, 4, 4, 31,
    31, 31, 31, 31, 31, 31, 31, 31, 31,
};

static constexpr uint8_t kRegionBrazil = 32;
static constexpr uint8_t kRegionAll = 63;

// TVs sold in Brazil, most common first. The Brasil region shows only these;
// every other region and Todas show them first. Indexes into kBrands.
// Generated with ir_brasil.inc.
static const int16_t kBrazil[] = {
    1,  // Samsung
    47,  // Samsung 2
    0,  // LG
    38,  // LG 2
    39,  // LG 3
    70,  // LG 4
    5,  // TCL
    57,  // TCL 2
    110,  // Semp TCL
    75,  // Philco
    76,  // Philco 2
    77,  // Philco 3
    78,  // Philco 4
    79,  // Philco 5
    80,  // Philco 6
    109,  // Britânia
    81,  // AOC
    82,  // AOC 2
    83,  // AOC 3
    84,  // AOC 4
    85,  // AOC 5
    86,  // AOC 6
    87,  // AOC 7
    88,  // AOC 8
    89,  // AOC 9
    90,  // AOC 10
    91,  // AOC 11
    92,  // AOC 12
    93,  // AOC 13
    94,  // AOC 14
    95,  // AOC 15
    3,  // Philips
    46,  // Philips 2
    2,  // Sony
    53,  // Sony 2
    74,  // Sony 3
    97,  // Multilaser
    96,  // Semp
    6,  // Panasonic
    45,  // Panasonic 2
    7,  // Toshiba
    4,  // Hisense
    98,  // Gradiente
    99,  // Gradiente 2
    100,  // Gradiente 3
    101,  // Gradiente 4
    102,  // Gradiente 5
    103,  // Gradiente 6
    34,  // CCE
    104,  // CCE 2
    105,  // CCE 3
    31,  // Android
    106,  // Aiwa
    107,  // Aiwa 2
    108,  // Lenoxx
    8,  // Sharp
    49,  // Sharp 2
    73,  // Sharp 3
    11,  // Hitachi
    37,  // Hitachi 2
    66,  // Hitachi 3
    67,  // Hitachi 4
    10,  // JVC
    68,  // JVC 2
    69,  // JVC 3
    15,  // Sanyo
    48,  // Sanyo 2
    36,  // Daewoo
    32,  // BGH
    64,  // Pioneer
    17,  // Toshiba CT
    111,  // LG 5
    112,  // LG 6
    113,  // TCL 3
    114,  // TCL 4
    115,  // Philips 3
    116,  // Toshiba 2
    117,  // Hisense 2
    118,  // Hisense 3
    119,  // Sharp 4
    120,  // BGH 2
};
static constexpr int kBrazilCount = (int)(sizeof(kBrazil) / sizeof(kBrazil[0]));
