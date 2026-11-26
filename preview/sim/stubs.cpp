// Stand-ins for storage, infrared, the network search and the Wi-Fi remote.
#include <stdio.h>
#include <string.h>

#include <M5Cardputer.h>
#include <SD.h>

#include "ac_engine.h"
#include "cast_net.h"
#include "ir_engine.h"
#include "sim.h"
#include "storage_manager.h"
#include "wifi_remote.h"

SimCardputer M5Cardputer;
SimM5 M5;
SimSD SD;
SimCast sim_cast;
WifiPhase sim_phase = WIFI_PHASE_OFF;
char sim_pin[10] = "";

// ---- keyboard ----
static Keyboard_Class::KeysState g_keys;
static bool g_changed = false;
static bool g_down = false;

void sim_key(const Keyboard_Class::KeysState& keys) {
    g_keys = keys;
    g_down = true;
    g_changed = true;
}
void sim_release() {
    g_keys = Keyboard_Class::KeysState();
    g_down = false;
    g_changed = true;
}
bool Keyboard_Class::isChange() {
    bool was = g_changed;
    g_changed = false;
    return was;
}
bool Keyboard_Class::isPressed() { return g_down; }
Keyboard_Class::KeysState Keyboard_Class::keysState() { return g_keys; }

// ---- storage ----
static Favorite g_favs[kFavMax];
static int g_count = 0;
static bool g_sound = false;
static uint8_t g_region = 0;
static uint8_t g_last_kind = 0;
static uint8_t g_last_index = 0;

void storage_begin() {}
int storage_count() { return g_count; }
const Favorite* storage_at(int index) {
    if (index < 0 || index >= g_count) return nullptr;
    return &g_favs[index];
}
bool storage_add_catalog(const char* name, int brand_index) {
    if (g_count >= kFavMax || brand_index < 0 || brand_index >= kBrandCount) return false;
    Favorite& fav = g_favs[g_count++];
    memset(&fav, 0, sizeof(fav));
    snprintf(fav.name, sizeof(fav.name), "%s", name);
    snprintf(fav.brand, sizeof(fav.brand), "%s", kBrands[brand_index].name);
    snprintf(fav.proto_name, sizeof(fav.proto_name), "%s", kBrands[brand_index].proto_name);
    fav.kind = FAV_CATALOG;
    fav.catalog = (uint8_t)brand_index;
    return true;
}
bool storage_add_custom(const char*, const char*, const char*, const IrKey[KEY_COUNT]) { return false; }
bool storage_add_raw(const char*, const uint16_t*, uint8_t, uint16_t) { return false; }
bool storage_remove(int index) {
    if (index < 0 || index >= g_count) return false;
    for (int i = index; i < g_count - 1; ++i) g_favs[i] = g_favs[i + 1];
    g_count--;
    return true;
}
bool storage_sound() { return g_sound; }
void storage_set_sound(bool on) { g_sound = on; }
uint8_t storage_region() { return g_region; }
void storage_set_region(uint8_t region) { g_region = region; }
uint8_t storage_last_kind() { return g_last_kind; }
uint8_t storage_last_index() { return g_last_index; }
void storage_set_last(uint8_t kind, uint8_t index) {
    g_last_kind = kind;
    g_last_index = index;
}
const char* storage_status() { return "NVS"; }
bool storage_sd_ready() { return false; }
bool storage_ac_get(uint8_t*, int) { return false; }
void storage_ac_set(const uint8_t*, int) {}

// ---- air conditioners: the real list, nothing sent ----
#define AC_BRAND(name, sub, proto, model) {name, sub},
static const struct { const char* name; const char* sub; } sim_ac[] = {
#include "ac_brands.inc"
};
#undef AC_BRAND
int ac_count() { return (int)(sizeof(sim_ac) / sizeof(sim_ac[0])); }
const char* ac_name(int b) { return b >= 0 && b < ac_count() ? sim_ac[b].name : ""; }
const char* ac_sub(int b) { return b >= 0 && b < ac_count() ? sim_ac[b].sub : ""; }
const char* ac_mode_name(uint8_t m) {
    static const char* const n[AC_MODE_N] = {"Frio", "Quente", "Auto", "Secar", "Ventilar"};
    return m < AC_MODE_N ? n[m] : "";
}
const char* ac_fan_name(uint8_t f) {
    static const char* const n[AC_FAN_N] = {"Auto", "Baixa", "Média", "Alta"};
    return f < AC_FAN_N ? n[f] : "";
}
bool ac_send(const AcState&) { return true; }
bool ac_repeat(int) { return false; }
AcState ac_default(uint8_t brand) { return AcState{brand, 0, AC_COOL, 24, AC_FAN_AUTO, 0}; }

