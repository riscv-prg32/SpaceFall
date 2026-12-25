/*
 * Host stand-in for the parts of the PRG32 ABI that Space Fall calls.
 *
 * Graphics follow components/prg32/prg32_framebuffer.c and prg32_sprite.c:
 * an 8-bit indexed 320x200 game area, a 256-entry palette (16 system colours,
 * the 6x6x6 cube, a grey ramp), RGB565 colours mapped with the same
 * truncating cube lookup, and packed 1/2/4/8-bpp indexed sprites. Snapshots
 * return the 320x240 screen with the firmware's 20-pixel bands left black.
 *
 * The microSD card is an in-memory folder that follows the rules of
 * docs/software/abi.md#files-on-the-microsd-card: names, modes, four
 * handles, end of file, list order and every error code the game checks.
 */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOST_BAND 20
static uint8_t host_fb[PRG32_GAME_W * PRG32_GAME_H];
static uint16_t host_palette[256];
static uint32_t host_ticks;
static uint32_t host_input;

/* ---- palette and colour mapping (prg32_gfx_common.h) ---- */
static uint16_t host_cube_color(unsigned index) {
  if (index < 232) {
    unsigned v = index - 16u, r = v / 36u, g = (v / 6u) % 6u, b = v % 6u;
    return (uint16_t)(((r * 31u / 5u) << 11) | ((g * 63u / 5u) << 5) | (b * 31u / 5u));
  } else {
    unsigned gray = (index - 232u) * 255u / 23u;
    return (uint16_t)(((gray * 31u / 255u) << 11) | ((gray * 63u / 255u) << 5) | (gray * 31u / 255u));
  }
}
static void host_palette_reset(void) {
  static const uint16_t sys[16] = {0x0000, 0xffff, 0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f,
                                   0x8410, 0xc618, 0x8000, 0x0400, 0x0010, 0x8400, 0x0410, 0x8010};
  unsigned i;
  for (i = 0; i < 256; i++) host_palette[i] = i < 16 ? sys[i] : host_cube_color(i);
}
static uint8_t host_index(uint16_t c) {
  static const uint16_t named[8] = {0x0000, 0xffff, 0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f};
  unsigned i, r, g, b;
  for (i = 0; i < 8; i++) if (c == named[i]) return (uint8_t)i;
  r = ((c >> 11) & 31u) * 5u / 31u;
  g = ((c >> 5) & 63u) * 5u / 63u;
  b = (c & 31u) * 5u / 31u;
  return (uint8_t)(16u + r * 36u + g * 6u + b);
}
static void host_put(int x, int y, uint8_t i) {
  if (x >= 0 && x < PRG32_GAME_W && y >= 0 && y < PRG32_GAME_H) host_fb[y * PRG32_GAME_W + x] = i;
}

/* ---- drawing ---- */
static int host_draw_calls;
void prg32_palette_set(uint8_t index, uint16_t rgb565) { host_palette[index] = rgb565; }
uint16_t prg32_palette_get(uint8_t index) { return host_palette[index]; }
void prg32_gfx_clear_indexed(uint8_t index) { memset(host_fb, index, sizeof host_fb); }
void prg32_gfx_pixel_indexed(int x, int y, uint8_t index) { host_draw_calls++; host_put(x, y, index); }
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index) {
  int i, j;
  host_draw_calls++;
  for (j = 0; j < h; j++) for (i = 0; i < w; i++) host_put(x + i, y + j, index);
}
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color) { prg32_gfx_rect_indexed(x, y, w, h, host_index(color)); }
void prg32_sprite_draw_indexed(int x, int y, const prg32_indexed_sprite_t *s, uint32_t frame) {
  size_t frame_bytes;
  const uint8_t *data;
  int px, py;
  host_draw_calls++;
  if (!s || !s->pixels || !s->palette || frame >= s->frame_count) { fprintf(stderr, "bad sprite draw\n"); abort(); }
  frame_bytes = ((size_t)s->width * s->height * s->bits_per_pixel + 7u) / 8u;
  data = s->pixels + frame * frame_bytes;
  for (py = 0; py < s->height; py++) {
    for (px = 0; px < s->width; px++) {
      size_t bit = ((size_t)py * s->width + (size_t)px) * s->bits_per_pixel;
      unsigned v = (data[bit / 8] >> (8 - s->bits_per_pixel - bit % 8)) & ((1u << s->bits_per_pixel) - 1u);
      if ((int)v == s->transparent_index || v >= s->palette_count) continue;
      host_put(x + px, y + py, host_index(s->palette[v]));
    }
  }
}
int prg32_gfx_snapshot_row_rgb565(int y, uint16_t *out, size_t pixels) {
  int x;
  if (!out || pixels < PRG32_LCD_W || y < 0 || y >= PRG32_LCD_H) return -1;
  for (x = 0; x < PRG32_LCD_W; x++) {
    int gy = y - HOST_BAND;
    out[x] = (gy >= 0 && gy < PRG32_GAME_H) ? host_palette[host_fb[gy * PRG32_GAME_W + x]] : 0;
  }
  return PRG32_LCD_W;
}

