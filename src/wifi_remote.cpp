#include "wifi_remote.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <errno.h>
#include <fcntl.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <mbedtls/base64.h>
#include <mbedtls/bignum.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/md.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/version.h>
#include <mbedtls/x509_crt.h>

#include <atomic>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ir_database.h"
#include "net_worker.h"

// Local TV remotes. Button names are the published ones for each brand.
// Samsung and LG speak WebSocket. Sony, Roku, Panasonic and Philips speak HTTP.
// Android TV / Google TV speak TLS + protobuf (Remote v2, ports 6467 / 6466).
// The Allow / PIN step is theirs. This device only keeps the token/cert they use.
//
// Two tasks meet in this file. The Arduino loop calls the wifi_remote_*
// functions: it owns the PIN field and hands out a session number each time
// a remote is opened or closed. Everything that talks to the TV (sockets,
// buffers, the stored token) runs on the network worker. They share g_state,
// g_resolved_kind, the key counter and the two flags below it, and nothing else.

enum Kind : uint8_t {
    KIND_NONE = 0,
    KIND_SAMSUNG,
    KIND_LG,
    KIND_SONY,
    KIND_ROKU,
    KIND_PANASONIC,
    KIND_PHILIPS,
    KIND_ANDROIDTV,
    KIND_AUTO_ROKU_ATV,
};

static constexpr char kNv[] = "metatvkey";
static constexpr char kAtvCertKey[] = "atvcrt";
static constexpr char kAtvPrivKey[] = "atvkey";

// Shared. g_state is the session number (upper 24 bits) and its phase.
static std::atomic<uint32_t> g_state{WIFI_PHASE_OFF};
static std::atomic<uint8_t> g_resolved_kind{KIND_NONE};
static std::atomic<bool> g_changed{false};
static std::atomic<bool> g_key_failed{false};
static std::atomic<int> g_keys_waiting{0};

static portMUX_TYPE g_notice_mux = portMUX_INITIALIZER_UNLOCKED;
static char g_notice[36] = "";
static uint32_t g_notice_session = 0;
static std::atomic<bool> g_notice_ready{false};
static std::atomic<bool> g_keygen_busy{false};

// Arduino loop only.
static uint32_t g_ui_session = 0;
static uint8_t g_ui_kind = 0;
static char g_pin[10];

// Network worker only.
static uint32_t g_session = 0;
static Kind g_kind = KIND_NONE;
static char g_ip[16];
static char g_secret[180];
static char g_tx[640];
static char g_rx[512];
static char g_path[240];
static bool g_ptr_asked = false;
static bool g_reopen = false;
static bool g_reopen_used = false;
static char* g_atv_cert = nullptr;
static char* g_atv_key = nullptr;
static uint32_t g_atv_err_count = 0;

struct OpenArg {
    uint32_t session;
    uint8_t kind;
    char ip[16];
};

struct KeyArg {
    uint32_t session;
    uint8_t key;
};

struct PinArg {
    uint32_t session;
    char pin[10];
};

static WiFiClient g_plain;
static WiFiClient g_plain2;
static WiFiClientSecure g_sec;
static WiFiClientSecure g_sec2;
static WiFiClient* g_ctl = nullptr;
static WiFiClient* g_btn = nullptr;

static void copy_cap(char* dst, int cap, const char* src) {
    if (!dst || cap <= 0) return;
    if (!src) src = "";
    int i = 0;
    for (; src[i] && i < cap - 1; ++i) dst[i] = src[i];
    dst[i] = 0;
}

static WifiPhase phase_now() { return (WifiPhase)(g_state.load() & 0xFF); }

// Worker: false once the loop closed this remote or opened another one.
static bool current() { return (g_state.load() >> 8) == g_session; }

// Worker: the phase only moves while the session is still the one on screen,
// so a slow reply from a TV the user already left cannot change the display.
static void set_phase(WifiPhase phase) {
    uint32_t seen = g_state.load();
    while ((seen >> 8) == g_session) {
        if ((seen & 0xFF) == (uint32_t)phase) return;
        if (g_state.compare_exchange_weak(seen, (g_session << 8) | (uint32_t)phase)) {
            g_changed.store(true);
            return;
        }
    }
}

// Loop: the phase of the session it just numbered.
static void ui_phase(WifiPhase phase) { g_state.store((g_ui_session << 8) | (uint32_t)phase); }

static void set_notice(const char* text) {
    if (!current()) return;
    portENTER_CRITICAL(&g_notice_mux);
    g_notice_session = g_session;
    copy_cap(g_notice, sizeof(g_notice), text);
    portEXIT_CRITICAL(&g_notice_mux);
    g_notice_ready.store(text && text[0]);
    g_changed.store(true);
}

static Kind kind_of(const char* brand) {
    if (!brand || !brand[0]) return KIND_NONE;
    if (!strcasecmp(brand, "Samsung")) return KIND_SAMSUNG;
    if (!strcasecmp(brand, "LG")) return KIND_LG;
    if (!strcasecmp(brand, "Sony")) return KIND_SONY;
    if (!strcasecmp(brand, "Roku")) return KIND_ROKU;
    if (!strcasecmp(brand, "Panasonic")) return KIND_PANASONIC;
    if (!strcasecmp(brand, "Philips")) return KIND_PHILIPS;
    if (!strcasecmp(brand, "Android TV") || !strcasecmp(brand, "Google TV") ||
        !strcasecmp(brand, "Chromecast") || !strcasecmp(brand, "Shield") ||
        !strcasecmp(brand, "Xiaomi") || !strcasecmp(brand, "Skyworth")) {
        return KIND_ANDROIDTV;
    }
    if (!strcasecmp(brand, "TCL") || !strcasecmp(brand, "Philco") ||
        !strcasecmp(brand, "AOC") || !strcasecmp(brand, "Semp") ||
        !strcasecmp(brand, "Hisense") || !strcasecmp(brand, "Sharp") ||
        !strcasecmp(brand, "Toshiba") || !strcasecmp(brand, "JVC") ||
        !strcasecmp(brand, "Multilaser") || !strcasecmp(brand, "Aiwa")) {
        return KIND_AUTO_ROKU_ATV;
    }
    return KIND_NONE;
}

bool wifi_remote_supported(const char* brand) { return kind_of(brand) != KIND_NONE; }

static void nvs_id(char* out, int cap, char kind) {
    int a = 0, b = 0, c = 0, d = 0;
    sscanf(g_ip, "%d.%d.%d.%d", &a, &b, &c, &d);
    snprintf(out, cap, "%c%03d%03d%03d%03d", kind, a, b, c, d);
}

static void secret_load(char kind) {
    g_secret[0] = 0;
    char key[16];
    nvs_id(key, sizeof(key), kind);
    Preferences prefs;
    if (!prefs.begin(kNv, true)) return;
    String value = prefs.getString(key, "");
    copy_cap(g_secret, sizeof(g_secret), value.c_str());
    prefs.end();
}

static void secret_save(char kind, const char* value) {
    char key[16];
    nvs_id(key, sizeof(key), kind);
    Preferences prefs;
    if (!prefs.begin(kNv, false)) return;
    if (!value || !value[0]) prefs.remove(key);
    else prefs.putString(key, value);
    prefs.end();
}

static bool grab(const char* json, const char* key, char* dst, int cap) {
    if (dst && cap > 0) dst[0] = 0;
    if (!json || !key) return false;
    char pat[28];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == ':') ++p;
    if (*p != '"') return false;
    ++p;
    int i = 0;
    while (*p && *p != '"' && i < cap - 1) {
        dst[i++] = *p++;
    }
    dst[i] = 0;
    return i > 0;
}

static void b64(const uint8_t* in, int n, char* out, int cap) {
    static const char* tab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int j = 0;
    for (int i = 0; i < n && j < cap - 1; i += 3) {
        int v = in[i] << 16;
        if (i + 1 < n) v |= in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        if (j < cap - 1) out[j++] = tab[(v >> 18) & 63];
        if (j < cap - 1) out[j++] = tab[(v >> 12) & 63];
        if (j < cap - 1) out[j++] = (i + 1 < n) ? tab[(v >> 6) & 63] : '=';
        if (j < cap - 1) out[j++] = (i + 2 < n) ? tab[v & 63] : '=';
    }
    out[j] = 0;
}

static void atv_tls_close();

static void stop_sockets() {
    atv_tls_close();
    g_plain.stop();
    g_plain2.stop();
    g_sec.stop();
    g_sec2.stop();
    g_sec.setCertificate(nullptr);
    g_sec.setPrivateKey(nullptr);
    g_sec2.setCertificate(nullptr);
    g_sec2.setPrivateKey(nullptr);
    g_ctl = nullptr;
    g_btn = nullptr;
}

static void atv_free_creds() {
    free(g_atv_cert);
    free(g_atv_key);
    g_atv_cert = nullptr;
    g_atv_key = nullptr;
}

static void stop_all() {
    stop_sockets();
    atv_free_creds();
}

static WiFiClient* client_for(bool tls, bool second) {
    if (!tls) return second ? &g_plain2 : &g_plain;
    atv_tls_close();
    WiFiClientSecure& sec = second ? g_sec2 : g_sec;
    sec.setInsecure();
    return &sec;
}

static bool ws_send_op(WiFiClient& client, uint8_t opcode, const uint8_t* data, int n) {
    if (n < 0) n = 0;
    uint8_t mask[4] = {0x13, 0x57, 0x9B, 0xDF};
    uint8_t hdr[8];
    int h = 0;
    hdr[h++] = 0x80 | opcode;
    if (n < 126) {
        hdr[h++] = (uint8_t)(0x80 | n);
    } else {
        hdr[h++] = 0x80 | 126;
        hdr[h++] = (uint8_t)((n >> 8) & 0xFF);
        hdr[h++] = (uint8_t)(n & 0xFF);
    }
    for (int i = 0; i < 4; ++i) hdr[h++] = mask[i];
    if (client.write(hdr, h) != (size_t)h) return false;
    uint8_t chunk[64];
    int off = 0;
    while (off < n) {
        int m = n - off;
        if (m > (int)sizeof(chunk)) m = (int)sizeof(chunk);
        for (int i = 0; i < m; ++i) chunk[i] = data[off + i] ^ mask[(off + i) & 3];
        if (client.write(chunk, m) != (size_t)m) return false;
        off += m;
    }
    return true;
}

static bool ws_send(WiFiClient& client, const char* text) {
    if (!text) text = "";
    return ws_send_op(client, 0x1, (const uint8_t*)text, (int)strlen(text));
}

static bool read_until_headers(WiFiClient& client) {
    int n = 0;
    uint32_t start = millis();
    while (millis() - start < 1200 && n < (int)sizeof(g_rx) - 1) {
        if (!client.connected() && !client.available()) break;
        if (!client.available()) {
            delay(4);
            continue;
        }
        g_rx[n++] = (char)client.read();
        if (n >= 4 && g_rx[n - 4] == '\r' && g_rx[n - 3] == '\n' && g_rx[n - 2] == '\r' && g_rx[n - 1] == '\n') {
            g_rx[n] = 0;
            return strstr(g_rx, " 101 ") != nullptr;
        }
    }
    return false;
}

static bool ws_open(WiFiClient& client, const char* host, uint16_t port, const char* path) {
    client.stop();
    if (!client.connect(host, port, 1200)) return false;
    int wrote = snprintf(g_tx, sizeof(g_tx),
                         "GET %s HTTP/1.1\r\n"
                         "Host: %s:%u\r\n"
                         "Upgrade: websocket\r\n"
                         "Connection: Upgrade\r\n"
                         "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                         "Sec-WebSocket-Version: 13\r\n"
                         "Origin: http://%s:%u\r\n\r\n",
                         path, host, (unsigned)port, host, (unsigned)port);
    if (wrote <= 0 || wrote >= (int)sizeof(g_tx)) {
        client.stop();
        return false;
    }
    if (client.write((const uint8_t*)g_tx, wrote) != (size_t)wrote) {
        client.stop();
        return false;
    }
    if (!read_until_headers(client)) {
        client.stop();
        return false;
    }
    return true;
}