// ---- infrared ----
void ir_begin() {}
bool ir_send(const IrKey&) { return true; }
bool ir_send_raw(const uint16_t*, uint16_t, uint16_t) { return true; }
void ir_format(const IrKey& key, char* out, int cap) {
    snprintf(out, cap, "%04X%04X", (unsigned)(key.address & 0xFFFF), (unsigned)key.command);
}
// The real counts, so the power screen shows the same number as the device.
// Duplicates are not removed here (that needs the IR library).
#include "ir_tvbgone.inc"
int ir_tbg_count() { return kTbgCount; }
int ir_tbg_na_count() { return kTbgNACount; }
int ir_tbg_eu_count() { return kTbgEUCount; }
int ir_tbg_na(int n) { return n >= 0 && n < kTbgNACount ? kTbgNA[n] : -1; }
int ir_tbg_eu(int n) { return n >= 0 && n < kTbgEUCount ? kTbgEU[n] : -1; }
bool ir_send_tbg(int) { return true; }
bool ir_tbg_same(int, const IrKey&) { return false; }
bool ir_tbg_same_tbg(int, int) { return false; }
void ir_tbg_label(int index, char* out, int cap) { snprintf(out, cap, "TVBG %d", index + 1); }

// ---- network search ----
void sim_rows(int count, const char* const titles[], const char* const subs[], const char* const extras[]) {
    sim_cast.count = count;
    for (int i = 0; i < count && i < 8; ++i) {
        snprintf(sim_cast.rows[i].title, sizeof(sim_cast.rows[i].title), "%s", titles[i]);
        snprintf(sim_cast.rows[i].sub, sizeof(sim_cast.rows[i].sub), "%s", subs ? subs[i] : "");
        snprintf(sim_cast.rows[i].extra, sizeof(sim_cast.rows[i].extra), "%s", extras ? extras[i] : "");
    }
    sim_cast.touched = true;
}

void cast_enter() {
    sim_cast.on = true;
    sim_cast.view = CAST_NETS;
    sim_cast.touched = true;
}
void cast_leave() {
    sim_cast.on = false;
    sim_cast.touched = true;
}
void cast_poll() {}
bool cast_active() { return sim_cast.on; }
bool cast_busy() { return false; }
bool cast_take_touch() {
    bool was = sim_cast.touched;
    sim_cast.touched = false;
    return was;
}
CastView cast_view() { return sim_cast.view; }
const char* cast_ssid() { return sim_cast.ssid; }
const char* cast_detail() { return sim_cast.detail; }
int cast_progress() { return sim_cast.progress; }
int cast_sel() { return sim_cast.sel; }
int cast_count() { return sim_cast.count; }
void cast_row(int index, CastRow* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (index >= 0 && index < sim_cast.count) *out = sim_cast.rows[index];
}
const char* cast_tv_brand() { return sim_cast.tv_brand; }
const char* cast_tv_name() { return sim_cast.tv_name; }
const char* cast_tv_ip() { return sim_cast.tv_ip; }
void cast_ask_wifi() {}
void cast_retry() {}
void cast_move(int dir) {
    if (sim_cast.count <= 0) return;
    sim_cast.sel = (sim_cast.sel + dir + sim_cast.count) % sim_cast.count;
    sim_cast.touched = true;
}
void cast_move_xy(int dx, int dy) { cast_move(dx + dy * 2); }
void cast_choose(int index) { sim_cast.sel = index; }
bool cast_back() {
    if (sim_cast.view == CAST_NETS) return false;
    if (sim_cast.view == CAST_PAD) sim_cast.view = CAST_TV;
    sim_cast.touched = true;
    return true;
}
CastResult cast_accept() { return CAST_STAY; }
bool cast_typing() { return sim_cast.view == CAST_KEY || sim_cast.view == CAST_URL || sim_cast.view == CAST_LABEL; }
const char* cast_field() { return sim_cast.field; }
void cast_type(char c) {
    int n = (int)strlen(sim_cast.field);
    if (n < 90) {
        sim_cast.field[n] = c;
        sim_cast.field[n + 1] = 0;
    }
    sim_cast.touched = true;
}
void cast_backspace() {}
bool cast_arm_drop() { return false; }
bool cast_confirming() { return sim_cast.confirming; }
void cast_cancel_drop() {}
bool cast_drop() { return false; }
bool cast_edit() { return false; }
bool cast_editing() { return sim_cast.editing; }

// ---- Wi-Fi remote ----
void wifi_remote_begin(const char*, const char*) {}
void wifi_remote_end() {}
bool wifi_remote_poll() { return false; }
WifiPhase wifi_remote_phase() { return sim_phase; }
const char* wifi_remote_status() { return ""; }
const char* wifi_remote_pin() { return sim_pin; }
bool wifi_remote_send(int) { return true; }
bool wifi_remote_failed() { return false; }
void wifi_remote_type(char c) {
    int n = (int)strlen(sim_pin);
    if (n < 8 && c >= '0' && c <= '9') {
        sim_pin[n] = c;
        sim_pin[n + 1] = 0;
    }
}
void wifi_remote_backspace() {}
bool wifi_remote_submit_pin() { return true; }
