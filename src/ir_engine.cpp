#include "ir_engine.h"

#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>

#include <stdio.h>
#include <string.h>

static IRsend ir_tx(IR_BLADE_TX_PIN);
// Sin demodulador a bordo. El objeto enlaza IRrecv; setTolerance no arranca el RMT.
static IRrecv ir_rx(1);

static bool rc5_flip = false;
static bool rc6_flip = false;

static uint64_t reverse_bits(uint64_t value, int bits) {
    uint64_t out = 0;
    for (int i = 0; i < bits; ++i) {
        if (value & (1ULL << i)) out |= 1ULL << (bits - 1 - i);
    }
    return out;
}

// Trama de 48 bits lista para sendPanasonic64 (MSB = primer bit en el aire).
// El empaquetado sigue el encoder Kaseikyo de Flipper (vendor, genero, comando, paridad).
static uint64_t pack_kaseikyo(uint32_t address, uint16_t command) {
    const uint8_t id = (address >> 24) & 0x03;
    const uint16_t vendor = (address >> 8) & 0xFFFF;
    const uint8_t genre1 = (address >> 4) & 0x0F;
    const uint8_t genre2 = address & 0x0F;
    const uint8_t d0 = vendor & 0xFF;
    const uint8_t d1 = vendor >> 8;
    uint8_t parity = d0 ^ d1;
    parity = (parity & 0x0F) ^ (parity >> 4);
    const uint8_t d2 = (parity & 0x0F) | (genre1 << 4);
    const uint8_t d3 = (genre2 & 0x0F) | ((command & 0x0F) << 4);
    const uint8_t d4 = (id << 6) | ((command >> 4) & 0x3F);
    const uint8_t d5 = d2 ^ d3 ^ d4;
    const uint64_t lsb = (uint64_t)d0 | ((uint64_t)d1 << 8) | ((uint64_t)d2 << 16) |
                         ((uint64_t)d3 << 24) | ((uint64_t)d4 << 32) | ((uint64_t)d5 << 40);
    return reverse_bits(lsb, 48);
}

// RCA 24 bits, LSB primero: addr4 + cmd8 + ~addr4 + ~cmd8 (Flipper infrared_decoder_rca).
static uint32_t pack_rca(uint32_t address, uint16_t command) {
    const uint8_t addr = address & 0x0F;
    const uint8_t cmd = command & 0xFF;
    const uint8_t addr_inv = (~addr) & 0x0F;
    const uint8_t cmd_inv = (~cmd) & 0xFF;
    return (uint32_t)addr | ((uint32_t)cmd << 4) | ((uint32_t)addr_inv << 12) | ((uint32_t)cmd_inv << 16);
}

// Trama NEC de 32 bits con el comando de 16 bits tal cual. encodeNEC solo sabe
// emitir comando + inverso, y pierde el segundo byte de un NECext.
// En el aire: direccion (byte bajo primero), luego comando (byte bajo primero).
static uint64_t pack_nec(uint32_t address, uint16_t command, bool wide_address) {
    uint32_t high;
    if (wide_address || address > 0xFF) {
        high = (uint32_t)reverse_bits(address & 0xFFFF, 16);
    } else {
        const uint32_t a = (uint32_t)reverse_bits(address & 0xFF, 8);
        high = (a << 8) | (a ^ 0xFF);
    }
    return ((uint64_t)high << 16) | reverse_bits(command, 16);
}

void ir_begin() {
    ir_tx.begin();
    ir_rx.setTolerance(25);
}