static int ws_recv(WiFiClient& client, char* out, int cap) {
    if (out && cap > 0) out[0] = 0;
    if (client.available() < 2) {
        if (!client.connected()) return -1;
        return 0;
    }
    int b0 = client.read();
    int b1 = client.read();
    if (b0 < 0 || b1 < 0) return -1;
    int opcode = b0 & 0x0F;
    bool masked = (b1 & 0x80) != 0;
    int len = b1 & 0x7F;
    if (len == 127) return -1;
    if (len == 126) {
        uint32_t start = millis();
        while (client.available() < 2 && millis() - start < 250) delay(2);
        if (client.available() < 2) return -1;
        len = (client.read() << 8) | client.read();
    }
    uint8_t mask[4] = {0, 0, 0, 0};
    if (masked) {
        uint32_t start = millis();
        while (client.available() < 4 && millis() - start < 250) delay(2);
        if (client.available() < 4) return -1;
        for (int i = 0; i < 4; ++i) mask[i] = (uint8_t)client.read();
    }
    int keep = len;
    if (keep > cap - 1) keep = cap - 1;
    int got = 0;
    uint32_t start = millis();
    while (got < len && millis() - start < 400) {
        if (!client.available()) {
            delay(2);
            continue;
        }
        int ch = client.read();
        if (ch < 0) break;
        if (got < keep && out) out[got] = (char)(ch ^ (masked ? mask[got & 3] : 0));
        ++got;
    }
    if (out && cap > 0) out[got < keep ? got : keep] = 0;
    if (opcode == 0x8) return -1;
    if (opcode == 0x9) {
        ws_send_op(client, 0xA, (const uint8_t*)out, keep);
        if (out && cap > 0) out[0] = 0;
        return 0;
    }
    if (opcode != 0x1) {
        if (out && cap > 0) out[0] = 0;
        return 0;
    }
    return keep;
}

static int http_req(const char* url, bool post, const char* ctype, const char* body,
                    const char* h1n, const char* h1v, const char* h2n, const char* h2v,
                    char* body_out, int body_cap, char* cookie_out, int cookie_cap) {
    if (body_out && body_cap > 0) body_out[0] = 0;
    if (cookie_out && cookie_cap > 0) cookie_out[0] = 0;
    HTTPClient http;
    http.setReuse(false);
    http.setConnectTimeout(900);
    http.setTimeout(1000);
    if (!http.begin(url)) return -1;
    if (ctype && ctype[0]) http.addHeader("Content-Type", ctype);
    if (h1n && h1v && h1v[0]) http.addHeader(h1n, h1v);
    if (h2n && h2v && h2v[0]) http.addHeader(h2n, h2v);
    if (cookie_out && cookie_cap > 0) {
        const char* keys[] = {"Set-Cookie"};
        http.collectHeaders(keys, 1);
    }
    int code;
    if (!post) code = http.GET();
    else code = http.POST((uint8_t*)(body ? body : ""), body ? strlen(body) : 0);
    if (code > 0 && cookie_out && cookie_cap > 0) {
        String cookie = http.header("Set-Cookie");
        copy_cap(cookie_out, cookie_cap, cookie.c_str());
        char* cut = strchr(cookie_out, ';');
        if (cut) *cut = 0;
    }
    if (code > 0 && body_out && body_cap > 0) {
        String text = http.getString();
        copy_cap(body_out, body_cap, text.c_str());
    }
    http.end();
    return code;
}

static const char* map_key(uint8_t kind, int key) {
    switch (kind) {
        case KIND_SAMSUNG:
            switch (key) {
                case KEY_POWER: return "KEY_POWER";
                case KEY_MUTE: return "KEY_MUTE";
                case KEY_VOL_UP: return "KEY_VOLUP";
                case KEY_VOL_DOWN: return "KEY_VOLDOWN";
                case KEY_CH_UP: return "KEY_CHUP";
                case KEY_CH_DOWN: return "KEY_CHDOWN";
                case KEY_SOURCE: return "KEY_SOURCE";
                case KEY_OK: return "KEY_ENTER";
                case KEY_UP: return "KEY_UP";
                case KEY_DOWN: return "KEY_DOWN";
                case KEY_LEFT: return "KEY_LEFT";
                case KEY_RIGHT: return "KEY_RIGHT";
                case KEY_BACK: return "KEY_RETURN";
                case KEY_MENU: return "KEY_HOME";
                default: return nullptr;
            }
        case KIND_LG:
            switch (key) {
                case KEY_POWER: return "POWER";
                case KEY_MUTE: return "MUTE";
                case KEY_VOL_UP: return "VOLUMEUP";
                case KEY_VOL_DOWN: return "VOLUMEDOWN";
                case KEY_CH_UP: return "CHANNELUP";
                case KEY_CH_DOWN: return "CHANNELDOWN";
                case KEY_SOURCE: return "INPUT_HUB";
                case KEY_OK: return "ENTER";
                case KEY_UP: return "UP";
                case KEY_DOWN: return "DOWN";
                case KEY_LEFT: return "LEFT";
                case KEY_RIGHT: return "RIGHT";
                case KEY_BACK: return "BACK";
                case KEY_MENU: return "HOME";
                default: return nullptr;
            }
        case KIND_ROKU:
            switch (key) {
                case KEY_MUTE: return "VolumeMute";
                case KEY_VOL_UP: return "VolumeUp";
                case KEY_VOL_DOWN: return "VolumeDown";
                case KEY_CH_UP: return "ChannelUp";
                case KEY_CH_DOWN: return "ChannelDown";
                case KEY_OK: return "Select";
                case KEY_UP: return "Up";
                case KEY_DOWN: return "Down";
                case KEY_LEFT: return "Left";
                case KEY_RIGHT: return "Right";
                case KEY_BACK: return "Back";
                case KEY_MENU: return "Home";
                default: return nullptr;
            }
        case KIND_PANASONIC:
            switch (key) {
                case KEY_POWER: return "NRC_POWER-ONOFF";
                case KEY_MUTE: return "NRC_MUTE-ONOFF";
                case KEY_VOL_UP: return "NRC_VOLUP-ONOFF";
                case KEY_VOL_DOWN: return "NRC_VOLDOWN-ONOFF";
                case KEY_CH_UP: return "NRC_CH_UP-ONOFF";
                case KEY_CH_DOWN: return "NRC_CH_DOWN-ONOFF";
                case KEY_SOURCE: return "NRC_CHG_INPUT-ONOFF";
                case KEY_OK: return "NRC_ENTER-ONOFF";
                case KEY_UP: return "NRC_UP-ONOFF";
                case KEY_DOWN: return "NRC_DOWN-ONOFF";
                case KEY_LEFT: return "NRC_LEFT-ONOFF";
                case KEY_RIGHT: return "NRC_RIGHT-ONOFF";
                case KEY_BACK: return "NRC_RETURN-ONOFF";
                case KEY_MENU: return "NRC_HOME-ONOFF";
                default: return nullptr;
            }
        case KIND_PHILIPS:
            switch (key) {
                case KEY_POWER: return "Standby";
                case KEY_MUTE: return "Mute";
                case KEY_VOL_UP: return "VolumeUp";
                case KEY_VOL_DOWN: return "VolumeDown";
                case KEY_CH_UP: return "ChannelStepUp";
                case KEY_CH_DOWN: return "ChannelStepDown";
                case KEY_SOURCE: return "Source";
                case KEY_OK: return "Confirm";
                case KEY_UP: return "CursorUp";
                case KEY_DOWN: return "CursorDown";
                case KEY_LEFT: return "CursorLeft";
                case KEY_RIGHT: return "CursorRight";
                case KEY_BACK: return "Back";
                case KEY_MENU: return "Home";
                default: return nullptr;
            }
        case KIND_SONY:
            switch (key) {
                case KEY_POWER: return "AAAAAQAAAAEAAAAVAw==";
                case KEY_SOURCE: return "AAAAAQAAAAEAAAAlAw==";
                case KEY_UP: return "AAAAAQAAAAEAAAB0Aw==";
                case KEY_DOWN: return "AAAAAQAAAAEAAAB1Aw==";
                case KEY_RIGHT: return "AAAAAQAAAAEAAAAzAw==";
                case KEY_LEFT: return "AAAAAQAAAAEAAAA0Aw==";
                case KEY_OK: return "AAAAAQAAAAEAAABlAw==";
                case KEY_BACK: return "AAAAAgAAAJcAAAAjAw==";
                case KEY_MENU: return "AAAAAQAAAAEAAABgAw==";
                case KEY_VOL_UP: return "AAAAAQAAAAEAAAASAw==";
                case KEY_VOL_DOWN: return "AAAAAQAAAAEAAAATAw==";
                case KEY_MUTE: return "AAAAAQAAAAEAAAAUAw==";
                case KEY_CH_UP: return "AAAAAQAAAAEAAAAQAw==";
                case KEY_CH_DOWN: return "AAAAAQAAAAEAAAARAw==";
                default: return nullptr;
            }
        default:
            return nullptr;
    }
}

static int androidtv_keycode(int key) {
    switch (key) {
        case KEY_MENU: return 3;       // KEYCODE_HOME
        case KEY_BACK: return 4;       // KEYCODE_BACK
        case KEY_UP: return 19;        // KEYCODE_DPAD_UP
        case KEY_DOWN: return 20;      // KEYCODE_DPAD_DOWN
        case KEY_LEFT: return 21;      // KEYCODE_DPAD_LEFT
        case KEY_RIGHT: return 22;     // KEYCODE_DPAD_RIGHT
        case KEY_OK: return 23;        // KEYCODE_DPAD_CENTER
        case KEY_VOL_UP: return 24;    // KEYCODE_VOLUME_UP
        case KEY_VOL_DOWN: return 25;  // KEYCODE_VOLUME_DOWN
        case KEY_POWER: return 26;     // KEYCODE_POWER
        case KEY_MUTE: return 164;     // KEYCODE_VOLUME_MUTE
        case KEY_CH_UP: return 166;    // KEYCODE_CHANNEL_UP
        case KEY_CH_DOWN: return 167;  // KEYCODE_CHANNEL_DOWN
        case KEY_SOURCE: return 178;   // KEYCODE_TV_INPUT
        default: return 0;
    }
}

static bool tcp_probe(const char* ip, uint16_t port, uint32_t timeout_ms) {
    WiFiClient probe;
    bool ok = probe.connect(ip, port, timeout_ms);
    probe.stop();
    return ok;
}

static void resolve_kind(Kind kind) {
    g_kind = kind;
    if (current()) g_resolved_kind.store((uint8_t)kind);
}

// ---- Android TV Remote v2: self-signed RSA-2048 cert, protobuf, TLS 6467/6466 ----

static void sha256_once(const uint8_t* data, size_t len, uint8_t out[32]) {
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
    mbedtls_sha256(data, len, out, 0);
#else
    mbedtls_sha256_ret(data, len, out, 0);
#endif
}

static int sha256_start(mbedtls_sha256_context* ctx) {
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
    return mbedtls_sha256_starts(ctx, 0);
#else
    return mbedtls_sha256_starts_ret(ctx, 0);
#endif
}

static int sha256_feed(mbedtls_sha256_context* ctx, const uint8_t* data, size_t len) {
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
    return mbedtls_sha256_update(ctx, data, len);
#else
    return mbedtls_sha256_update_ret(ctx, data, len);
#endif
}