/* ---- time and input ---- */
uint32_t prg32_ticks_ms(void) { return host_ticks += 1; }
uint32_t prg32_input_read(void) { return host_input; }
static int32_t host_axis;
static int host_analog;
int32_t prg32_input_axis_x(void) { return host_axis; }
int prg32_input_has_analog(void) { return host_analog; }

/* ---- multiplayer: a room whose other players the test moves by hand ---- */
static int host_mp_available = 1, host_mp_joined, host_mp_joins, host_mp_leaves, host_mp_ticks, host_mp_peers;
static uint32_t host_mp_id = 1;
static char host_mp_room[64];
static prg32_player_state_t host_mp_me, host_mp_peer[8];
void prg32_multiplayer_init(void) {}
bool prg32_multiplayer_available(void) { return host_mp_available; }
int prg32_multiplayer_join(const char *signature, uint32_t flags) {
  if (host_mp_joined || !(flags & PRG32_MP_FLAG_ENABLE)) return -1;
  snprintf(host_mp_room, sizeof host_mp_room, "%s", signature);
  host_mp_joined = 1;
  host_mp_joins++;
  return 0;
}
int prg32_multiplayer_leave(void) { host_mp_joined = 0; host_mp_leaves++; return 0; }
void prg32_multiplayer_tick(void) { if (!host_mp_joined) abort(); host_mp_ticks++; }
uint32_t prg32_multiplayer_local_player_id(void) { return host_mp_joined ? host_mp_id : 0; }
int prg32_multiplayer_set_local_state(int16_t x, int16_t y, uint16_t sprite, uint16_t flags) {
  host_mp_me.x = x; host_mp_me.y = y; host_mp_me.sprite = sprite; host_mp_me.flags = flags;
  return 0;
}
int prg32_multiplayer_set_input(uint32_t input) { if (input > 127u) abort(); host_mp_me.input = input; return 0; }
int prg32_multiplayer_get_peer_count(void) { return host_mp_joined ? host_mp_peers : 0; }
int prg32_multiplayer_get_peer(int index, prg32_player_state_t *out) {
  if (index < 0 || index >= host_mp_peers) return -1;
  *out = host_mp_peer[index];
  return 0;
}

/* ---- audio ---- */
static int host_mod_plays, host_mod_stops, host_sfx, host_last_song_len, host_mod_bad;
static uint8_t host_music_volume = 255;
int prg32_audio_mod_play(const uint8_t *mod, uint32_t size, uint8_t flags) {
  (void)flags;
  host_mod_plays++;
  if (size < 1084 || memcmp(mod + 1080, "M.K.", 4) != 0 || mod[950] == 0) host_mod_bad++;
  host_last_song_len = mod[950];
  return 0;
}
void prg32_audio_mod_stop(void) { host_mod_stops++; }
int prg32_audio_play_sample_pan(uint16_t id, uint8_t volume, uint16_t pitch, int8_t pan) {
  (void)volume;
  if (id >= 17 || pitch == 0 || pan < -64 || pan > 63) { fprintf(stderr, "bad sfx %u\n", id); abort(); }
  host_sfx++;
  return 0;
}
static int host_voice, host_voice_age;
int prg32_audio_play_sample_handle(uint16_t id, uint8_t volume, uint16_t pitch, int8_t pan) {
  prg32_audio_play_sample_pan(id, volume, pitch, pan);
  host_voice_age = 0;
  return ++host_voice;
}
int prg32_audio_voice_playing(int handle) { return handle == host_voice && host_voice_age++ < 12; }
int prg32_audio_voice_set_pan(int handle, int8_t pan) { (void)handle; if (pan < -64 || pan > 63) abort(); return 0; }
int prg32_audio_voice_set_pitch(int handle, uint16_t pitch) { (void)handle; if (pitch == 0) abort(); return 0; }
int prg32_audio_reserve_voices(uint8_t bus, uint8_t count) { (void)bus; (void)count; return 0; }
void prg32_audio_set_bus_volume(uint8_t bus, uint8_t volume) { if (bus == PRG32_AUDIO_BUS_MUSIC) host_music_volume = volume; }

