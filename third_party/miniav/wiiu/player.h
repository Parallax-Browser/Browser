#ifndef MINIAV_WIIU_PLAYER_H
#define MINIAV_WIIU_PLAYER_H
#include <stdint.h>
typedef struct { void *ctx; int (*read)(void *ctx, uint64_t off, void *dst, uint32_t len); uint64_t size; } wiiu_source;
enum { WIIU_PLAY_IDLE, WIIU_PLAY_DREW, WIIU_PLAY_ENDED, WIIU_PLAY_FAILED };
int    wiiu_player_open(const wiiu_source *src, int out_w, int out_h, int allow_hardware);
int    wiiu_player_step(const uint32_t **frame);
void   wiiu_player_pause(int paused);
void   wiiu_player_seek(double seconds);
int    wiiu_player_paused(void);
int    wiiu_player_buffering(void);
double wiiu_player_time(void);
double wiiu_player_duration(void);
const char *wiiu_player_decoder(void);
long   wiiu_player_audio_played(void);
const char *wiiu_player_hw_status(void);
const char *wiiu_player_error(void);
void   wiiu_player_close(void);
#endif
