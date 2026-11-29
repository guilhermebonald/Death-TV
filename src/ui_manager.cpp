#include "ui_manager.h"

#include <M5Cardputer.h>
#include <SD.h>

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ac_engine.h"
#include "cast_net.h"
#include "ir_engine.h"
#include "storage_manager.h"
#include "wifi_remote.h"

// DEATH TV. The remote comes first: the device opens on the pad of the last
// TV it drove. Everything else sits behind four tabs at the bottom.
//   1 Controle   2 Buscar   3 Rede   4 Mais        Tab goes to the next one.
// On the pad the Cardputer keys are the TV keys. There is no focus to move.
// Screen text is Portuguese, so the fonts are the ones that carry accents.

static const char kName[] = "DEATH TV";
static const char kVersion[] = "1.3.0";

enum Screen : uint8_t {
    SCR_BOOT = 0,
    SCR_REGION,
    SCR_REMOTE,
    SCR_SWEEP,
    SCR_NET,
    SCR_MORE,
    SCR_POWER,
    SCR_NAME,
    SCR_FAVS,
    SCR_BRANDS,
    SCR_SD,
    SCR_SIGS,
    SCR_HELP,
    SCR_AC,
};

enum Tab : uint8_t { TAB_REMOTE = 0, TAB_SWEEP, TAB_BLAST, TAB_AC, TAB_NET, TAB_MORE, TAB_COUNT };

struct Input {
    bool edge;
    bool tab;
    bool enter;
    bool space;
    bool del;
    bool fn;
    bool ctrl;
    char ch[6];
    int nch;
    bool up;
    bool down;
    bool left;
    bool right;
    bool vol_up;
    bool vol_down;
    bool esc;
};

// 6x12 and a bold 8x16, both with the Latin accents. Font0 is for codes.
static const lgfx::IFont* const F_S = &fonts::efontJA_12;
static const lgfx::IFont* const F_L = &fonts::efontJA_16_b;
static const lgfx::IFont* const F_C = &fonts::Font0;

// No parent here: M5Cardputer.Display is a reference inside another global,
// and it may not be bound yet while this file's statics are built. The
// sprite is pushed to the display by name in paint_end().
static M5Canvas canvas;
static bool canvas_ok = false;
static bool dirty = true;
static Screen screen = SCR_BOOT;
static int help_top = 0;
static int more_sel = 0;
static int list_sel = 0;
static int sweep_i = -1;
static bool auto_on = false;
static uint32_t auto_at = 0;
static int last_shot = -1;
static uint32_t shot_at = 0;
static int probe = KEY_MUTE;
static int lit_key = -1;
static uint32_t lit_at = 0;
static bool blast_on = false;
static int blast_i = 0;
static int blast_n = 0;
// Catalog index, or kBlastTbg | TV-B-Gone index.
static constexpr uint16_t kBlastTbg = 0x8000;
static uint16_t blast_idx[kBrandCount + 300];
static uint32_t blast_at = 0;
static char blast_code[20] = "";
static uint32_t boot_at = 0;
static bool first_run = false;

static const char* const kTabName[TAB_COUNT] = {"Controle", "Buscar", "BF", "Ar", "Rede", "Mais"};
// Brasil first: the catalog, the sweep and the power blast put the
// Brazilian brands in front in every region (see kBrazil).
static const char* const kRegionName[] = {"Brasil", "Américas", "Europa", "Ásia", "Japão", "Oceania", "Todas"};
static const uint8_t kRegionBit[] = {kRegionBrazil, 4, 1, 2, 8, 16, kRegionAll};
static constexpr int kRegionN = 7;

static uint32_t auto_gap() { return 450; }
static int rem_brand = -1;
static int rem_fav = -1;
static Screen name_back = SCR_REMOTE;
static char name_buf[kFavName] = "";
static int batt = -1;
static uint32_t batt_at = 0;
static char note[32] = "";
static uint32_t note_until = 0;
static char held[8];
static int held_n = 0;
static bool vol_armed = false;
static uint32_t vol_at = 0;

static constexpr int kSigMax = 24;
static char sig_path[64];
static char sig_name[kSigMax][20];
static uint8_t sig_raw[kSigMax];
static int sig_n = 0;

static constexpr int kFileMax = 24;
static char file_path[kFileMax][64];
static char file_name[kFileMax][22];
static int file_n = 0;

static uint16_t C_BG, C_CARD, C_LINE, C_INK, C_DIM, C_ACC, C_RED;

static void blip(int hz, int ms) {
    if (!storage_sound()) return;
    if (ms < 15) ms = 15;
    if (ms > 25) ms = 25;
    M5Cardputer.Speaker.tone((float)hz, (uint32_t)ms);
}

static void set_note(const char* text) {
    strncpy(note, text, sizeof(note) - 1);
    note[sizeof(note) - 1] = 0;
    note_until = millis() + 900;
    dirty = true;
}

static int battery() {
    // Read on the first call too, so the bar does not open with "--".
    if (batt_at == 0 || millis() - batt_at > 4000) {
        batt_at = millis() | 1;
        int value = M5.Power.getBatteryLevel();
        int next = (value < 0 || value > 100) ? -1 : value;
        if (next != batt) dirty = true;
        batt = next;
    }
    return batt;
}

// ---- Drawing ----

static lgfx::LovyanGFX* gfx() {
    return canvas_ok ? static_cast<lgfx::LovyanGFX*>(&canvas) : static_cast<lgfx::LovyanGFX*>(&M5Cardputer.Display);
}

static void paint_begin() {
    lgfx::LovyanGFX* g = gfx();
    g->fillScreen(C_BG);
    g->setTextDatum(textdatum_t::top_left);
    g->setTextSize(1);
}

static void paint_end() {
    if (canvas_ok) canvas.pushSprite(&M5Cardputer.Display, 0, 0);
}

static void text_at(const char* str, int x, int y, uint16_t color, const lgfx::IFont* font) {
    lgfx::LovyanGFX* g = gfx();
    g->setFont(font);
    g->setTextColor(color);
    g->setTextDatum(textdatum_t::top_left);
    g->drawString(str, x, y);
}

static void text_right(const char* str, int x, int y, uint16_t color, const lgfx::IFont* font) {
    lgfx::LovyanGFX* g = gfx();
    g->setFont(font);
    g->setTextColor(color);
    g->setTextDatum(textdatum_t::top_right);
    g->drawString(str, x, y);
    g->setTextDatum(textdatum_t::top_left);
}

static void text_center(const char* str, int x, int y, uint16_t color, const lgfx::IFont* font) {
    lgfx::LovyanGFX* g = gfx();
    g->setFont(font);
    g->setTextColor(color);
    g->setTextDatum(textdatum_t::middle_center);
    g->drawString(str, x, y);
    g->setTextDatum(textdatum_t::top_left);
}

static int text_w(const char* str, const lgfx::IFont* font) {
    lgfx::LovyanGFX* g = gfx();
    g->setFont(font);
    return (int)g->textWidth(str);
}

static void fill_r(int x, int y, int w, int h, int r, uint16_t color) { gfx()->fillRoundRect(x, y, w, h, r, color); }
static void draw_r(int x, int y, int w, int h, int r, uint16_t color) { gfx()->drawRoundRect(x, y, w, h, r, color); }
static void hline(int x, int y, int w, uint16_t color) { gfx()->drawFastHLine(x, y, w, color); }
static void line(int x0, int y0, int x1, int y1, uint16_t color) { gfx()->drawLine(x0, y0, x1, y1, color); }
static void fill_circle(int x, int y, int r, uint16_t color) { gfx()->fillCircle(x, y, r, color); }
static void plot(int x, int y, uint16_t color) { gfx()->drawPixel(x, y, color); }
static void fill_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
    gfx()->fillTriangle(x0, y0, x1, y1, x2, y2, color);
}

// Name on the left, where you are next to it, battery on the right.
static void top_bar(const char* where) {
    text_at(kName, 6, 2, C_RED, F_S);
    if (where && where[0]) text_at(where, 62, 2, C_DIM, F_S);
    char bat[8];
    int level = battery();
    if (level < 0) snprintf(bat, sizeof(bat), "--");
    else snprintf(bat, sizeof(bat), "%d%%", level);
    text_right(bat, 234, 2, C_DIM, F_S);
    hline(0, 15, 240, C_LINE);
}

// The six tabs. Each is as wide as its name, and the space left over is
// shared out evenly. A short message takes their place for a moment.
static void tab_bar(int active) {
    hline(0, 118, 240, C_LINE);
    if (note[0] && millis() < note_until) {
        fill_r(4, 120, 232, 14, 4, C_INK);
        text_center(note, 120, 127, C_BG, F_S);
        return;
    }
    lgfx::LovyanGFX* g = gfx();
    g->setFont(F_S);
    int w[TAB_COUNT];
    int sum = 0;
    for (int i = 0; i < TAB_COUNT; ++i) {
        w[i] = g->textWidth(kTabName[i]);
        sum += w[i];
    }
    const int pad = (236 - sum) / TAB_COUNT;
    int x = 2;
    for (int i = 0; i < TAB_COUNT; ++i) {
        const int cell = w[i] + pad;
        bool on = i == active;
        if (on) fill_r(x, 120, cell - 1, 14, 4, C_ACC);
        text_center(kTabName[i], x + cell / 2, 127, on ? C_BG : C_DIM, F_S);
        x += cell;
    }
}

// "OK dispara": the key in the accent color, then what it does.
// Returns the x where the next hint starts.
static int hint(int x, int y, const char* key, const char* what) {
    text_at(key, x, y, C_ACC, F_S);
    x += text_w(key, F_S) + 4;
    text_at(what, x, y, C_DIM, F_S);
    return x + text_w(what, F_S) + 10;
}

static void bar(int x, int y, int w, int h, int pct, uint16_t color) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    fill_r(x, y, w, h, h / 2, C_CARD);
    int fill = pct * w / 100;
    if (pct > 0 && fill < h) fill = h;
    if (fill > 0) fill_r(x, y, fill, h, h / 2, color);
}

// ---- Keys ----

static bool has_char(const Input& in, char lower) {
    for (int i = 0; i < in.nch; ++i) {
        char c = in.ch[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == lower) return true;
    }
    return false;
}

#ifdef DT_TEST
// Test build only: a USB serial console that presses keys and dumps the
// screen, so every screen can be driven from the PC.
//   k <tokens>   one key press. Tokens: tab enter space del ctrl fn esc,
//                or single characters (` ; . , / = - and letters/digits).
//   shot         screen as "SHOT 64800", base64 lines, "END".
//   st           screen, tab, TV and free heap.
static Input test_in;
static bool test_pending = false;
static char test_line[96];
static int test_len = 0;

static void test_shot() {
    if (!canvas_ok) {
        Serial.println("SHOT 0");
        return;
    }
    const uint8_t* buf = (const uint8_t*)canvas.getBuffer();
    const size_t n = 240 * 135 * 2;
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    Serial.printf("SHOT %u\n", (unsigned)n);
    char out[100];
    int o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = buf[i] << 16 | (i + 1 < n ? buf[i + 1] << 8 : 0) | (i + 2 < n ? buf[i + 2] : 0);
        out[o++] = b64[(v >> 18) & 63];
        out[o++] = b64[(v >> 12) & 63];
        out[o++] = i + 1 < n ? b64[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? b64[v & 63] : '=';
        if (o >= 96) {
            out[o] = 0;
            Serial.println(out);
            o = 0;
        }
    }
    if (o) {
        out[o] = 0;
        Serial.println(out);
    }
    Serial.println("END");
}

