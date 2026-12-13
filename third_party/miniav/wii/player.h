#ifndef MINIAV_WII_PLAYER_H
#define MINIAV_WII_PLAYER_H
#include <gccore.h>
#include <stdint.h>
typedef struct { void *ctx; int (*read)(void *ctx, uint64_t off, void *dst, uint32_t len); uint64_t size; } wii_source;
typedef struct {
    const uint32_t *pixels; int w, h, x, y, visible, changed;
    int screen_w, screen_h, pointer_x, pointer_y;
    const unsigned char *cursor_luma, *cursor_alpha; int cursor_w, cursor_h;
} wii_overlay;
enum { WII_PLAY_IDLE, WII_PLAY_DREW, WII_PLAY_ENDED, WII_PLAY_FAILED };
int    wii_player_open(const wii_source *src, GXRModeObj *mode, void *fb0, void *fb1);
int    wii_player_step(const wii_overlay *overlay);
void   wii_player_pause(int paused);
void   wii_player_seek(double seconds);
int    wii_player_paused(void);
int    wii_player_buffering(void);
double wii_player_time(void);
double wii_player_duration(void);
const char *wii_player_error(void);
void   wii_player_close(void);
#endif