static int sha256_end(mbedtls_sha256_context* ctx, uint8_t out[32]) {
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
    return mbedtls_sha256_finish(ctx, out);
#else
    return mbedtls_sha256_finish_ret(ctx, out);
#endif
}

struct DerBuf {
    uint8_t* data;
    int len;
    int cap;
    bool ok;

    void put(const uint8_t* p, int n) {
        if (!ok || n < 0 || len + n > cap) {
            ok = false;
            return;
        }
        if (n > 0) memcpy(data + len, p, n);
        len += n;
    }

    void put_u8(uint8_t b) { put(&b, 1); }

    void wrap(uint8_t tag, int start) {
        if (!ok || start < 0 || start > len) {
            ok = false;
            return;
        }
        int body = len - start;
        int hdr = 1 + (body < 128 ? 1 : (body < 256 ? 2 : 3));
        if (len + hdr > cap) {
            ok = false;
            return;
        }
        memmove(data + start + hdr, data + start, body);
        data[start] = tag;
        if (body < 128) {
            data[start + 1] = (uint8_t)body;
        } else if (body < 256) {
            data[start + 1] = 0x81;
            data[start + 2] = (uint8_t)body;
        } else {
            data[start + 1] = 0x82;
            data[start + 2] = (uint8_t)(body >> 8);
            data[start + 3] = (uint8_t)(body & 0xFF);
        }
        len += hdr;
    }

    void put_int_u8(uint8_t v) {
        int s = len;
        put_u8(v);
        wrap(0x02, s);
    }

    void put_int_mpi(const mbedtls_mpi* x) {
        int s = len;
        size_t sz = mbedtls_mpi_size(x);
        if (sz == 0) {
            put_u8(0);
            wrap(0x02, s);
            return;
        }
        if (!ok || len + (int)sz + 1 > cap) {
            ok = false;
            return;
        }
        if (mbedtls_mpi_write_binary(x, data + len, sz) != 0) {
            ok = false;
            return;
        }
        size_t off = 0;
        while (off + 1 < sz && data[len + off] == 0) ++off;
        if (off > 0) memmove(data + len, data + len + off, sz - off);
        sz -= off;
        if (data[len] & 0x80) {
            memmove(data + len + 1, data + len, sz);
            data[len] = 0;
            ++sz;
        }
        len += (int)sz;
        wrap(0x02, s);
    }
};

static bool pem_encode(const char* hdr, const char* ftr, const uint8_t* der, size_t der_len, char* out, size_t cap) {
    size_t pos = 0;
    int n = snprintf(out, cap, "%s\n", hdr);
    if (n <= 0 || (size_t)n >= cap) return false;
    pos = (size_t)n;
    for (size_t off = 0; off < der_len; off += 48) {
        size_t chunk = der_len - off;
        if (chunk > 48) chunk = 48;
        size_t olen = 0;
        if (pos + 68 >= cap) return false;
        if (mbedtls_base64_encode((unsigned char*)(out + pos), cap - pos, &olen, der + off, chunk) != 0) return false;
        pos += olen;
        if (pos + 2 >= cap) return false;
        out[pos++] = '\n';
    }
    n = snprintf(out + pos, cap - pos, "%s\n", ftr);
    return n > 0 && pos + (size_t)n < cap;
}

static bool atv_generate_and_save() {
    struct KeygenGuard {
        KeygenGuard() { g_keygen_busy.store(true); }
        ~KeygenGuard() { g_keygen_busy.store(false); }
    } keygen_guard;
    static constexpr size_t kDerCap = 2048;
    static constexpr size_t kCertPemCap = 1400;
    static constexpr size_t kKeyPemCap = 2048;

    uint8_t* der = static_cast<uint8_t*>(malloc(kDerCap));
    char* cert_pem = static_cast<char*>(malloc(kCertPemCap));
    char* key_pem = static_cast<char*>(malloc(kKeyPemCap));
    auto* entropy = static_cast<mbedtls_entropy_context*>(malloc(sizeof(mbedtls_entropy_context)));
    auto* drbg = static_cast<mbedtls_ctr_drbg_context*>(malloc(sizeof(mbedtls_ctr_drbg_context)));
    auto* rsa = static_cast<mbedtls_rsa_context*>(malloc(sizeof(mbedtls_rsa_context)));
    if (!der || !cert_pem || !key_pem || !entropy || !drbg || !rsa) {
        free(der);
        free(cert_pem);
        free(key_pem);
        free(entropy);
        free(drbg);
        free(rsa);
        return false;
    }

    mbedtls_entropy_init(entropy);
    mbedtls_ctr_drbg_init(drbg);
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
    mbedtls_rsa_init(rsa);
    mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V15, MBEDTLS_MD_NONE);
#else
    mbedtls_rsa_init(rsa, MBEDTLS_RSA_PKCS_V15, 0);
#endif

    mbedtls_mpi N, P, Q, D, E, DP, DQ, QP;
    mbedtls_mpi_init(&N);
    mbedtls_mpi_init(&P);
    mbedtls_mpi_init(&Q);
    mbedtls_mpi_init(&D);
    mbedtls_mpi_init(&E);
    mbedtls_mpi_init(&DP);
    mbedtls_mpi_init(&DQ);
    mbedtls_mpi_init(&QP);

    bool ok = mbedtls_ctr_drbg_seed(drbg, mbedtls_entropy_func, entropy, (const uint8_t*)"DeathTV", 7) == 0;
    if (ok) {
        // Yield to IDLE0 while generating primes so Core 0 TWDT never fires.
        UBaseType_t prev = uxTaskPriorityGet(nullptr);
        vTaskPrioritySet(nullptr, tskIDLE_PRIORITY);
        ok = mbedtls_rsa_gen_key(rsa, mbedtls_ctr_drbg_random, drbg, 2048, 65537) == 0;
        vTaskPrioritySet(nullptr, prev);
    }
    if (ok) {
        ok = mbedtls_rsa_export(rsa, &N, &P, &Q, &D, &E) == 0 &&
             mbedtls_rsa_export_crt(rsa, &DP, &DQ, &QP) == 0;
    }

    // 1. PKCS#1 RSAPrivateKey DER -> PEM
    if (ok) {
        DerBuf d{der, 0, (int)kDerCap, true};
        int seq = d.len;
        d.put_int_u8(0);
        d.put_int_mpi(&N);
        d.put_int_mpi(&E);
        d.put_int_mpi(&D);
        d.put_int_mpi(&P);
        d.put_int_mpi(&Q);
        d.put_int_mpi(&DP);
        d.put_int_mpi(&DQ);
        d.put_int_mpi(&QP);
        d.wrap(0x30, seq);
        ok = d.ok && pem_encode("-----BEGIN RSA PRIVATE KEY-----", "-----END RSA PRIVATE KEY-----",
                                d.data, (size_t)d.len, key_pem, kKeyPemCap);
    }

    // 2. X.509 v3 self-signed Certificate DER -> PEM
    if (ok) {
        static const uint8_t kAlgSha256Rsa[] = {0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48, 0x86,
                                                0xF7, 0x0D, 0x01, 0x01, 0x0B, 0x05, 0x00};
        static const uint8_t kAlgRsa[] = {0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48, 0x86,
                                          0xF7, 0x0D, 0x01, 0x01, 0x01, 0x05, 0x00};
        static const uint8_t kNameCnDeathTv[] = {0x30, 0x12, 0x31, 0x10, 0x30, 0x0E, 0x06, 0x03, 0x55, 0x04,
                                                 0x03, 0x0C, 0x07, 'D',  'e',  'a',  't',  'h',  'T',  'V'};
        static const uint8_t kValidity[] = {0x30, 0x1E, 0x17, 0x0D, '2', '5', '0', '1', '0', '1', '0', '0',
                                            '0',  '0',  '0',  '0',  'Z', 0x17, 0x0D, '4', '9', '1', '2', '3',
                                            '1',  '2',  '3',  '5',  '9', '5',  '9',  'Z'};
        uint8_t serial[8];
        ok = mbedtls_ctr_drbg_random(drbg, serial, sizeof(serial)) == 0;
        serial[0] = (uint8_t)((serial[0] & 0x7F) | 0x01);

        DerBuf d{der, 0, (int)kDerCap, true};
        int cert_seq = d.len;
        int tbs_seq = d.len;
        // version [0] EXPLICIT INTEGER 2 (v3)
        static const uint8_t kVer3[] = {0xA0, 0x03, 0x02, 0x01, 0x02};
        d.put(kVer3, sizeof(kVer3));
        // serialNumber
        int ser_s = d.len;
        d.put(serial, sizeof(serial));
        d.wrap(0x02, ser_s);
        // signature AlgorithmIdentifier
        d.put(kAlgSha256Rsa, sizeof(kAlgSha256Rsa));
        // issuer, validity, subject
        d.put(kNameCnDeathTv, sizeof(kNameCnDeathTv));
        d.put(kValidity, sizeof(kValidity));
        d.put(kNameCnDeathTv, sizeof(kNameCnDeathTv));
        // subjectPublicKeyInfo
        int spki_seq = d.len;
        d.put(kAlgRsa, sizeof(kAlgRsa));
        int bit_s = d.len;
        d.put_u8(0);  // unused bits
        int pub_seq = d.len;
        d.put_int_mpi(&N);
        d.put_int_mpi(&E);
        d.wrap(0x30, pub_seq);
        d.wrap(0x03, bit_s);
        d.wrap(0x30, spki_seq);
        d.wrap(0x30, tbs_seq);

        uint8_t hash[32];
        uint8_t sig[256];
        if (d.ok) {
            sha256_once(d.data + tbs_seq, (size_t)(d.len - tbs_seq), hash);
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
            ok = mbedtls_rsa_pkcs1_sign(rsa, mbedtls_ctr_drbg_random, drbg, MBEDTLS_MD_SHA256, 32, hash, sig) == 0;
#else
            ok = mbedtls_rsa_pkcs1_sign(rsa, mbedtls_ctr_drbg_random, drbg, MBEDTLS_RSA_PRIVATE, MBEDTLS_MD_SHA256, 32, hash, sig) == 0;
#endif
        } else {
            ok = false;
        }
        if (ok) {
            d.put(kAlgSha256Rsa, sizeof(kAlgSha256Rsa));
            int sig_bit = d.len;
            d.put_u8(0);
            d.put(sig, sizeof(sig));
            d.wrap(0x03, sig_bit);
            d.wrap(0x30, cert_seq);
            ok = d.ok && pem_encode("-----BEGIN CERTIFICATE-----", "-----END CERTIFICATE-----",
                                    d.data, (size_t)d.len, cert_pem, kCertPemCap);
        }
    }

    mbedtls_mpi_free(&N);
    mbedtls_mpi_free(&P);
    mbedtls_mpi_free(&Q);
    mbedtls_mpi_free(&D);
    mbedtls_mpi_free(&E);
    mbedtls_mpi_free(&DP);
    mbedtls_mpi_free(&DQ);
    mbedtls_mpi_free(&QP);
    mbedtls_rsa_free(rsa);
    mbedtls_ctr_drbg_free(drbg);
    mbedtls_entropy_free(entropy);
    free(rsa);
    free(drbg);
    free(entropy);
    free(der);

    if (!ok) {
        free(cert_pem);
        free(key_pem);
        return false;
    }

    Preferences prefs;
    bool saved = false;
    if (prefs.begin(kNv, false)) {
        size_t w1 = prefs.putString(kAtvCertKey, cert_pem);
        size_t w2 = prefs.putString(kAtvPrivKey, key_pem);
        if (w1 == strlen(cert_pem) && w2 == strlen(key_pem)) {
            saved = true;
        } else {
            prefs.remove(kAtvCertKey);
            prefs.remove(kAtvPrivKey);
        }
        prefs.end();
    }
    if (!saved) set_notice("NVS cheio: chave não salva");
    atv_free_creds();
    g_atv_cert = cert_pem;
    g_atv_key = key_pem;
    return true;
}

