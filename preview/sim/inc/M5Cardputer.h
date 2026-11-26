// Stand-in for the Cardputer: a 240x135 sprite as the screen, a scripted
// keyboard, and nothing behind the speaker and the battery.
#pragma once

#include <stdint.h>
#include <vector>

#include <lgfx/v1/LGFXBase.hpp>
#include <lgfx/v1/LGFX_Sprite.hpp>
#include <lgfx/v1/lgfx_fonts.hpp>

using lgfx::textdatum_t;

// On the device these two are Arduino's.
inline unsigned long millis() { return lgfx::millis(); }
inline void delay(unsigned long ms) { lgfx::delay(ms); }

class M5Canvas : public lgfx::LGFX_Sprite {
public:
    M5Canvas(lgfx::LovyanGFX* parent = nullptr) : lgfx::LGFX_Sprite(parent) {}
};

struct Keyboard_Class {
    struct KeysState {
        bool tab = false;
        bool enter = false;
        bool space = false;
        bool del = false;
        bool fn = false;
        bool ctrl = false;
        std::vector<char> word;
    };
    bool isChange();
    bool isPressed();
    KeysState keysState();
};

struct SimSpeaker {
    void tone(float, uint32_t) {}
};

struct SimCardputer {
    lgfx::LGFX_Sprite Display;
    Keyboard_Class Keyboard;
    SimSpeaker Speaker;
};

struct SimPower {
    int getBatteryLevel() { return 87; }
};

struct SimM5 {
    SimPower Power;
};

extern SimCardputer M5Cardputer;
extern SimM5 M5;