/* ---- flash save slots ---- */
static uint8_t host_save[256];
static int host_save_size = -1, host_save_writes;
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size) {
  (void)schema;
  if (slot != 0 || size > sizeof host_save) return PRG32_SAVE_ERR_INVALID;
  memcpy(host_save, data, size);
  host_save_size = (int)size;
  host_save_writes++;
  return 0;
}
int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity) {
  if (slot != 0 || host_save_size < 0) return PRG32_SAVE_ERR_NOT_FOUND;
  if (capacity < (uint32_t)host_save_size) return PRG32_SAVE_ERR_TOO_SMALL;
  memcpy(buffer, host_save, (size_t)host_save_size);
  return host_save_size;
}

/* ---- microSD card ---- */
#define HOST_SD_FILES 64
typedef struct { char name[32]; uint8_t *data; uint32_t size, cap; int used; } host_file_t;
typedef struct { int used, file; uint32_t mode, pos; int eof; } host_handle_t;
static host_file_t host_files[HOST_SD_FILES];
static host_handle_t host_handles[PRG32_SD_MAX_OPEN];
static int host_card = 1, host_sd_calls;

static int host_upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int host_same(const char *a, const char *b) {
  while (*a && *b) if (host_upper(*a++) != host_upper(*b++)) return 0;
  return *a == *b;
}
static int host_name_ok(const char *n) {
  size_t len = 0, stem = 0;
  if (!n) return 0;
  while (n[len]) {
    char c = n[len];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
      return 0;
    len++;
  }
  if (len == 0 || len >= PRG32_SD_NAME_MAX || n[0] == '.') return 0;
  while (n[stem] && n[stem] != '.') stem++;
  if (stem == 3) {
    static const char *dev[4] = {"CON", "PRN", "AUX", "NUL"};
    int k;
    for (k = 0; k < 4; k++)
      if (host_upper(n[0]) == dev[k][0] && host_upper(n[1]) == dev[k][1] && host_upper(n[2]) == dev[k][2]) return 0;
  }
  if (stem == 4 && n[3] >= '1' && n[3] <= '9') {
    int a = host_upper(n[0]), b = host_upper(n[1]), c = host_upper(n[2]);
    if ((a == 'C' && b == 'O' && c == 'M') || (a == 'L' && b == 'P' && c == 'T')) return 0;
  }
  return 1;
}
static int host_find(const char *n) {
  int i;
  for (i = 0; i < HOST_SD_FILES; i++) if (host_files[i].used && host_same(host_files[i].name, n)) return i;
  return -1;
}
static void host_sd_reset(int card) {
  int i;
  for (i = 0; i < HOST_SD_FILES; i++) { free(host_files[i].data); memset(&host_files[i], 0, sizeof host_files[i]); }
  memset(host_handles, 0, sizeof host_handles);
  host_card = card;
}
static void host_sd_put(const char *name, const void *data, uint32_t size) {
  int i = host_find(name);
  if (i < 0) for (i = 0; i < HOST_SD_FILES && host_files[i].used; i++) {}
  host_files[i].used = 1;
  strcpy(host_files[i].name, name);
  free(host_files[i].data);
  host_files[i].data = malloc(size ? size : 1);
  memcpy(host_files[i].data, data, size);
  host_files[i].size = host_files[i].cap = size;
}
static const host_file_t *host_sd_get(const char *name) { int i = host_find(name); return i < 0 ? NULL : &host_files[i]; }