static bool atv_ensure_creds() {
    if (g_atv_cert && g_atv_key) return true;
    static constexpr uint32_t kAtvGenMinHeap = 40960;
    Preferences prefs;
    bool nvs_ok = prefs.begin(kNv, true);
    if (!nvs_ok) nvs_ok = prefs.begin(kNv, false);
    if (!nvs_ok) {
        set_notice("Erro ao abrir NVS");
        return false;
    }
    bool has_crt = prefs.isKey(kAtvCertKey);
    bool has_key = prefs.isKey(kAtvPrivKey);
    if (has_crt && has_key) {
        String crt = prefs.getString(kAtvCertKey, "");
        String key = prefs.getString(kAtvPrivKey, "");
        prefs.end();
        if (crt.length() > 100 && key.length() > 100) {
            g_atv_cert = static_cast<char*>(malloc(crt.length() + 1));
            g_atv_key = static_cast<char*>(malloc(key.length() + 1));
            if (!g_atv_cert || !g_atv_key) {
                atv_free_creds();
                set_notice("Sem memória para chave");
                return false;
            }
            memcpy(g_atv_cert, crt.c_str(), crt.length() + 1);
            memcpy(g_atv_key, key.c_str(), key.length() + 1);
            return true;
        }
        // Corrupted/short entry: regenerate only if heap is sufficient; otherwise abort without overwriting.
        if (ESP.getFreeHeap() < kAtvGenMinHeap) {
            set_notice("Sem memória para chave");
            return false;
        }
    } else {
        prefs.end();
        if (ESP.getFreeHeap() < kAtvGenMinHeap) {
            set_notice("Sem memória para chave");
            return false;
        }
    }
    if (!current()) return false;
    set_phase(WIFI_PHASE_KEYGEN);
    bool ok = atv_generate_and_save();
    if (!ok && current()) set_notice("Falha ao gerar chave");
    return ok;
}

static bool hash_crt_rsa(mbedtls_sha256_context* sha, const mbedtls_x509_crt* crt) {
    if (!crt) return false;
    mbedtls_pk_context* pk = const_cast<mbedtls_pk_context*>(&crt->pk);
    if (mbedtls_pk_get_type(pk) != MBEDTLS_PK_RSA) return false;
    mbedtls_rsa_context* rsa = mbedtls_pk_rsa(*pk);
    if (!rsa) return false;
    mbedtls_mpi N, E;
    mbedtls_mpi_init(&N);
    mbedtls_mpi_init(&E);
    bool ok = mbedtls_rsa_export(rsa, &N, nullptr, nullptr, nullptr, &E) == 0;
    uint8_t buf[280];
    if (ok) {
        size_t nlen = mbedtls_mpi_size(&N);
        ok = nlen > 0 && nlen <= sizeof(buf) && mbedtls_mpi_write_binary(&N, buf, nlen) == 0;
        if (ok) {
            size_t off = 0;
            while (off + 1 < nlen && buf[off] == 0) ++off;
            ok = sha256_feed(sha, buf + off, nlen - off) == 0;
        }
    }
    if (ok) {
        size_t elen = mbedtls_mpi_size(&E);
        ok = elen > 0 && elen <= sizeof(buf) && mbedtls_mpi_write_binary(&E, buf, elen) == 0;
        if (ok) {
            size_t off = 0;
            while (off + 1 < elen && buf[off] == 0) ++off;
            ok = sha256_feed(sha, buf + off, elen - off) == 0;
        }
    }
    mbedtls_mpi_free(&N);
    mbedtls_mpi_free(&E);
    return ok;
}

// ---- Minimal Protobuf encoder/decoder + varint framing ----

static int pb_put_varint(uint8_t* dst, int cap, uint32_t v) {
    int n = 0;
    do {
        if (n >= cap) return -1;
        uint8_t b = (uint8_t)(v & 0x7F);
        v >>= 7;
        if (v) b |= 0x80;
        dst[n++] = b;
    } while (v);
    return n;
}

static int pb_put_field_varint(uint8_t* dst, int cap, uint32_t field, uint32_t val) {
    int a = pb_put_varint(dst, cap, (field << 3) | 0);
    if (a < 0) return -1;
    int b = pb_put_varint(dst + a, cap - a, val);
    return b < 0 ? -1 : a + b;
}

static int pb_put_field_bytes(uint8_t* dst, int cap, uint32_t field, const void* data, int len) {
    int a = pb_put_varint(dst, cap, (field << 3) | 2);
    if (a < 0) return -1;
    int b = pb_put_varint(dst + a, cap - a, (uint32_t)len);
    if (b < 0 || a + b + len > cap) return -1;
    if (len > 0) memcpy(dst + a + b, data, len);
    return a + b + len;
}

static int pb_put_field_str(uint8_t* dst, int cap, uint32_t field, const char* s) {
    return pb_put_field_bytes(dst, cap, field, s, (int)strlen(s));
}

static bool pb_get_varint(const uint8_t* buf, int len, int* pos, uint32_t* out) {
    uint32_t v = 0;
    int shift = 0;
    while (*pos < len && shift < 35) {
        uint8_t b = buf[(*pos)++];
        v |= (uint32_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) {
            *out = v;
            return true;
        }
        shift += 7;
    }
    return false;
}

static bool pb_find(const uint8_t* buf, int len, uint32_t want_field, uint8_t* out_wt,
                    uint32_t* out_val, const uint8_t** out_ptr, int* out_len) {
    int pos = 0;
    while (pos < len) {
        uint32_t tag = 0;
        if (!pb_get_varint(buf, len, &pos, &tag)) return false;
        uint32_t field = tag >> 3;
        uint8_t wt = (uint8_t)(tag & 7);
        if (wt == 0) {
            uint32_t v = 0;
            if (!pb_get_varint(buf, len, &pos, &v)) return false;
            if (field == want_field) {
                if (out_wt) *out_wt = wt;
                if (out_val) *out_val = v;
                return true;
            }
        } else if (wt == 1) {
            if (pos + 8 > len) return false;
            pos += 8;
        } else if (wt == 2) {
            uint32_t slen = 0;
            if (!pb_get_varint(buf, len, &pos, &slen)) return false;
            if (pos + (int)slen > len) return false;
            if (field == want_field) {
                if (out_wt) *out_wt = wt;
                if (out_ptr) *out_ptr = buf + pos;
                if (out_len) *out_len = (int)slen;
                return true;
            }
            pos += (int)slen;
        } else if (wt == 5) {
            if (pos + 4 > len) return false;
            pos += 4;
        } else {
            return false;
        }
    }
    return false;
}

struct AtvTls {
    int fd;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cert;
    mbedtls_pk_context key;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_entropy_context entropy;
    bool open;
};

static AtvTls* g_atv = nullptr;
static int g_atv_last_err = 0;

static void atv_tls_close() {
    if (!g_atv) return;
    if (g_atv->open) {
        mbedtls_ssl_close_notify(&g_atv->ssl);
    }
    mbedtls_ssl_free(&g_atv->ssl);
    mbedtls_ssl_config_free(&g_atv->conf);
    mbedtls_x509_crt_free(&g_atv->cert);
    mbedtls_pk_free(&g_atv->key);
    mbedtls_ctr_drbg_free(&g_atv->drbg);
    mbedtls_entropy_free(&g_atv->entropy);
    if (g_atv->fd >= 0) {
        lwip_close(g_atv->fd);
        g_atv->fd = -1;
    }
    free(g_atv);
    g_atv = nullptr;
}

static int atv_bio_send(void* ctx, const unsigned char* buf, size_t len) {
    int fd = *static_cast<int*>(ctx);
    if (fd < 0) return MBEDTLS_ERR_NET_SEND_FAILED;
    int r = lwip_send(fd, buf, len, 0);
    if (r < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return r;
}

static int atv_bio_recv(void* ctx, unsigned char* buf, size_t len) {
    int fd = *static_cast<int*>(ctx);
    if (fd < 0) return MBEDTLS_ERR_NET_RECV_FAILED;
    int r = lwip_recv(fd, buf, len, 0);
    if (r == 0) return 0;  // EOF -> mbedTLS maps to MBEDTLS_ERR_SSL_CONN_EOF
    if (r < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return r;
}

static void atv_wait_io(int fd, bool want_write, uint32_t wait_ms) {
    if (fd < 0) return;
    fd_set rset, wset;
    FD_ZERO(&rset);
    FD_ZERO(&wset);
    if (want_write) FD_SET(fd, &wset);
    else FD_SET(fd, &rset);
    struct timeval tv;
    tv.tv_sec = wait_ms / 1000;
    tv.tv_usec = (wait_ms % 1000) * 1000;
    select(fd + 1, want_write ? nullptr : &rset, want_write ? &wset : nullptr, nullptr, &tv);
}

static int atv_connect_lwip(const char* ip, uint16_t port, uint32_t conn_ms) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (!inet_aton(ip, &addr.sin_addr)) return -1;

    int fd = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        lwip_close(fd);
        return -1;
    }

    int rc = lwip_connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        lwip_close(fd);
        return -1;
    }
    if (rc < 0) {
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        struct timeval tv;
        tv.tv_sec = conn_ms / 1000;
        tv.tv_usec = (conn_ms % 1000) * 1000;
        int sr = select(fd + 1, nullptr, &wset, nullptr, &tv);
        int sockerr = 0;
        socklen_t slen = sizeof(sockerr);
        if (sr <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &sockerr, &slen) < 0 || sockerr != 0) {
            lwip_close(fd);
            return -1;
        }
    }

    int enable = 1;
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable));
    lwip_setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &enable, sizeof(enable));
    return fd;
}

