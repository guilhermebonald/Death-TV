// What the test script can set behind the interface's back.
#pragma once

#include <M5Cardputer.h>

#include "cast_net.h"
#include "wifi_remote.h"

struct SimCast {
    bool on = false;
    CastView view = CAST_NETS;
    int sel = 0;
    int count = 0;
    CastRow rows[8];
    char ssid[33] = "";
    char detail[48] = "";
    int progress = -1;
    char field[96] = "";
    bool confirming = false;
    bool editing = false;
    char tv_brand[16] = "";
    char tv_name[28] = "";
    char tv_ip[16] = "";
    bool touched = false;
};

extern SimCast sim_cast;
extern WifiPhase sim_phase;
extern char sim_pin[10];

void sim_key(const Keyboard_Class::KeysState& keys);
void sim_release();
void sim_advance(uint32_t ms);
void sim_rows(int count, const char* const titles[], const char* const subs[], const char* const extras[]);
