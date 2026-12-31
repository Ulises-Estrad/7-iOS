#pragma once

#include "ppu_recomp.h"

uint32_t rr7_option_native_label(uint32_t label);
uint32_t rr7_av_last(uint32_t object, uint32_t address);
uint32_t rr7_av_available(uint32_t object, uint32_t address);
uint32_t rr7_av_id(uint32_t object, uint32_t address);
uint32_t rr7_av_play_id(uint32_t object, uint32_t id);
void rr7_av_mark_played(uint32_t object, uint32_t address);
bool rr7_av_choose_song(ppu_context* ctx);
bool rr7_race_super_shuffle(ppu_context*,uint32_t,uint32_t);
void rr7_net_disc_publish_rows(ppu_context* ctx);
bool rr7_net_disc_get_row(ppu_context* ctx);
bool rr7_net_disc_is_downloaded(ppu_context* ctx);
bool rr7_net_disc_available(ppu_context* ctx);
bool rr7_net_disc_lookup_text(ppu_context* ctx);
bool rr7_net_disc_start(ppu_context* ctx);
void rr7_net_disc_stop_owner(ppu_context* ctx);
bool rr7_stock_disc_start(ppu_context* ctx);
bool rr7_race_music_pause(ppu_context* ctx, bool paused);
bool rr7_stock_disc_gain(ppu_context* ctx);
bool rr7_net_disc_count_for_disc(ppu_context* ctx);
bool rr7_net_disc_song_at(ppu_context* ctx);
bool rr7_net_disc_song_disc(ppu_context* ctx);
bool rr7_net_disc_song_position(ppu_context* ctx);
bool rr7_net_disc_song_title(ppu_context* ctx);
bool rr7_net_disc_song_artist(ppu_context* ctx);
uint32_t rr7_flyover_disc_position(uint32_t disc, uint32_t count, uint32_t stored);
bool rr7_net_disc_random_song(ppu_context* ctx);

extern "C" void rr7_net_disc_mix(float* stereo, uint32_t frames);