static bool atv_open_tls(uint16_t port, uint32_t conn_ms, uint32_t hs_ms) {
    stop_sockets();
    g_atv_last_err = 0;
    if (!atv_ensure_creds()) return false;
    if (!current()) return false;

    if (phase_now() == WIFI_PHASE_KEYGEN) set_phase(WIFI_PHASE_WAIT);

    g_atv = static_cast<AtvTls*>(calloc(1, sizeof(AtvTls)));
    if (!g_atv) {
        g_atv_last_err = MBEDTLS_ERR_SSL_ALLOC_FAILED;
        return false;
    }
    g_atv->fd = -1;
    mbedtls_ssl_init(&g_atv->ssl);
    mbedtls_ssl_config_init(&g_atv->conf);
    mbedtls_x509_crt_init(&g_atv->cert);
    mbedtls_pk_init(&g_atv->key);
    mbedtls_ctr_drbg_init(&g_atv->drbg);
    mbedtls_entropy_init(&g_atv->entropy);

    g_atv->fd = atv_connect_lwip(g_ip, port, conn_ms);
    if (g_atv->fd < 0) {
        g_atv_last_err = MBEDTLS_ERR_NET_CONNECT_FAILED;
        atv_tls_close();
        return false;
    }

    int ret = mbedtls_ctr_drbg_seed(&g_atv->drbg, mbedtls_entropy_func, &g_atv->entropy,
                                    reinterpret_cast<const uint8_t*>("DeathTV"), 7);
    if (ret == 0) {
        ret = mbedtls_ssl_config_defaults(&g_atv->conf, MBEDTLS_SSL_IS_CLIENT,
                                          MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    }
    if (ret == 0) {
        mbedtls_ssl_conf_authmode(&g_atv->conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&g_atv->conf, mbedtls_ctr_drbg_random, &g_atv->drbg);
        ret = mbedtls_x509_crt_parse(&g_atv->cert, reinterpret_cast<const uint8_t*>(g_atv_cert),
                                     strlen(g_atv_cert) + 1);
    }
    if (ret == 0) {
#if defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 4
        ret = mbedtls_pk_parse_key(&g_atv->key, reinterpret_cast<const uint8_t*>(g_atv_key),
                                   strlen(g_atv_key) + 1, nullptr, 0);
#elif defined(MBEDTLS_VERSION_MAJOR) && MBEDTLS_VERSION_MAJOR >= 3
        ret = mbedtls_pk_parse_key(&g_atv->key, reinterpret_cast<const uint8_t*>(g_atv_key),
                                   strlen(g_atv_key) + 1, nullptr, 0,
                                   mbedtls_ctr_drbg_random, &g_atv->drbg);
#else
        ret = mbedtls_pk_parse_key(&g_atv->key, reinterpret_cast<const uint8_t*>(g_atv_key),
                                   strlen(g_atv_key) + 1, nullptr, 0);
#endif
    }
    if (ret == 0) ret = mbedtls_ssl_conf_own_cert(&g_atv->conf, &g_atv->cert, &g_atv->key);
    if (ret == 0) ret = mbedtls_ssl_setup(&g_atv->ssl, &g_atv->conf);
    if (ret == 0) ret = mbedtls_ssl_set_hostname(&g_atv->ssl, g_ip);
    if (ret != 0) {
        g_atv_last_err = ret;
        atv_tls_close();
        return false;
    }

    mbedtls_ssl_set_bio(&g_atv->ssl, &g_atv->fd, atv_bio_send, atv_bio_recv, nullptr);

    uint32_t start = millis();
    while ((ret = mbedtls_ssl_handshake(&g_atv->ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            g_atv_last_err = ret;
            atv_tls_close();
            return false;
        }
        if ((uint32_t)(millis() - start) >= hs_ms || !current()) {
            g_atv_last_err = MBEDTLS_ERR_SSL_TIMEOUT;
            atv_tls_close();
            return false;
        }
        atv_wait_io(g_atv->fd, ret == MBEDTLS_ERR_SSL_WANT_WRITE, 20);
    }

    g_atv->open = true;
    return true;
}

static bool atv_tls_write(const uint8_t* data, int len, uint32_t timeout_ms) {
    if (!g_atv || !g_atv->open || len < 0) return false;
    int sent = 0;
    uint32_t start = millis();
    while (sent < len) {
        int r = mbedtls_ssl_write(&g_atv->ssl, data + sent, (size_t)(len - sent));
        if (r > 0) {
            sent += r;
            start = millis();
            continue;
        }
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
            g_atv_last_err = r;
            g_atv->open = false;
            return false;
        }
        if ((uint32_t)(millis() - start) >= timeout_ms || !current()) {
            g_atv_last_err = MBEDTLS_ERR_SSL_TIMEOUT;
            return false;
        }
        atv_wait_io(g_atv->fd, r == MBEDTLS_ERR_SSL_WANT_WRITE, 20);
    }
    return true;
}

static int atv_tls_read_some(uint8_t* dst, int len, uint32_t deadline_ms) {
    if (!g_atv || !g_atv->open) return -1;
    for (;;) {
        int r = mbedtls_ssl_read(&g_atv->ssl, dst, (size_t)len);
        if (r > 0) return r;
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF) {
            g_atv_last_err = r;
            g_atv->open = false;
            return -1;
        }
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
            g_atv_last_err = r;
            g_atv->open = false;
            return -1;
        }
        if ((int32_t)(millis() - deadline_ms) >= 0 || !current()) {
            g_atv_last_err = MBEDTLS_ERR_SSL_TIMEOUT;
            return -2;
        }
        atv_wait_io(g_atv->fd, r == MBEDTLS_ERR_SSL_WANT_WRITE, 20);
    }
}

static bool atv_tls_poll(bool* closed) {
    *closed = false;
    if (!g_atv || !g_atv->open || g_atv->fd < 0) {
        *closed = true;
        return false;
    }
    if (mbedtls_ssl_get_bytes_avail(&g_atv->ssl) > 0) return true;
    fd_set rset;
    FD_ZERO(&rset);
    FD_SET(g_atv->fd, &rset);
    struct timeval tv = {0, 0};
    int sr = select(g_atv->fd + 1, &rset, nullptr, nullptr, &tv);
    if (sr < 0) {
        *closed = true;
        return false;
    }
    if (sr == 0) return false;
    int r = mbedtls_ssl_read(&g_atv->ssl, nullptr, 0);
    size_t avail = mbedtls_ssl_get_bytes_avail(&g_atv->ssl);
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF ||
        (r == 0 && avail == 0) ||
        (r < 0 && r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE)) {
        g_atv_last_err = r;
        g_atv->open = false;
        *closed = true;
        return false;
    }
    return avail > 0;
}

static bool atv_send_frame(const uint8_t* payload, int len) {
    if (!g_atv || !g_atv->open || len < 0) return false;
    uint8_t hdr[6];
    int h = pb_put_varint(hdr, sizeof(hdr), (uint32_t)len);
    if (h <= 0) return false;
    if (!atv_tls_write(hdr, h, 2500)) return false;
    if (len > 0 && !atv_tls_write(payload, len, 2500)) return false;
    return true;
}

// Returns >=0 bytes read (truncated to cap while draining), -1 on peer close/TLS error, -2 on timeout.
static int atv_read_frame(uint8_t* out, int cap, uint32_t timeout_ms) {
    uint32_t deadline = millis() + timeout_ms;
    uint32_t len = 0;
    int shift = 0;
    bool got_len = false;
    while (!got_len) {
        uint8_t b = 0;
        int r = atv_tls_read_some(&b, 1, deadline);
        if (r < 0) return r;
        len |= (uint32_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) {
            got_len = true;
            break;
        }
        shift += 7;
        if (shift >= 35) return -1;
    }
    if (len > 8192) return -1;
    uint32_t got = 0;
    uint8_t sink[64];
    while (got < len) {
        uint32_t rem = len - got;
        if (got < (uint32_t)cap) {
            uint32_t space = (uint32_t)cap - got;
            int chunk = (int)(rem < space ? rem : space);
            int r = atv_tls_read_some(out + got, chunk, deadline);
            if (r < 0) return r;
            got += (uint32_t)r;
        } else {
            int chunk = (int)(rem < sizeof(sink) ? rem : sizeof(sink));
            int r = atv_tls_read_some(sink, chunk, deadline);
            if (r < 0) return r;
            got += (uint32_t)r;
        }
    }
    return (int)(len < (uint32_t)cap ? len : (uint32_t)cap);
}

static bool atv_send_pair_hdr(uint8_t* buf, int cap, int* pos, uint32_t field, const uint8_t* inner, int inner_len) {
    int p = 0;
    int n = pb_put_field_varint(buf + p, cap - p, 1, 2);  // protocol_version = 2
    if (n < 0) return false;
    p += n;
    n = pb_put_field_varint(buf + p, cap - p, 2, 200);  // status = STATUS_OK
    if (n < 0) return false;
    p += n;
    n = pb_put_field_bytes(buf + p, cap - p, field, inner, inner_len);
    if (n < 0) return false;
    *pos = p + n;
    return true;
}

static bool atv_pair_expect(uint32_t want_field, uint32_t timeout_ms) {
    int n = atv_read_frame((uint8_t*)g_rx, sizeof(g_rx), timeout_ms);
    if (n <= 0) return false;
    uint32_t status = 0;
    if (!pb_find((const uint8_t*)g_rx, n, 2, nullptr, &status, nullptr, nullptr) || status != 200) return false;
    return pb_find((const uint8_t*)g_rx, n, want_field, nullptr, nullptr, nullptr, nullptr);
}

static bool atv_send_ping_resp(uint32_t val1) {
    uint8_t inner[12];
    int in_len = pb_put_field_varint(inner, sizeof(inner), 1, val1);
    if (in_len < 0) return false;
    uint8_t* tx = (uint8_t*)g_tx;
    int tx_len = pb_put_field_bytes(tx, sizeof(g_tx), 9, inner, in_len);  // remote_ping_response
    return tx_len > 0 && atv_send_frame(tx, tx_len);
}

enum AtvOpenRes : uint8_t { ATV_OK = 0, ATV_UNAUTH, ATV_FAIL };

static bool atv_err_is_unauth(int err) {
    return err == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE || err == MBEDTLS_ERR_SSL_CONN_EOF ||
           err == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || err == MBEDTLS_ERR_NET_RECV_FAILED;
}

static AtvOpenRes androidtv_open_remote() {
    if (!atv_open_tls(6466, 2500, 8000)) {
        return atv_err_is_unauth(g_atv_last_err) ? ATV_UNAUTH : ATV_FAIL;
    }

    // Wait for TV's initial RemoteConfigure
    bool got_cfg = false;
    uint32_t start = millis();
    while (!got_cfg && (uint32_t)(millis() - start) < 2500 && current()) {
        int n = atv_read_frame((uint8_t*)g_rx, sizeof(g_rx), 1500);
        if (n <= 0) {
            stop_sockets();
            return (n == -1) ? ATV_UNAUTH : ATV_FAIL;
        }
        const uint8_t* sub = nullptr;
        int slen = 0;
        if (pb_find((const uint8_t*)g_rx, n, 8, nullptr, nullptr, &sub, &slen)) {
            uint32_t v = 0;
            pb_find(sub, slen, 1, nullptr, &v, nullptr, nullptr);
            atv_send_ping_resp(v);
        } else if (pb_find((const uint8_t*)g_rx, n, 1, nullptr, nullptr, nullptr, nullptr)) {
            got_cfg = true;
        }
    }
    if (!got_cfg || !current()) {
        stop_sockets();
        return ATV_FAIL;
    }

    // Send RemoteConfigure (code1 = 622, device_info)
    uint8_t dev[128];
    int dp = 0;
    dp += pb_put_field_str(dev + dp, sizeof(dev) - dp, 1, "Cardputer");
    dp += pb_put_field_str(dev + dp, sizeof(dev) - dp, 2, "M5Stack");
    dp += pb_put_field_varint(dev + dp, sizeof(dev) - dp, 3, 1);
    dp += pb_put_field_str(dev + dp, sizeof(dev) - dp, 4, "1");
    dp += pb_put_field_str(dev + dp, sizeof(dev) - dp, 5, "com.deathtv.remote");
    dp += pb_put_field_str(dev + dp, sizeof(dev) - dp, 6, "1.3.0");

    uint8_t cfg[160];
    int cp = 0;
    cp += pb_put_field_varint(cfg + cp, sizeof(cfg) - cp, 1, 622);
    cp += pb_put_field_bytes(cfg + cp, sizeof(cfg) - cp, 2, dev, dp);

    uint8_t* tx = (uint8_t*)g_tx;
    int tx_len = pb_put_field_bytes(tx, sizeof(g_tx), 1, cfg, cp);
    if (tx_len < 0 || !atv_send_frame(tx, tx_len)) {
        stop_sockets();
        return atv_err_is_unauth(g_atv_last_err) ? ATV_UNAUTH : ATV_FAIL;
    }

    // Wait for TV's RemoteSetActive (field 2) or RemoteStart (field 40)
    bool active_sent = false;
    bool started = false;
    bool peer_closed = false;
    start = millis();
    while (!started && (uint32_t)(millis() - start) < 3000 && current()) {
        int n = atv_read_frame((uint8_t*)g_rx, sizeof(g_rx), 1500);
        if (n <= 0) {
            if (n == -1) peer_closed = true;
            break;
        }
        const uint8_t* sub = nullptr;
        int slen = 0;
        if (pb_find((const uint8_t*)g_rx, n, 8, nullptr, nullptr, &sub, &slen)) {
            uint32_t v = 0;
            pb_find(sub, slen, 1, nullptr, &v, nullptr, nullptr);
            atv_send_ping_resp(v);
        }
        if (pb_find((const uint8_t*)g_rx, n, 2, nullptr, nullptr, nullptr, nullptr) && !active_sent) {
            uint8_t act[12];
            int ap = pb_put_field_varint(act, sizeof(act), 1, 622);
            tx_len = pb_put_field_bytes(tx, sizeof(g_tx), 2, act, ap);
            if (tx_len < 0 || !atv_send_frame(tx, tx_len)) {
                peer_closed = atv_err_is_unauth(g_atv_last_err);
                break;
            }
            active_sent = true;
        }
        if (pb_find((const uint8_t*)g_rx, n, 40, nullptr, nullptr, nullptr, nullptr)) {
            started = true;
        }
    }
    if (!started && active_sent && !peer_closed && g_atv && g_atv->open) started = true;
    if (!started || !current()) {
        stop_sockets();
        return peer_closed ? ATV_UNAUTH : ATV_FAIL;
    }
    if (!active_sent) {
        uint8_t act[12];
        int ap = pb_put_field_varint(act, sizeof(act), 1, 622);
        tx_len = pb_put_field_bytes(tx, sizeof(g_tx), 2, act, ap);
        if (tx_len > 0) atv_send_frame(tx, tx_len);
    }
    g_ctl = nullptr;
    g_btn = nullptr;
    return ATV_OK;
}