static int tab_now();
static void test_cmd(char* line) {
    if (!strcmp(line, "shot")) {
        test_shot();
        return;
    }
    if (!strcmp(line, "st")) {
        Serial.printf("ST screen=%d tab=%d brand=%d fav=%d heap=%u min=%u note=%s\n", (int)screen, tab_now(), rem_brand,
                      rem_fav, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), note);
        return;
    }
    if (line[0] == 'k' && line[1] == ' ') {
        Input& in = test_in;
        memset(&in, 0, sizeof(in));
        in.edge = true;
        held_n = 0;
        char* save = nullptr;
        for (char* t = strtok_r(line + 2, " ", &save); t; t = strtok_r(nullptr, " ", &save)) {
            char c = 0;
            if (!strcmp(t, "tab")) in.tab = true;
            else if (!strcmp(t, "enter")) in.enter = true;
            else if (!strcmp(t, "space")) in.space = true;
            else if (!strcmp(t, "del")) in.del = true;
            else if (!strcmp(t, "ctrl")) in.ctrl = true;
            else if (!strcmp(t, "fn")) in.fn = true;
            else if (!strcmp(t, "esc")) c = '`';
            else if (strlen(t) == 1) c = t[0];
            if (!c) continue;
            if (c == '`' || c == 0x1B) in.esc = true;
            if (held_n < 8) held[held_n++] = c;
            if (in.nch < 6) in.ch[in.nch++] = c;
            if (c == ';') in.up = true;
            if (c == ',') in.left = true;
            if (c == '.') in.down = true;
            if (c == '/') in.right = true;
            if (c == '=' || c == '+') in.vol_up = true;
            if (c == '-' || c == '_') in.vol_down = true;
        }
        test_pending = true;
        Serial.println("OK");
        return;
    }
    Serial.println("ERR");
}

static void test_serial() {
    while (Serial.available()) {
        int c = Serial.read();
        if (c == '\r') continue;
        if (c == '\n') {
            test_line[test_len] = 0;
            if (test_len) test_cmd(test_line);
            test_len = 0;
        } else if (test_len < (int)sizeof(test_line) - 1) {
            test_line[test_len++] = (char)c;
        }
    }
}
#endif

static void poll(Input& in) {
#ifdef DT_TEST
    static bool release = false;
    test_serial();
    if (test_pending) {
        in = test_in;
        test_pending = false;
        release = true;
        return;
    }
    if (release) {
        release = false;
        held_n = 0;
        memset(&in, 0, sizeof(in));
        return;
    }
#endif
    memset(&in, 0, sizeof(in));
    for (int i = 0; i < held_n; ++i) {
        if (held[i] == '=' || held[i] == '+') in.vol_up = true;
        if (held[i] == '-' || held[i] == '_') in.vol_down = true;
    }
    if (!M5Cardputer.Keyboard.isChange()) return;
    if (!M5Cardputer.Keyboard.isPressed()) {
        held_n = 0;
        in.vol_up = false;
        in.vol_down = false;
        return;
    }
    Keyboard_Class::KeysState state = M5Cardputer.Keyboard.keysState();
    in.edge = true;
    in.tab = state.tab;
    in.enter = state.enter;
    in.space = state.space;
    in.del = state.del;
    in.fn = state.fn;
    in.ctrl = state.ctrl;
    held_n = 0;
    for (char c : state.word) {
        if (c == ' ') {
            in.space = true;
            continue;
        }
        if (c == '`' || c == 0x1B) in.esc = true;
        if (held_n < 8) held[held_n++] = c;
        if (in.nch < 6) in.ch[in.nch++] = c;
        if (c == ';') in.up = true;
        if (c == ',') in.left = true;
        if (c == '.') in.down = true;
        if (c == '/') in.right = true;
    }
    in.vol_up = false;
    in.vol_down = false;
    for (int i = 0; i < held_n; ++i) {
        if (held[i] == '=' || held[i] == '+') in.vol_up = true;
        if (held[i] == '-' || held[i] == '_') in.vol_down = true;
    }
}

static void go(Screen next) {
    screen = next;
    list_sel = 0;
    dirty = true;
    auto_on = false;
}

// ---- The TV the remote drives ----

static bool tv_chosen() {
    if (rem_fav >= 0) return storage_at(rem_fav) != nullptr;
    return rem_brand >= 0 && rem_brand < kBrandCount;
}

static void use_catalog(int index) {
    if (index < 0 || index >= kBrandCount) return;
    rem_brand = index;
    rem_fav = -1;
    storage_set_last(1, (uint8_t)index);
}

static void use_fav(int index) {
    const Favorite* fav = storage_at(index);
    if (!fav) return;
    rem_fav = index;
    rem_brand = fav->kind == FAV_CATALOG ? fav->catalog : -1;
    storage_set_last(2, (uint8_t)index);
}

static void forget_tv() {
    rem_brand = -1;
    rem_fav = -1;
    storage_set_last(0, 0);
}

static void load_last_tv() {
    rem_brand = -1;
    rem_fav = -1;
    uint8_t kind = storage_last_kind();
    uint8_t index = storage_last_index();
    if (kind == 1 && index < kBrandCount) {
        rem_brand = index;
    } else if (kind == 2 && index < storage_count()) {
        const Favorite* fav = storage_at(index);
        if (fav) {
            rem_fav = index;
            rem_brand = fav->kind == FAV_CATALOG ? fav->catalog : -1;
        }
    }
}

static const IrKey* remote_key(int id) {
    if (id < 0 || id >= KEY_COUNT) return nullptr;
    if (rem_fav >= 0) {
        const Favorite* fav = storage_at(rem_fav);
        if (!fav) return nullptr;
        if (fav->kind == FAV_CATALOG) {
            if (fav->catalog >= kBrandCount) return nullptr;
            return &kBrands[fav->catalog].key[id];
        }
        if (fav->kind == FAV_CUSTOM) return &fav->key[id];
        return nullptr;
    }
    if (rem_brand < 0 || rem_brand >= kBrandCount) return nullptr;
    return &kBrands[rem_brand].key[id];
}

static const char* remote_title() {
    if (rem_fav >= 0) {
        const Favorite* fav = storage_at(rem_fav);
        return fav ? fav->name : "Salvo";
    }
    if (rem_brand >= 0 && rem_brand < kBrandCount) return kBrands[rem_brand].name;
    return "TV";
}

static const char* remote_proto() {
    if (rem_fav >= 0) {
        const Favorite* fav = storage_at(rem_fav);
        return fav ? fav->proto_name : "";
    }
    if (rem_brand >= 0 && rem_brand < kBrandCount) return kBrands[rem_brand].proto_name;
    return "";
}

static bool remote_is_raw() {
    if (rem_fav < 0) return false;
    const Favorite* fav = storage_at(rem_fav);
    return fav && fav->kind == FAV_RAW;
}

// ---- The pad, shared by the infrared remote and the Wi-Fi remote ----

struct Pad {
    int key;
    const char* label;
    const char* hint;
    int x, y, w, h;
};

static const Pad kPad[] = {
    {KEY_POWER, "Liga", "P", 6, 33, 60, 19},
    {KEY_MUTE, "Mudo", "M", 6, 54, 60, 19},
    {KEY_SOURCE, "Fonte", "F", 6, 75, 60, 19},
    {KEY_MENU, "Menu", "H", 6, 96, 60, 19},
    {KEY_VOL_UP, "Vol+", "=", 174, 33, 60, 19},
    {KEY_VOL_DOWN, "Vol-", "-", 174, 54, 60, 19},
    {KEY_CH_UP, "Canal+", "N", 174, 75, 60, 19},
    {KEY_CH_DOWN, "Canal-", "B", 174, 96, 60, 19},
    {KEY_BACK, "Voltar", "X", 88, 96, 64, 19},
};
static constexpr int kPadN = (int)(sizeof(kPad) / sizeof(kPad[0]));

static void press(int key) {
    lit_key = key;
    lit_at = millis();
    dirty = true;
}

static bool lit(int key) { return key == lit_key && millis() - lit_at < 170; }

// Which TV key the pressed Cardputer key stands for, or -1.
static int pad_key(const Input& in) {
    if (in.up) return KEY_UP;
    if (in.down) return KEY_DOWN;
    if (in.left) return KEY_LEFT;
    if (in.right) return KEY_RIGHT;
    if (in.enter) return KEY_OK;
    if (has_char(in, 'p')) return KEY_POWER;
    if (has_char(in, 'm')) return KEY_MUTE;
    if (has_char(in, 'f')) return KEY_SOURCE;
    if (has_char(in, 'h')) return KEY_MENU;
    if (has_char(in, 'x')) return KEY_BACK;
    if (has_char(in, 'n')) return KEY_CH_UP;
    if (has_char(in, 'b')) return KEY_CH_DOWN;
    return -1;
}

static void draw_pad() {
    for (int i = 0; i < kPadN; ++i) {
        const Pad& p = kPad[i];
        bool on = lit(p.key);
        bool power = p.key == KEY_POWER;
        uint16_t fill = on ? C_INK : (power ? C_RED : C_CARD);
        fill_r(p.x, p.y, p.w, p.h, 4, fill);
        text_at(p.label, p.x + 5, p.y + 3, on ? C_BG : C_INK, F_S);
        text_right(p.hint, p.x + p.w - 5, p.y + 3, on ? C_BG : (power ? C_INK : C_DIM), F_S);
    }
    const int cx = 120;
    const int cy = 63;
    fill_circle(cx, cy, 30, C_CARD);
    fill_tri(cx, cy - 26, cx - 7, cy - 16, cx + 7, cy - 16, lit(KEY_UP) ? C_ACC : C_INK);
    fill_tri(cx, cy + 26, cx - 7, cy + 16, cx + 7, cy + 16, lit(KEY_DOWN) ? C_ACC : C_INK);
    fill_tri(cx - 26, cy, cx - 16, cy - 7, cx - 16, cy + 7, lit(KEY_LEFT) ? C_ACC : C_INK);
    fill_tri(cx + 26, cy, cx + 16, cy - 7, cx + 16, cy + 7, lit(KEY_RIGHT) ? C_ACC : C_INK);
    fill_circle(cx, cy, 11, lit(KEY_OK) ? C_INK : C_ACC);
    text_center("OK", cx, cy, C_BG, F_S);
}

// A message in the place of the pad: two lines and what to press.
static void draw_panel(const char* title, const char* line1, const char* line2, uint16_t title_color) {
    fill_r(6, 33, 228, 82, 6, C_CARD);
    text_center(title, 120, 50, title_color, F_L);
    if (line1 && line1[0]) text_center(line1, 120, 74, C_INK, F_S);
    if (line2 && line2[0]) text_center(line2, 120, 92, C_DIM, F_S);
}

static void send_id(int id) {
    press(id);
    const IrKey* key = remote_key(id);
    if (!key || key->proto == PROTO_NONE) {
        set_note("Sem código para esta tecla");
        blip(220, 30);
        return;
    }
    ir_send(*key);
    blip(1700, 16);
}

static void open_catalog(int index) {
    use_catalog(index);
    go(SCR_REMOTE);
}

static void open_fav(int index) {
    use_fav(index);
    go(SCR_REMOTE);
}

static void draw_remote() {
    paint_begin();
    top_bar("");
    if (!tv_chosen()) {
        draw_panel("Nenhuma TV ainda", "Buscar acha a TV na sua frente", "Mais tem a lista de marcas", C_INK);
        text_at("Escolha uma TV", 8, 18, C_DIM, F_S);
    } else if (remote_is_raw()) {
        text_at(remote_title(), 8, 18, C_INK, F_S);
        text_right("IR  sinal bruto", 232, 18, C_DIM, F_S);
        draw_panel("Sinal gravado", "Este salvo tem um sinal só", "OK envia", C_ACC);
    } else {
        text_at(remote_title(), 8, 18, C_INK, F_S);
        char how[24];
        snprintf(how, sizeof(how), "IR  %s", remote_proto());
        text_right(how, 232, 18, C_DIM, F_S);
        draw_pad();
    }
    tab_bar(TAB_REMOTE);
    paint_end();
}

static void draw_name() {
    paint_begin();
    top_bar("Salvar");
    text_at("Nome nos salvos", 8, 22, C_ACC, F_S);
    fill_r(8, 42, 224, 26, 4, C_CARD);
    draw_r(8, 42, 224, 26, 4, C_ACC);
    char shown[20];
    snprintf(shown, sizeof(shown), "%s_", name_buf);
    text_at(shown, 16, 47, C_INK, F_L);
    text_at(remote_title(), 8, 76, C_DIM, F_S);
    int x = hint(8, 100, "OK", "salva");
    hint(x, 100, "`", "cancela");
    tab_bar(name_back == SCR_SWEEP ? TAB_SWEEP : TAB_REMOTE);
    paint_end();
}

