// A clock the test script owns, and the library's own PC platform layer.
#include <SDL.h>

static uint64_t g_us = 0;

extern "C" {
uint32_t SDL_GetTicks(void) { return (uint32_t)(g_us / 1000); }
// Each look at the clock moves it, so the library's busy waits end.
uint64_t SDL_GetPerformanceCounter(void) {
    g_us += 250;
    return g_us;
}
uint64_t SDL_GetPerformanceFrequency(void) { return 1000000; }
void SDL_Delay(uint32_t ms) { g_us += (uint64_t)ms * 1000; }
}

void sim_advance(uint32_t ms) { g_us += (uint64_t)ms * 1000; }

#define LGFX_V1_IMPLEMENTATION
#include <lgfx/v1/platforms/sdl/common.inl>