static bool androidtv_open_pair() {
    if (!atv_open_tls(6467, 2500, 8000)) return false;

    uint8_t* tx = (uint8_t*)g_tx;
    int tx_len = 0;

    // 1. PairingRequest
    uint8_t req[64];
    int rp = 0;
    rp += pb_put_field_str(req + rp, sizeof(req) - rp, 1, "androidtv-remote");
    rp += pb_put_field_str(req + rp, sizeof(req) - rp, 2, "Death TV");
    if (!atv_send_pair_hdr(tx, sizeof(g_tx), &tx_len, 10, req, rp) || !atv_send_frame(tx, tx_len) ||
        !atv_pair_expect(11, 2500) || !current()) {
        stop_sockets();
        return false;
    }

    // 2. PairingOption: input_encodings=[{HEXADECIMAL=3, len=6}], preferred_role=INPUT(1)
    uint8_t enc[12];
    int ep = 0;
    ep += pb_put_field_varint(enc + ep, sizeof(enc) - ep, 1, 3);  // ENCODING_TYPE_HEXADECIMAL
    ep += pb_put_field_varint(enc + ep, sizeof(enc) - ep, 2, 6);  // symbol_length = 6

    uint8_t opt[24];
    int op = 0;
    op += pb_put_field_bytes(opt + op, sizeof(opt) - op, 1, enc, ep);
    op += pb_put_field_varint(opt + op, sizeof(opt) - op, 3, 1);  // ROLE_TYPE_INPUT
    if (!atv_send_pair_hdr(tx, sizeof(g_tx), &tx_len, 20, opt, op) || !atv_send_frame(tx, tx_len) ||
        !atv_pair_expect(20, 2500) || !current()) {
        stop_sockets();
        return false;
    }

    // 3. PairingConfiguration: encoding={HEXADECIMAL=3, len=6}, client_role=INPUT(1)
    uint8_t pcfg[24];
    int cp = 0;
    cp += pb_put_field_bytes(pcfg + cp, sizeof(pcfg) - cp, 1, enc, ep);
    cp += pb_put_field_varint(pcfg + cp, sizeof(pcfg) - cp, 2, 1);
    if (!atv_send_pair_hdr(tx, sizeof(g_tx), &tx_len, 30, pcfg, cp) || !atv_send_frame(tx, tx_len) ||
        !atv_pair_expect(31, 2500) || !current()) {
        stop_sockets();
        return false;
    }

    return true;
}

static void connect_androidtv() {
    bool has_6466 = tcp_probe(g_ip, 6466, 450);
    if (!current()) return;
    bool has_6467 = !has_6466 && tcp_probe(g_ip, 6467, 450);
    if (!current()) return;
    if (!has_6466 && !has_6467) {
        set_phase(WIFI_PHASE_DOWN);
        return;
    }
    if (!atv_ensure_creds() || !current()) {
        if (current()) set_phase(WIFI_PHASE_DOWN);
        return;
    }
    if (has_6466) {
        AtvOpenRes res = androidtv_open_remote();
        if (!current()) return;
        if (res == ATV_OK) {
            set_phase(WIFI_PHASE_READY);
            return;
        }
        if (res == ATV_FAIL) {
            set_phase(WIFI_PHASE_DOWN);
            return;
        }
        // ATV_UNAUTH: TV rejected our cert on 6466 -> probe 6467 and pair.
        if (!tcp_probe(g_ip, 6467, 450)) {
            if (current()) set_phase(WIFI_PHASE_DOWN);
            return;
        }
    }
    if (androidtv_open_pair()) {
        set_phase(WIFI_PHASE_PIN);
        return;
    }
    if (!current()) return;
    set_phase(WIFI_PHASE_DOWN);
}

static void socket_lost();