// Three rows and one line of hints. The row in the middle follows the choice.
static void draw_list(const char* title, int count, const char* (*label)(int), const char* (*sub)(int),
                      const char* empty, void (*hints)()) {
    paint_begin();
    top_bar(title);
    if (count <= 0) {
        text_center(empty, 120, 56, C_DIM, F_S);
    } else {
        if (list_sel < 0) list_sel = 0;
        if (list_sel >= count) list_sel = count - 1;
        const int rows = 3;
        int start = list_sel - 1;
        if (start > count - rows) start = count - rows;
        if (start < 0) start = 0;
        for (int row = 0; row < rows && start + row < count; ++row) {
            int i = start + row;
            int y = 19 + row * 26;
            bool on = i == list_sel;
            fill_r(8, y, 224, 24, 4, on ? C_ACC : C_CARD);
            text_at(label(i), 16, y + 6, on ? C_BG : C_INK, F_S);
            if (sub) text_right(sub(i), 224, y + 6, on ? C_BG : C_DIM, F_S);
        }
        if (count > rows) {
            int track = rows * 26 - 2;
            int knob = track * rows / count;
            if (knob < 8) knob = 8;
            int y = 19 + (track - knob) * start / (count - rows);
            fill_r(235, y, 3, knob, 1, C_LINE);
        }
    }
    if (hints) hints();
    tab_bar(TAB_MORE);
    paint_end();
}

// ---- Buscar: fire one brand at a time until the TV reacts ----

static int region_index(uint8_t bits) {
    if (bits == 31) return kRegionN - 1;  // "every region" before Brasil existed
    for (int i = 0; i < kRegionN; ++i) if (kRegionBit[i] == bits) return i;
    return kRegionN - 1;
}

static const char* region_name() { return kRegionName[region_index(storage_region())]; }

static bool brazilian(int i) {
    for (int n = 0; n < kBrazilCount; ++n) {
        if (kBrazil[n] == i) return true;
    }
    return false;
}

static bool in_region(int i) {
    if (i < 0 || i >= kBrandCount) return false;
    uint8_t want = storage_region();
    if (want == 0 || want == 31 || want == kRegionAll) return true;
    if (want == kRegionBrazil) return brazilian(i);
    return (kRegion[i] & want) != 0;
}

// Catalog order on screen: the Brazilian list first, then the rest as stored.
// Saved TVs keep pointing at catalog indexes, so the catalog itself is never
// reordered.
static int16_t g_order[kBrandCount];
static int16_t g_pos[kBrandCount];
static bool g_order_ok = false;

static void build_order() {
    if (g_order_ok) return;
    int n = 0;
    for (int k = 0; k < kBrazilCount; ++k) {
        int i = kBrazil[k];
        if (i < 0 || i >= kBrandCount) continue;
        bool dup = false;
        for (int j = 0; j < n; ++j) dup = dup || g_order[j] == i;
        if (!dup) g_order[n++] = (int16_t)i;
    }
    for (int i = 0; i < kBrandCount; ++i) {
        if (!brazilian(i)) g_order[n++] = (int16_t)i;
    }
    for (int p = 0; p < kBrandCount; ++p) g_pos[g_order[p]] = (int16_t)p;
    g_order_ok = true;
}

static int order_at(int pos) {
    build_order();
    return g_order[pos];
}

static int order_pos(int index) {
    build_order();
    return index >= 0 && index < kBrandCount ? g_pos[index] : -1;
}

// from is a catalog index (-1 = before the first). Steps in screen order.
static int find_probe(int from, int dir) {
    if (kBrandCount <= 0) return -1;
    int p = from < 0 ? (dir > 0 ? -1 : 0) : order_pos(from);
    for (int n = 0; n < kBrandCount; ++n) {
        p = (p + dir + kBrandCount) % kBrandCount;
        const int i = order_at(p);
        if (!in_region(i)) continue;
        if (kBrands[i].key[probe].proto != PROTO_NONE) return i;
    }
    return -1;
}

static void ensure_sweep() {
    if (sweep_i >= 0 && sweep_i < kBrandCount && in_region(sweep_i) && kBrands[sweep_i].key[probe].proto != PROTO_NONE) return;
    int next = find_probe(-1, 1);
    sweep_i = next < 0 ? 0 : next;
}

static void fire_current() {
    ensure_sweep();
    if (sweep_i < 0 || sweep_i >= kBrandCount || kBrands[sweep_i].key[probe].proto == PROTO_NONE) {
        set_note("Sem código");
        blip(220, 24);
        return;
    }
    ir_send(kBrands[sweep_i].key[probe]);
    last_shot = sweep_i;
    shot_at = millis();
    if (!auto_on) blip(1800, 18);
    dirty = true;
}

// Position of the brand on screen among the ones this sweep will try.
static void sweep_place(int* at, int* total) {
    int n = 0;
    int pos = 0;
    for (int p = 0; p < kBrandCount; ++p) {
        const int i = order_at(p);
        if (!in_region(i) || kBrands[i].key[probe].proto == PROTO_NONE) continue;
        ++n;
        if (i == sweep_i) pos = n;
    }
    *at = pos;
    *total = n;
}

static void chip(int x, const char* label, bool on) {
    fill_r(x, 19, 52, 15, 7, on ? C_ACC : C_CARD);
    text_center(label, x + 26, 26, on ? C_BG : C_DIM, F_S);
}

static void draw_sweep() {
    ensure_sweep();
    paint_begin();
    top_bar(region_name());
    chip(8, "Liga", probe == KEY_POWER);
    chip(64, "Mudo", probe == KEY_MUTE);
    chip(120, "Vol +", probe == KEY_VOL_UP);
    hint(182, 20, "T", "troca");

    const bool flashed = last_shot == sweep_i && millis() - shot_at < 160;
    fill_r(8, 38, 224, 40, 6, C_CARD);
    draw_r(8, 38, 224, 40, 6, flashed ? C_RED : (auto_on ? C_ACC : C_LINE));
    if (sweep_i >= 0 && sweep_i < kBrandCount) {
        const Brand& brand = kBrands[sweep_i];
        text_center(brand.name, 120, 51, C_INK, F_L);
        int at = 0;
        int total = 0;
        sweep_place(&at, &total);
        char sub[36];
        snprintf(sub, sizeof(sub), "%s   %d de %d", brand.proto_name, at, total);
        text_center(sub, 120, 68, flashed ? C_RED : C_DIM, F_S);
    }
    if (auto_on) {
        uint32_t gap = auto_gap();
        uint32_t gone = millis() - auto_at;
        if (gone > gap) gone = gap;
        bar(8, 81, 224, 4, (int)(100 * (gap - gone) / gap), C_ACC);
    }
    int x = hint(8, 89, "OK", "dispara");
    x = hint(x, 89, "A", auto_on ? "para" : "auto");
    hint(x, 89, ", /", "outra marca");
    x = hint(8, 103, "G", "usar no Controle");
    hint(x, 103, "S", "salva");
    tab_bar(TAB_SWEEP);
    paint_end();
}

// ---- Ar: air conditioners ----
// An AC remote sends the whole state on every key, so every change is sent
// at once, like the unit's own remote. The state is kept across power-ups.

static AcState ac;
static bool ac_ready = false;
static bool ac_auto = false;
static uint32_t ac_auto_at = 0;
static uint32_t ac_sent_at = 0;
static constexpr uint32_t kAcAutoGap = 2000;  // time to hear the unit beep

static void ac_load() {
    if (ac_ready) return;
    ac_ready = true;
    AcState s;
    if (storage_ac_get((uint8_t*)&s, sizeof(s)) && s.brand < ac_count() && s.mode < AC_MODE_N &&
        s.fan < AC_FAN_N && s.temp >= kAcTempMin && s.temp <= kAcTempMax) {
        ac = s;
    } else {
        ac = ac_default(0);
    }
}

static void ac_save() { storage_ac_set((const uint8_t*)&ac, sizeof(ac)); }

static void ac_fire() {
    if (!ac_send(ac)) {
        set_note("Marca não disponível");
        blip(220, 24);
        return;
    }
    ac_sent_at = millis();
    ac_save();
    if (!ac_auto) blip(1800, 16);
    dirty = true;
}

static void ac_step_brand(int dir) {
    const int n = ac_count();
    ac.brand = (uint8_t)((ac.brand + dir + n) % n);
    ac_save();
    dirty = true;
}

static void draw_ac() {
    ac_load();
    paint_begin();
    top_bar("Ar-condicionado");
    text_at(ac_name(ac.brand), 8, 19, C_INK, F_L);
    char pos[16];
    snprintf(pos, sizeof(pos), "%d de %d", ac.brand + 1, ac_count());
    text_right(pos, 232, 22, C_DIM, F_S);
    if (ac_auto) text_at("Procurando. A para quando apitar", 8, 35, C_ACC, F_S);
    else if (ac_sub(ac.brand)[0]) text_at(ac_sub(ac.brand), 8, 35, C_DIM, F_S);

    const bool flashed = millis() - ac_sent_at < 160;
    fill_r(8, 50, 96, 40, 6, C_CARD);
    draw_r(8, 50, 96, 40, 6, flashed ? C_RED : (ac_auto ? C_ACC : C_LINE));
    char temp[8];
    snprintf(temp, sizeof(temp), "%d°C", ac.temp);
    text_center(temp, 56, 62, ac.power ? C_INK : C_DIM, F_L);
    text_center(ac.power ? "Ligado" : "Desligado", 56, 80, ac.power ? C_ACC : C_DIM, F_S);

    static const char* const labels[3] = {"Modo", "Vento", "Direção"};
    const char* values[3] = {ac_mode_name(ac.mode), ac_fan_name(ac.fan), ac.swing ? "Movendo" : "Fixa"};
    for (int i = 0; i < 3; ++i) {
        const int y = 52 + i * 13;
        text_at(labels[i], 112, y, C_DIM, F_S);
        text_right(values[i], 232, y, C_INK, F_S);
    }
    if (ac_auto) {
        uint32_t gone = millis() - ac_auto_at;
        if (gone > kAcAutoGap) gone = kAcAutoGap;
        bar(8, 92, 224, 3, (int)(100 * (kAcAutoGap - gone) / kAcAutoGap), C_ACC);
    }
    int x = hint(8, 94, "P", "liga");
    x = hint(x, 94, "; .", "temp");
    x = hint(x, 94, "M", "modo");
    hint(x, 94, "V", "vento");
    x = hint(8, 106, "D", "direção");
    x = hint(x, 106, ", /", "marca");
    hint(x, 106, "A", ac_auto ? "para" : "busca");
    tab_bar(TAB_AC);
    paint_end();
}

static void handle_ac(const Input& in) {
    ac_load();
    if (ac_auto) {
        // Each brand gets "on, cooling at 24" and some time to beep.
        if (millis() - ac_auto_at >= kAcAutoGap) {
            ac_step_brand(1);
            for (int n = 0; n < ac_count() && ac_repeat(ac.brand); ++n) ac_step_brand(1);
            ac_fire();
            ac_auto_at = millis();
        }
        static uint32_t painted = 0;
        if (millis() - painted > 100) {
            painted = millis();
            dirty = true;
        }
        if (in.edge && (has_char(in, 'a') || in.esc || in.enter || in.space)) {
            ac_auto = false;
            set_note(ac_name(ac.brand));
            blip(980, 18);
            dirty = true;
        }
        return;
    }
    if (!in.edge) return;
    bool send = false;
    if (has_char(in, 'p')) {
        ac.power = !ac.power;
        send = true;
    } else if ((in.up || in.vol_up) && ac.temp < kAcTempMax) {
        ac.temp++;
        send = true;
    } else if ((in.down || in.vol_down) && ac.temp > kAcTempMin) {
        ac.temp--;
        send = true;
    } else if (has_char(in, 'm')) {
        ac.mode = (uint8_t)((ac.mode + 1) % AC_MODE_N);
        send = true;
    } else if (has_char(in, 'v')) {
        ac.fan = (uint8_t)((ac.fan + 1) % AC_FAN_N);
        send = true;
    } else if (has_char(in, 'd')) {
        ac.swing = !ac.swing;
        send = true;
    } else if (in.left || in.right) {
        ac_step_brand(in.right ? 1 : -1);
    } else if (in.enter || in.space) {
        send = true;
    } else if (has_char(in, 'a')) {
        ac_auto = true;
        ac.power = 1;
        ac.mode = AC_COOL;
        ac.temp = 24;
        ac.fan = AC_FAN_AUTO;
        ac.swing = 0;
        ac_fire();
        ac_auto_at = millis();
        blip(1800, 16);
    }
    if (send) ac_fire();
    dirty = true;
}

