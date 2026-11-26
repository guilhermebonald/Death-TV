// Walks the interface through its screens with scripted keys and saves each
// one as a BMP. Rendering is the firmware's own code with the real fonts.
#include <stdio.h>
#include <string.h>

#include <M5Cardputer.h>

#include "sim.h"
#include "ui_manager.h"

static int g_n = 0;
static const char* g_dir = "out";

static void shot(const char* name) {
    char path[300];
    snprintf(path, sizeof(path), "%s/%02d-%s.bmp", g_dir, ++g_n, name);
    FILE* f = fopen(path, "wb");
    if (!f) {
        printf("cannot write %s\n", path);
        return;
    }
    const int w = 240;
    const int h = 135;
    const int size = 54 + w * h * 3;
    unsigned char head[54] = {'B', 'M'};
    head[2] = (unsigned char)size;
    head[3] = (unsigned char)(size >> 8);
    head[4] = (unsigned char)(size >> 16);
    head[10] = 54;
    head[14] = 40;
    head[18] = (unsigned char)w;
    head[22] = (unsigned char)h;
    head[26] = 1;
    head[28] = 24;
    fwrite(head, 1, 54, f);
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) {
            auto c = M5Cardputer.Display.readPixelRGB(x, y);
            unsigned char bgr[3] = {c.b, c.g, c.r};
            fwrite(bgr, 1, 3, f);
        }
    }
    fclose(f);
    printf("%s\n", path);
}

static void loops(int n) {
    for (int i = 0; i < n; ++i) ui_loop();
}

static void tap(const Keyboard_Class::KeysState& keys) {
    sim_key(keys);
    loops(1);
    sim_release();
    loops(1);
}

static void ch(char c) {
    Keyboard_Class::KeysState keys;
    keys.word.push_back(c);
    tap(keys);
}

static void enter() {
    Keyboard_Class::KeysState keys;
    keys.enter = true;
    tap(keys);
}

static void esc() { ch('`'); }

static void rest() {
    sim_advance(1200);
    loops(2);
}

static void view(CastView v) {
    sim_cast.view = v;
    sim_cast.touched = true;
    loops(2);
}

static void phase(WifiPhase p) {
    sim_phase = p;
    sim_cast.touched = true;
    loops(2);
}

static void say(const char* text) { snprintf(sim_cast.detail, sizeof(sim_cast.detail), "%s", text); }