static void androidtv_pump() {
    if (!g_atv || !g_atv->open) return;
    bool closed = false;
    while (atv_tls_poll(&closed)) {
        int n = atv_read_frame((uint8_t*)g_rx, sizeof(g_rx), 400);
        if (n < 0) {
            stop_sockets();
            socket_lost();
            return;
        }
        if (phase_now() != WIFI_PHASE_READY) continue;
        const uint8_t* sub = nullptr;
        int slen = 0;
        if (pb_find((const uint8_t*)g_rx, n, 8, nullptr, nullptr, &sub, &slen)) {
            uint32_t v = 0;
            pb_find(sub, slen, 1, nullptr, &v, nullptr, nullptr);
            if (!atv_send_ping_resp(v)) {
                stop_sockets();
                socket_lost();
                return;
            }
        } else if (pb_find((const uint8_t*)g_rx, n, 3, nullptr, nullptr, nullptr, nullptr)) {
            // RemoteError: record and keep the session open.
            ++g_atv_err_count;
        }
    }
    if (closed) {
        stop_sockets();
        socket_lost();
    }
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool androidtv_send_pin(const char* pin) {
    if (!pin || strlen(pin) != 6) {
        set_notice("PIN errado, digite de novo");
        return false;
    }
    uint8_t pin_bytes[3];
    for (int i = 0; i < 3; ++i) {
        int hi = hex_nibble(pin[i * 2]);
        int lo = hex_nibble(pin[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            set_notice("PIN errado, digite de novo");
            return false;
        }
        pin_bytes[i] = (uint8_t)((hi << 4) | lo);
    }
    if (!g_atv || !g_atv->open) return false;
    const mbedtls_x509_crt* peer = mbedtls_ssl_get_peer_cert(&g_atv->ssl);
    if (!peer || !g_atv_cert) return false;

    auto* client_crt = static_cast<mbedtls_x509_crt*>(malloc(sizeof(mbedtls_x509_crt)));
    if (!client_crt) {
        set_notice("Sem memória para PIN");
        return false;
    }
    mbedtls_x509_crt_init(client_crt);

    uint8_t digest[32];
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    bool ok = mbedtls_x509_crt_parse(client_crt, reinterpret_cast<const unsigned char*>(g_atv_cert),
                                     strlen(g_atv_cert) + 1) == 0 &&
              sha256_start(&sha) == 0 &&
              hash_crt_rsa(&sha, client_crt) &&
              hash_crt_rsa(&sha, peer) &&
              sha256_feed(&sha, pin_bytes + 1, 2) == 0 &&
              sha256_end(&sha, digest) == 0;
    mbedtls_sha256_free(&sha);
    mbedtls_x509_crt_free(client_crt);
    free(client_crt);

    if (!ok) {
        set_notice("Erro ao conferir PIN");
        return false;
    }
    if (digest[0] != pin_bytes[0]) {
        set_notice("PIN errado, digite de novo");
        return false;
    }

    uint8_t sec_msg[40];
    int sp = pb_put_field_bytes(sec_msg, sizeof(sec_msg), 1, digest, sizeof(digest));
    uint8_t* tx = (uint8_t*)g_tx;
    int tx_len = 0;
    if (sp < 0 || !atv_send_pair_hdr(tx, sizeof(g_tx), &tx_len, 40, sec_msg, sp) ||
        !atv_send_frame(tx, tx_len) || !atv_pair_expect(41, 3000) || !current()) {
        if (g_atv && g_atv->open) set_notice("PIN errado, digite de novo");
        return false;
    }

    // Close pairing TLS before opening control TLS so only one TLS session lives at a time.
    stop_sockets();
    AtvOpenRes res = androidtv_open_remote();
    if (res != ATV_OK && current()) {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (current()) res = androidtv_open_remote();
    }
    if (res == ATV_OK) {
        set_phase(WIFI_PHASE_READY);
        return true;
    }
    if (current()) set_notice("Falha ao abrir controle");
    return false;
}

static void append_query(char* dst, int cap, const char* src) {
    int n = (int)strlen(dst);
    for (int i = 0; src && src[i] && n < cap - 1; ++i) {
        unsigned char c = (unsigned char)src[i];
        bool raw = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (raw) {
            dst[n++] = (char)c;
            dst[n] = 0;
        } else if (n < cap - 4) {
            snprintf(dst + n, cap - n, "%%%02X", c);
            n = (int)strlen(dst);
        }
    }
}

static bool samsung_open(bool tls, uint16_t port) {
    g_path[0] = 0;
    snprintf(g_path, sizeof(g_path), "/api/v2/channels/samsung.remote.control?name=TWV0YVRW");
    if (g_secret[0]) {
        strncat(g_path, "&token=", sizeof(g_path) - strlen(g_path) - 1);
        append_query(g_path, sizeof(g_path), g_secret);
    }
    WiFiClient* client = client_for(tls, false);
    if (!ws_open(*client, g_ip, port, g_path)) return false;
    g_ctl = client;
    g_btn = client;
    return true;
}

static void lg_send_register() {
    if (!g_ctl) return;
    if (g_secret[0]) {
        snprintf(g_tx, sizeof(g_tx),
                 "{\"type\":\"register\",\"id\":\"reg0\",\"payload\":{\"forcePairing\":false,\"pairingType\":\"PROMPT\",\"client-key\":\"%s\",\"manifest\":{\"manifestVersion\":1,\"appVersion\":\"1.1\",\"permissions\":[\"LAUNCH\",\"CONTROL_AUDIO\",\"CONTROL_INPUT_TV\",\"CONTROL_POWER\",\"CONTROL_MOUSE_AND_KEYBOARD\",\"CONTROL_INPUT_TEXT\",\"READ_POWER_STATE\"]}}}",
                 g_secret);
    } else {
        snprintf(g_tx, sizeof(g_tx),
                 "{\"type\":\"register\",\"id\":\"reg0\",\"payload\":{\"forcePairing\":false,\"pairingType\":\"PROMPT\",\"manifest\":{\"manifestVersion\":1,\"appVersion\":\"1.1\",\"permissions\":[\"LAUNCH\",\"CONTROL_AUDIO\",\"CONTROL_INPUT_TV\",\"CONTROL_POWER\",\"CONTROL_MOUSE_AND_KEYBOARD\",\"CONTROL_INPUT_TEXT\",\"READ_POWER_STATE\"]}}}");
    }
    ws_send(*g_ctl, g_tx);
}

static bool parse_ws_url(const char* url, bool* tls, char* host, int host_cap, uint16_t* port, char* path, int path_cap) {
    *tls = false;
    *port = 3000;
    if (!strncmp(url, "wss://", 6)) {
        *tls = true;
        *port = 3001;
        url += 6;
    } else if (!strncmp(url, "ws://", 5)) {
        url += 5;
    } else return false;
    const char* slash = strchr(url, '/');
    const char* colon = strchr(url, ':');
    if (colon && (!slash || colon < slash)) {
        int n = (int)(colon - url);
        if (n >= host_cap) n = host_cap - 1;
        memcpy(host, url, n);
        host[n] = 0;
        *port = (uint16_t)atoi(colon + 1);
    } else {
        int n = slash ? (int)(slash - url) : (int)strlen(url);
        if (n >= host_cap) n = host_cap - 1;
        memcpy(host, url, n);
        host[n] = 0;
    }
    if (slash) copy_cap(path, path_cap, slash);
    else copy_cap(path, path_cap, "/");
    return host[0] != 0;
}

static bool lg_open_pointer(const char* socket_path) {
    bool tls = false;
    char host[48];
    char path[180];
    uint16_t port = 3000;
    if (!parse_ws_url(socket_path, &tls, host, sizeof(host), &port, path, sizeof(path))) return false;
    WiFiClient* client = client_for(tls, true);
    if (!ws_open(*client, host, port, path)) return false;
    g_btn = client;
    return true;
}

static void on_text(const char* msg) {
    if (!msg || !msg[0]) return;
    if (g_kind == KIND_SAMSUNG) {
        if (strstr(msg, "unauthorized")) {
            if (g_secret[0] && !g_reopen_used) {
                g_secret[0] = 0;
                secret_save('s', "");
                g_reopen = true;
                g_reopen_used = true;
            }
            set_phase(WIFI_PHASE_ALLOW);
            return;
        }
        char token[96];
        if (grab(msg, "token", token, sizeof(token))) {
            copy_cap(g_secret, sizeof(g_secret), token);
            secret_save('s', g_secret);
            set_phase(WIFI_PHASE_READY);
            return;
        }
        if (strstr(msg, "ms.channel.connect")) set_phase(WIFI_PHASE_READY);
        return;
    }
    if (g_kind != KIND_LG) return;
    char path[180];
    if (grab(msg, "socketPath", path, sizeof(path))) {
        if (lg_open_pointer(path)) set_phase(WIFI_PHASE_READY);
        else set_phase(WIFI_PHASE_DOWN);
        return;
    }
    char key[80];
    if (grab(msg, "client-key", key, sizeof(key))) {
        copy_cap(g_secret, sizeof(g_secret), key);
        secret_save('l', g_secret);
        if (!g_ptr_asked && g_ctl) {
            g_ptr_asked = true;
            ws_send(*g_ctl, "{\"type\":\"request\",\"id\":\"ptr\",\"uri\":\"ssap://com.webos.service.networkinput/getPointerInputSocket\"}");
        }
        if (phase_now() != WIFI_PHASE_READY) set_phase(WIFI_PHASE_WAIT);
        return;
    }
    if (strstr(msg, "\"PIN\"")) set_phase(WIFI_PHASE_PIN);
}

static void socket_lost() {
    WifiPhase phase = phase_now();
    if (phase == WIFI_PHASE_READY || phase == WIFI_PHASE_ALLOW || phase == WIFI_PHASE_PIN ||
        phase == WIFI_PHASE_WAIT || phase == WIFI_PHASE_KEYGEN) {
        set_phase(WIFI_PHASE_DOWN);
    }
}

static void pump_socket(WiFiClient* client) {
    if (!client) return;
    if (!client->connected() && !client->available()) {
        socket_lost();
        return;
    }
    for (int n = 0; n < 4; ++n) {
        int got = ws_recv(*client, g_rx, sizeof(g_rx));
        if (got < 0) {
            socket_lost();
            break;
        }
        if (got == 0 && !g_rx[0]) break;
        on_text(g_rx);
        if (client->available() < 2) break;
    }
}

static bool alive(const char* url) {
    int code = http_req(url, false, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 0, nullptr, 0);
    return code > 0;
}

static bool connect_sony_http() {
    secret_load('y');
    if (g_secret[0]) {
        char url[48];
        snprintf(url, sizeof(url), "http://%s/sony/system", g_ip);
        int code = http_req(url, true, "application/json",
                            "{\"method\":\"getPowerStatus\",\"id\":1,\"params\":[],\"version\":\"1.0\"}",
                            "Cookie", g_secret, nullptr, nullptr, nullptr, 0, nullptr, 0);
        if (!current()) return true;
        if (code == 200) {
            set_phase(WIFI_PHASE_READY);
            return true;
        }
        g_secret[0] = 0;
        secret_save('y', "");
    }
    char url[56];
    snprintf(url, sizeof(url), "http://%s/sony/accessControl", g_ip);
    char cookie[180];
    cookie[0] = 0;
    int code = http_req(url, true, "application/json",
                        "{\"method\":\"actRegister\",\"id\":8,\"version\":\"1.0\",\"params\":[{\"clientid\":\"MetaTV:1\",\"nickname\":\"META TV\",\"level\":\"private\"},[{\"function\":\"WOL\",\"value\":\"yes\"}]]}",
                        nullptr, nullptr, nullptr, nullptr, nullptr, 0, cookie, sizeof(cookie));
    if (!current()) return true;
    if (code < 0 || code == 404 || code == 501) return false;
    if (cookie[0]) {
        copy_cap(g_secret, sizeof(g_secret), cookie);
        secret_save('y', g_secret);
        set_phase(WIFI_PHASE_READY);
        return true;
    }
    if (code == 401 || code == 403 || code == 200) {
        set_phase(WIFI_PHASE_PIN);
        return true;
    }
    return false;
}

static void connect_now() {
    char url[80];
    if (g_kind == KIND_SAMSUNG) {
        secret_load('s');
        bool ok = samsung_open(false, 8001);
        if (!ok && current()) ok = samsung_open(true, 8002);
        if (!current()) {
            stop_all();
            return;
        }
        set_phase(ok ? WIFI_PHASE_ALLOW : WIFI_PHASE_DOWN);
        return;
    }
    if (g_kind == KIND_LG) {
        secret_load('l');
        WiFiClient* client = client_for(false, false);
        bool ok = ws_open(*client, g_ip, 3000, "/");
        if (!ok && current()) {
            client = client_for(true, false);
            ok = ws_open(*client, g_ip, 3001, "/");
        }
        if (!current()) {
            stop_all();
            return;
        }
        if (!ok) {
            set_phase(WIFI_PHASE_DOWN);
            return;
        }
        g_ctl = client;
        g_ptr_asked = false;
        lg_send_register();
        set_phase(WIFI_PHASE_ALLOW);
        return;
    }
    if (g_kind == KIND_ANDROIDTV) {
        connect_androidtv();
        return;
    }
    if (g_kind == KIND_AUTO_ROKU_ATV) {
        snprintf(url, sizeof(url), "http://%s:8060/query/device-info", g_ip);
        if (alive(url)) {
            resolve_kind(KIND_ROKU);
            set_phase(WIFI_PHASE_READY);
            return;
        }
        if (!current()) return;
        if (tcp_probe(g_ip, 6466, 450) || tcp_probe(g_ip, 6467, 450)) {
            resolve_kind(KIND_ANDROIDTV);
            connect_androidtv();
            return;
        }
        if (!current()) return;
        set_phase(WIFI_PHASE_DOWN);
        return;
    }
    if (g_kind == KIND_SONY) {
        if (connect_sony_http() || !current()) return;
        if (tcp_probe(g_ip, 6466, 450) || tcp_probe(g_ip, 6467, 450)) {
            resolve_kind(KIND_ANDROIDTV);
            connect_androidtv();
            return;
        }
        if (!current()) return;
        set_phase(WIFI_PHASE_DOWN);
        return;
    }
    if (g_kind == KIND_PHILIPS) {
        if (tcp_probe(g_ip, 6466, 450) || tcp_probe(g_ip, 6467, 450)) {
            resolve_kind(KIND_ANDROIDTV);
            connect_androidtv();
            return;
        }
        if (!current()) return;
        snprintf(url, sizeof(url), "http://%s:1925/system", g_ip);
        bool ok = alive(url);
        if (!ok && current()) {
            snprintf(url, sizeof(url), "http://%s:1925/6/system", g_ip);
            ok = alive(url);
        }
        if (!current()) return;
        set_phase(ok ? WIFI_PHASE_READY : WIFI_PHASE_DOWN);
        return;
    }
    if (g_kind == KIND_ROKU) {
        snprintf(url, sizeof(url), "http://%s:8060/query/device-info", g_ip);
    } else if (g_kind == KIND_PANASONIC) {
        snprintf(url, sizeof(url), "http://%s:55000/nrc/ddd.xml", g_ip);
    } else {
        set_phase(WIFI_PHASE_IR);
        return;
    }
    bool ok = alive(url);
    if (!current()) return;
    set_phase(ok ? WIFI_PHASE_READY : WIFI_PHASE_DOWN);
}

static bool sony_send(const char* code) {
    char url[48];
    snprintf(url, sizeof(url), "http://%s/sony/ircc", g_ip);
    snprintf(g_tx, sizeof(g_tx),
             "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:X_SendIRCC xmlns:u=\"urn:schemas-sony-com:service:IRCC:1\"><IRCCCode>%s</IRCCCode></u:X_SendIRCC></s:Body></s:Envelope>",
             code);
    int code_http = http_req(url, true, "text/xml; charset=UTF-8", g_tx,
                             "SOAPACTION", "\"urn:schemas-sony-com:service:IRCC:1#X_SendIRCC\"",
                             g_secret[0] ? "Cookie" : nullptr, g_secret[0] ? g_secret : nullptr,
                             nullptr, 0, nullptr, 0);
    if (code_http == 200) return true;
    if (code_http == 401 || code_http == 403) {
        g_secret[0] = 0;
        secret_save('y', "");
        set_phase(WIFI_PHASE_PIN);
    }
    return false;
}

static bool http_key(const char* name) {
    char url[80];
    if (g_kind == KIND_ROKU) {
        const char* key = name;
        if (!name) {
            snprintf(url, sizeof(url), "http://%s:8060/query/device-info", g_ip);
            int code = http_req(url, false, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, g_rx, sizeof(g_rx), nullptr, 0);
            key = (code == 200 && strstr(g_rx, "PowerOn")) ? "PowerOff" : "PowerOn";
        }
        snprintf(url, sizeof(url), "http://%s:8060/keypress/%s", g_ip, key);
        int code = http_req(url, true, nullptr, "", nullptr, nullptr, nullptr, nullptr, nullptr, 0, nullptr, 0);
        return code >= 200 && code < 300;
    }
    if (g_kind == KIND_PANASONIC) {
        snprintf(url, sizeof(url), "http://%s:55000/nrc/control_0", g_ip);
        snprintf(g_tx, sizeof(g_tx),
                 "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:X_SendKey xmlns:u=\"urn:panasonic-com:service:p00NetworkControl:1\"><X_KeyEvent>%s</X_KeyEvent></u:X_SendKey></s:Body></s:Envelope>",
                 name);
        int code = http_req(url, true, "text/xml; charset=\"utf-8\"", g_tx,
                            "SOAPACTION", "\"urn:panasonic-com:service:p00NetworkControl:1#X_SendKey\"",
                            nullptr, nullptr, nullptr, 0, nullptr, 0);
        return code >= 200 && code < 300;
    }
    if (g_kind == KIND_PHILIPS) {
        snprintf(url, sizeof(url), "http://%s:1925/6/input/key", g_ip);
        snprintf(g_tx, sizeof(g_tx), "{\"key\":\"%s\"}", name);
        int code = http_req(url, true, "application/json", g_tx, nullptr, nullptr, nullptr, nullptr, nullptr, 0, nullptr, 0);
        if (code < 0) {
            snprintf(url, sizeof(url), "http://%s:1925/1/input/key", g_ip);
            code = http_req(url, true, "application/json", g_tx, nullptr, nullptr, nullptr, nullptr, nullptr, 0, nullptr, 0);
        }
        return code >= 200 && code < 300;
    }
    return false;
}

// ---- Network worker ----

static bool send_key(int key_id) {
    if (phase_now() != WIFI_PHASE_READY) return false;
    if (g_kind == KIND_ANDROIDTV) {
        if (!g_atv || !g_atv->open) return false;
        int kc = androidtv_keycode(key_id);
        if (kc <= 0) return false;
        uint8_t inj[16];
        int ip = 0;
        ip += pb_put_field_varint(inj + ip, sizeof(inj) - ip, 1, (uint32_t)kc);
        ip += pb_put_field_varint(inj + ip, sizeof(inj) - ip, 2, 3);  // SHORT
        uint8_t* tx = (uint8_t*)g_tx;
        int tx_len = pb_put_field_bytes(tx, sizeof(g_tx), 10, inj, ip);  // remote_key_inject
        if (tx_len > 0 && atv_send_frame(tx, tx_len)) return true;
        stop_sockets();
        set_phase(WIFI_PHASE_DOWN);
        return false;
    }
    if (g_kind == KIND_ROKU && key_id == KEY_POWER) return http_key(nullptr);
    const char* name = map_key(g_kind, key_id);
    if (!name) return false;
    if (g_kind == KIND_SAMSUNG) {
        if (!g_btn) return false;
        snprintf(g_tx, sizeof(g_tx),
                 "{\"method\":\"ms.remote.control\",\"params\":{\"Cmd\":\"Click\",\"DataOfCmd\":\"%s\",\"Option\":\"false\",\"TypeOfRemote\":\"SendRemoteKey\"}}",
                 name);
        if (ws_send(*g_btn, g_tx)) return true;
        set_phase(WIFI_PHASE_DOWN);
        return false;
    }
    if (g_kind == KIND_LG) {
        if (!g_btn) return false;
        snprintf(g_tx, sizeof(g_tx), "type:button\nname:%s\n\n", name);
        if (ws_send(*g_btn, g_tx)) return true;
        set_phase(WIFI_PHASE_DOWN);
        return false;
    }
    if (g_kind == KIND_SONY) return sony_send(name);
    return http_key(name);
}

// Always leaves a phase behind: the loop shows "Connecting" until it does.
static void send_pin(const char* pin) {
    if (g_kind == KIND_ANDROIDTV) {
        if (androidtv_send_pin(pin)) return;
        if (!current()) return;
        if (g_atv && g_atv->open) {
            set_phase(WIFI_PHASE_PIN);
        } else {
            stop_sockets();
            set_phase(WIFI_PHASE_DOWN);
        }
        return;
    }
    if (g_kind == KIND_LG) {
        if (!g_ctl) {
            set_phase(WIFI_PHASE_DOWN);
            return;
        }
        snprintf(g_tx, sizeof(g_tx),
                 "{\"type\":\"request\",\"id\":\"pin\",\"uri\":\"ssap://pairing/setPin\",\"payload\":{\"pin\":\"%s\"}}",
                 pin);
        set_phase(ws_send(*g_ctl, g_tx) ? WIFI_PHASE_ALLOW : WIFI_PHASE_DOWN);
        return;
    }
    if (g_kind != KIND_SONY) {
        set_phase(WIFI_PHASE_PIN);
        return;
    }
    uint8_t raw[12];
    int n = 0;
    raw[n++] = ':';
    for (int i = 0; pin[i] && n < (int)sizeof(raw); ++i) raw[n++] = (uint8_t)pin[i];
    char auth[24];
    b64(raw, n, auth, sizeof(auth));
    char header[40];
    snprintf(header, sizeof(header), "Basic %s", auth);
    char url[56];
    snprintf(url, sizeof(url), "http://%s/sony/accessControl", g_ip);
    char cookie[180];
    cookie[0] = 0;
    int code = http_req(url, true, "application/json",
                        "{\"method\":\"actRegister\",\"id\":8,\"version\":\"1.0\",\"params\":[{\"clientid\":\"MetaTV:1\",\"nickname\":\"META TV\",\"level\":\"private\"},[{\"function\":\"WOL\",\"value\":\"yes\"}]]}",
                        "Authorization", header, nullptr, nullptr, nullptr, 0, cookie, sizeof(cookie));
    if (!current()) return;
    if (cookie[0] && code > 0) {
        copy_cap(g_secret, sizeof(g_secret), cookie);
        secret_save('y', g_secret);
        set_phase(WIFI_PHASE_READY);
        return;
    }
    set_phase(WIFI_PHASE_PIN);
}

static void job_open(const void* arg) {
    const OpenArg* a = static_cast<const OpenArg*>(arg);
    stop_all();
    g_session = a->session;
    g_kind = (Kind)a->kind;
    copy_cap(g_ip, sizeof(g_ip), a->ip);
    g_secret[0] = 0;
    g_ptr_asked = false;
    g_reopen = false;
    g_reopen_used = false;
    if (!current()) {
        g_kind = KIND_NONE;
        return;
    }
    connect_now();
}

static void job_key(const void* arg) {
    const KeyArg* a = static_cast<const KeyArg*>(arg);
    g_keys_waiting.fetch_sub(1);
    if (a->session != g_session || !current()) return;
    if (!send_key(a->key) && current()) g_key_failed.store(true);
}

static void job_pin(const void* arg) {
    const PinArg* a = static_cast<const PinArg*>(arg);
    if (a->session != g_session || !current()) return;
    send_pin(a->pin);
}

// Between jobs: read what the TV says on its sockets, and let go of them once
// the loop closed the remote.
static void worker_idle() {
    if (g_kind == KIND_NONE) return;
    if (!current()) {
        stop_all();
        g_kind = KIND_NONE;
        return;
    }
    if (g_kind == KIND_ANDROIDTV) {
        androidtv_pump();
        return;
    }
    if (g_ctl) pump_socket(g_ctl);
    if (g_btn && g_btn != g_ctl) pump_socket(g_btn);
    if (g_reopen && g_kind == KIND_SAMSUNG) {
        g_reopen = false;
        stop_all();
        bool ok = samsung_open(false, 8001);
        if (!ok && current()) ok = samsung_open(true, 8002);
        set_phase(ok ? WIFI_PHASE_ALLOW : WIFI_PHASE_DOWN);
    }
}

// ---- Arduino loop ----

void wifi_remote_begin(const char* ip, const char* brand) {
    g_ui_session = (g_ui_session + 1) & 0xFFFFFF;
    g_ui_kind = kind_of(brand);
    g_resolved_kind.store(g_ui_kind);
    g_pin[0] = 0;
    g_changed.store(false);
    g_key_failed.store(false);
    g_notice_ready.store(false);
    portENTER_CRITICAL(&g_notice_mux);
    g_notice[0] = 0;
    portEXIT_CRITICAL(&g_notice_mux);
    if (!ip || !ip[0] || g_ui_kind == KIND_NONE) {
        ui_phase(WIFI_PHASE_IR);
        return;
    }
    OpenArg a;
    memset(&a, 0, sizeof(a));
    a.session = g_ui_session;
    a.kind = g_ui_kind;
    copy_cap(a.ip, sizeof(a.ip), ip);
    net_set_idle(worker_idle);
    // The phase goes first. Whatever the worker sets after that is newer.
    ui_phase(g_keygen_busy.load() ? WIFI_PHASE_KEYGEN : WIFI_PHASE_WAIT);
    if (!net_post(job_open, &a, sizeof(a))) ui_phase(WIFI_PHASE_DOWN);
}

void wifi_remote_end() {
    // A new number is enough. The worker sees it between jobs, closes the
    // sockets, and drops what was still queued for the old one.
    g_ui_session = (g_ui_session + 1) & 0xFFFFFF;
    g_ui_kind = KIND_NONE;
    g_resolved_kind.store(KIND_NONE);
    g_notice_ready.store(false);
    portENTER_CRITICAL(&g_notice_mux);
    g_notice[0] = 0;
    portEXIT_CRITICAL(&g_notice_mux);
    ui_phase(WIFI_PHASE_OFF);
}

bool wifi_remote_poll() { return g_changed.exchange(false); }

bool wifi_remote_take_notice(char* out, int cap) {
    if (!g_notice_ready.exchange(false)) return false;
    bool same = false;
    portENTER_CRITICAL(&g_notice_mux);
    same = (g_notice_session == g_ui_session) && g_notice[0] != 0;
    if (same) copy_cap(out, cap, g_notice);
    g_notice[0] = 0;
    portEXIT_CRITICAL(&g_notice_mux);
    return same;
}

bool wifi_remote_keygen_busy() { return g_keygen_busy.load(); }

WifiPhase wifi_remote_phase() { return phase_now(); }

const char* wifi_remote_status() {
    switch (phase_now()) {
        case WIFI_PHASE_WAIT: return "Connecting";
        case WIFI_PHASE_KEYGEN: return "Gerando chave (so na 1a vez)";
        case WIFI_PHASE_ALLOW: return "Allow on the TV";
        case WIFI_PHASE_PIN: return "Type the TV pin";
        case WIFI_PHASE_READY: return "Ready";
        case WIFI_PHASE_IR: return "This TV uses IR";
        case WIFI_PHASE_DOWN: return "Keys use IR";
        default: return "";
    }
}

const char* wifi_remote_pin() { return g_pin; }

bool wifi_remote_send(int key_id) {
    if (phase_now() != WIFI_PHASE_READY) return false;
    uint8_t kind = g_resolved_kind.load();
    // This brand has no name for the key: say so now instead of queueing it.
    bool roku_power = kind == KIND_ROKU && key_id == KEY_POWER;
    bool atv_key = kind == KIND_ANDROIDTV && androidtv_keycode(key_id) > 0;
    if (!roku_power && !atv_key && !map_key(kind, key_id)) return false;
    // A slow TV must not collect presses that play back after the key is released.
    if (g_keys_waiting.load() >= 3) return false;
    KeyArg a;
    memset(&a, 0, sizeof(a));
    a.session = g_ui_session;
    a.key = (uint8_t)key_id;
    g_keys_waiting.fetch_add(1);
    if (!net_post(job_key, &a, sizeof(a))) {
        g_keys_waiting.fetch_sub(1);
        return false;
    }
    return true;
}

bool wifi_remote_failed() { return g_key_failed.exchange(false); }

void wifi_remote_type(char c) {
    if (phase_now() != WIFI_PHASE_PIN) return;
    uint8_t kind = g_resolved_kind.load();
    int n = (int)strlen(g_pin);
    if (kind == KIND_ANDROIDTV) {
        if (n >= 6) return;
        if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 'A');
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return;
        g_pin[n] = c;
        g_pin[n + 1] = 0;
        return;
    }
    if (c < '0' || c > '9') return;
    if (n >= 8) return;
    g_pin[n] = c;
    g_pin[n + 1] = 0;
}

void wifi_remote_backspace() {
    int n = (int)strlen(g_pin);
    if (n <= 0) return;
    g_pin[n - 1] = 0;
}

bool wifi_remote_submit_pin() {
    if (phase_now() != WIFI_PHASE_PIN) return false;
    uint8_t kind = g_resolved_kind.load();
    int len = (int)strlen(g_pin);
    if (kind == KIND_ANDROIDTV) {
        if (len != 6) return false;
    } else if (kind == KIND_LG || kind == KIND_SONY) {
        if (len < 4) return false;
    } else {
        return false;
    }
    PinArg a;
    memset(&a, 0, sizeof(a));
    a.session = g_ui_session;
    copy_cap(a.pin, sizeof(a.pin), g_pin);
    // "Connecting" until the TV answers. The worker sets what comes next.
    ui_phase(WIFI_PHASE_WAIT);
    if (!net_post(job_pin, &a, sizeof(a))) {
        ui_phase(WIFI_PHASE_PIN);
        return false;
    }
    g_pin[0] = 0;
    return true;
}