// ---- BF (Brute Force): power codes for every TV nearby ----

static bool same_power(const IrKey& a, const IrKey& b) {
    if (a.proto != b.proto || a.bits != b.bits || a.address != b.address) return false;
    if (a.proto == PROTO_KASEIKYO || a.proto == PROTO_PIONEER || a.proto == PROTO_NECEXT) return a.command == b.command;
    return (a.command & 0xFF) == (b.command & 0xFF);
}

static constexpr int kBlastMax = (int)(sizeof(blast_idx) / sizeof(blast_idx[0]));

// Power is a toggle, so the same code twice in one pass switches the TV back
// on. Both lists are checked against what is already queued.
static bool blast_has_tbg(int t) {
    for (int j = 0; j < blast_n; ++j) {
        const uint16_t e = blast_idx[j];
        if (e & kBlastTbg) {
            if (ir_tbg_same_tbg(t, e & ~kBlastTbg)) return true;
        } else if (ir_tbg_same(t, kBrands[e].key[KEY_POWER])) {
            return true;
        }
    }
    return false;
}

static void add_tbg(int t) {
    if (t < 0 || blast_n >= kBlastMax) return;
    for (int j = 0; j < blast_n; ++j) {
        if (blast_idx[j] == (kBlastTbg | t)) return;
    }
    if (!blast_has_tbg(t)) blast_idx[blast_n++] = (uint16_t)(kBlastTbg | t);
}

static void build_blast() {
    blast_n = 0;
    for (int p = 0; p < kBrandCount && blast_n < kBlastMax; ++p) {
        const int i = order_at(p);
        if (!in_region(i)) continue;
        const IrKey& key = kBrands[i].key[KEY_POWER];
        if (key.proto == PROTO_NONE) continue;
        bool dup = false;
        for (int j = 0; j < blast_n; ++j) {
            if (same_power(key, kBrands[blast_idx[j]].key[KEY_POWER])) {
                dup = true;
                break;
            }
        }
        if (!dup) blast_idx[blast_n++] = (uint16_t)i;
    }
    // TV-B-Gone: Europe and Oceania start with its European table, every
    // other region (Brasil included) with the North American one.
    const uint8_t want = storage_region();
    const bool eu_first = want == 1 || want == 16;
    for (int pass = 0; pass < 2; ++pass) {
        const bool eu = eu_first ? pass == 0 : pass == 1;
        const int n = eu ? ir_tbg_eu_count() : ir_tbg_na_count();
        for (int k = 0; k < n; ++k) add_tbg(eu ? ir_tbg_eu(k) : ir_tbg_na(k));
    }
}

static void blast_step() {
    if (!blast_on || blast_n <= 0) return;
    // One pass, then stop. Power is a toggle on most sets, so a second pass
    // would switch back on the TV the first pass switched off.
    if (blast_i >= blast_n) {
        blast_on = false;
        set_note("Pronto");
        blip(980, 18);
        return;
    }
    // A short gap lets each TV take the code before the next one starts.
    if (millis() - blast_at < 120) return;
    const uint16_t e = blast_idx[blast_i];
    if (e & kBlastTbg) {
        ir_tbg_label(e & ~kBlastTbg, blast_code, sizeof(blast_code));
        ir_send_tbg(e & ~kBlastTbg);
    } else {
        const IrKey& key = kBrands[e].key[KEY_POWER];
        ir_format(key, blast_code, sizeof(blast_code));
        ir_send(key);
    }
    blast_at = millis();
    blast_i++;
    dirty = true;
}

static void draw_power() {
    paint_begin();
    top_bar("Brute Force");
    text_at("Liga ou desliga as TVs por perto.", 8, 20, C_INK, F_S);
    text_at("Cada código uma vez. OK para no meio.", 8, 34, C_DIM, F_S);
    char count[40];
    if (blast_on) {
        bar(8, 54, 224, 10, blast_n > 0 ? blast_i * 100 / blast_n : 0, C_RED);
        snprintf(count, sizeof(count), "%d de %d", blast_i, blast_n);
        text_at(count, 8, 69, C_INK, F_S);
        text_right(blast_code, 232, 72, C_DIM, F_C);
        fill_r(8, 88, 224, 24, 6, C_RED);
        text_center("OK para", 120, 100, C_INK, F_S);
    } else {
        snprintf(count, sizeof(count), "%d códigos, %s primeiro", blast_n, region_name());
        text_at(count, 8, 58, C_DIM, F_S);
        fill_r(8, 88, 224, 24, 6, C_CARD);
        draw_r(8, 88, 224, 24, 6, C_RED);
        text_center("OK começa", 120, 100, C_INK, F_S);
    }
    tab_bar(TAB_BLAST);
    paint_end();
}

// ---- Lists behind Mais ----

static const char* fav_label(int i) {
    const Favorite* fav = storage_at(i);
    return fav ? fav->name : "";
}
static const char* fav_sub(int i) {
    const Favorite* fav = storage_at(i);
    return fav ? fav->brand : "";
}

static int here_count() {
    int n = 0;
    for (int i = 0; i < kBrandCount; ++i) {
        if (in_region(i)) n++;
    }
    return n;
}

static int here_at(int nth) {
    int n = 0;
    for (int p = 0; p < kBrandCount; ++p) {
        const int i = order_at(p);
        if (!in_region(i)) continue;
        if (n == nth) return i;
        n++;
    }
    return 0;
}

static const char* here_label(int i) { return kBrands[here_at(i)].name; }
static const char* here_sub(int i) { return kBrands[here_at(i)].proto_name; }
static const char* file_label(int i) { return file_name[i]; }
static const char* sig_label(int i) { return sig_name[i]; }
static const char* sig_sub(int i) { return sig_raw[i] ? "bruto" : "IR"; }
static const char* region_label(int i) { return kRegionName[i]; }
static const char* region_sub(int i) {
    if (storage_region() == 0) return "";  // first start: nothing chosen yet
    return i == region_index(storage_region()) ? "atual" : "";
}

static constexpr int kMoreN = 5;
enum { MORE_FAVS = 0, MORE_BRANDS, MORE_REGION, MORE_SOUND, MORE_HELP };

static const char* more_label(int i) {
    static const char* const text[kMoreN] = {"Salvos", "Marcas", "Região", "Som", "Ajuda"};
    return text[i];
}

static const char* more_sub(int i) {
    switch (i) {
        case MORE_FAVS: return "suas TVs";
        case MORE_BRANDS: return "controle por marca";
        case MORE_REGION: return region_name();
        case MORE_SOUND: return storage_sound() ? "ligado" : "desligado";
        case MORE_HELP: return "como usar";
        default: return "";
    }
}

static void hints_more() { hint(8, 100, "OK", "abre"); }
static void hints_favs() {
    int x = hint(8, 100, "OK", "usa no Controle");
    hint(x, 100, "Del", "apaga");
}
static void hints_brands() {
    int x = hint(8, 100, "OK", "usa no Controle");
    hint(x, 100, "D", "cartão SD");
}
static void hints_sd() {
    int x = hint(8, 100, "OK", "abre");
    hint(x, 100, "`", "volta");
}
static void hints_sigs() {
    int x = hint(8, 100, "OK", "testa");
    hint(x, 100, "S", "salva o arquivo");
}
static void hints_region() { hint(8, 100, "OK", "escolhe"); }

// ---- Ajuda ----

static const char* const kHelp[] = {
    "O CONTROLE VEM PRIMEIRO",
    "",
    "O aparelho abre no controle da",
    "última TV usada. As teclas do",
    "Cardputer são as teclas da TV:",
    "; . , /  setas     OK confirma",
    "P liga    M mudo    F fonte",
    "H menu    X voltar",
    "= e -  volume (pode segurar)",
    "N e B  canal",
    "S  guarda a TV nos salvos",
    "",
    "AS ABAS",
    "",
    "1 Controle    2 Buscar",
    "3 BF (Brute Force)",
    "4 Ar          5 Rede",
    "6 Mais",
    "Tab passa para a próxima.",
    "` volta. Ctrl+M liga o som.",
    "",
    "BUSCAR",
    "",
    "Aponte para a TV. T troca o",
    "sinal de teste: Liga, Mudo ou",
    "Vol +. Mudo e Vol + testam sem",
    "desligar a tela.",
    "OK dispara a marca da tela.",
    ", e / trocam de marca.",
    "A percorre as marcas sozinho.",
    "Quando a TV reagir, aperte A",
    "de novo e confira com OK.",
    "G leva a marca ao Controle.",
    "",
    "REDE",
    "",
    "OK liga o Wi-Fi e mostra as",
    "redes. A senha é digitada uma",
    "vez e fica guardada.",
    "A TV precisa estar na mesma",
    "rede. R procura de novo.",
    "W escolhe outra rede.",
    "Controle Wi-Fi: Samsung, LG,",
    "Sony, Roku, Panasonic, Philips.",
    "A TV pode pedir para permitir",
    "ou mostrar um PIN.",
    "Espaço manda OK por",
    "infravermelho, para aceitar.",
    "Enviar vídeo abre um link do",
    "YouTube na TV. X apaga um",
    "link guardado, E edita.",
    "` no começo da Rede desliga",
    "o Wi-Fi.",
    "",
    "BF (BRUTE FORCE)",
    "",
    "Liga ou desliga as TVs por",
    "perto. Manda o código de liga",
    "de cada marca do catálogo e",
    "depois os do TV-B-Gone, cada",
    "um uma vez. OK começa e para.",
    "",
    "AR",
    "",
    "Ar-condicionado. Cada tecla",
    "manda tudo de uma vez:",
    "P liga, ; . temperatura,",
    "M modo, V vento, D direção.",
    ", / troca a marca. A procura:",
    "manda liga em cada marca;",
    "aperte A quando o ar apitar.",
    "",
    "MAIS",
    "",
    "Salvos guarda até 8 TVs.",
    "Marcas abre o controle de uma",
    "marca. D lê arquivos .ir do",
    "cartão SD, na pasta /ir.",
    "Região encurta a busca.",
};
static constexpr int kHelpN = (int)(sizeof(kHelp) / sizeof(kHelp[0]));
static constexpr int kHelpRows = 7;

static bool help_heading(const char* text) {
    if (!text || !text[0]) return false;
    for (const char* p = text; *p; ++p) {
        if (*p >= 'a' && *p <= 'z') return false;
    }
    return true;
}

static void draw_help() {
    paint_begin();
    top_bar("Ajuda");
    if (help_top > kHelpN - kHelpRows) help_top = kHelpN - kHelpRows;
    if (help_top < 0) help_top = 0;
    for (int i = 0; i < kHelpRows && help_top + i < kHelpN; ++i) {
        const char* text = kHelp[help_top + i];
        if (!text[0]) continue;
        text_at(text, 8, 19 + i * 14, help_heading(text) ? C_ACC : C_INK, F_S);
    }
    if (kHelpN > kHelpRows) {
        int track = kHelpRows * 14 - 2;
        int y = 19 + help_top * (track - 12) / (kHelpN - kHelpRows);
        fill_r(235, y, 3, 12, 1, C_ACC);
    }
    tab_bar(TAB_MORE);
    paint_end();
}

