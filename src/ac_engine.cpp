#include "ac_engine.h"

#include <IRac.h>
#include <IRremoteESP8266.h>

struct AcBrand {
    const char* name;
    const char* sub;
    decode_type_t proto;
    int16_t model;
};

#define AC_BRAND(name, sub, proto, model) {name, sub, decode_type_t::proto, model},
static const AcBrand kAcBrands[] = {
#include "ac_brands.inc"
};
#undef AC_BRAND

static constexpr int kAcCount = (int)(sizeof(kAcBrands) / sizeof(kAcBrands[0]));

// IRac keeps only the pin. Each send builds the protocol's own encoder.
static IRac g_ac(IR_BLADE_TX_PIN);
// Some protocols toggle (swing, power) instead of setting, so IRac needs the
// state the unit last got.
static stdAc::state_t g_prev;
static bool g_has_prev = false;

int ac_count() { return kAcCount; }

const char* ac_name(int brand) { return brand >= 0 && brand < kAcCount ? kAcBrands[brand].name : ""; }

const char* ac_sub(int brand) { return brand >= 0 && brand < kAcCount ? kAcBrands[brand].sub : ""; }

bool ac_repeat(int brand) {
    if (brand <= 0 || brand >= kAcCount) return false;
    for (int i = 0; i < brand; ++i) {
        if (kAcBrands[i].proto == kAcBrands[brand].proto && kAcBrands[i].model == kAcBrands[brand].model) return true;
    }
    return false;
}

#ifdef UNIT_TEST
IRac* ac_engine_irac() { return &g_ac; }
int ac_proto(int brand) { return (int)kAcBrands[brand].proto; }
int ac_model(int brand) { return kAcBrands[brand].model; }
#endif

const char* ac_mode_name(uint8_t mode) {
    static const char* const names[AC_MODE_N] = {"Frio", "Quente", "Auto", "Secar", "Ventilar"};
    return mode < AC_MODE_N ? names[mode] : "";
}

const char* ac_fan_name(uint8_t fan) {
    static const char* const names[AC_FAN_N] = {"Auto", "Baixa", "Média", "Alta"};
    return fan < AC_FAN_N ? names[fan] : "";
}

AcState ac_default(uint8_t brand) {
    AcState s;
    s.brand = brand;
    s.power = 0;
    s.mode = AC_COOL;
    s.temp = 24;
    s.fan = AC_FAN_AUTO;
    s.swing = 0;
    return s;
}

bool ac_send(const AcState& in) {
    if (in.brand >= kAcCount) return false;
    const decode_type_t proto = kAcBrands[in.brand].proto;
    if (!IRac::isProtocolSupported(proto)) return false;
    static const stdAc::opmode_t modes[AC_MODE_N] = {stdAc::opmode_t::kCool, stdAc::opmode_t::kHeat,
                                                     stdAc::opmode_t::kAuto, stdAc::opmode_t::kDry,
                                                     stdAc::opmode_t::kFan};
    // Lowest and highest, not kLow/kHigh: on three-speed units (Gree, Coolix)
    // kLow lands on the middle speed. Checked against captured remotes.
    static const stdAc::fanspeed_t fans[AC_FAN_N] = {stdAc::fanspeed_t::kAuto, stdAc::fanspeed_t::kMin,
                                                     stdAc::fanspeed_t::kMedium, stdAc::fanspeed_t::kMax};
    stdAc::state_t s;
    s.protocol = proto;
    s.model = kAcBrands[in.brand].model;
    s.power = in.power != 0;
    s.mode = modes[in.mode < AC_MODE_N ? in.mode : 0];
    s.celsius = true;
    s.degrees = in.temp < kAcTempMin ? kAcTempMin : (in.temp > kAcTempMax ? kAcTempMax : in.temp);
    s.fanspeed = fans[in.fan < AC_FAN_N ? in.fan : 0];
    s.swingv = in.swing ? stdAc::swingv_t::kAuto : stdAc::swingv_t::kOff;
    s.swingh = stdAc::swingh_t::kOff;
    s.beep = true;
#ifdef DT_TEST
    Serial.printf("AC %s power=%d mode=%d temp=%d fan=%d swing=%d\n", kAcBrands[in.brand].name, in.power, in.mode,
                  in.temp, in.fan, in.swing);
#endif
    // The previous state only means something for the same protocol.
    const bool same = g_has_prev && g_prev.protocol == proto && g_prev.model == s.model;
    const bool ok = g_ac.sendAc(s, same ? &g_prev : nullptr);
    g_prev = s;
    g_has_prev = true;
    return ok;
}