static bool encode_frame(const IrKey& key, uint64_t* frame, uint16_t* bits, bool apply_toggle) {
    *frame = 0;
    *bits = key.bits ? key.bits : 32;
    switch (key.proto) {
        case PROTO_NEC:
            // Un comando de mas de 8 bits ya trae su segundo byte (p. ej. 0x4002).
            if (key.command > 0xFF) *frame = pack_nec(key.address, key.command, false);
            else *frame = ir_tx.encodeNEC(static_cast<uint16_t>(key.address), key.command & 0xFF);
            *bits = 32;
            return true;
        case PROTO_NECEXT:
            *frame = pack_nec(key.address, key.command, true);
            *bits = 32;
            return true;
        case PROTO_SAMSUNG:
            *frame = ir_tx.encodeSAMSUNG(key.address & 0xFF, key.command & 0xFF);
            *bits = 32;
            return true;
        case PROTO_SONY:
            *frame = ir_tx.encodeSony(key.bits ? key.bits : 12, key.command & 0x7F, key.address & 0xFF);
            *bits = key.bits ? key.bits : 12;
            return *frame != 0;
        case PROTO_RC5: {
            uint64_t data = ir_tx.encodeRC5(key.address & 0x1F, key.command & 0x7F);
            if (apply_toggle && rc5_flip) data = ir_tx.toggleRC5(data);
            if (apply_toggle) rc5_flip = !rc5_flip;
            *frame = data;
            *bits = kRC5XBits;
            return true;
        }
        case PROTO_RC6: {
            uint64_t data = ir_tx.encodeRC6(key.address, key.command & 0xFF);
            if (apply_toggle && rc6_flip) data = ir_tx.toggleRC6(data);
            if (apply_toggle) rc6_flip = !rc6_flip;
            *frame = data;
            *bits = kRC6Mode0Bits;
            return true;
        }
        case PROTO_KASEIKYO:
            *frame = pack_kaseikyo(key.address, key.command);
            *bits = 48;
            return true;
        case PROTO_RCA:
            *frame = pack_rca(key.address, key.command);
            *bits = 24;
            return true;
        case PROTO_JVC:
            *frame = ir_tx.encodeJVC(key.address & 0xFF, key.command & 0xFF);
            *bits = 16;
            return true;
        case PROTO_PIONEER:
            *frame = ir_tx.encodePioneer(key.address & 0xFFFF, key.command);
            *bits = 64;
            return true;
        case PROTO_SHARP:
            *frame = ir_tx.encodeSharp(key.address & 0xFFFF, key.command & 0xFF);
            *bits = kSharpBits;
            return true;
        default:
            return false;
    }
}

bool ir_send(const IrKey& key) {
    if (key.proto == PROTO_NONE) return false;
    uint64_t frame = 0;
    uint16_t bits = 0;
    if (!encode_frame(key, &frame, &bits, true)) return false;
#ifdef DT_TEST
    Serial.printf("IR proto=%d bits=%u frame=%08X%08X\n", (int)key.proto, (unsigned)bits, (unsigned)(frame >> 32),
                  (unsigned)frame);
#endif
    switch (key.proto) {
        case PROTO_NEC:
        case PROTO_NECEXT:
            ir_tx.sendNEC(frame, bits);
            return true;
        case PROTO_SAMSUNG:
            ir_tx.sendSAMSUNG(frame, bits);
            return true;
        case PROTO_SONY:
            ir_tx.sendSony(frame, bits, kSonyMinRepeat);
            return true;
        case PROTO_RC5:
            ir_tx.sendRC5(frame, bits);
            return true;
        case PROTO_RC6:
            ir_tx.sendRC6(frame, bits);
            return true;
        case PROTO_KASEIKYO:
            ir_tx.sendPanasonic64(frame, bits);
            return true;
        case PROTO_RCA:
            ir_tx.sendGeneric(4000, 4000, 500, 2000, 500, 1000, 500, 40000, frame, bits, 38, false, 0, 33);
            return true;
        case PROTO_JVC:
            ir_tx.sendJVC(frame, bits, 1);
            return true;
        case PROTO_PIONEER:
            ir_tx.sendPioneer(frame, bits);
            return true;
        case PROTO_SHARP:
            ir_tx.sendSharpRaw(frame, bits);
            return true;
        default:
            return false;
    }
}

// ---- TV-B-Gone power codes ----

#include "ir_tvbgone.inc"

int ir_tbg_count() { return kTbgCount; }
int ir_tbg_na_count() { return kTbgNACount; }
int ir_tbg_eu_count() { return kTbgEUCount; }
int ir_tbg_na(int n) { return n >= 0 && n < kTbgNACount ? pgm_read_word(&kTbgNA[n]) : -1; }
int ir_tbg_eu(int n) { return n >= 0 && n < kTbgEUCount ? pgm_read_word(&kTbgEU[n]) : -1; }