static void draw_boot() {
    paint_begin();
    lgfx::LovyanGFX* g = gfx();
    g->setFont(F_L);
    g->setTextSize(2);
    g->setTextColor(C_RED);
    g->setTextDatum(textdatum_t::middle_center);
    g->drawString(kName, 120, 52);
    g->setTextSize(1);
    g->setTextDatum(textdatum_t::top_left);
    fill_r(56, 76, 128, 3, 1, C_CARD);
    int sx = 56 + (int)(((millis() - boot_at) % 900) * 104 / 900);
    fill_r(sx, 76, 24, 3, 1, C_ACC);
    text_center(kVersion, 120, 98, C_DIM, F_S);
    paint_end();
}

// ---- Rede ----

// Copies at most `chars` characters, and never half of an accented one.
static void clip_text(char* dst, int cap, const char* src, int chars) {
    int j = 0;
    int n = 0;
    if (!src) src = "";
    while (src[j] && j < cap - 1) {
        bool lead = ((unsigned char)src[j] & 0xC0) != 0x80;
        if (lead && n == chars) break;
        if (lead) ++n;
        dst[j] = src[j];
        ++j;
    }
    while (j > 0 && src[j] && ((unsigned char)src[j] & 0xC0) == 0x80) --j;
    dst[j] = 0;
}

static void draw_search_waves(int phase) {
    const int x = 120;
    const int y = 66;
    fill_circle(x, y, 3, C_ACC);
    for (int ring = 1; ring <= 3; ++ring) {
        uint16_t color = ring <= phase ? C_ACC : C_LINE;
        int rx = 8 + ring * 16;
        int ry = 5 + ring * 8;
        for (int deg = 206; deg <= 334; deg += 7) {
            float rad = deg * 0.0174533f;
            plot(x + (int)(cosf(rad) * rx), y + (int)(sinf(rad) * ry), color);
        }
    }
}

// Three rows of whatever list the network screen is on.
static void draw_net_rows() {
    int count = cast_count();
    int sel = cast_sel();
    if (sel < 0) sel = 0;
    const int rows = 3;
    int start = sel - 1;
    if (start > count - rows) start = count - rows;
    if (start < 0) start = 0;
    for (int row = 0; row < rows && start + row < count; ++row) {
        int i = start + row;
        int y = 19 + row * 26;
        bool on = i == sel;
        CastRow item;
        cast_row(i, &item);
        fill_r(8, y, 224, 24, 4, on ? C_ACC : C_CARD);
        // One line: the name, and on the right the address of a TV or the
        // note of a network ("salva"). The brand of a TV is on its own screen.
        char title[100];
        const char* right = item.extra[0] ? item.extra : item.sub;
        clip_text(title, sizeof(title), item.title, item.extra[0] ? 19 : (right[0] ? 26 : 34));
        text_at(title, 16, y + 6, on ? C_BG : C_INK, F_S);
        if (item.extra[0]) text_right(right, 224, y + 8, on ? C_BG : C_DIM, F_C);
        else if (right[0]) text_right(right, 224, y + 6, on ? C_BG : C_DIM, F_S);
    }
}

static void mark_youtube(int x, int y) {
    fill_r(x, y, 28, 18, 5, C_RED);
    fill_tri(x + 11, y + 4, x + 11, y + 14, x + 20, y + 9, C_INK);
}

static void mark_wifi(int x, int y, uint16_t color) {
    fill_circle(x + 14, y + 16, 2, color);
    for (int ring = 1; ring <= 3; ++ring) {
        int rx = 3 + ring * 3;
        int ry = 2 + ring * 2;
        for (int deg = 206; deg <= 334; deg += 8) {
            float rad = deg * 0.0174533f;
            plot(x + 14 + (int)(cosf(rad) * rx), y + 16 + (int)(sinf(rad) * ry), color);
        }
    }
}

static void mark_ir(int x, int y, uint16_t color) {
    fill_r(x + 2, y + 5, 8, 10, 2, color);
    line(x + 12, y + 4, x + 22, y + 1, color);
    line(x + 12, y + 10, x + 24, y + 10, color);
    line(x + 12, y + 16, x + 22, y + 19, color);
}

// The things to do with a TV that was found, in the order cast_net lists them.
static void draw_tv_actions(int sel) {
    int count = cast_count();
    bool wifi_ok = count >= 4;
    int top_y = 19;
    int row_h = 48;
    int h = 44;
    if (!wifi_ok) {
        text_center("Esta TV só aceita infravermelho", 120, 24, C_DIM, F_S);
        top_y = 34;
        row_h = 42;
        h = 38;
    }
    for (int i = 0; i < count; ++i) {
        CastRow item;
        cast_row(i, &item);
        int x = 8 + (i % 2) * 114;
        int y = top_y + (i / 2) * row_h;
        const int w = 110;
        bool on = i == sel;
        fill_r(x, y, w, h, 6, C_CARD);
        if (on) {
            draw_r(x, y, w, h, 6, C_ACC);
            draw_r(x + 1, y + 1, w - 2, h - 2, 5, C_ACC);
        }
        int mx = x + (w - 28) / 2;
        if (!strcmp(item.title, "Controle Wi-Fi")) mark_wifi(mx, y + 2, on ? C_ACC : C_DIM);
        else if (!strcmp(item.title, "Controle IR")) mark_ir(mx, y + (wifi_ok ? 3 : 1), on ? C_ACC : C_DIM);
        else mark_youtube(mx, y + (wifi_ok ? 5 : 3));
        text_center(item.title, x + w / 2, y + (wifi_ok ? 34 : 29), on ? C_INK : C_DIM, F_S);
    }
}

// The Wi-Fi remote of the TV picked in Rede. Same pad, other way to the TV.
static void draw_wifi_pad() {
    const char* name = cast_tv_name();
    if (!name || !name[0]) name = cast_tv_brand();
    if (!name || !name[0]) name = "TV";
    char shown[90];
    clip_text(shown, sizeof(shown), name, 20);
    text_at(shown, 8, 18, C_INK, F_S);
    WifiPhase phase = wifi_remote_phase();
    if (phase == WIFI_PHASE_READY) {
        text_right("Wi-Fi pronto", 232, 18, C_ACC, F_S);
        draw_pad();
        return;
    }
    text_right("Wi-Fi", 232, 18, C_DIM, F_S);
    if (phase == WIFI_PHASE_PIN) {
        fill_r(6, 33, 228, 82, 6, C_CARD);
        text_center("PIN que a TV mostra", 120, 47, C_ACC, F_L);
        fill_r(70, 60, 100, 24, 4, C_BG);
        draw_r(70, 60, 100, 24, 4, C_ACC);
        char pin[16];
        snprintf(pin, sizeof(pin), "%s_", wifi_remote_pin());
        text_center(pin, 120, 72, C_INK, F_L);
        text_center("OK envia  Espaço: IR  ` volta", 120, 100, C_DIM, F_S);
    } else if (phase == WIFI_PHASE_KEYGEN) {
        draw_panel("Gerando chave", "Só na 1ª vez (aguarde)", "` volta", C_ACC);
    } else if (phase == WIFI_PHASE_ALLOW) {
        draw_panel("Permita na TV", "A TV mostra um pedido na tela", "Espaço: OK por IR    ` volta", C_ACC);
    } else if (phase == WIFI_PHASE_DOWN) {
        draw_panel("Sem resposta", "A TV não respondeu pelo Wi-Fi", "G abre IR    ` volta", C_RED);
    } else if (phase == WIFI_PHASE_IR) {
        draw_panel("Só infravermelho", "Esta TV não tem controle Wi-Fi", "G abre IR    ` volta", C_INK);
    } else {
        draw_panel("Conectando", "Falando com a TV pelo Wi-Fi", "` volta", C_INK);
    }
}

static void draw_net() {
    paint_begin();
    if (!cast_active()) {
        top_bar("Rede");
        fill_r(6, 19, 228, 96, 6, C_CARD);
        text_center("Wi-Fi desligado", 120, 40, C_INK, F_L);
        text_center("OK liga e procura as redes", 120, 66, C_ACC, F_S);
        text_center("A TV e o aparelho precisam", 120, 86, C_DIM, F_S);
        text_center("estar na mesma rede", 120, 100, C_DIM, F_S);
        tab_bar(TAB_NET);
        paint_end();
        return;
    }
    CastView view = cast_view();
    const char* ssid = cast_ssid();
    if (!ssid) ssid = "";
    const char* note_text = cast_detail();
    if (!note_text) note_text = "";

    if (view == CAST_PAD) {
        top_bar("");
        draw_wifi_pad();
        tab_bar(TAB_NET);
        paint_end();
        return;
    }

    if (view == CAST_NETS) {
        top_bar("Redes Wi-Fi");
        if (cast_count() <= 0) {
            text_center(note_text[0] ? note_text : "Procurando redes", 120, 60, C_INK, F_S);
            int x = hint(8, 100, "R", "procura");
            hint(x, 100, "`", "desliga o Wi-Fi");
        } else {
            draw_net_rows();
            int x = hint(8, 100, "OK", "entra");
            x = hint(x, 100, "R", "procura");
            hint(x, 100, "`", "desliga");
        }
    } else if (view == CAST_JOIN) {
        top_bar("Wi-Fi");
        text_center("Entrando na rede", 120, 36, C_DIM, F_S);
        char shown[100];
        clip_text(shown, sizeof(shown), ssid[0] ? ssid : "...", 26);
        text_center(shown, 120, 58, C_INK, F_L);
        bar(16, 76, 208, 10, cast_progress(), C_ACC);
        int x = hint(8, 100, "W", "outras redes");
        hint(x, 100, "`", "volta");
    } else if (view == CAST_FAIL) {
        top_bar("Wi-Fi");
        text_center("Não conectou", 120, 34, C_RED, F_L);
        char shown[100];
        clip_text(shown, sizeof(shown), ssid, 34);
        text_center(shown, 120, 56, C_INK, F_S);
        text_center(note_text[0] ? note_text : "Confira a senha", 120, 74, C_DIM, F_S);
        int x = hint(8, 100, "OK", "tenta de novo");
        x = hint(x, 100, "W", "redes");
        hint(x, 100, "`", "volta");
    } else if (view == CAST_SEEK) {
        top_bar("TVs");
        draw_search_waves((int)((millis() / 280) % 4));
        int pct = cast_progress();
        if (pct < 0) pct = 100;
        text_center(note_text[0] ? note_text : "Procurando TVs", 120, 84, C_INK, F_S);
        bar(16, 98, 208, 8, pct, C_ACC);
    } else if (view == CAST_EMPTY) {
        top_bar("TVs");
        text_center("Nenhuma TV encontrada", 120, 34, C_INK, F_L);
        text_center("A TV precisa estar ligada e", 120, 58, C_DIM, F_S);
        text_center("na mesma rede Wi-Fi", 120, 72, C_DIM, F_S);
        int x = hint(8, 100, "R", "procura de novo");
        x = hint(x, 100, "W", "redes");
        hint(x, 100, "`", "volta");
    } else if (view == CAST_LIST) {
        top_bar(note_text[0] ? note_text : "TVs");
        draw_net_rows();
        int x = hint(8, 100, "OK", "abre");
        x = hint(x, 100, "R", "procura de novo");
        hint(x, 100, "`", "volta");
    } else if (view == CAST_TV) {
        char shown[90];
        clip_text(shown, sizeof(shown), cast_tv_name(), 22);
        top_bar(shown);
        draw_tv_actions(cast_sel());
    } else if (view == CAST_LINKS) {
        top_bar(cast_confirming() ? "Apagar?" : "Vídeos");
        draw_net_rows();
        if (cast_confirming()) {
            int x = hint(8, 100, "OK", "apaga");
            hint(x, 100, "`", "cancela");
        } else {
            int x = hint(8, 100, "OK", "envia");
            x = hint(x, 100, "X", "apaga");
            x = hint(x, 100, "E", "edita");
            hint(x, 100, "`", "volta");
        }
    } else if (view == CAST_KEY || view == CAST_URL || view == CAST_LABEL) {
        const char* title = "Senha do Wi-Fi";
        const char* under = ssid;
        const char* ok = "entra";
        if (view == CAST_URL) {
            title = cast_editing() ? "Trocar o link" : "Link do YouTube";
            under = "Endereço ou código do vídeo";
            ok = "segue";
        } else if (view == CAST_LABEL) {
            title = "Nome do vídeo";
            under = "Fica guardado no aparelho";
            ok = "salva";
        }
        top_bar(view == CAST_KEY ? "Wi-Fi" : "Vídeos");
        text_at(title, 8, 19, C_ACC, F_S);
        char shown[100];
        clip_text(shown, sizeof(shown), under, 36);
        text_at(shown, 8, 33, C_DIM, F_S);
        const char* field = cast_field();
        if (!field) field = "";
        int n = (int)strlen(field);
        const char* tail = n > 34 ? field + (n - 34) : field;
        char typed[40];
        snprintf(typed, sizeof(typed), "%s_", tail);
        fill_r(8, 50, 224, 24, 4, C_CARD);
        draw_r(8, 50, 224, 24, 4, C_ACC);
        text_at(typed, 14, 56, C_INK, F_S);
        if (view == CAST_URL) {
            if (!strcmp(note_text, "Link inválido")) text_at("Não achei um vídeo nesse link", 8, 80, C_RED, F_S);
            else text_at("exemplo: dQw4w9WgXcQ", 8, 80, C_DIM, F_S);
        }
        int x = hint(8, 100, "OK", ok);
        hint(x, 100, "`", "volta");
    } else {
        char shown[90];
        clip_text(shown, sizeof(shown), cast_tv_name(), 22);
        top_bar(shown);
        fill_r(6, 19, 228, 96, 6, C_CARD);
        text_center(note_text[0] ? note_text : "Enviado", 120, 40, C_INK, F_L);
        text_center("Se a TV pedir para confirmar,", 120, 68, C_DIM, F_S);
        text_center("aperte Espaço: OK por IR", 120, 84, C_ACC, F_S);
        text_center("` volta", 120, 100, C_DIM, F_S);
    }
    tab_bar(TAB_NET);
    paint_end();
}
static uint32_t hex_le(const char* text) {
    uint32_t byte[4] = {0, 0, 0, 0};
    int n = 0;
    const char* p = text;
    while (*p && n < 4) {
        while (*p == ' ') ++p;
        if (!*p) break;
        char* end = nullptr;
        byte[n++] = strtoul(p, &end, 16);
        if (end == p) break;
        p = end;
    }
    return byte[0] | (byte[1] << 8) | (byte[2] << 16) | (byte[3] << 24);
}

