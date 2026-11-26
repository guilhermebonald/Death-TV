// Stand-in for SDL: only the clock the graphics library asks for.
#pragma once
#define SDL_h_
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t SDL_GetTicks(void);
uint64_t SDL_GetPerformanceCounter(void);
uint64_t SDL_GetPerformanceFrequency(void);
void SDL_Delay(uint32_t ms);
#ifdef __cplusplus
}
#endif