bool ir_send_tbg(int index) {
    if (index < 0 || index >= kTbgCount) return false;
    const TbgCode& code = kTbgCodes[index];
#ifdef DT_TEST
    Serial.printf("IR tbg=%d hz=%u pairs=%u\n", index, (unsigned)code.hz, (unsigned)code.pairs);
#endif
    // mark()/space() instead of sendRaw: some gaps are longer than 65 ms and
    // some carriers are above 65 kHz, which sendRaw's 16-bit fields can't hold.
    ir_tx.enableIROut(code.hz, 33);
    uint32_t bitpos = 0;
    for (int p = 0; p < code.pairs; ++p) {
        uint8_t idx = 0;
        for (int b = 0; b < code.comp; ++b) {
            const uint8_t byte = pgm_read_byte(&kTbgBits[code.codes + bitpos / 8]);
            idx = (uint8_t)(idx << 1 | ((byte >> (7 - bitpos % 8)) & 1));
            ++bitpos;
        }
        const uint32_t on = pgm_read_word(&kTbgTimes[code.times + idx * 2]) * 10u;
        const uint32_t off = pgm_read_word(&kTbgTimes[code.times + idx * 2 + 1]) * 10u;
        if (on) ir_tx.mark(on > 65535 ? 65535 : (uint16_t)on);
        if (off) ir_tx.space(off);
    }
    ir_tx.space(0);
    return true;
}

// The power code a catalog key puts on air, in the same terms as the
// TV-B-Gone table (see ir_tvbgone.inc). False when it can't be compared.
static bool air_frame(const IrKey& key, uint8_t* proto, uint16_t* bits, uint64_t* frame) {
    uint64_t f = 0;
    uint16_t n = 0;
    switch (key.proto) {
        case PROTO_NEC:
        case PROTO_NECEXT:
        case PROTO_SAMSUNG:
        case PROTO_SONY:
        case PROTO_KASEIKYO:
        case PROTO_JVC:
        case PROTO_RCA:
            if (!encode_frame(key, &f, &n, false)) return false;
            if (key.proto == PROTO_RCA) f = reverse_bits(f, n);  // sent LSB first
            *proto = key.proto == PROTO_NECEXT ? PROTO_NEC : key.proto;
            *bits = n;
            *frame = f;
            return true;
        case PROTO_RC5:
            *proto = PROTO_RC5;
            *bits = 13;
            *frame = ((uint64_t)(key.address & 0x1F) << 16) | (key.command & 0x7F);
            return true;
        case PROTO_RC6:
            *proto = PROTO_RC6;
            *bits = 20;
            *frame = ((uint64_t)(key.address & 0xFF) << 16) | (key.command & 0xFF);
            return true;
        default:
            return false;
    }
}

bool ir_tbg_same(int index, const IrKey& key) {
    if (index < 0 || index >= kTbgCount) return false;
    const TbgCode& code = kTbgCodes[index];
    if (!code.proto) return false;
    uint8_t proto = 0;
    uint16_t bits = 0;
    uint64_t frame = 0;
    if (!air_frame(key, &proto, &bits, &frame)) return false;
    return proto == code.proto && bits == code.bits && frame == code.frame;
}

bool ir_tbg_same_tbg(int a, int b) {
    if (a < 0 || b < 0 || a >= kTbgCount || b >= kTbgCount) return false;
    const TbgCode& x = kTbgCodes[a];
    const TbgCode& y = kTbgCodes[b];
    return x.proto && x.proto == y.proto && x.bits == y.bits && x.frame == y.frame;
}

void ir_tbg_label(int index, char* out, int cap) {
    if (!out || cap < 4) return;
    snprintf(out, cap, "TVBG %d", index + 1);
}

bool ir_send_raw(const uint16_t* timings, uint16_t count, uint16_t khz) {
    if (!timings || count < 2) return false;
#ifdef DT_TEST
    Serial.printf("IR raw n=%u khz=%u\n", (unsigned)count, (unsigned)khz);
#endif
    ir_tx.sendRaw(timings, count, khz ? khz : 38);
    return true;
}

void ir_format(const IrKey& key, char* out, int cap) {
    if (!out || cap < 8) return;
    if (key.proto == PROTO_NONE) {
        snprintf(out, cap, "no code");
        return;
    }
    uint64_t frame = 0;
    uint16_t bits = 0;
    if (!encode_frame(key, &frame, &bits, false)) {
        snprintf(out, cap, "----");
        return;
    }
    if (bits <= 16) snprintf(out, cap, "%04X", (unsigned)(frame & 0xFFFF));
    else if (bits <= 32) snprintf(out, cap, "%08X", (unsigned)frame);
    else snprintf(out, cap, "%04X%08X", (unsigned)(frame >> 32), (unsigned)frame);
}