static int alias_of(const char* name) {
    char n[24];
    int j = 0;
    for (int i = 0; name[i] && j < (int)sizeof(n) - 1; ++i) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == ' ') c = '_';
        n[j++] = c;
    }
    n[j] = 0;
    if (!strcmp(n, "mute")) return KEY_MUTE;
    if (!strcmp(n, "vol_up") || !strcmp(n, "volume_up")) return KEY_VOL_UP;
    if (!strcmp(n, "vol_dn") || !strcmp(n, "vol_down") || !strcmp(n, "volume_down")) return KEY_VOL_DOWN;
    if (!strcmp(n, "power") || !strcmp(n, "standby")) return KEY_POWER;
    if (!strcmp(n, "ch_next") || !strcmp(n, "ch_up") || !strcmp(n, "channel_up")) return KEY_CH_UP;
    if (!strcmp(n, "ch_prev") || !strcmp(n, "ch_down") || !strcmp(n, "channel_down")) return KEY_CH_DOWN;
    if (!strcmp(n, "source") || !strcmp(n, "sources") || !strcmp(n, "input")) return KEY_SOURCE;
    if (!strcmp(n, "ok") || !strcmp(n, "enter") || !strcmp(n, "select")) return KEY_OK;
    if (!strcmp(n, "up")) return KEY_UP;
    if (!strcmp(n, "down")) return KEY_DOWN;
    if (!strcmp(n, "left")) return KEY_LEFT;
    if (!strcmp(n, "right")) return KEY_RIGHT;
    if (!strcmp(n, "back") || !strcmp(n, "return") || !strcmp(n, "exit")) return KEY_BACK;
    if (!strcmp(n, "menu") || !strcmp(n, "home")) return KEY_MENU;
    return -1;
}

static bool map_proto(const char* proto, uint8_t* id, uint8_t* bits) {
    if (!strcmp(proto, "NEC")) { *id = PROTO_NEC; *bits = 32; return true; }
    if (!strcmp(proto, "NECext")) { *id = PROTO_NECEXT; *bits = 32; return true; }
    if (!strcmp(proto, "Samsung32")) { *id = PROTO_SAMSUNG; *bits = 32; return true; }
    if (!strcmp(proto, "SIRC")) { *id = PROTO_SONY; *bits = 12; return true; }
    if (!strcmp(proto, "SIRC15")) { *id = PROTO_SONY; *bits = 15; return true; }
    if (!strcmp(proto, "SIRC20")) { *id = PROTO_SONY; *bits = 20; return true; }
    if (!strcmp(proto, "RC5") || !strcmp(proto, "RC5X")) { *id = PROTO_RC5; *bits = 13; return true; }
    if (!strcmp(proto, "RC6")) { *id = PROTO_RC6; *bits = 20; return true; }
    if (!strcmp(proto, "Kaseikyo")) { *id = PROTO_KASEIKYO; *bits = 48; return true; }
    if (!strcmp(proto, "RCA")) { *id = PROTO_RCA; *bits = 24; return true; }
    if (!strcmp(proto, "JVC")) { *id = PROTO_JVC; *bits = 16; return true; }
    if (!strcmp(proto, "Pioneer")) { *id = PROTO_PIONEER; *bits = 64; return true; }
    if (!strcmp(proto, "Sharp")) { *id = PROTO_SHARP; *bits = 15; return true; }
    return false;
}

static const char* proto_label(uint8_t id) {
    switch (id) {
        case PROTO_NEC: return "NEC";
        case PROTO_NECEXT: return "NECEXT";
        case PROTO_SAMSUNG: return "SAMSUNG";
        case PROTO_SONY: return "SIRC";
        case PROTO_RC5: return "RC5";
        case PROTO_RC6: return "RC6";
        case PROTO_KASEIKYO: return "KASEIKYO";
        case PROTO_RCA: return "RCA";
        case PROTO_JVC: return "JVC";
        case PROTO_PIONEER: return "PIONEER";
        case PROTO_SHARP: return "SHARP";
        default: return "IR";
    }
}

struct Walk {
    int index;
    int seen;
    bool want_send;
    bool want_save;
    int save_raw_index;
    IrKey keys[KEY_COUNT];
    int parsed;
    uint8_t label_proto;
    bool sent;
    uint16_t raw[120];
    uint8_t raw_n;
    uint16_t raw_hz;
    bool got_raw;
};

static void walk_file(const char* path, Walk* walk, bool list_only) {
    File file = SD.open(path, FILE_READ);
    if (!file) return;
    char name[24] = "";
    char type[12] = "";
    char proto[16] = "";
    char address[24] = "";
    char command[24] = "";
    int freq = 38000;
    bool in_sig = false;

    auto flush = [&]() {
        if (!in_sig || !name[0]) return;
        bool parsed = strcmp(type, "parsed") == 0;
        if (list_only && sig_n < kSigMax) {
            strncpy(sig_name[sig_n], name, sizeof(sig_name[0]) - 1);
            sig_name[sig_n][sizeof(sig_name[0]) - 1] = 0;
            sig_raw[sig_n] = parsed ? 0 : 1;
            sig_n++;
        }
        if (walk && walk->seen == walk->index && walk->want_send) {
            if (parsed) {
                uint8_t id = 0, bits = 0;
                if (map_proto(proto, &id, &bits)) {
                    IrKey key = {};
                    key.proto = id;
                    key.bits = bits;
                    key.address = hex_le(address);
                    key.command = (uint16_t)(hex_le(command) & 0xFFFF);
                    ir_send(key);
                    walk->sent = true;
                }
            }
        }
        if (walk && walk->want_save && parsed) {
            int slot = alias_of(name);
            uint8_t id = 0, bits = 0;
            if (slot >= 0 && map_proto(proto, &id, &bits) && walk->keys[slot].proto == PROTO_NONE) {
                walk->keys[slot].proto = id;
                walk->keys[slot].bits = bits;
                walk->keys[slot].address = hex_le(address);
                walk->keys[slot].command = (uint16_t)(hex_le(command) & 0xFFFF);
                walk->parsed++;
                walk->label_proto = id;
            }
        }
        if (walk) walk->seen++;
        name[0] = type[0] = proto[0] = address[0] = command[0] = 0;
        freq = 38000;
    };

    static char line[1400];
    while (file.available()) {
        int n = 0;
        while (file.available()) {
            char c = (char)file.read();
            if (c == '\n' || c == '\r') break;
            if (n < (int)sizeof(line) - 1) line[n++] = c;
        }
        line[n] = 0;
        if (!strncmp(line, "name:", 5)) {
            flush();
            in_sig = true;
            strncpy(name, line + 5, sizeof(name) - 1);
            while (name[0] == ' ') memmove(name, name + 1, strlen(name));
        } else if (!strncmp(line, "type:", 5)) {
            strncpy(type, line + 6, sizeof(type) - 1);
            while (type[0] == ' ') memmove(type, type + 1, strlen(type));
        } else if (!strncmp(line, "protocol:", 9)) {
            strncpy(proto, line + 9, sizeof(proto) - 1);
            while (proto[0] == ' ') memmove(proto, proto + 1, strlen(proto));
        } else if (!strncmp(line, "address:", 8)) {
            strncpy(address, line + 8, sizeof(address) - 1);
        } else if (!strncmp(line, "command:", 8)) {
            strncpy(command, line + 8, sizeof(command) - 1);
        } else if (!strncmp(line, "frequency:", 10)) {
            freq = atoi(line + 10);
        } else if (!strncmp(line, "data:", 5) && walk && walk->want_send && walk->seen == walk->index && strcmp(type, "parsed") != 0) {
            uint16_t buf[160];
            int count = 0;
            char* p = line + 5;
            while (*p && count < 160) {
                while (*p == ' ') ++p;
                if (!*p) break;
                buf[count++] = (uint16_t)atoi(p);
                while (*p && *p != ' ') ++p;
            }
            // El resto de la linea ya se leyo; data de Flipper cabe en una linea larga.
            if (count >= 2) {
                uint16_t khz = freq > 1000 ? (uint16_t)(freq / 1000) : (uint16_t)freq;
                ir_send_raw(buf, (uint16_t)count, khz ? khz : 38);
                walk->sent = true;
            }
        } else if (!strncmp(line, "data:", 5) && walk && walk->want_save && walk->seen == walk->save_raw_index && strcmp(type, "parsed") != 0) {
            char* p = line + 5;
            walk->raw_n = 0;
            walk->raw_hz = freq > 1000 ? (uint16_t)(freq / 1000) : (uint16_t)freq;
            while (*p && walk->raw_n < kRawMax) {
                while (*p == ' ') ++p;
                if (!*p) break;
                walk->raw[walk->raw_n++] = (uint16_t)atoi(p);
                while (*p && *p != ' ') ++p;
            }
            walk->got_raw = walk->raw_n >= 2;
        }
    }
    flush();
    file.close();
}

static void load_sig_names() {
    sig_n = 0;
    walk_file(sig_path, nullptr, true);
}

