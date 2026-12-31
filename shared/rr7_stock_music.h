#pragma once

#include <cstdint>

bool rr7_stock_music_start(uint32_t owner, uint32_t slot);
void rr7_stock_music_stop(uint32_t owner);
bool rr7_stock_music_pause(uint32_t owner, bool paused);
bool rr7_stock_music_gain(uint32_t owner, float gain);
void rr7_stock_music_mix(float* stereo, uint32_t frames);
void rr7_stock_music_shutdown();