int prg32_sd_available(void) { host_sd_calls++; return host_card; }
int prg32_sd_open(const char *name, uint32_t mode) {
  int f, h;
  host_sd_calls++;
  if (!host_name_ok(name)) return PRG32_SD_ERR_NAME;
  if (mode > PRG32_SD_APPEND) return PRG32_SD_ERR_INVALID;
  if (!host_card) return PRG32_SD_ERR_UNAVAILABLE;
  for (h = 0; h < (int)PRG32_SD_MAX_OPEN && host_handles[h].used; h++) {}
  if (h == (int)PRG32_SD_MAX_OPEN) return PRG32_SD_ERR_TOO_MANY;
  f = host_find(name);
  if (mode == PRG32_SD_READ && f < 0) return PRG32_SD_ERR_NOT_FOUND;
  if (f < 0) {
    for (f = 0; f < HOST_SD_FILES && host_files[f].used; f++) {}
    if (f == HOST_SD_FILES) return PRG32_SD_ERR_FULL;
    memset(&host_files[f], 0, sizeof host_files[f]);
    host_files[f].used = 1;
    strcpy(host_files[f].name, name);
  }
  if (mode == PRG32_SD_WRITE) host_files[f].size = 0;
  host_handles[h].used = 1;
  host_handles[h].file = f;
  host_handles[h].mode = mode;
  host_handles[h].pos = mode == PRG32_SD_APPEND ? host_files[f].size : 0;
  host_handles[h].eof = 0;
  return h;
}
static host_handle_t *host_h(int h) { return (h >= 0 && h < (int)PRG32_SD_MAX_OPEN && host_handles[h].used) ? &host_handles[h] : NULL; }
int prg32_sd_read(int handle, void *buffer, uint32_t size) {
  host_handle_t *h = host_h(handle);
  host_file_t *f;
  uint32_t n;
  host_sd_calls++;
  if (!buffer) return PRG32_SD_ERR_INVALID;
  if (!host_card) return PRG32_SD_ERR_UNAVAILABLE;
  if (!h) return PRG32_SD_ERR_HANDLE;
  if (h->mode != PRG32_SD_READ) return PRG32_SD_ERR_INVALID;
  f = &host_files[h->file];
  n = h->pos < f->size ? f->size - h->pos : 0;
  if (n > size) n = size;
  memcpy(buffer, f->data + h->pos, n);
  h->pos += n;
  if (n < size) h->eof = 1;
  return (int)n;
}
int prg32_sd_eof(int handle) {
  host_handle_t *h = host_h(handle);
  if (!h) return PRG32_SD_ERR_HANDLE;
  if (h->mode != PRG32_SD_READ) return PRG32_SD_ERR_INVALID;
  return h->eof;
}
int prg32_sd_write(int handle, const void *data, uint32_t size) {
  host_handle_t *h = host_h(handle);
  host_file_t *f;
  host_sd_calls++;
  if (!data) return PRG32_SD_ERR_INVALID;
  if (!host_card) return PRG32_SD_ERR_UNAVAILABLE;
  if (!h) return PRG32_SD_ERR_HANDLE;
  if (h->mode == PRG32_SD_READ) return PRG32_SD_ERR_INVALID;
  f = &host_files[h->file];
  if (h->pos + size > f->cap) {
    uint32_t cap = (h->pos + size) * 2u + 64u;
    f->data = realloc(f->data, cap);
    f->cap = cap;
  }
  if (h->pos > f->size) memset(f->data + f->size, 0, h->pos - f->size);
  memcpy(f->data + h->pos, data, size);
  h->pos += size;
  if (h->pos > f->size) f->size = h->pos;
  return (int)size;
}
int prg32_sd_seek(int handle, uint32_t offset) {
  host_handle_t *h = host_h(handle);
  if (!h) return PRG32_SD_ERR_HANDLE;
  h->pos = offset;
  h->eof = 0;
  return 0;
}
int prg32_sd_close(int handle) {
  host_handle_t *h = host_h(handle);
  if (!h) return PRG32_SD_ERR_HANDLE;
  h->used = 0;
  return 0;
}
int prg32_sd_size(const char *name) {
  int f;
  if (!host_name_ok(name)) return PRG32_SD_ERR_NAME;
  if (!host_card) return PRG32_SD_ERR_UNAVAILABLE;
  f = host_find(name);
  return f < 0 ? PRG32_SD_ERR_NOT_FOUND : (int)host_files[f].size;
}
int prg32_sd_delete(const char *name) {
  int f, h;
  if (!host_name_ok(name)) return PRG32_SD_ERR_NAME;
  if (!host_card) return PRG32_SD_ERR_UNAVAILABLE;
  f = host_find(name);
  if (f < 0) return PRG32_SD_ERR_NOT_FOUND;
  for (h = 0; h < (int)PRG32_SD_MAX_OPEN; h++) if (host_handles[h].used && host_handles[h].file == f) return PRG32_SD_ERR_INVALID;
  free(host_files[f].data);
  memset(&host_files[f], 0, sizeof host_files[f]);
  return 0;
}
int prg32_sd_list(uint32_t index, char *name, uint32_t capacity) {
  int i;
  uint32_t k = 0;
  if (!name) return PRG32_SD_ERR_INVALID;
  if (!host_card) return PRG32_SD_ERR_UNAVAILABLE;
  for (i = 0; i < HOST_SD_FILES; i++) {
    if (!host_files[i].used) continue;
    if (k++ == index) {
      if (strlen(host_files[i].name) + 1 > capacity) return PRG32_SD_ERR_INVALID;
      strcpy(name, host_files[i].name);
      return (int)host_files[i].size;
    }
  }
  return PRG32_SD_ERR_NOT_FOUND;
}

/* ---- PPM output of the 320x200 game area ---- */
static void host_write_ppm(const char *path) {
  FILE *f = fopen(path, "wb");
  int i;
  if (!f) { perror(path); exit(1); }
  fprintf(f, "P6\n320 200\n255\n");
  for (i = 0; i < PRG32_GAME_W * PRG32_GAME_H; i++) {
    uint16_t c = host_palette[host_fb[i]];
    fputc((int)(((c >> 11) & 31u) * 255u / 31u), f);
    fputc((int)(((c >> 5) & 63u) * 255u / 63u), f);
    fputc((int)((c & 31u) * 255u / 31u), f);
  }
  fclose(f);
}