static void scan_sd() {
    file_n = 0;
    if (strcmp(storage_status(), "SD+NVS") != 0) {
        set_note("Sem cartão SD");
        return;
    }
    File root = SD.open("/ir");
    if (!root) {
        set_note("Sem a pasta /ir no cartão");
        return;
    }
    File entry = root.openNextFile();
    while (entry && file_n < kFileMax) {
        const char* raw = entry.name();
        const char* base = raw;
        for (const char* p = raw; *p; ++p) if (*p == '/') base = p + 1;
        if (entry.isDirectory()) {
            char child[64];
            snprintf(child, sizeof(child), "/ir/%s", base);
            File sub = SD.open(child);
            if (sub) {
                File inner = sub.openNextFile();
                while (inner && file_n < kFileMax) {
                    const char* iname = inner.name();
                    const char* ibase = iname;
                    for (const char* p = iname; *p; ++p) if (*p == '/') ibase = p + 1;
                    int len = (int)strlen(ibase);
                    if (!inner.isDirectory() && len > 3 && !strcasecmp(ibase + len - 3, ".ir")) {
                        snprintf(file_path[file_n], 64, "/ir/%s/%s", base, ibase);
                        strncpy(file_name[file_n], ibase, 21);
                        file_name[file_n][21] = 0;
                        file_n++;
                    }
                    inner.close();
                    inner = sub.openNextFile();
                }
                sub.close();
            }
        } else {
            int len = (int)strlen(base);
            if (len > 3 && !strcasecmp(base + len - 3, ".ir")) {
                snprintf(file_path[file_n], 64, "/ir/%s", base);
                strncpy(file_name[file_n], base, 21);
                file_name[file_n][21] = 0;
                file_n++;
            }
        }
        entry.close();
        entry = root.openNextFile();
    }
    root.close();
    if (file_n == 0) set_note("Nenhum arquivo .ir");
}

static void save_current_file() {
    Walk walk = {};
    walk.want_save = true;
    walk.save_raw_index = list_sel;
    walk.index = -1;
    walk_file(sig_path, &walk, false);
    const char* base = file_name[0];
    for (int i = 0; i < file_n; ++i) {
        if (!strcmp(file_path[i], sig_path)) base = file_name[i];
    }
    char title[kFavName];
    strncpy(title, base, sizeof(title) - 1);
    title[sizeof(title) - 1] = 0;
    char* dot = strrchr(title, '.');
    if (dot) *dot = 0;
    bool ok = false;
    if (walk.parsed > 0) {
        ok = storage_add_custom(title, title, proto_label(walk.label_proto), walk.keys);
    } else if (walk.got_raw) {
        ok = storage_add_raw(title, walk.raw, walk.raw_n, walk.raw_hz);
    }
    if (ok) {
        set_note("Salvo");
        blip(1040, 28);
    } else {
        set_note(walk.parsed == 0 && !walk.got_raw ? "Sem códigos no arquivo" : "Lista de salvos cheia");
        blip(220, 30);
    }
}

// ---- What each screen does with a key ----

static void move_list(int dir, int count) {
    if (count <= 0) return;
    int next = list_sel + dir;
    if (next < 0) next = count - 1;
    if (next >= count) next = 0;
    if (next != list_sel) {
        list_sel = next;
        dirty = true;
    }
}

static void back_to_more() {
    screen = SCR_MORE;
    list_sel = more_sel;
    auto_on = false;
    dirty = true;
}

static int tab_now() {
    switch (screen) {
        case SCR_REMOTE: return TAB_REMOTE;
        case SCR_SWEEP: return TAB_SWEEP;
        case SCR_NET: return TAB_NET;
        case SCR_NAME: return name_back == SCR_SWEEP ? TAB_SWEEP : TAB_REMOTE;
        case SCR_POWER: return TAB_BLAST;
        case SCR_AC: return TAB_AC;
        default: return TAB_MORE;
    }
}

// Digits belong to a text field while one is open.
static bool typing_now() {
    if (screen == SCR_NAME) return true;
    if (screen != SCR_NET || !cast_active()) return false;
    if (cast_typing()) return true;
    return cast_view() == CAST_PAD && wifi_remote_phase() == WIFI_PHASE_PIN;
}

static void switch_tab(int tab) {
    auto_on = false;
    blast_on = false;
    if (tab == TAB_REMOTE) {
        screen = SCR_REMOTE;
    } else if (tab == TAB_SWEEP) {
        ensure_sweep();
        screen = SCR_SWEEP;
    } else if (tab == TAB_BLAST) {
        blast_i = 0;
        blast_code[0] = 0;
        build_blast();
        screen = SCR_POWER;
    } else if (tab == TAB_AC) {
        ac_auto = false;
        ac_load();
        screen = SCR_AC;
    } else if (tab == TAB_NET) {
        screen = SCR_NET;
    } else {
        screen = SCR_MORE;
        list_sel = more_sel;
    }
    dirty = true;
    blip(1400, 15);
}

static void ask_name(Screen from) {
    strncpy(name_buf, remote_title(), sizeof(name_buf) - 1);
    name_buf[sizeof(name_buf) - 1] = 0;
    name_back = from;
    screen = SCR_NAME;
    dirty = true;
    blip(1500, 14);
}

static void handle_remote(const Input& in) {
    bool pad = tv_chosen() && !remote_is_raw();
    if (pad && (in.vol_up || in.vol_down)) {
        if (!vol_armed || millis() >= vol_at) {
            send_id(in.vol_up ? KEY_VOL_UP : KEY_VOL_DOWN);
            vol_at = millis() + (vol_armed ? 110 : 280);
            vol_armed = true;
        }
    } else {
        vol_armed = false;
    }
    if (!in.edge || !tv_chosen()) return;
    if (remote_is_raw()) {
        if (in.enter || in.space) {
            const Favorite* fav = storage_at(rem_fav);
            if (fav && fav->raw_count >= 2) {
                ir_send_raw(fav->raw, fav->raw_count, fav->raw_hz);
                blip(1700, 16);
            }
        }
        return;
    }
    if (has_char(in, 's')) {
        ask_name(SCR_REMOTE);
        return;
    }
    int key = in.space ? KEY_OK : pad_key(in);
    if (key >= 0) send_id(key);
}

static void handle_sweep(const Input& in) {
    if (in.edge && has_char(in, 't')) {
        if (probe == KEY_POWER) probe = KEY_MUTE;
        else if (probe == KEY_MUTE) probe = KEY_VOL_UP;
        else probe = KEY_POWER;
        ensure_sweep();
        dirty = true;
    }
    if (in.edge && (in.left || in.up)) {
        auto_on = false;
        int prev = find_probe(sweep_i < 0 ? 0 : sweep_i, -1);
        if (prev >= 0) sweep_i = prev;
        dirty = true;
    } else if (in.edge && (in.right || in.down)) {
        auto_on = false;
        int next = find_probe(sweep_i < 0 ? -1 : sweep_i, 1);
        if (next >= 0) sweep_i = next;
        dirty = true;
    }
    if (in.edge && has_char(in, 'a')) {
        auto_on = !auto_on;
        auto_at = millis();
        dirty = true;
        if (auto_on) fire_current();
    }
    if (in.edge && (in.enter || in.space)) {
        auto_on = false;
        fire_current();
    }
    if (in.edge && has_char(in, 'g') && sweep_i >= 0 && sweep_i < kBrandCount) {
        auto_on = false;
        open_catalog(sweep_i);
        blip(1500, 16);
        return;
    }
    if (in.edge && has_char(in, 's') && sweep_i >= 0 && sweep_i < kBrandCount) {
        auto_on = false;
        use_catalog(sweep_i);
        ask_name(SCR_SWEEP);
        return;
    }
    if (auto_on && millis() - auto_at >= auto_gap()) {
        auto_at = millis();
        int next = find_probe(sweep_i < 0 ? -1 : sweep_i, 1);
        if (next >= 0) sweep_i = next;
        fire_current();
    }
}

static void handle_power(const Input& in) {
    if (in.edge && (in.esc || in.del)) {
        if (blast_on) {
            blast_on = false;
            dirty = true;
            blip(980, 18);
        }
        return;
    }
    if (in.edge && (in.enter || in.space)) {
        if (blast_on) {
            blast_on = false;
            dirty = true;
            blip(980, 18);
        } else {
            build_blast();
            blast_i = 0;
            blast_code[0] = 0;
            blast_on = blast_n > 0;
            dirty = true;
            blip(1800, 16);
        }
    }
    if (blast_on) blast_step();
}

static void type_name(const Input& in) {
    if (in.del && name_buf[0]) {
        name_buf[strlen(name_buf) - 1] = 0;
        dirty = true;
        return;
    }
    if (in.enter) {
        bool ok = false;
        if (rem_fav >= 0) {
            const Favorite* fav = storage_at(rem_fav);
            if (fav && fav->kind == FAV_CUSTOM) ok = storage_add_custom(name_buf, fav->brand, fav->proto_name, fav->key);
            else if (fav && fav->kind == FAV_CATALOG) ok = storage_add_catalog(name_buf, fav->catalog);
            else if (fav && fav->kind == FAV_RAW) ok = storage_add_raw(name_buf, fav->raw, fav->raw_count, fav->raw_hz);
        } else {
            ok = storage_add_catalog(name_buf, rem_brand);
        }
        set_note(ok ? "Salvo" : "Lista de salvos cheia");
        if (ok) blip(1040, 28);
        screen = name_back;
        dirty = true;
        return;
    }
    for (int i = 0; i < in.nch && (int)strlen(name_buf) < kFavName - 1; ++i) {
        char c = in.ch[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-') {
            int n = (int)strlen(name_buf);
            name_buf[n] = c;
            name_buf[n + 1] = 0;
            dirty = true;
        }
    }
}

static void handle_more(const Input& in) {
    if (!in.edge) return;
    if (in.up || in.down) {
        move_list(in.down ? 1 : -1, kMoreN);
        more_sel = list_sel;
        return;
    }
    if (!(in.enter || in.space)) return;
    more_sel = list_sel;
    switch (list_sel) {
        case MORE_FAVS: go(SCR_FAVS); break;
        case MORE_BRANDS: go(SCR_BRANDS); break;
        case MORE_REGION:
            first_run = false;
            screen = SCR_REGION;
            list_sel = region_index(storage_region());
            dirty = true;
            break;
        case MORE_SOUND:
            storage_set_sound(!storage_sound());
            if (storage_sound()) blip(1400, 18);
            dirty = true;
            break;
        default:
            help_top = 0;
            go(SCR_HELP);
            break;
    }
}

// Removing a favorite moves the ones after it up one place.
static void drop_fav(int index) {
    if (!storage_remove(index)) return;
    if (rem_fav == index) {
        forget_tv();
    } else if (rem_fav > index) {
        rem_fav--;
        storage_set_last(2, (uint8_t)rem_fav);
    }
    if (list_sel >= storage_count() && list_sel > 0) list_sel--;
    dirty = true;
    blip(400, 20);
}

static int ir_for_brand(const char* brand) {
    if (!brand || !brand[0]) return -1;
    for (int i = 0; i < kBrandCount; ++i) {
        if (!strcasecmp(kBrands[i].name, brand)) return i;
    }
    return -1;
}

static void enter_net() {
    cast_enter();
    blip(1400, 16);
    dirty = true;
}

static void leave_net() {
    cast_leave();
    set_note("Wi-Fi desligado");
}

// OK by infrared, for a prompt the TV shows before the Wi-Fi remote is allowed.
static void net_ir_ok() {
    int index = ir_for_brand(cast_tv_brand());
    if (index < 0) {
        set_note("Sem controle IR desta marca");
        blip(220, 30);
        return;
    }
    ir_send(kBrands[index].key[KEY_OK]);
    set_note("OK por infravermelho");
    blip(1700, 16);
}

// The infrared remote of the brand of the TV found on the network.
static void net_open_remote() {
    int index = ir_for_brand(cast_tv_brand());
    if (cast_view() == CAST_PAD) cast_back();
    if (index < 0) {
        go(SCR_BRANDS);
        set_note("Escolha a marca IR");
        blip(1400, 16);
        return;
    }
    open_catalog(index);
}

static void send_wifi_key(int key, bool quiet) {
    press(key);
    if (wifi_remote_send(key)) {
        blip(1700, 12);
        return;
    }
    if (!quiet) set_note("Tecla não enviada");
    blip(220, 20);
}