int main(int argc, char** argv) {
    if (argc > 1) g_dir = argv[1];
    M5Cardputer.Display.setColorDepth(16);
    M5Cardputer.Display.createSprite(240, 135);
    ui_begin();

    loops(2);
    shot("abertura");
    sim_advance(2000);
    loops(2);
    shot("regiao-primeira-vez");
    // Brasil is preselected on the first start.
    enter();
    loops(1);
    shot("controle-sem-tv");

    ch('2');
    shot("buscar");
    ch('/');
    ch('/');
    ch('t');
    shot("buscar-outra-marca");
    ch('a');
    sim_advance(200);
    loops(3);
    shot("buscar-auto");
    ch('a');
    ch('g');
    rest();
    shot("controle-ir");
    ch('p');
    shot("controle-tecla-liga");
    ch(';');
    shot("controle-tecla-cima");
    rest();
    ch('s');
    shot("salvar-nome");
    enter();
    loops(1);
    shot("aviso-salvo");
    rest();

    ch('3');
    shot("brute-force");
    enter();
    loops(6);
    shot("brute-force-rodando");
    enter();

    ch('4');
    shot("ar");
    ch('p');
    shot("ar-ligado");
    ch(';');
    ch('m');
    ch('v');
    shot("ar-ajustes");
    ch('a');
    loops(3);
    shot("ar-busca");
    ch('a');
    rest();

    ch('6');
    shot("mais");
    ch('.');
    ch('.');
    ch('.');
    ch('.');
    shot("mais-rolado");
    ch('.');
    enter();
    shot("salvos");
    esc();
    ch('.');
    enter();
    shot("marcas");
    esc();
    ch('.');
    enter();
    shot("regiao");
    esc();
    ch('.');
    ch('.');
    enter();
    shot("ajuda");
    ch('.');
    ch('.');
    ch('.');
    shot("ajuda-rolada");
    esc();

    ch('5');
    shot("rede-desligada");
    snprintf(sim_cast.ssid, sizeof(sim_cast.ssid), "Casa-5G");
    const char* const nets[] = {"Casa-5G", "Vizinho_2.4G", "CLARO_WIFI_8F2A", "Padaria"};
    const char* const nets_sub[] = {"salva", "", "", ""};
    enter();
    sim_rows(4, nets, nets_sub, nullptr);
    loops(2);
    shot("rede-redes");
    snprintf(sim_cast.field, sizeof(sim_cast.field), "minhasenha2026");
    view(CAST_KEY);
    shot("rede-senha");
    sim_cast.progress = 45;
    view(CAST_JOIN);
    shot("rede-entrando");
    sim_cast.progress = -1;
    say("Sem resposta");
    view(CAST_FAIL);
    shot("rede-falhou");
    say("Procurando TVs");
    sim_cast.progress = 60;
    view(CAST_SEEK);
    shot("rede-procurando-tvs");
    sim_cast.progress = -1;
    say("Mesma rede Wi-Fi da TV");
    view(CAST_EMPTY);
    shot("rede-nenhuma-tv");
    const char* const tvs[] = {"[LG] webOS TV OLED55C2", "TV da sala"};
    const char* const tvs_sub[] = {"LG", "Samsung"};
    const char* const tvs_ip[] = {"192.168.0.23", "192.168.0.31"};
    sim_rows(2, tvs, tvs_sub, tvs_ip);
    sim_cast.sel = 1;
    say("2 TVs");
    view(CAST_LIST);
    shot("rede-lista-tvs");
    snprintf(sim_cast.tv_name, sizeof(sim_cast.tv_name), "TV da sala");
    snprintf(sim_cast.tv_brand, sizeof(sim_cast.tv_brand), "Samsung");
    snprintf(sim_cast.tv_ip, sizeof(sim_cast.tv_ip), "192.168.0.31");
    sim_cast.count = 4;
    sim_cast.sel = 0;
    say("");
    view(CAST_TV);
    shot("rede-acoes-da-tv");
    const char* const links[] = {"Clipe da festa", "Aula de violão", "Adicionar link"};
    sim_rows(3, links, nullptr, nullptr);
    sim_cast.sel = 0;
    view(CAST_LINKS);
    shot("rede-videos");
    sim_cast.confirming = true;
    say("Apagar este vídeo?");
    view(CAST_LINKS);
    sim_cast.touched = true;
    loops(2);
    shot("rede-videos-apagar");
    sim_cast.confirming = false;
    say("");
    snprintf(sim_cast.field, sizeof(sim_cast.field), "https://youtu.be/dQw4w9WgXcQ");
    view(CAST_URL);
    shot("rede-link");
    say("Link inválido");
    snprintf(sim_cast.field, sizeof(sim_cast.field), "youtube.com/meucanal");
    sim_cast.touched = true;
    loops(2);
    shot("rede-link-invalido");
    say("");
    snprintf(sim_cast.field, sizeof(sim_cast.field), "Clipe da festa");
    view(CAST_LABEL);
    shot("rede-nome-do-video");
    say("Vídeo enviado");
    view(CAST_SENT);
    shot("rede-enviado");

    say("");
    sim_phase = WIFI_PHASE_WAIT;
    view(CAST_PAD);
    shot("wifi-conectando");
    phase(WIFI_PHASE_ALLOW);
    shot("wifi-permita");
    snprintf(sim_pin, sizeof(sim_pin), "4821");
    phase(WIFI_PHASE_PIN);
    shot("wifi-pin");
    phase(WIFI_PHASE_READY);
    rest();
    shot("wifi-pronto");
    ch('m');
    shot("wifi-tecla-mudo");
    rest();
    phase(WIFI_PHASE_DOWN);
    shot("wifi-sem-resposta");
    phase(WIFI_PHASE_IR);
    shot("wifi-so-ir");
    printf("done %d\n", g_n);
    return 0;
}