static void handle_wifi_pad(const Input& in) {
    // Keys go out in the background. This is the late answer for one that failed.
    if (wifi_remote_failed()) {
        set_note("Sem resposta da TV");
        blip(220, 20);
    }
    char wmsg[36];
    if (wifi_remote_take_notice(wmsg, sizeof(wmsg))) {
        set_note(wmsg);
        blip(220, 20);
    }
    WifiPhase phase = wifi_remote_phase();
    bool ready = phase == WIFI_PHASE_READY;
    if (ready && (in.vol_up || in.vol_down)) {
        if (!vol_armed || millis() >= vol_at) {
            send_wifi_key(in.vol_up ? KEY_VOL_UP : KEY_VOL_DOWN, vol_armed);
            vol_at = millis() + (vol_armed ? 110 : 280);
            vol_armed = true;
        }
    } else {
        vol_armed = false;
    }
    if (!in.edge) return;
    if (in.esc || (in.del && phase != WIFI_PHASE_PIN)) {
        cast_back();
        return;
    }
    if (phase == WIFI_PHASE_PIN) {
        if (in.space) {
            net_ir_ok();
            return;
        }
        if (in.del) {
            wifi_remote_backspace();
            dirty = true;
            return;
        }
        if (in.enter) {
            set_note(wifi_remote_submit_pin() ? "PIN enviado" : "Confira o PIN");
            return;
        }
        for (int i = 0; i < in.nch; ++i) wifi_remote_type(in.ch[i]);
        dirty = true;
        return;
    }
    if (has_char(in, 'g')) {
        net_open_remote();
        return;
    }
    if (in.space) {
        net_ir_ok();
        return;
    }
    if (!ready) return;
    int key = pad_key(in);
    if (key >= 0) send_wifi_key(key, false);
}

static void handle_net(const Input& in) {
    if (!cast_active()) {
        if (in.edge && (in.enter || in.space)) enter_net();
        return;
    }
    if (cast_view() == CAST_PAD) {
        handle_wifi_pad(in);
        return;
    }
    if (cast_typing()) {
        if (!in.edge) return;
        if (in.esc) {
            cast_back();
            return;
        }
        if (in.del) {
            cast_backspace();
            return;
        }
        if (in.enter) {
            cast_accept();
            return;
        }
        if (in.space) cast_type(' ');
        for (int i = 0; i < in.nch; ++i) cast_type(in.ch[i]);
        return;
    }
    if (!in.edge) return;
    CastView view = cast_view();
    bool on_set = view == CAST_TV || view == CAST_SENT;
    if (in.space && on_set) {
        net_ir_ok();
        return;
    }
    if (has_char(in, 'w')) {
        if (wifi_remote_keygen_busy()) set_note("Gerando chave, aguarde");
        else cast_ask_wifi();
        return;
    }
    if (has_char(in, 'r')) {
        if (wifi_remote_keygen_busy()) set_note("Gerando chave, aguarde");
        else cast_retry();
        return;
    }
    if (has_char(in, 'g') && (view == CAST_TV || view == CAST_LINKS || view == CAST_LIST || view == CAST_SENT)) {
        net_open_remote();
        return;
    }
    if (view == CAST_LINKS && cast_confirming()) {
        if (in.enter) {
            cast_drop();
            return;
        }
        cast_cancel_drop();
        if (!(in.up || in.down)) return;
    }
    if (view == CAST_LINKS && has_char(in, 'x')) {
        cast_arm_drop();
        return;
    }
    if (view == CAST_LINKS && has_char(in, 'e')) {
        cast_edit();
        return;
    }
    if (in.esc || in.del) {
        if (!cast_back()) leave_net();
        return;
    }
    if (view == CAST_TV && (in.left || in.right || in.up || in.down)) {
        cast_move_xy(in.right ? 1 : (in.left ? -1 : 0), in.down ? 1 : (in.up ? -1 : 0));
        return;
    }
    if (in.up) {
        cast_move(-1);
        return;
    }
    if (in.down) {
        cast_move(1);
        return;
    }
    if (in.enter || (in.space && !on_set)) {
        if (view == CAST_EMPTY && wifi_remote_keygen_busy()) {
            set_note("Gerando chave, aguarde");
            return;
        }
        if (cast_accept() == CAST_OPEN_IR) net_open_remote();
    }
}

static void draw_current() {
    switch (screen) {
        case SCR_BOOT: draw_boot(); break;
        case SCR_REGION: draw_list("Região", kRegionN, region_label, region_sub, "", hints_region); break;
        case SCR_REMOTE: draw_remote(); break;
        case SCR_SWEEP: draw_sweep(); break;
        case SCR_NET: draw_net(); break;
        case SCR_MORE: draw_list("Mais", kMoreN, more_label, more_sub, "", hints_more); break;
        case SCR_POWER: draw_power(); break;
        case SCR_AC: draw_ac(); break;
        case SCR_NAME: draw_name(); break;
        case SCR_FAVS: draw_list("Salvos", storage_count(), fav_label, fav_sub, "Nenhuma TV salva ainda", hints_favs); break;
        case SCR_BRANDS: draw_list("Marcas", here_count(), here_label, here_sub, "Nenhuma marca nesta região", hints_brands); break;
        case SCR_SD: draw_list("Cartão SD", file_n, file_label, nullptr, "Nenhum arquivo .ir em /ir", hints_sd); break;
        case SCR_SIGS: draw_list("Arquivo", sig_n, sig_label, sig_sub, "Arquivo sem sinais", hints_sigs); break;
        case SCR_HELP: draw_help(); break;
    }
}

void ui_begin() {
    C_BG = M5Cardputer.Display.color565(16, 24, 32);
    C_CARD = M5Cardputer.Display.color565(34, 48, 60);
    C_LINE = M5Cardputer.Display.color565(52, 72, 90);
    C_INK = M5Cardputer.Display.color565(242, 244, 247);
    C_DIM = M5Cardputer.Display.color565(159, 179, 200);
    C_ACC = M5Cardputer.Display.color565(88, 196, 220);
    C_RED = M5Cardputer.Display.color565(229, 72, 77);
    canvas.setColorDepth(16);
    canvas_ok = canvas.createSprite(240, 135);
    load_last_tv();
    boot_at = millis();
    dirty = true;
}

void ui_loop() {
    Input in;
    poll(in);
    if (in.edge && in.ctrl && has_char(in, 'm')) {
        storage_set_sound(!storage_sound());
        set_note(storage_sound() ? "Som ligado" : "Som desligado");
        if (storage_sound()) blip(1400, 18);
        return;
    }
    // 1 to 6 change the tab outside text fields; Tab changes the tab from anywhere.
    if (in.edge && screen != SCR_BOOT) {
        int tab = -1;
        if (!typing_now()) {
            if (has_char(in, '1')) tab = TAB_REMOTE;
            else if (has_char(in, '2')) tab = TAB_SWEEP;
            else if (has_char(in, '3')) tab = TAB_BLAST;
            else if (has_char(in, '4')) tab = TAB_AC;
            else if (has_char(in, '5')) tab = TAB_NET;
            else if (has_char(in, '6')) tab = TAB_MORE;
        }
        if (tab < 0 && in.tab && screen != SCR_NAME) tab = (tab_now() + 1) % TAB_COUNT;
        if (tab >= 0) {
            switch_tab(tab);
            return;
        }
    }
    switch (screen) {
        case SCR_BOOT:
            if (in.edge || millis() - boot_at >= 1800) {
                // No region yet means a first start: ask once, then the remote.
                first_run = storage_region() == 0;
                if (first_run) {
                    screen = SCR_REGION;
                    list_sel = 0;  // Brasil
                } else {
                    screen = SCR_REMOTE;
                }
            }
            dirty = true;
            break;
        case SCR_REGION:
            if (in.edge && (in.esc || in.del)) {
                if (first_run) go(SCR_REMOTE);
                else back_to_more();
                first_run = false;
            } else if (in.edge && (in.up || in.down)) {
                move_list(in.down ? 1 : -1, kRegionN);
            } else if (in.edge && (in.enter || in.space)) {
                storage_set_region(kRegionBit[list_sel]);
                sweep_i = -1;
                if (first_run) go(SCR_REMOTE);
                else back_to_more();
                first_run = false;
            }
            break;
        case SCR_REMOTE: handle_remote(in); break;
        case SCR_SWEEP: handle_sweep(in); break;
        case SCR_NET: handle_net(in); break;
        case SCR_MORE: handle_more(in); break;
        case SCR_POWER: handle_power(in); break;
        case SCR_AC: handle_ac(in); break;
        case SCR_NAME:
            if (in.edge && in.esc) {
                screen = name_back;
                dirty = true;
            } else if (in.edge) {
                type_name(in);
            }
            break;
        case SCR_FAVS:
            if (in.edge && in.esc) back_to_more();
            else if (in.edge && in.del && storage_count() > 0) drop_fav(list_sel);
            else if (in.edge && in.del) back_to_more();
            else if (in.edge && (in.up || in.down)) move_list(in.down ? 1 : -1, storage_count());
            else if (in.edge && in.enter && storage_count() > 0) open_fav(list_sel);
            break;
        case SCR_BRANDS:
            if (in.edge && (in.esc || in.del)) back_to_more();
            else if (in.edge && has_char(in, 'd')) {
                scan_sd();
                go(SCR_SD);
            } else if (in.edge && (in.up || in.down)) move_list(in.down ? 1 : -1, here_count());
            else if (in.edge && in.enter && here_count() > 0) open_catalog(here_at(list_sel));
            break;
        case SCR_SD:
            if (in.edge && (in.esc || in.del)) go(SCR_BRANDS);
            else if (in.edge && (in.up || in.down)) move_list(in.down ? 1 : -1, file_n);
            else if (in.edge && in.enter && file_n > 0) {
                strncpy(sig_path, file_path[list_sel], sizeof(sig_path) - 1);
                load_sig_names();
                go(SCR_SIGS);
            }
            break;
        case SCR_SIGS:
            if (in.edge && (in.esc || in.del)) go(SCR_SD);
            else if (in.edge && (in.up || in.down)) move_list(in.down ? 1 : -1, sig_n);
            else if (in.edge && in.enter && sig_n > 0) {
                Walk walk = {};
                walk.want_send = true;
                walk.index = list_sel;
                walk_file(sig_path, &walk, false);
                blip(walk.sent ? 1700 : 220, walk.sent ? 16 : 30);
                if (!walk.sent) set_note("Não enviado");
            } else if (in.edge && has_char(in, 's')) save_current_file();
            break;
        case SCR_HELP:
            if (in.edge && (in.esc || in.del)) {
                back_to_more();
            } else if (in.edge && in.down && help_top + kHelpRows < kHelpN) {
                help_top += 3;
                dirty = true;
            } else if (in.edge && in.up && help_top > 0) {
                help_top -= 3;
                dirty = true;
            }
            break;
    }
    if (note[0] && millis() > note_until) {
        note[0] = 0;
        dirty = true;
    }
    if (lit_key >= 0 && millis() - lit_at >= 170) {
        lit_key = -1;
        dirty = true;
    }
    if (cast_active()) {
        cast_poll();
        if (screen == SCR_NET) {
            if (cast_take_touch()) dirty = true;
            int pct = cast_progress();
            static int shown = -1000;
            static CastView shown_view = CAST_NETS;
            CastView view = cast_view();
            if (view != shown_view) {
                shown_view = view;
                shown = -1000;
                dirty = true;
            }
            if (view == CAST_SEEK) {
                static uint32_t waved = 0;
                if (millis() - waved > 120) {
                    waved = millis();
                    dirty = true;
                }
            } else if (pct >= 0 && pct / 8 != shown) {
                shown = pct / 8;
                dirty = true;
            }
        }
    }
    if (screen == SCR_SWEEP && (auto_on || (shot_at && millis() - shot_at < 480))) {
        static uint32_t painted = 0;
        if (millis() - painted > 80) {
            painted = millis();
            dirty = true;
        }
    }
    if (dirty) {
        draw_current();
        dirty = false;
    }
    delay(8);
}
