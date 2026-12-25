/*
 * SPACE FALL - an original PRG32 arcade shooter.
 *
 * Formation flight, diving attacks, a gravity snare that can steal your ship,
 * twin-ship rescues, power-ups, bonus "star gate" stages, four sectors that
 * each end in a boss, network squadrons and duels, an attract tour flown by an
 * autopilot, a hall of fame, and microSD support: high scores, lifetime
 * statistics, a flight log, BMP screenshots and a CARD CHECK self-test.
 *
 * Portable cartridge for the PRG32 ABI 1.20 (microSD files, prg32_sd_eof).
 * Every graphic, note and sound effect is original; see tools/.
 *
 * One frame: update() reads the controller and advances the world, draw()
 * paints the 320x200 viewport into PRG32's indexed framebuffer.
 */
#include <stdint.h>
#include "prg32.h"
#include "prg32_audio.h"
#include "prg32_multiplayer.h"
#include "art.h"
#include "art.c"
#include "music.h"
#include "music.c"
#include "sfx.h"

/* ------------------------------------------------------------------------
 * Freestanding helpers. Cartridges link with -nostdlib, so the compiler's
 * occasional memset/memcpy calls for struct copies must find these.
 * --------------------------------------------------------------------- */
#ifndef SPACEFALL_HOST
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memset(void *dst, int value, size_t count) {
  volatile uint8_t *d = (volatile uint8_t *)dst;
  while (count--) *d++ = (uint8_t)value;
  return dst;
}
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memcpy(void *dst, const void *src, size_t count) {
  volatile uint8_t *d = (volatile uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;
  while (count--) *d++ = *s++;
  return dst;
}
#endif

/* ------------------------------------------------------------------------
 * Screen layout and colours
 * --------------------------------------------------------------------- */
#define SW 320
#define SH 200
#define PF_X 56                 /* playfield: x 56..263, side panels around it */
#define PF_W 208
#define PF_R (PF_X + PF_W)
#define PF_CX (PF_X + PF_W / 2)
#define PLAYER_TOP 178          /* sprite top row of the player's ship */
#define PLAYER_CY (PLAYER_TOP + 8)
/* START, or C on boards without a START button (the ESP32-P4 DevKit). */
#define BTN_MENU (PRG32_BTN_START | PRG32_BTN_C)
#define FX(v) ((int32_t)(v) * 256)  /* pixels -> Q8 fixed point */
#define PX(v) ((int)((v) >> 8))

/* An RGB565 key that the firmware maps exactly onto colour-cube entry
 * (r, g, b), each 0..5 (see tools/generate_art.py). */
#define CUBE(r, g, b) ((uint16_t)(((((r) * 31 + 4) / 5) << 11) | \
                                  ((((g) * 63 + 4) / 5) << 5) | (((b) * 31 + 4) / 5)))
/* Custom palette entries 232..255 (by default a grey ramp nothing else uses):
 * the sky gradient, the snare beam and the twinkling stars. They are reached
 * only through the *_indexed drawing calls, so the cube stays intact. */
#define PAL_SKY 232   /* 12 entries */
#define PAL_BEAM 244  /* 4 entries */
#define PAL_STAR 248  /* 8 entries */
#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))

#define COL_PANEL CUBE(0, 0, 1)
#define COL_PANEL2 CUBE(0, 0, 2)
#define COL_EDGE CUBE(1, 2, 5)
#define COL_EDGE2 CUBE(0, 1, 3)
#define COL_BLACK CUBE(0, 0, 0)
#define COL_DARK CUBE(1, 0, 1)
#define COL_BAR CUBE(0, 4, 2)
#define COL_BAR_BG CUBE(0, 1, 1)
#define COL_RED CUBE(5, 1, 1)

/* ------------------------------------------------------------------------
 * Fixed-point trigonometry. Angles are 0..255 per turn with 0 pointing down
 * the screen (+y) and 64 pointing right; a heading keeps 8 more bits.
 * --------------------------------------------------------------------- */
static int32_t isin(uint8_t a) { return art_sin[a]; }
static int32_t icos(uint8_t a) { return art_sin[(uint8_t)(a + 64)]; }

/* The angle a with (sin a, cos a) pointing along (dx, dy). */
static uint8_t angle_to(int32_t dx, int32_t dy) {
  int32_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, t, a;
  if (ax == 0 && ay == 0) return 0;
  if (ax <= ay) {
    t = (ax << 8) / ay;                            /* tan, Q8 */
    a = (32 * t + 11 * t * (256 - t) / 256) / 256;  /* atan, 32 = 45 degrees */
  } else {
    t = (ay << 8) / ax;
    a = 64 - (32 * t + 11 * t * (256 - t) / 256) / 256;
  }
  if (dx >= 0 && dy >= 0) return (uint8_t)a;
  if (dx >= 0) return (uint8_t)(128 - a);
  if (dy < 0) return (uint8_t)(128 + a);
  return (uint8_t)(256 - a);
}

/* Sprite frame for a heading: sprites are drawn head-up (heading 128) and
 * rotated in 16 steps by tools/generate_art.py. */
static int dir_frame(uint16_t heading) { return ((uint8_t)((heading >> 8) + 128 + 8)) >> 4; }

/* xorshift32: deterministic, so the attract demo and the tests repeat. */
static uint32_t rng_state = 0x5EED1234u;
static uint32_t rnd(void) {
  uint32_t x = rng_state;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  return rng_state = x;
}
static int rnd_n(int n) { return n > 0 ? (int)(rnd() % (uint32_t)n) : 0; }

static int iabs(int v) { return v < 0 ? -v : v; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* ------------------------------------------------------------------------
 * Text: the bold 2-bpp arcade font of tools/font7.py, drawn as sprites so
 * that it is transparent over the stars.
 * --------------------------------------------------------------------- */
static int text_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void text(int x, int y, const char *s, int font, int shadow) {
  for (; *s; s++, x += 8) {
    unsigned c = (unsigned char)*s;
    uint8_t f = (c >= 32 && c < 128) ? art_font_map[c - 32] : 255;
    if (f == 255 || f == 0) continue;
    if (shadow) prg32_sprite_draw_indexed(x + 1, y + 1, &art_spr[SPR_FONT_SHADOW], f);
    prg32_sprite_draw_indexed(x, y, &art_spr[font], f);
  }
}
static void text_c(int cx, int y, const char *s, int font, int shadow) {
  text(cx - text_len(s) * 4, y, s, font, shadow);
}

/* Decimal digits of v into buf, padded with zeros to width (0 = no pad). */
static char *fmt_u(char *buf, uint32_t v, int width) {
  char tmp[12];
  int n = 0, i = 0;
  do { tmp[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < 11);
  while (n < width && n < 11) tmp[n++] = '0';
  while (n) buf[i++] = tmp[--n];
  buf[i] = 0;
  return buf;
}
/* Concatenate b onto a (a must have room); returns a. */
static char *cat(char *a, const char *b) {
  char *p = a;
  while (*p) p++;
  while (*b) *p++ = *b++;
  *p = 0;
  return a;
}
static void scopy(char *dst, const char *src, int cap) {
  int i = 0;
  while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
  dst[i] = 0;
}

/* ------------------------------------------------------------------------
 * Audio: one MOD module holds every song; samples in the AUDIO block.
 * --------------------------------------------------------------------- */
#define MUSIC_TITLE_VOLUME 200
#define MUSIC_BATTLE_VOLUME 120
static int cur_song = -1;
static int sound_on = 1;

static void music_play(int song, int force) {
  int i;
  if (song == cur_song && !force) return;
  prg32_audio_mod_stop();
  cur_song = song;
  if (song < 0) return;
  /* Rewrite the order list: byte 950 = length, 951 = restart, 952.. = orders. */
  music_mod[950] = music_lengths[song];
  music_mod[951] = 0;
  for (i = 0; i < 128; i++)
    music_mod[952 + i] = (uint8_t)(i < MUSIC_MAX_ORDERS ? music_orders[song][i] : MUSIC_PAD_PATTERN);
  prg32_audio_mod_play(music_mod, MUSIC_SIZE, (uint8_t)(music_loops[song] ? PRG32_AUDIO_MOD_LOOP : 0));
}
static int music_vol, duck_t;
static void music_volume(int v) {
  music_vol = v;
  prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, (uint8_t)(sound_on ? v : 0));
}
/* Big explosions push the music down for half a second. */
static void duck_update(void) {
  if (duck_t && sound_on) {
    duck_t--;
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, (uint8_t)(music_vol * (18 - duck_t) / 18));
  }
}

/* Effects pan with their horizontal position (+-44 of 64: mono-safe). */
static int pan_of(int x) { return clampi((x - PF_CX) * 44 / (PF_W / 2), -44, 44); }
static void sfx_at(int id, int pitch, int volume, int x) {
  int pan = pan_of(x);
  if (!sound_on) return;
  if (id == SFX_PBOOM) duck_t = 15;
  prg32_audio_play_sample_pan((uint16_t)id, (uint8_t)volume, (uint16_t)pitch, (int8_t)pan);
}
#define SFX(name, vol, x) sfx_at(SFX_##name, SFX_##name##_PITCH, (vol), (x))

/* Two sounds follow what makes them, through voice handles: the snare or
 * laser hum pans with its source, and a dive whistle also falls in pitch. */
static int hum_voice, dive_voice, dive_enemy;
static void sfx_follow(int id, int pitch, int volume, int x) {
  if (sound_on) hum_voice = prg32_audio_play_sample_handle((uint16_t)id, (uint8_t)volume, (uint16_t)pitch, (int8_t)pan_of(x));
}

/* ------------------------------------------------------------------------
 * Game state
 * --------------------------------------------------------------------- */
enum { MODE_TITLE, MODE_HALL, MODE_GAME, MODE_ENTRY, MODE_CARD, MODE_LOBBY };
enum { PH_INTRO, PH_PLAY, PH_CLEAR, PH_BONUS_RESULT, PH_GAMEOVER, PH_REPORT };
enum { PL_ALIVE, PL_DEAD, PL_PULLED, PL_HELD, PL_WAIT, PL_DOWN };
enum { T_MITE, T_HORNET, T_WARDEN, T_CAPTIVE, T_METEOR };
enum {
  E_FREE, E_ENTER, E_HOME, E_FORM, E_LEAVE, E_ATTACK, E_LOOPBACK, E_ESCORT,
  E_CAPGO, E_BEAM, E_EXIT, E_FALL
};
enum { IT_RAPID, IT_SPREAD, IT_SHIELD, IT_BOMB };
enum { NET_OFF, NET_SQUAD, NET_DUEL };

#define MAX_ENEMIES 44
#define MAX_SHOTS 30
#define MAX_BULLETS 40
#define MAX_BOOMS 18
#define MAX_ITEMS 4
#define MAX_SPARKS 40
#define POWER_FRAMES 420
#define MAX_POPS 6
#define MAX_STARS 70
#define SLOTS 50

typedef struct {
  int32_t x, y;          /* Q8 centre */
  uint16_t heading;      /* Q8 angle */
  int16_t speed;         /* Q8 pixels per frame */
  uint8_t type, state, hp, slot;
  uint8_t path, seg;     /* entrance or bonus path and its segment */
  uint16_t seg_left;     /* frames left in the segment */
  int8_t mirror;         /* +1, or -1 for the mirrored path */
  int8_t leader;         /* escort: index of the diving warden, else -1 */
  int16_t ox, oy;        /* escort offset from the leader, pixels */
  int16_t timer;         /* state timer */
  int8_t turn_dir;       /* +1 / -1 */
  uint8_t shots_left;
  int16_t fire_timer;
  uint8_t captive;       /* a warden holding the player's captured ship */
  uint8_t spr;           /* sprite descriptor */
  uint8_t escorts;       /* number of escorts that left with this warden */
} enemy_t;

typedef struct { int32_t x, y, vx; uint8_t on; } shot_t;   /* on: 1 mine, 2 a wingman's */
typedef struct { int32_t x, y, vx, vy; uint8_t on; } bullet_t;
typedef struct { int16_t x, y; uint8_t on, big, frame, tick; } boom_t;
typedef struct { int16_t x, y; uint16_t value; uint8_t timer; } pop_t;
typedef struct { int16_t x; int32_t y; uint8_t layer, color; } star_t;
typedef struct { int32_t x, y; uint8_t on, kind; } item_t;
typedef struct { int32_t x, y; int16_t vx, vy; uint8_t life, color; } spark_t;

static enemy_t en[MAX_ENEMIES];
static shot_t shots[MAX_SHOTS];
static bullet_t bullets[MAX_BULLETS];
static boom_t booms[MAX_BOOMS];
static pop_t pops[MAX_POPS];
static star_t stars[MAX_STARS];
static item_t items[MAX_ITEMS];
static spark_t sparks[MAX_SPARKS];

static int pause_volume;
static int mode = MODE_TITLE, phase, phase_t, demo, demo_t, paused, pause_sel;
static uint32_t frame_no;
static uint32_t buttons, pressed;

/* Player */
static int32_t pl_x;           /* Q8 centre of the left ship */
static int pl_state, pl_timer, pl_twin, pl_reserve, pl_fire_hold, pl_need_ship;
static int32_t pl_pull_y;      /* Q8: the ship being pulled up the beam */
static int pl_holder;          /* warden index holding or pulling the ship */
static uint32_t score, hiscore, next_extra;
static int stage, stage_is_bonus, bonus_hits, bonus_total;
static uint32_t shots_fired, shots_hit, play_frames;
static int pl_inv, pl_shield, pl_bombs, pl_rapid, pl_spread;  /* frames, or a count */
static int chain, chain_t, chain_best, drop_pity;
static int diff = 1;           /* 0 cadet, 1 pilot, 2 ace */
static int sector, loop_no, stage_is_boss;   /* four sectors of five stages, then again */
static int flash_t, shake_t, shx, shy;       /* bomb flash and screen shake */
static int net_mode, tour_idx;
static int capture_lost_flag;  /* last ship captured: game over afterwards */

/* Rescue of a captured ship (spins down and docks beside the player). */
static int rescue_on, rescue_phase;
static int32_t rescue_x, rescue_y;
static int rescue_spin;

/* Formation */
static int form_t, form_breath, form_sway;
static int dives_on, dive_timer;
static int wave_idx, wave_pos, wave_wait, waves_done;
static int beam_owner = -1, beam_len;
static int snare_due;          /* this stage still owes the player a snare */
static int message_t;
static char message[32];
static int message_font;
static int planet_y, planet_x, nebula_y, meteor_t;

/* Hall of fame and statistics */
#define HALL_N 5
typedef struct { char name[4]; uint32_t score; uint8_t stage; } hall_t;
static hall_t hall[HALL_N];
static int hall_new = -1;
typedef struct { uint32_t games, shots, hits, seconds, best_stage, best_score; } stats_t;
static stats_t stats;

/* ------------------------------------------------------------------------
 * Formation geometry: 10 columns x 5 rows, wardens on top, hornets in rows
 * 1-2, mites in rows 3-4. The formation sways while it assembles and then
 * "breathes" (spreads and gathers) while it attacks.
 * --------------------------------------------------------------------- */
static void slot_pos(int slot, int32_t *x, int32_t *y) {
  int row = slot / 10, col = slot % 10;
  int spread = 256, lift = 0;
  if (form_breath) {
    int s = isin((uint8_t)(form_t * 2)) >> 4;   /* -256..256 */
    spread = 256 + s / 10;
    lift = row * s / 100;
  }
  *x = FX(PF_CX + form_sway) + (int32_t)(2 * col - 9) * 9 * spread;
  *y = FX(30 + row * 15 + lift);
  /* Each stage of a sector flies another shape. */
  switch ((stage + sector) & 3) {
    case 2: *y += FX((9 - iabs(2 * col - 9)) * 2); break;                       /* arrowhead */
    case 3: *x += FX(col < 5 ? -7 : 7); break;                                  /* two wings */
    case 0: *y += isin((uint8_t)(form_t * 3 + col * 26)) * 5 >> 4; break;       /* ripple */
    default: break;                                                            /* block */
  }
}
static int slot_type(int slot) { int row = slot / 10; return row == 0 ? T_WARDEN : (row < 3 ? T_HORNET : T_MITE); }

/* ------------------------------------------------------------------------
 * Flight paths: a start point and heading, then segments of (frames, turn
 * per frame, speed). Mirroring flips x and every turn. Paths 0-5 bring
 * enemies into formation; 6-9 fly through bonus stages and leave.
 * --------------------------------------------------------------------- */
#define DEG(d) ((d) * 65536 / 360)
typedef struct { int16_t x, y; uint8_t heading; uint8_t first_seg; } path_t;
typedef struct { int16_t frames; int16_t turn; int16_t speed; } seg_t;
static const seg_t SEGS[] = {
  /* 0: top loop */            {22, 0, 768}, {48, -DEG(300) / 48, 768}, {10, 0, 768}, {0, 0, 0},
  /* 4: side sweep */          {16, 0, 820}, {50, DEG(240) / 50, 820}, {10, 0, 820}, {0, 0, 0},
  /* 8: top-side swirl */      {18, 0, 768}, {40, DEG(200) / 40, 768}, {25, -DEG(120) / 25, 768}, {0, 0, 0},
  /* 12: top inner loop */     {30, 0, 768}, {55, DEG(330) / 55, 768}, {0, 0, 0},
  /* 15: low side loop */      {12, 0, 820}, {60, DEG(300) / 60, 820}, {0, 0, 0},
  /* 18: zig-zag */            {14, 0, 768}, {30, -DEG(150) / 30, 768}, {50, DEG(260) / 50, 768}, {0, 0, 0},
  /* 22: bonus full loop */    {20, 0, 800}, {60, DEG(360) / 60, 800}, {60, 0, 800}, {0, 0, 0},
  /* 26: bonus snake */        {20, 0, 800}, {30, -DEG(180) / 30, 800}, {18, 0, 800}, {30, DEG(180) / 30, 800},
                               {80, 0, 800}, {0, 0, 0},
  /* 32: bonus spiral */       {16, 0, 700}, {110, DEG(720) / 110, 700}, {60, 0, 800}, {0, 0, 0},
  /* 36: bonus wave */         {20, DEG(60) / 20, 800}, {20, -DEG(120) / 20, 800}, {20, DEG(120) / 20, 800},
                               {20, -DEG(120) / 20, 800}, {80, 0, 800}, {0, 0, 0},
};
static const path_t PATHS[] = {
  {-20, -16, 0, 0}, {-112, 150, 96, 4}, {-90, -16, 16, 8},
  {-40, -16, 0, 12}, {-112, 110, 80, 15}, {-100, -16, 24, 18},
  {-60, -16, 0, 22}, {-112, 40, 64, 26}, {-30, -16, 0, 32}, {-112, 20, 72, 36},
};

/* Five entrance waves of eight. mode 0: all on the path, 1: all mirrored,
 * 2: pairs, one on each side. Slot numbers are row * 10 + column. */
typedef struct { uint8_t path, mode; uint8_t slots[8]; } wave_t;
static const wave_t WAVES[5] = {
  {0, 2, {13, 33, 14, 34, 15, 35, 16, 36}},
  {1, 0, {3, 11, 4, 12, 5, 17, 6, 18}},
  {1, 1, {21, 22, 23, 24, 25, 26, 27, 28}},
  {2, 0, {30, 31, 32, 37, 38, 39, 44, 45}},
  {2, 1, {40, 41, 42, 43, 46, 47, 48, 49}},
};

/* ------------------------------------------------------------------------
 * Difficulty grows with the stage.
 * --------------------------------------------------------------------- */
static int level(void) { return clampi(stage + (diff - 1) * 5 + loop_no * 6, 0, 50); }
static int max_divers(void) { return clampi(2 + level() / 2, 2, 9); }
static int dive_gap(void) { return clampi(100 - level() * 6, 20, 104); }
static int dive_speed(void) { return clampi(710 + level() * 26, 680, 1240); }
static int bullet_speed(void) { return clampi(650 + level() * 26, 600, 1240); }
static int bullets_per_dive(void) { return clampi(1 + level() / 3, 1, 5); }

/* ------------------------------------------------------------------------
 * Effects: explosions, score pop-ups, messages
 * --------------------------------------------------------------------- */
static void boom_at(int x, int y, int big) {
  int i;
  for (i = 0; i < MAX_BOOMS; i++) {
    if (!booms[i].on) {
      booms[i].on = 1; booms[i].big = (uint8_t)big; booms[i].frame = 0; booms[i].tick = 0;
      booms[i].x = (int16_t)x; booms[i].y = (int16_t)y;
      return;
    }
  }
}
static void spark_add(int32_t x, int32_t y, int vx, int vy, int life, int color) {
  int i;
  for (i = 0; i < MAX_SPARKS; i++) {
    if (!sparks[i].life) {
      sparks[i].x = x; sparks[i].y = y; sparks[i].vx = (int16_t)vx; sparks[i].vy = (int16_t)vy;
      sparks[i].life = (uint8_t)life; sparks[i].color = (uint8_t)color;
      return;
    }
  }
}
static void sparks_at(int32_t x, int32_t y, int n) {
  int i;
  for (i = 0; i < n; i++) {
    uint8_t a = (uint8_t)(i * 256 / n + (int)(frame_no * 7));
    int v = 260 + (i & 3) * 130;
    spark_add(x, y, isin(a) * v >> 12, icos(a) * v >> 12, 10 + (i & 7), i & 7);
  }
}
static void sparks_update(void) {
  int i;
  for (i = 0; i < MAX_SPARKS; i++)
    if (sparks[i].life) { sparks[i].life--; sparks[i].x += sparks[i].vx; sparks[i].y += sparks[i].vy; }
}
static void bullet_add(int32_t x, int32_t y, int32_t vx, int32_t vy) {
  int i;
  for (i = 0; i < MAX_BULLETS; i++) {
    if (!bullets[i].on) {
      bullets[i].on = 1;
      bullets[i].x = x; bullets[i].y = y; bullets[i].vx = vx; bullets[i].vy = vy;
      return;
    }
  }
}
static void item_add(int32_t x, int32_t y, int kind) {
  int i;
  for (i = 0; i < MAX_ITEMS; i++) {
    if (!items[i].on) {
      items[i].on = 1; items[i].kind = (uint8_t)kind;
      items[i].x = clampi(x, FX(PF_X + 8), FX(PF_R - 8)); items[i].y = y;
      return;
    }
  }
}
static void pop_at(int x, int y, unsigned value) {
  int i;
  for (i = 0; i < MAX_POPS; i++) {
    if (!pops[i].timer) {
      pops[i].x = (int16_t)x; pops[i].y = (int16_t)y; pops[i].value = (uint16_t)value; pops[i].timer = 50;
      return;
    }
  }
}
static void say(const char *s, int frames, int font) {
  scopy(message, s, (int)sizeof message);
  message_t = frames;
  message_font = font;
}

static void add_score(uint32_t v) {
  score += v;
  if (demo) return;   /* the attract demo scores on screen only */
  if (score > hiscore) hiscore = score;
  if (score >= next_extra) {
    pl_reserve++;
    SFX(LIFE, 230, PF_CX);
    say("EXTRA SHIP!", 60, SPR_FONT_GREEN);
    next_extra = next_extra < 120000u ? 120000u : next_extra + 180000u;
  }
}

/* ------------------------------------------------------------------------
 * Stars and sky
 * --------------------------------------------------------------------- */
static int star_speed_q8 = 256;   /* 256 = normal flight, more during warp */

static void stars_init(void) {
  int i;
  for (i = 0; i < MAX_STARS; i++) {
    stars[i].x = (int16_t)(rnd_n(SW));
    stars[i].y = FX(rnd_n(SH));
    stars[i].layer = (uint8_t)(i % 3);
    stars[i].color = (uint8_t)(i & 7);
  }
}
static void stars_update(void) {
  int i;
  for (i = 0; i < MAX_STARS; i++) {
    int32_t v = (int32_t)(64 + stars[i].layer * 80) * star_speed_q8 / 256;
    stars[i].y += v;
    if (stars[i].y >= FX(SH)) {
      stars[i].y -= FX(SH);
      stars[i].x = (int16_t)rnd_n(SW);
    }
  }
}

/* Sky gradient: deep navy at the top to violet at the horizon. */
static const uint8_t SKY[12][3] = {
  {2, 2, 14}, {3, 3, 20}, {4, 4, 26}, {6, 5, 32}, {8, 6, 38}, {11, 7, 44},
  {15, 8, 50}, {20, 9, 56}, {26, 10, 62}, {32, 12, 68}, {40, 14, 74}, {50, 16, 82},
};
/* Star tints: white, ice, gold, rose, mint, sky, lilac, amber. */
static const uint8_t STAR_TINT[8][3] = {
  {255, 255, 255}, {170, 220, 255}, {255, 230, 120}, {255, 150, 170},
  {150, 255, 190}, {120, 190, 255}, {220, 170, 255}, {255, 190, 110},
};

/* The sector tints the gradient; a bomb whitens it for a moment. */
static void palette_setup(void) {
  int i, add = flash_t * 14;
  for (i = 0; i < 12; i++) {
    int r = SKY[i][0], g = SKY[i][1], b = SKY[i][2];
    if (mode == MODE_GAME) {
      if (sector == 1) { int t = r; r = b * 3 / 4; g = g / 2; b = t / 2 + 8; }
      else if (sector == 2) { r = r / 2; g = b / 2; b = b * 9 / 8; }
      else if (sector == 3) { r = r / 3; g = b / 2; b = b * 5 / 8; }
    }
    r = clampi(r + add, 0, 255); g = clampi(g + add, 0, 255); b = clampi(b + add, 0, 255);
    prg32_palette_set((uint8_t)(PAL_SKY + i), RGB(r, g, b));
  }
}

/* Twinkle: each star colour pulses on its own phase; the beam colours run. */
static void palette_cycle(void) {
  int i;
  for (i = 0; i < 8; i++) {
    int phase_v = (int)((frame_no * (3 + i)) + (uint32_t)i * 37) & 63;
    int level = phase_v < 32 ? phase_v : 63 - phase_v;   /* 0..31 */
    int k = 96 + level * 5;                               /* 96..251 */
    prg32_palette_set((uint8_t)(PAL_STAR + i),
                      RGB(STAR_TINT[i][0] * k / 255, STAR_TINT[i][1] * k / 255, STAR_TINT[i][2] * k / 255));
  }
  if (beam_owner >= 0 || stage_is_boss) {
    for (i = 0; i < 4; i++) {
      int p = (int)((frame_no / 2 + (uint32_t)i) & 3);
      static const uint8_t BEAM[4][3] = {{80, 200, 255}, {160, 120, 255}, {255, 120, 220}, {120, 255, 230}};
      prg32_palette_set((uint8_t)(PAL_BEAM + i), RGB(BEAM[p][0], BEAM[p][1], BEAM[p][2]));
    }
  }
}

static void draw_sky(int x0, int w) {
  int i;
  for (i = 0; i < 12; i++) {
    int y0 = i * SH / 12, y1 = (i + 1) * SH / 12;
    prg32_gfx_rect_indexed(x0, y0, w, y1 - y0, (uint8_t)(PAL_SKY + i));
  }
}
static void draw_stars(int x0, int x1) {
  int i;
  for (i = 0; i < MAX_STARS; i++) {
    int x = stars[i].x, y = PX(stars[i].y);
    if (x < x0 || x >= x1) continue;
    if (star_speed_q8 > 600 && stars[i].layer) {
      int len = stars[i].layer * star_speed_q8 / 256;
      prg32_gfx_rect_indexed(x, y - len, 1, len + 1, (uint8_t)(PAL_STAR + stars[i].color));
    } else if (stars[i].layer == 2) {
      prg32_gfx_rect_indexed(x, y, 1, 2, (uint8_t)(PAL_STAR + stars[i].color));
    } else {
      prg32_gfx_pixel_indexed(x, y, (uint8_t)(PAL_STAR + stars[i].color));
    }
  }
}

/* ------------------------------------------------------------------------
 * Persistence: the flash save slot (every target) and the microSD card
 * (ESP32-P4 boards with a card). Both hold the hall of fame and the
 * statistics; the card also keeps a readable text table, a flight log and
 * screenshots in PRG32/DATA/org.riscv-prg32.spacefall/.
 * --------------------------------------------------------------------- */
#define SAVE_SCHEMA 1u
#define SAVE_BYTES 72
static int sd_ready;                 /* card mounted at the last check */
static int sd_files;                 /* files in the cartridge folder */
static int sd_last_error;            /* last negative result, 0 = none */
static char sd_note[40];             /* last card activity, shown in the HUD */
static int sd_note_t;
static uint8_t io_buf[5120];         /* shared I/O buffer (8 BMP rows) */

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t checksum(const uint8_t *p, int n) {
  uint32_t h = 2166136261u;
  while (n--) { h ^= *p++; h *= 16777619u; }
  return h;
}

static void hall_defaults(void) {
  static const char NAMES[HALL_N][4] = {"ACE", "VEX", "ORB", "ZAP", "NOX"};
  static const uint32_t SCORES[HALL_N] = {30000, 20000, 15000, 10000, 5000};
  int i, j;
  for (i = 0; i < HALL_N; i++) {
    for (j = 0; j < 4; j++) hall[i].name[j] = NAMES[i][j];
    hall[i].score = SCORES[i];
    hall[i].stage = (uint8_t)(5 - i);
  }
}

/* Insert an entry if it ranks; returns its rank or -1. */
static int hall_insert(const char *name, uint32_t sc, int st) {
  int i, j, at = -1;
  for (i = 0; i < HALL_N; i++) {
    if (sc > hall[i].score) { at = i; break; }
  }
  if (at < 0) return -1;
  for (i = HALL_N - 1; i > at; i--) hall[i] = hall[i - 1];
  for (j = 0; j < 3; j++) hall[at].name[j] = name[j] ? name[j] : ' ';
  hall[at].name[3] = 0;
  hall[at].score = sc;
  hall[at].stage = (uint8_t)clampi(st, 0, 255);
  return at;
}

static void save_flash(void) {
  uint8_t buf[SAVE_BYTES];
  int i, j;
  for (i = 0; i < SAVE_BYTES; i++) buf[i] = 0;
  buf[0] = 'S'; buf[1] = 'F'; buf[2] = 'H'; buf[3] = '1';
  for (i = 0; i < HALL_N; i++) {
    uint8_t *p = buf + 4 + i * 8;
    for (j = 0; j < 3; j++) p[j] = (uint8_t)hall[i].name[j];
    p[3] = hall[i].stage;
    put32(p + 4, hall[i].score);
  }
  put32(buf + 44, stats.games); put32(buf + 48, stats.shots); put32(buf + 52, stats.hits);
  put32(buf + 56, stats.seconds); put32(buf + 60, stats.best_stage); put32(buf + 64, stats.best_score);
  put32(buf + 68, checksum(buf, 68));
  prg32_save_write(0, SAVE_SCHEMA, buf, SAVE_BYTES);
}

static void load_flash(void) {
  uint8_t buf[SAVE_BYTES];
  int i, j;
  if (prg32_save_read(0, buf, SAVE_BYTES) != SAVE_BYTES) return;
  if (buf[0] != 'S' || buf[1] != 'F' || buf[2] != 'H' || buf[3] != '1') return;
  if (get32(buf + 68) != checksum(buf, 68)) return;
  for (i = 0; i < HALL_N; i++) {
    const uint8_t *p = buf + 4 + i * 8;
    for (j = 0; j < 3; j++) hall[i].name[j] = (char)p[j];
    hall[i].name[3] = 0;
    hall[i].stage = p[3];
    hall[i].score = get32(p + 4);
  }
  stats.games = get32(buf + 44); stats.shots = get32(buf + 48); stats.hits = get32(buf + 52);
  stats.seconds = get32(buf + 56); stats.best_stage = get32(buf + 60); stats.best_score = get32(buf + 64);
}

static void sd_status(const char *s) { scopy(sd_note, s, (int)sizeof sd_note); sd_note_t = 120; }

/* Count the cartridge's files; refreshes sd_ready. */
static void sd_probe_count(int count) {
  char name[PRG32_SD_NAME_MAX];
  int n = 0;
  int was = sd_ready;
  sd_ready = prg32_sd_available() == 1;
  if (!count && sd_ready == was) return;
  if (sd_ready) {
    while (n < 999 && prg32_sd_list((uint32_t)n, name, sizeof name) >= 0) n++;
  }
  sd_files = n;
}
static void sd_probe(void) { sd_probe_count(1); }

/* Write a whole small file in one handle; returns 0 or an error. */
static int sd_write_file(const char *name, const void *data, uint32_t size, uint32_t mode) {
  int h = prg32_sd_open(name, mode), r;
  if (h < 0) return sd_last_error = h;
  r = prg32_sd_write(h, data, size);
  if (prg32_sd_close(h) < 0 && r >= 0) r = PRG32_SD_ERR_IO;
  if (r < 0) return sd_last_error = r;
  return 0;
}

/* Read a file into buf (at most cap bytes) using sd_eof to stop. */
static int sd_read_file(const char *name, uint8_t *buf, int cap) {
  int h = prg32_sd_open(name, PRG32_SD_READ), total = 0, r;
  if (h < 0) return h;
  while (total < cap) {
    int want = cap - total < 128 ? cap - total : 128;
    r = prg32_sd_read(h, buf + total, (uint32_t)want);
    if (r < 0) { prg32_sd_close(h); return r; }
    total += r;
    if (r < want || prg32_sd_eof(h) == 1) break;
  }
  prg32_sd_close(h);
  return total;
}

/* HISCORE.TXT: a table a computer can read, and that the game reads back. */
static int hall_to_text(char *out) {
  int i;
  char num[12];
  out[0] = 0;
  cat(out, "SPACE FALL HALL OF FAME\r\nRANK NAME SCORE   STAGE\r\n");
  for (i = 0; i < HALL_N; i++) {
    char line[40], nm[4];
    line[0] = 0;
    cat(line, fmt_u(num, (uint32_t)(i + 1), 0));
    cat(line, "    ");
    nm[0] = hall[i].name[0]; nm[1] = hall[i].name[1]; nm[2] = hall[i].name[2]; nm[3] = 0;
    cat(line, nm);
    cat(line, "  ");
    cat(line, fmt_u(num, hall[i].score, 7));
    cat(line, " ");
    cat(line, fmt_u(num, hall[i].stage, 2));
    cat(line, "\r\n");
    cat(out, line);
  }
  return text_len(out);
}

static int is_digit(int c) { return c >= '0' && c <= '9'; }

/* Parse the rows "r    NNN  sssssss ss"; returns the entries found. */
static int hall_from_text(const char *s, int n) {
  int i = 0, found = 0;
  hall_t parsed[HALL_N];
  while (i < n && found < HALL_N) {
    int line_end = i, p;
    while (line_end < n && s[line_end] != '\n') line_end++;
    p = i;
    if (p < line_end && is_digit(s[p])) {
      uint32_t sc = 0, st = 0;
      int k;
      while (p < line_end && is_digit(s[p])) p++;
      while (p < line_end && s[p] == ' ') p++;
      if (p + 3 <= line_end) {
        for (k = 0; k < 3; k++) parsed[found].name[k] = s[p + k];
        parsed[found].name[3] = 0;
        p += 3;
        while (p < line_end && s[p] == ' ') p++;
        while (p < line_end && is_digit(s[p])) sc = sc * 10u + (uint32_t)(s[p++] - '0');
        while (p < line_end && s[p] == ' ') p++;
        while (p < line_end && is_digit(s[p])) st = st * 10u + (uint32_t)(s[p++] - '0');
        parsed[found].score = sc;
        parsed[found].stage = (uint8_t)clampi((int)st, 0, 255);
        found++;
      }
    }
    i = line_end + 1;
  }
  for (i = 0; i < found; i++) {
    /* Merge: a card entry that is not already in the table and ranks gets in. */
    int j, dup = 0;
    for (j = 0; j < HALL_N; j++)
      if (hall[j].score == parsed[i].score && hall[j].name[0] == parsed[i].name[0] &&
          hall[j].name[1] == parsed[i].name[1] && hall[j].name[2] == parsed[i].name[2]) dup = 1;
    if (!dup) hall_insert(parsed[i].name, parsed[i].score, parsed[i].stage);
  }
  return found;
}

static void stats_to_bin(uint8_t *b) {
  int i;
  for (i = 0; i < 32; i++) b[i] = 0;
  b[0] = 'S'; b[1] = 'F'; b[2] = 'S'; b[3] = 'T';
  put32(b + 4, stats.games); put32(b + 8, stats.shots); put32(b + 12, stats.hits);
  put32(b + 16, stats.seconds); put32(b + 20, stats.best_stage); put32(b + 24, stats.best_score);
  put32(b + 28, checksum(b, 28));
}

static void load_sd(void) {
  static char txt[512];
  uint8_t b[32];
  int n;
  sd_probe();
  if (!sd_ready) return;
  n = sd_read_file("HISCORE.TXT", (uint8_t *)txt, (int)sizeof txt - 1);
  if (n > 0) { txt[n] = 0; hall_from_text(txt, n); }
  if (sd_read_file("STATS.BIN", b, 32) == 32 && b[0] == 'S' && b[1] == 'F' && b[2] == 'S' && b[3] == 'T' &&
      get32(b + 28) == checksum(b, 28) && get32(b + 4) > stats.games) {
    stats.games = get32(b + 4); stats.shots = get32(b + 8); stats.hits = get32(b + 12);
    stats.seconds = get32(b + 16); stats.best_stage = get32(b + 20); stats.best_score = get32(b + 24);
  }
  sd_status("CARD READ");
}

/* After every game: flash save, then the card's table, stats and log. */
static void persist_game(void) {
  static char txt[512];
  uint8_t b[32];
  char line[96], num[12];
  save_flash();
  sd_probe();
  if (!sd_ready) return;
  hall_to_text(txt);
  if (sd_write_file("HISCORE.TXT", txt, (uint32_t)text_len(txt), PRG32_SD_WRITE) < 0) { sd_status("CARD WRITE FAILED"); return; }
  stats_to_bin(b);
  sd_write_file("STATS.BIN", b, 32, PRG32_SD_WRITE);
  line[0] = 0;
  cat(line, "GAME "); cat(line, fmt_u(num, stats.games, 5));
  cat(line, " SCORE "); cat(line, fmt_u(num, score, 7));
  cat(line, " STAGE "); cat(line, fmt_u(num, (uint32_t)stage, 2));
  cat(line, " SHOTS "); cat(line, fmt_u(num, shots_fired, 4));
  cat(line, " HITS "); cat(line, fmt_u(num, shots_hit, 4));
  cat(line, " TIME "); cat(line, fmt_u(num, play_frames / 30u, 4)); cat(line, "S\r\n");
  sd_write_file("FLIGHTS.LOG", line, (uint32_t)text_len(line), PRG32_SD_APPEND);
  sd_probe();
  sd_status("SAVED TO CARD");
}

/* Screenshot of the full 320x240 screen as a 16-bit BMP on the card. */
static int snapshot_request;
static void snapshot_save(void) {
  char name[16], num[8];
  int n, h, y, r = 0, rows = 0;
  uint16_t row[PRG32_LCD_W];
  sd_probe();
  if (!sd_ready) { say("NO MICROSD CARD", 60, SPR_FONT_RED); return; }
  for (n = 1; n < 10000; n++) {
    name[0] = 0;
    cat(name, "SHOT"); cat(name, fmt_u(num, (uint32_t)n, 4)); cat(name, ".BMP");
    if (prg32_sd_size(name) == PRG32_SD_ERR_NOT_FOUND) break;
  }
  h = prg32_sd_open(name, PRG32_SD_WRITE);
  if (h < 0) { say("CARD ERROR", 60, SPR_FONT_RED); return; }
  {
    uint8_t *p = io_buf;
    uint32_t image = PRG32_LCD_W * PRG32_LCD_H * 2u;
    int i;
    for (i = 0; i < 66; i++) p[i] = 0;
    p[0] = 'B'; p[1] = 'M'; put32(p + 2, 66u + image); put32(p + 10, 66u);
    put32(p + 14, 40u); put32(p + 18, PRG32_LCD_W); put32(p + 22, PRG32_LCD_H);
    put16(p + 26, 1); put16(p + 28, 16); put32(p + 30, 3u); put32(p + 34, image);
    put32(p + 38, 2835u); put32(p + 42, 2835u);
    put32(p + 54, 0xF800u); put32(p + 58, 0x07E0u); put32(p + 62, 0x001Fu);
    r = prg32_sd_write(h, p, 66);
  }
  for (y = PRG32_LCD_H - 1; y >= 0 && r >= 0; y--) {
    int x;
    if (prg32_gfx_snapshot_row_rgb565(y, row, PRG32_LCD_W) < 0) { r = -100; break; }
    for (x = 0; x < PRG32_LCD_W; x++) put16(io_buf + rows * 640 + x * 2, row[x]);
    if (++rows == 8 || y == 0) {
      r = prg32_sd_write(h, io_buf, (uint32_t)rows * 640u);
      rows = 0;
    }
  }
  if (prg32_sd_close(h) < 0 && r >= 0) r = PRG32_SD_ERR_IO;
  if (r < 0) { say("SNAPSHOT FAILED", 60, SPR_FONT_RED); sd_last_error = r; return; }
  sd_probe();
  say(name, 70, SPR_FONT_GREEN);
  sd_status("SCREENSHOT SAVED");
  SFX(OK, 200, PF_CX);
}

/* ------------------------------------------------------------------------
 * Player
 * --------------------------------------------------------------------- */
static void net_note_shot(void);
static void shots_clear(void) {
  int i;
  for (i = 0; i < MAX_SHOTS; i++) shots[i].on = 0;
  for (i = 0; i < MAX_BULLETS; i++) bullets[i].on = 0;
}

static int count_shots(void) {
  int i, n = 0;
  for (i = 0; i < MAX_SHOTS; i++) n += shots[i].on == 1;
  return n;
}

/* One volley: a twin ship doubles it, the spread capsule triples it, and the
 * rapid capsule allows four volleys on the screen instead of two. */
static void fire(void) {
  int i, guns = pl_twin ? 2 : 1, need = guns * (pl_spread ? 3 : 1), fired = 0;
  if (count_shots() + need > need * (pl_rapid ? 4 : 2)) return;
  for (i = 0; i < MAX_SHOTS && fired < need; i++) {
    if (!shots[i].on) {
      int way = fired / guns;
      shots[i].on = 1;
      shots[i].x = pl_x + FX((fired % guns) * 16);
      shots[i].y = FX(PLAYER_TOP - 2);
      shots[i].vx = way == 0 ? 0 : way == 1 ? -420 : 420;
      fired++;
    }
  }
  if (!demo) shots_fired += (uint32_t)fired;
  net_note_shot();
  SFX(SHOT, 150, PX(pl_x));
}

static void player_kill(int half) {
  /* half: 0 = left ship, 1 = right ship of a twin. */
  if (pl_twin) {
    boom_at(PX(pl_x) + half * 16, PLAYER_CY, 1);
    SFX(PBOOM, 200, PX(pl_x));
    if (half == 0) pl_x += FX(16);
    pl_twin = 0;
    pl_inv = 45;
    return;
  }
  boom_at(PX(pl_x), PLAYER_CY, 1);
  SFX(PBOOM, 255, PX(pl_x));
  sparks_at(pl_x, FX(PLAYER_CY), 16);
  shake_t = 12;
  pl_rapid = pl_spread = 0;
  chain = 0;
  pl_state = PL_DEAD;
  pl_timer = 0;
  shots_clear();
}

/* A hit: ignored just after a launch, taken by the shield, or deadly. */
static void player_hit(int half) {
  if (pl_inv) return;
  if (pl_shield) {
    pl_shield = 0;
    pl_inv = 45;
    sparks_at(pl_x, FX(PLAYER_CY), 14);
    SFX(SHIELD, 230, PX(pl_x));
    return;
  }
  player_kill(half);
}

/* ------------------------------------------------------------------------
 * Enemies
 * --------------------------------------------------------------------- */
static int enemy_spr(int type) {
  if (stage_is_bonus) {
    static const uint8_t BONUS_SPR[5] = {SPR_MITE_GOLD, SPR_HORNET_SILVER, SPR_WARDEN_PRISM, SPR_HORNET, SPR_MITE};
    return BONUS_SPR[wave_idx % 5];
  }
  if (sector && type == T_MITE) return SPR_MITE1 + sector - 1;
  if (sector && type == T_HORNET) return SPR_HORNET1 + sector - 1;
  if (type == T_METEOR) return SPR_METEOR;
  return type == T_MITE ? SPR_MITE : type == T_HORNET ? SPR_HORNET : type == T_WARDEN ? SPR_WARDEN : SPR_CAPTIVE;
}

static int enemy_alloc(void) {
  int i;
  for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state == E_FREE) return i;
  return -1;
}

/* A rock from the top: a hazard of sectors 2 to 4, and a duel's weapon. */
static void meteor_add(int x) {
  int i = enemy_alloc();
  enemy_t *e;
  if (i < 0) return;
  e = &en[i];
  e->type = T_METEOR; e->state = E_FALL; e->hp = 2; e->slot = 0; e->leader = -1; e->captive = 0;
  e->escorts = 0; e->timer = 0; e->heading = 0; e->spr = SPR_METEOR;
  e->x = FX(clampi(x, PF_X + 10, PF_R - 10));
  e->y = FX(-10);
  e->speed = (int16_t)(520 + rnd_n(260));
  e->ox = (int16_t)(rnd_n(160) - 80);
}

static void sfx_dive(int i) {
  if (!sound_on) return;
  dive_enemy = i;
  dive_voice = prg32_audio_play_sample_handle(SFX_DIVE, 120, SFX_DIVE_PITCH, (int8_t)pan_of(PX(en[i].x)));
}
/* Keep the hum and the last dive whistle on their sources. */
static void sfx_track(void) {
  if (dive_voice > 0) {
    enemy_t *e = &en[dive_enemy];
    if (e->state == E_FREE || !prg32_audio_voice_playing(dive_voice)) dive_voice = 0;
    else {
      prg32_audio_voice_set_pan(dive_voice, (int8_t)pan_of(PX(e->x)));
      prg32_audio_voice_set_pitch(dive_voice, (uint16_t)(SFX_DIVE_PITCH + 60 - clampi(PX(e->y), 0, 200) / 2));
    }
  }
  if (hum_voice > 0) {
    if (!prg32_audio_voice_playing(hum_voice)) hum_voice = 0;
    else if (beam_owner >= 0) prg32_audio_voice_set_pan(hum_voice, (int8_t)pan_of(PX(en[beam_owner].x)));
  }
}

static void enemy_start_path(enemy_t *e, int path, int mirror) {
  const path_t *p = &PATHS[path];
  e->path = (uint8_t)path;
  e->seg = p->first_seg;
  e->seg_left = (uint16_t)SEGS[e->seg].frames;
  e->speed = SEGS[e->seg].speed;
  e->mirror = (int8_t)mirror;
  e->x = FX(PF_CX + p->x * mirror);
  e->y = FX(p->y);
  e->heading = (uint16_t)((mirror > 0 ? p->heading : (uint8_t)(256 - p->heading)) << 8);
}

static void spawn(int slot, int path, int mirror) {
  int i = enemy_alloc();
  enemy_t *e;
  if (i < 0) return;
  e = &en[i];
  e->type = (uint8_t)slot_type(slot);
  e->hp = (uint8_t)((e->type == T_WARDEN && !stage_is_bonus) ? 2 : 1);
  e->slot = (uint8_t)slot;
  e->state = E_ENTER;
  e->leader = -1;
  e->captive = 0;
  e->timer = 0;
  e->escorts = 0;
  e->spr = (uint8_t)enemy_spr(e->type);
  enemy_start_path(e, path, mirror);
}

/* Follow the path one frame; returns 0 at its end. */
static int follow_path(enemy_t *e) {
  const seg_t *s = &SEGS[e->seg];
  if (s->frames == 0) return 0;
  e->heading = (uint16_t)(e->heading + s->turn * e->mirror);
  e->speed = s->speed;
  if (--e->seg_left == 0) {
    e->seg++;
    e->seg_left = (uint16_t)SEGS[e->seg].frames;
  }
  return 1;
}

static void move(enemy_t *e) {
  uint8_t a = (uint8_t)(e->heading >> 8);
  e->x += isin(a) * e->speed >> 12;
  e->y += icos(a) * e->speed >> 12;
}

static void steer_to(enemy_t *e, int32_t tx, int32_t ty, int rate) {
  uint8_t want = angle_to((tx - e->x) >> 4, (ty - e->y) >> 4);
  int16_t diff = (int16_t)((uint16_t)(want << 8) - e->heading);
  if (diff > rate) diff = (int16_t)rate;
  if (diff < -rate) diff = (int16_t)-rate;
  e->heading = (uint16_t)(e->heading + diff);
}

static int count_state(int s) {
  int i, n = 0;
  for (i = 0; i < MAX_ENEMIES; i++) n += en[i].state == s;
  return n;
}
static int count_alive(void) {
  int i, n = 0;
  for (i = 0; i < MAX_ENEMIES; i++) n += en[i].state != E_FREE;
  return n;
}
static int count_divers(void) {
  int i, n = 0;
  for (i = 0; i < MAX_ENEMIES; i++) {
    int s = en[i].state;
    n += (s == E_LEAVE || s == E_ATTACK || s == E_LOOPBACK || s == E_ESCORT || s == E_CAPGO || s == E_BEAM);
  }
  return n;
}
static int captive_exists(void) {
  int i;
  for (i = 0; i < MAX_ENEMIES; i++)
    if (en[i].state != E_FREE && (en[i].captive || en[i].type == T_CAPTIVE)) return 1;
  return pl_state == PL_PULLED || pl_state == PL_HELD || rescue_on;
}

static void enemy_fire(enemy_t *e) {
  int32_t dy, vx, vy = bullet_speed(), target = pl_x + (pl_twin ? FX(8) : 0);
  if (pl_state != PL_ALIVE || demo > 1) return;
  dy = FX(PLAYER_CY) - (e->y + FX(6));
  if (dy < FX(30)) dy = FX(30);
  vx = (target - e->x) * vy / dy;
  bullet_add(e->x, e->y + FX(6), clampi(vx, -400, 400), vy);
  SFX(EFIRE, 90, PX(e->x));
}

/* Leave the formation with a half loop toward the near edge. */
static void begin_leave(enemy_t *e, int next_state) {
  int col = e->slot % 10;
  e->turn_dir = (int8_t)(col < 5 ? 1 : -1);
  e->state = E_LEAVE;
  e->timer = 26;
  e->speed = 600;
  e->heading = 128 << 8;
  e->shots_left = (uint8_t)bullets_per_dive();
  e->fire_timer = (int16_t)(18 + rnd_n(30));
  e->ox = (int16_t)next_state;  /* remembered until the loop ends */
  sfx_dive((int)(e - en));
}

static void start_dive(void) {
  int i, pick = -1, tries;
  if (count_divers() >= max_divers()) return;
  /* One time in four, a warden goes: with escorts, or to cast its snare. */
  if (snare_due || rnd_n(4) == 0) {
    int w = -1, cand[4], nc = 0;
    for (i = 0; i < MAX_ENEMIES; i++)
      if (en[i].state == E_FORM && en[i].type == T_WARDEN && nc < 4) cand[nc++] = i;
    if (nc) w = cand[rnd_n(nc)];
    if (w >= 0) {
      enemy_t *e = &en[w];
      if (!e->captive && !captive_exists() && beam_owner < 0 && pl_state == PL_ALIVE && !pl_twin &&
          (snare_due || rnd_n(100) < 45)) {
        snare_due = 0;
        begin_leave(e, E_CAPGO);
        return;
      }
      begin_leave(e, E_ATTACK);
      e->escorts = 0;
      /* Up to two hornets from the row below follow it. */
      for (i = 0; i < MAX_ENEMIES && e->escorts < 2; i++) {
        enemy_t *h = &en[i];
        if (h->state == E_FORM && h->type == T_HORNET && h->slot / 10 == 1 && iabs(h->slot % 10 - e->slot % 10) <= 1) {
          h->state = E_ESCORT;
          h->leader = (int8_t)w;
          h->ox = (int16_t)(e->escorts ? 14 : -14);
          h->oy = 10;
          h->shots_left = (uint8_t)bullets_per_dive();
          h->fire_timer = (int16_t)(30 + rnd_n(30));
          e->escorts++;
        }
      }
      return;
    }
  }
  for (tries = 0; tries < 12 && pick < 0; tries++) {
    i = rnd_n(MAX_ENEMIES);
    if (en[i].state == E_FORM && en[i].type != T_WARDEN) pick = i;
  }
  if (pick >= 0) begin_leave(&en[pick], en[pick].type == T_MITE ? E_LOOPBACK : E_ATTACK);
}

static void enemy_return(enemy_t *e) {
  /* Re-enter from the top and fly back to the slot. */
  int32_t sx, sy;
  if (stage_is_boss) { e->state = E_FREE; return; }
  slot_pos(e->slot, &sx, &sy);
  e->x = sx;
  e->y = FX(-16);
  e->heading = 0;
  e->speed = 700;
  e->state = E_HOME;
  e->leader = -1;
}

static void capture_begin(int w);

static void enemy_update(int i) {
  enemy_t *e = &en[i];
  int32_t sx, sy;
  switch (e->state) {
    case E_ENTER:
      if (!follow_path(e)) {
        e->state = stage_is_bonus ? E_EXIT : E_HOME;
        e->speed = 820;
      }
      move(e);
      if (stage_is_bonus && (e->y > FX(SH + 20) || e->y < FX(-40) || e->x < FX(PF_X - 40) || e->x > FX(PF_R + 40)) &&
          e->seg > PATHS[e->path].first_seg)
        e->state = E_FREE;
      break;
    case E_EXIT:
      move(e);
      if (e->y > FX(SH + 20) || e->y < FX(-40) || e->x < FX(PF_X - 40) || e->x > FX(PF_R + 40)) e->state = E_FREE;
      break;
    case E_FALL:
      e->timer++;
      e->x += e->ox;
      e->y += e->speed;
      if (e->y > FX(SH + 12)) e->state = E_FREE;
      break;
    case E_HOME: {
      int32_t dx, dy, d;
      slot_pos(e->slot, &sx, &sy);
      dx = sx - e->x; dy = sy - e->y;
      d = iabs(dx >> 8) + iabs(dy >> 8);
      if (d < 22) {
        e->x += dx / 4 + (dx > 0 ? 64 : -64) * (iabs(dx) > 128);
        e->y += dy / 4 + (dy > 0 ? 64 : -64) * (iabs(dy) > 128);
        {
          int16_t diff = (int16_t)((uint16_t)(128 << 8) - e->heading);
          e->heading = (uint16_t)(e->heading + diff / 4);
        }
        if (d <= 1) { e->state = E_FORM; e->heading = 128 << 8; }
      } else {
        steer_to(e, sx, sy, 2600);
        e->speed = 760;
        move(e);
      }
      break;
    }
    case E_FORM:
      slot_pos(e->slot, &e->x, &e->y);
      e->heading = 128 << 8;
      break;
    case E_LEAVE:
      e->heading = (uint16_t)(e->heading + e->turn_dir * DEG(200) / 26);
      e->speed = 640;
      move(e);
      if (--e->timer <= 0) {
        int next = e->ox;
        e->ox = 0;
        e->timer = 0;
        e->state = (uint8_t)next;
        e->speed = (int16_t)dive_speed();
      }
      break;
    case E_ATTACK:
    case E_LOOPBACK: {
      int32_t tx = pl_x + (pl_twin ? FX(8) : 0);
      e->timer++;
      if (e->y < FX(130)) steer_to(e, tx, FX(PLAYER_CY), 420);
      if (e->type == T_HORNET || e->type == T_CAPTIVE)
        e->heading = (uint16_t)(e->heading + (isin((uint8_t)(e->timer * 6)) >> 4));
      move(e);
      if (e->shots_left && e->y > FX(36) && e->y < FX(130) && --e->fire_timer <= 0) {
        enemy_fire(e);
        e->shots_left--;
        e->fire_timer = (int16_t)(14 + rnd_n(16));
      }
      if (e->state == E_LOOPBACK && e->y > FX(128)) {
        /* Mites swing round and fly back up to the formation. */
        e->heading = (uint16_t)(e->heading + e->turn_dir * DEG(9));
        if (e->timer > 30 && (uint8_t)((e->heading >> 8) - 96) < 64) e->state = E_HOME;
      }
      if (e->y > FX(SH + 14)) enemy_return(e);
      break;
    }
    case E_ESCORT: {
      enemy_t *l = e->leader >= 0 ? &en[e->leader] : 0;
      if (!l || (l->state != E_LEAVE && l->state != E_ATTACK)) {
        e->state = E_ATTACK;
        e->leader = -1;
        e->speed = (int16_t)dive_speed();
        break;
      }
      e->heading = l->heading;
      {
        /* The offset turns with the leader: ox across its path, oy behind it. */
        uint8_t a = (uint8_t)(l->heading >> 8);
        int32_t ox = e->ox, oy = e->oy;
        e->x = l->x + ((ox * icos(a) - oy * isin(a)) >> 4);
        e->y = l->y + ((-ox * isin(a) - oy * icos(a)) >> 4);
      }
      if (e->shots_left && e->y > FX(36) && e->y < FX(130) && --e->fire_timer <= 0) {
        enemy_fire(e);
        e->shots_left--;
        e->fire_timer = (int16_t)(18 + rnd_n(16));
      }
      break;
    }
    case E_CAPGO: {
      int32_t tx = clampi(PX(pl_x), PF_X + 24, PF_R - 24);
      int d = iabs(PX(e->x) - tx) + iabs(PX(e->y) - 108);
      if (d > 30) {
        steer_to(e, FX(tx), FX(108), 1400);
        e->speed = 760;
        move(e);
      } else {
        /* Close in smoothly and turn to face down. */
        int16_t diff = (int16_t)(0 - e->heading);
        e->x += (FX(tx) - e->x) / 6;
        e->y += (FX(108) - e->y) / 6;
        e->heading = (uint16_t)(e->heading + diff / 6);
      }
      if (d <= 3) {
        if (beam_owner < 0 && pl_state == PL_ALIVE && !pl_twin) {
          e->state = E_BEAM;
          e->timer = 0;
          e->heading = 0;
          e->x = FX(tx);
          e->y = FX(108);
          beam_owner = i;
          beam_len = 0;
        } else {
          e->state = E_ATTACK;
          e->shots_left = 0;
        }
      }
      break;
    }
    case E_BEAM:
      e->timer++;
      e->heading = 0;
      if (pl_state == PL_PULLED || pl_state == PL_HELD) {
        if (beam_len < 72) beam_len += 3;
        break;     /* hold the beam while the ship rises */
      }
      if (e->timer < 30) beam_len = e->timer * 72 / 30;
      else if (e->timer < 150) {
        beam_len = 72;
        if (e->timer % 13 == 1) sfx_follow(SFX_BEAM, SFX_BEAM_PITCH, 110, PX(e->x));
        if (pl_state == PL_ALIVE && !pl_twin && iabs(PX(pl_x) - PX(e->x)) < 18 && e->timer > 40) capture_begin(i);
      } else if (e->timer < 180) beam_len = (180 - e->timer) * 72 / 30;
      else {
        beam_len = 0;
        beam_owner = -1;
        e->state = E_ATTACK;
        e->shots_left = 0;
        e->speed = (int16_t)dive_speed();
      }
      break;
    default:
      break;
  }
}

/* ------------------------------------------------------------------------
 * Capture and rescue
 * --------------------------------------------------------------------- */
static void battle_music(void) {
  music_play(stage_is_boss ? SONG_BOSS : (sector & 1) ? SONG_DEEP : SONG_BATTLE, 1);
  music_volume(MUSIC_BATTLE_VOLUME + (stage_is_boss ? 30 : 0));
}

static void capture_begin(int w) {
  pl_state = PL_PULLED;
  pl_holder = w;
  pl_pull_y = FX(PLAYER_TOP);
  pl_timer = 0;
  shots_clear();
  music_play(SONG_CAPTURED, 1);
  music_volume(MUSIC_TITLE_VOLUME);
  SFX(CAPTURE, 220, PX(pl_x));
}

static void capture_update(void) {
  enemy_t *w = &en[pl_holder];
  if (w->state != E_BEAM) {       /* the warden was destroyed under way */
    pl_state = PL_ALIVE;
    beam_owner = -1;
    beam_len = 0;
    battle_music();
    return;
  }
  if (pl_state == PL_PULLED) {
    pl_timer++;
    pl_pull_y -= 160;
    pl_x += (w->x - pl_x) / 16;
    if (pl_pull_y <= w->y - FX(8)) {
      pl_state = PL_HELD;
      pl_timer = 0;
      w->captive = 1;
      say("FIGHTER CAPTURED", 90, SPR_FONT_RED);
    }
  } else if (pl_state == PL_HELD) {
    if (++pl_timer > 40) {
      beam_owner = -1;
      beam_len = 0;
      w->state = E_HOME;
      w->speed = 600;
      w->heading = 128 << 8;
      if (pl_reserve == 0) capture_lost_flag = 1;
      pl_need_ship = 1;
      pl_state = PL_WAIT;
      pl_timer = 0;
      pl_x = FX(PF_CX);
    }
  }
}

static void rescue_start(int32_t x, int32_t y) {
  rescue_on = 1;
  rescue_phase = 0;
  rescue_x = x;
  rescue_y = y;
  rescue_spin = 0;
  music_play(SONG_RESCUED, 1);
  music_volume(MUSIC_TITLE_VOLUME);
  say("FIGHTER RESCUED!", 90, SPR_FONT_GREEN);
}

static void rescue_update(void) {
  if (pl_state != PL_ALIVE) {      /* nobody to dock with: the ship is lost */
    if (rescue_y < FX(SH + 20)) { rescue_y += 512; rescue_spin++; return; }
    rescue_on = 0;
    return;
  }
  if (rescue_phase == 0) {
    rescue_spin++;
    rescue_y += 300;
    if (rescue_y >= FX(PLAYER_CY)) { rescue_y = FX(PLAYER_CY); rescue_phase = 1; }
  } else {
    int32_t target = pl_x + FX(16);
    if (target > FX(PF_R - 8)) { pl_x -= 256; target = pl_x + FX(16); }
    if (iabs(PX(rescue_x - target)) <= 2) {
      rescue_on = 0;
      pl_twin = 1;
      SFX(LIFE, 220, PX(pl_x));
      battle_music();
      return;
    }
    rescue_x += rescue_x < target ? 512 : -512;
    rescue_spin = 0;
  }
}

static void net_note_kill(void);
static void game_over(void);
static void stage_begin(void);
static void game_begin(int is_demo);
static void title_enter(void);
static int net_alive(void);
static int net_team_damage(void);
static void draw_spr(int id, int x, int y, int frame);
#include "boss.c"

/* ------------------------------------------------------------------------
 * Hits
 * --------------------------------------------------------------------- */
static int chain_mult(void) { return clampi(1 + chain / 8, 1, 4); }

static void enemy_destroyed(int i) {
  enemy_t *e = &en[i];
  int x = PX(e->x), y = PX(e->y);
  uint32_t pts;
  int formation = e->state == E_FORM || e->state == E_HOME || e->state == E_ENTER;
  if (stage_is_bonus) {
    pts = 100;
    bonus_hits++;
  } else if (e->type == T_METEOR) pts = 200;
  else if (e->type == T_MITE) pts = formation ? 50 : 100;
  else if (e->type == T_HORNET) pts = formation ? 80 : 160;
  else if (e->type == T_CAPTIVE) pts = 1000;
  else {
    if (formation) pts = 150;
    else {
      int alive = 0, k;
      for (k = 0; k < MAX_ENEMIES; k++) alive += en[k].state == E_ESCORT && en[k].leader == i;
      pts = alive == 2 ? 1600 : alive == 1 ? 800 : 400;
    }
  }
  /* Kills less than two seconds apart chain: x2 from 8, x3 from 16, x4 from 24. */
  chain++;
  chain_t = 60;
  if (chain > chain_best) chain_best = chain;
  if (!stage_is_bonus) {
    pts *= (uint32_t)chain_mult();
    net_note_kill();
    drop_pity++;
    if (rnd_n(100) < (e->type == T_WARDEN ? 14 : e->type == T_HORNET ? 4 : 2) || drop_pity >= 28) {
      int k = rnd_n(10);
      drop_pity = 0;
      item_add(e->x, e->y, k < 3 ? IT_RAPID : k < 6 ? IT_SPREAD : k < 8 ? IT_SHIELD : IT_BOMB);
    }
  }
  add_score(pts);
  if (pts >= 400 && !demo) pop_at(x, y, pts);
  boom_at(x, y, 0);
  sparks_at(e->x, e->y, 6);
  SFX(BOOM, 200, x);
  if (e->type == T_WARDEN && e->captive) {
    if (formation) {
      /* The captured ship turns against you and takes the warden's slot. */
      int k = enemy_alloc();
      if (k >= 0) {
        enemy_t *c = &en[k];
        c->type = T_CAPTIVE; c->hp = 1; c->slot = e->slot; c->state = E_HOME;
        c->x = e->x; c->y = e->y - FX(16); c->heading = 128 << 8; c->speed = 600;
        c->leader = -1; c->captive = 0; c->spr = SPR_CAPTIVE;
      }
    } else {
      rescue_start(e->x, e->y - FX(16));
    }
  }
  if (beam_owner == i) { beam_owner = -1; beam_len = 0; }
  e->state = E_FREE;
  e->captive = 0;
}

static void hits_update(void) {
  int s, i;
  for (s = 0; s < MAX_SHOTS; s++) {
    if (!shots[s].on) continue;
    shots[s].y -= 7 * 256;
    shots[s].x += shots[s].vx;
    if (shots[s].y < FX(-8) || shots[s].x < FX(PF_X) || shots[s].x > FX(PF_R)) { shots[s].on = 0; continue; }
    if (boss_solid() && iabs(PX(shots[s].x - boss.x)) < 20 && iabs(PX(shots[s].y - boss.y)) < 15) {
      /* A wingman's shot already counts on the wingman's own console. */
      if (shots[s].on == 1) {
        boss_hurt(1);
        if (!demo) shots_hit++;
        if ((frame_no & 1) || !pl_rapid) SFX(HIT, 150, PX(boss.x));
      }
      spark_add(shots[s].x, shots[s].y, (int)(frame_no & 7) * 90 - 315, 300, 9, 2);
      shots[s].on = 0;
      continue;
    }
    for (i = 0; i < MAX_ENEMIES; i++) {
      enemy_t *e = &en[i];
      int sx = PX(shots[s].x), sy = PX(shots[s].y);
      if (e->state == E_FREE) continue;
      /* The captured ship above a warden can be shot too: it is lost. */
      if (e->captive && iabs(sx - PX(e->x)) < 7 && iabs(sy - (PX(e->y) - 16)) < 7 && e->state != E_BEAM) {
        shots[s].on = 0;
        e->captive = 0;
        boom_at(PX(e->x), PX(e->y) - 16, 0);
        SFX(BOOM, 200, sx);
        say("FIGHTER LOST", 60, SPR_FONT_RED);
        break;
      }
      if (iabs(sx - PX(e->x)) < 7 && iabs(sy - PX(e->y)) < 7) {
        if (!demo && shots[s].on == 1) shots_hit++;
        shots[s].on = 0;
        if (--e->hp == 0) enemy_destroyed(i);
        else {
          if (e->type == T_WARDEN) e->spr = SPR_WARDEN_HURT;
          spark_add(e->x, e->y, 200, 200, 8, 0);
          spark_add(e->x, e->y, -200, 200, 8, 0);
          SFX(HIT, 200, sx);
        }
        break;
      }
    }
  }
  for (i = 0; i < MAX_BULLETS; i++) {
    bullet_t *b = &bullets[i];
    if (!b->on) continue;
    b->x += b->vx;
    b->y += b->vy;
    if (b->y > FX(SH + 8) || b->y < FX(-8) || b->x < FX(PF_X - 4) || b->x > FX(PF_R + 4)) { b->on = 0; continue; }
    if (pl_state == PL_ALIVE && !pl_inv) {
      int bx = PX(b->x), by = PX(b->y), half;
      for (half = 0; half <= pl_twin; half++) {
        if (iabs(bx - (PX(pl_x) + half * 16)) < 6 && iabs(by - PLAYER_CY) < 7) {
          b->on = 0;
          player_hit(half);
          break;
        }
      }
    }
  }
  /* Collisions between divers and the ship. */
  if (pl_state == PL_ALIVE && !pl_inv) {
    for (i = 0; i < MAX_ENEMIES; i++) {
      enemy_t *e = &en[i];
      int half;
      if (e->state == E_FREE || e->state == E_FORM || e->state == E_BEAM) continue;
      for (half = 0; half <= pl_twin; half++) {
        if (iabs(PX(e->x) - (PX(pl_x) + half * 16)) < 11 && iabs(PX(e->y) - PLAYER_CY) < 11) {
          enemy_destroyed(i);
          player_hit(half);
          break;
        }
      }
      if (pl_state != PL_ALIVE || pl_inv) break;
    }
  }
}

/* B: the smart bomb clears every bullet and everything out of formation. */
static void bomb(void) {
  int i;
  if (!pl_bombs || pl_state != PL_ALIVE || flash_t) return;
  pl_bombs--;
  flash_t = 14;
  shake_t = 14;
  for (i = 0; i < MAX_BULLETS; i++) bullets[i].on = 0;
  for (i = 0; i < MAX_ENEMIES; i++) {
    int st = en[i].state;
    if (st != E_FREE && st != E_FORM && st != E_HOME) enemy_destroyed(i);
  }
  boss_hurt(8);
  SFX(PBOOM, 255, PF_CX);
}

static void items_update(void) {
  int i;
  for (i = 0; i < MAX_ITEMS; i++) {
    item_t *it = &items[i];
    int half, got = 0;
    if (!it->on) continue;
    it->y += 330;
    if (it->y > FX(SH + 8)) { it->on = 0; continue; }
    if (pl_state != PL_ALIVE) continue;
    for (half = 0; half <= pl_twin; half++)
      got |= iabs(PX(it->x - pl_x) - half * 16) < 13 && iabs(PX(it->y) - PLAYER_CY) < 13;
    if (!got) continue;
    it->on = 0;
    if (it->kind == IT_RAPID) { pl_rapid = POWER_FRAMES; say("RAPID FIRE", 40, SPR_FONT_ORANGE); }
    else if (it->kind == IT_SPREAD) { pl_spread = POWER_FRAMES; say("SPREAD SHOT", 40, SPR_FONT_CYAN); }
    else if (it->kind == IT_SHIELD) { pl_shield = 1; say("SHIELD UP", 40, SPR_FONT_GREEN); }
    else { if (pl_bombs < 3) pl_bombs++; say("BOMB: PRESS B", 40, SPR_FONT_PURPLE); }
    add_score(500);
    SFX(POWER, 220, PX(pl_x));
  }
  if (pl_rapid) pl_rapid--;
  if (pl_spread) pl_spread--;
  if (pl_inv) pl_inv--;
  if (chain_t && --chain_t == 0) chain = 0;
}

#include "net.c"
static void net_note_shot(void) { if (!demo) net_shots++; }
/* Duel: every sixth kill of a chain sends a rock to each rival. */
static void net_note_kill(void) {
  if (net_mode != NET_DUEL || chain % 6) return;
  net_attacks++;
  say("METEOR SENT", 30, SPR_FONT_ORANGE);
}

/* ------------------------------------------------------------------------
 * Stage flow
 * --------------------------------------------------------------------- */
static void enemies_clear(void) {
  int i;
  for (i = 0; i < MAX_ENEMIES; i++) { en[i].state = E_FREE; en[i].captive = 0; }
  beam_owner = -1;
  beam_len = 0;
}

static void stage_begin(void) {
  int step, i;
  stage++;
  step = (stage - 1) % 5;                 /* fight, fight, bonus, fight, boss */
  sector = ((stage - 1) / 5) % 4;
  loop_no = (stage - 1) / 20;
  stage_is_bonus = step == 2;
  stage_is_boss = step == 4;
  boss.on = 0;
  meteor_t = 200;
  snare_due = rnd_n(3) != 0;
  net_stage_reset();
  for (i = 0; i < MAX_ITEMS; i++) items[i].on = 0;
  if (pl_state == PL_DOWN) {              /* the squadron brought the pilot back */
    pl_state = PL_WAIT;
    pl_timer = pl_need_ship = pl_twin = 0;
    say("BACK IN THE FIGHT!", 60, SPR_FONT_GREEN);
  }
  phase = PH_INTRO;
  phase_t = 0;
  wave_idx = 0;
  wave_pos = 0;
  wave_wait = 0;
  waves_done = 0;
  dives_on = 0;
  dive_timer = 60;
  form_t = 0;
  form_breath = 0;
  form_sway = 0;
  bonus_hits = 0;
  bonus_total = 0;
  shots_clear();
  planet_y = -60 - rnd_n(80);
  planet_x = PF_X + 8 + rnd_n(PF_W - 80);
  nebula_y = rnd_n(SH);
  star_speed_q8 = 1400;
  palette_setup();
  if (stage_is_boss) {
    waves_done = 1;                       /* no formation: the boss itself */
    boss_begin(sector);
  }
  if (stage == 1) music_play(SONG_START, 1);
  else if (stage_is_bonus) music_play(SONG_BONUS, 1);
  else battle_music();
  if (stage == 1 || stage_is_bonus) music_volume(MUSIC_TITLE_VOLUME);
}

static void pops_clear(void) {
  int i;
  for (i = 0; i < MAX_POPS; i++) pops[i].timer = 0;
  for (i = 0; i < MAX_BOOMS; i++) booms[i].on = 0;
  for (i = 0; i < MAX_SPARKS; i++) sparks[i].life = 0;
}

/* The attract demo tours the sectors: an entrance, then formations already
 * assembled, a bonus stage and the four bosses, eleven seconds each. */
#define TOUR_STOPS 8
#define TOUR_FRAMES 330
static void tour_next(void) {
  static const uint8_t STOPS[TOUR_STOPS] = {1, 5, 6, 10, 13, 15, 16, 20};
  int i;
  enemies_clear();
  shots_clear();
  pops_clear();
  rescue_on = 0;
  stage = STOPS[tour_idx] - 1;
  pl_state = PL_ALIVE;
  pl_twin = tour_idx == 5;
  pl_reserve = 2;
  pl_bombs = 1;
  pl_inv = 60;
  stage_begin();
  if (!stage_is_bonus && !stage_is_boss) {
    waves_done = 1;
    for (i = 0; i < 40; i++) {
      spawn(i < 4 ? i + 3 : i + 7, 0, 1);
      en[i].state = E_FORM;
    }
  }
  if (tour_idx == 2) pl_spread = POWER_FRAMES;
  if (tour_idx == 6) { pl_rapid = POWER_FRAMES; pl_shield = 1; }
}

static void game_begin(int is_demo) {
  mode = MODE_GAME;
  demo = is_demo;
  demo_t = 0;
  paused = 0;
  score = 0;
  stage = 0;
  pl_reserve = 2;
  pl_twin = 0;
  pl_state = PL_WAIT;
  pl_timer = 0;
  pl_need_ship = 0;
  pl_x = FX(PF_CX);
  next_extra = 30000;
  pl_inv = pl_shield = pl_rapid = pl_spread = 0;
  pl_bombs = 1;
  chain = chain_t = chain_best = drop_pity = 0;
  flash_t = shake_t = 0;
  tour_idx = 0;
  pops_clear();
  shots_fired = shots_hit = play_frames = 0;
  capture_lost_flag = 0;
  rescue_on = 0;
  enemies_clear();
  if (is_demo) rng_state = 0xDE30u;
  else rng_state ^= prg32_ticks_ms() | 1u;
  stage_begin();
}

/* From sector 2 on, rocks cross the fights. */
static void hazards_update(void) {
  if (sector == 0 || stage_is_bonus || stage_is_boss || !dives_on || pl_state != PL_ALIVE) return;
  if (--meteor_t > 0) return;
  meteor_t = clampi(260 - level() * 8, 70, 260) + rnd_n(60);
  if (count_state(E_FALL) < 3 && count_state(E_FORM) > 0) meteor_add(PF_X + 10 + rnd_n(PF_W - 20));
}

static void waves_update(void) {
  const wave_t *w;
  int path, mirror, even = (stage & 1) == 0;
  if (waves_done) return;
  if (wave_wait > 0) { wave_wait--; return; }
  w = &WAVES[wave_idx];
  if (stage_is_bonus) path = 6 + (wave_idx % 4);
  else path = w->path + (even ? 3 : 0);
  if (w->mode == 2) {
    int left = wave_pos;
    spawn(w->slots[left], path, even ? -1 : 1);
    spawn(w->slots[left + 1], path, even ? 1 : -1);
    wave_pos += 2;
    wave_wait = 8;
  } else {
    mirror = w->mode == 1 ? -1 : 1;
    if (stage_is_bonus) mirror = (wave_idx & 1) ? -1 : 1;
    if (even && !stage_is_bonus) mirror = -mirror;
    spawn(w->slots[wave_pos], path, mirror);
    wave_pos += 1;
    wave_wait = 7;
  }
  if (stage_is_bonus) bonus_total = (wave_idx * 8) + wave_pos;
  if (wave_pos >= 8) {
    wave_pos = 0;
    wave_idx++;
    wave_wait = stage_is_bonus ? 60 : 50;
    if (wave_idx >= 5) {
      waves_done = 1;
      if (stage_is_bonus) bonus_total = 40;
    }
  }
}

static void formation_update(void) {
  form_t++;
  if (!form_breath) {
    form_sway = isin((uint8_t)(form_t * 2)) * 10 >> 12;
    if (waves_done && count_state(E_ENTER) == 0 && count_state(E_HOME) == 0) {
      if (form_sway == 0) { form_breath = 1; form_t = 0; }
    }
  }
}

/* The autopilot that flies the attract demo. Returns a button mask. */
static uint32_t autopilot(void) {
  uint32_t b = 0;
  int i, px = PX(pl_x) + (pl_twin ? 8 : 0), target = PF_CX, best = 9999, danger = 0;
  if (pl_state != PL_ALIVE) return 0;
  for (i = 0; i < MAX_ENEMIES; i++) {
    enemy_t *e = &en[i];
    int d;
    if (e->state == E_FREE) continue;
    d = iabs(PX(e->x) - px) + (SH - PX(e->y)) / 2;
    if (e->state == E_BEAM) continue;
    if (d < best) { best = d; target = PX(e->x); }
  }
  for (i = 0; i < MAX_BULLETS; i++) {
    bullet_t *bl = &bullets[i];
    if (bl->on && PX(bl->y) > PLAYER_TOP - 50 && iabs(PX(bl->x) - px) < 12) danger = PX(bl->x) < px ? 1 : -1;
  }
  if (boss.on) target = PX(boss.x + boss.vx * 15) + (isin((uint8_t)(frame_no * 5)) >> 10);
  for (i = 0; i < MAX_ITEMS; i++) if (items[i].on && PX(items[i].y) > 90) target = PX(items[i].x);
  if (boss.laser && iabs(PX(boss.x) - px) < 26) danger = PX(boss.x) < px || px < PF_X + 30 ? 1 : -1;
  if (danger && pl_bombs && boss.on && (frame_no & 63) == 0) b |= PRG32_BTN_B;
  if (beam_owner >= 0 && iabs(PX(en[beam_owner].x) - px) < 34) danger = PX(en[beam_owner].x) < px ? 1 : -1;
  if (danger > 0) b |= PRG32_BTN_RIGHT;
  else if (danger < 0) b |= PRG32_BTN_LEFT;
  else if (target < px - 3) b |= PRG32_BTN_LEFT;
  else if (target > px + 3) b |= PRG32_BTN_RIGHT;
  if (iabs(target - px) < 10 && (frame_no & 3) == 0) b |= PRG32_BTN_A;
  return b;
}

static void game_over(void) {
  if (net_mode == NET_SQUAD && net_alive() > 0) {
    /* Out of ships: watch until the squadron clears the stage. */
    pl_state = PL_DOWN;
    pl_timer = 0;
    capture_lost_flag = 0;
    if (cur_song == SONG_CAPTURED) battle_music();
    return;
  }
  if (net_win) say("VICTORY!", 150, SPR_FONT_YELLOW);
  phase = PH_GAMEOVER;
  phase_t = 0;
  pl_state = PL_DEAD;
  pl_timer = 0;
  music_play(net_win ? SONG_RESCUED : SONG_GAME_OVER, 1);
  music_volume(MUSIC_TITLE_VOLUME);
}

static void player_update(void) {
  int speed = 3 * 256;
  int left_limit = FX(PF_X + 8), right_limit = FX(PF_R - (pl_twin ? 24 : 8));
  if (pl_state == PL_ALIVE) {
    int32_t axis = demo || paused ? 0 : prg32_input_axis_x();
    if (rescue_on && rescue_phase == 1) return;
    /* An analog stick sets the speed; buttons always give the full one. */
    if (axis && prg32_input_has_analog()) pl_x += axis * speed / 127;
    else {
      if (buttons & PRG32_BTN_LEFT) pl_x -= speed;
      if (buttons & PRG32_BTN_RIGHT) pl_x += speed;
    }
    if (pl_x < left_limit) pl_x = left_limit;
    if (pl_x > right_limit) pl_x = right_limit;
    if (pressed & PRG32_BTN_A) { fire(); pl_fire_hold = 0; }
    else if (buttons & PRG32_BTN_A) { if (++pl_fire_hold >= (pl_rapid ? 5 : 9)) { fire(); pl_fire_hold = 0; } }
    if (pressed & PRG32_BTN_B) bomb();
    if (frame_no & 1) spark_add(pl_x + ((frame_no & 2) ? 256 : -256), FX(PLAYER_TOP + 15), 0, 300, 5, (frame_no & 2) ? 7 : 2);
  } else if (pl_state == PL_DOWN) {
    int best = net_best_stage();
    if (net_alive() == 0) game_over();
    else if (best > stage) { stage = best - 1; enemies_clear(); stage_begin(); }
  } else if (pl_state == PL_DEAD) {
    pl_timer++;
    if (pl_timer > 75 && (count_divers() == 0 || pl_timer > 210)) {
      if (pl_reserve == 0) {
        game_over();
      } else {
        pl_state = PL_WAIT;
        pl_timer = 0;
        pl_need_ship = 1;
      }
    }
  } else if (pl_state == PL_PULLED || pl_state == PL_HELD) {
    capture_update();
  } else if (pl_state == PL_WAIT) {
    int ready_at = (phase == PH_INTRO && stage == 1) ? 100 : 60;
    pl_timer++;
    if (capture_lost_flag) {
      if (pl_timer > 60) game_over();
      return;
    }
    if (pl_timer > ready_at && (count_divers() == 0 || pl_timer > 200)) {
      if (pl_need_ship && pl_reserve > 0) pl_reserve--;
      pl_need_ship = 0;
      pl_state = PL_ALIVE;
      pl_inv = 75;
      if (pl_bombs == 0) pl_bombs = 1;
      pl_x = FX(PF_CX);
      if (cur_song == SONG_CAPTURED) battle_music();
      say("READY", 40, SPR_FONT_CYAN);
    }
  }
}

static void game_update(void) {
  int i;
  phase_t++;
  if (!demo) play_frames++;
  if (star_speed_q8 > 256) star_speed_q8 -= 24;
  if (star_speed_q8 < 256) star_speed_q8 = 256;
  if ((frame_no & 7) == 0) planet_y++;
  if ((frame_no & 15) == 0 && ++nebula_y >= SH + 50) nebula_y = 0;
  if (shake_t) shake_t--;
  if (flash_t) { flash_t--; palette_setup(); }
  sparks_update();
  sfx_track();

  switch (phase) {
    case PH_INTRO:
      if (stage == 1 && phase_t == 1) say("PLAYER 1", 70, SPR_FONT_CYAN);
      if (phase_t == (stage == 1 ? 70 : 1)) {
        char buf[24], num[8];
        buf[0] = 0;
        if (stage_is_bonus) cat(buf, "BONUS STAGE");
        else if (stage_is_boss) cat(buf, "SECTOR BOSS");
        else { cat(buf, "STAGE "); cat(buf, fmt_u(num, (uint32_t)stage, 0)); }
        say(buf, 70, stage_is_bonus ? SPR_FONT_PURPLE : SPR_FONT_YELLOW);
      }
      if (phase_t > (stage == 1 ? 120 : 50)) { phase = PH_PLAY; phase_t = 0; }
      if (stage == 1 && phase_t == 118) battle_music();
      player_update();
      break;
    case PH_PLAY:
      waves_update();
      formation_update();
      hazards_update();
      if (!stage_is_bonus && waves_done && !dives_on && count_state(E_ENTER) == 0) dives_on = 1;
      if (dives_on && pl_state == PL_ALIVE && !rescue_on && --dive_timer <= 0) {
        start_dive();
        dive_timer = dive_gap() + rnd_n(30);
      }
      for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state != E_FREE) enemy_update(i);
      boss_update();
      player_update();
      if (phase != PH_PLAY) break;        /* game over, or called to a later stage */
      if (rescue_on) rescue_update();
      hits_update();
      items_update();
      net_duel_update();
      if (phase != PH_PLAY) break;
      if (waves_done && !boss.on && count_alive() == 0 && !rescue_on && pl_state != PL_PULLED && pl_state != PL_HELD) {
        if (stage_is_bonus) {
          phase = PH_BONUS_RESULT;
          music_play(bonus_hits == 40 ? SONG_RESCUED : SONG_CLEAR, 1);
          music_volume(MUSIC_TITLE_VOLUME);
        } else if (pl_state != PL_DEAD) {
          phase = PH_CLEAR;
          music_play(SONG_CLEAR, 1);
          music_volume(MUSIC_TITLE_VOLUME);
        }
        phase_t = 0;
      }
      break;
    case PH_CLEAR:
      player_update();
      if (phase != PH_CLEAR) break;
      hits_update();
      items_update();
      if (phase_t == 40 && stage % 20 == 0) { add_score(50000); SFX(LIFE, 230, PF_CX); }
      /* A squadron regroups, for at most fifteen seconds. */
      if (phase_t > (stage % 20 == 0 ? 200 : 90) &&
          (net_mode != NET_SQUAD || !net_behind() || phase_t > 450)) stage_begin();
      break;
    case PH_BONUS_RESULT:
      if (phase_t == 40) {
        uint32_t bonus = bonus_hits == 40 ? 10000u : (uint32_t)bonus_hits * 100u;
        add_score(bonus);
        SFX(OK, 200, PF_CX);
      }
      if (phase_t > 160) stage_begin();
      player_update();
      break;
    case PH_GAMEOVER:
      for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state != E_FREE) enemy_update(i);
      hits_update();
      if (phase_t > (demo ? 60 : 150)) {
        boss.on = 0;
        if (demo) { mode = MODE_HALL; phase_t = 0; music_play(SONG_HALL, 0); return; }
        phase = PH_REPORT;
        phase_t = 0;
      }
      break;
    case PH_REPORT:
      if (phase_t > 40 && (pressed & (PRG32_BTN_A | BTN_MENU))) phase_t = 400;
      if (phase_t >= 400) {
        int rank;
        stats.games++;
        stats.shots += shots_fired;
        stats.hits += shots_hit;
        stats.seconds += play_frames / 30u;
        if ((uint32_t)stage > stats.best_stage) stats.best_stage = (uint32_t)stage;
        if (score > stats.best_score) stats.best_score = score;
        rank = -1;
        {
          int k;
          for (k = 0; k < HALL_N; k++) if (score > hall[k].score) { rank = k; break; }
        }
        if (rank >= 0) {
          mode = MODE_ENTRY;
          phase_t = 0;
          music_play(SONG_HALL, 1);
          music_volume(MUSIC_TITLE_VOLUME);
        } else {
          persist_game();
          hall_new = -1;
          mode = MODE_HALL;
          phase_t = 0;
          music_play(SONG_HALL, 1);
          music_volume(MUSIC_TITLE_VOLUME);
        }
      }
      break;
    default:
      break;
  }
  for (i = 0; i < MAX_BOOMS; i++) {
    if (booms[i].on && ++booms[i].tick >= (booms[i].big ? 5 : 3)) {
      booms[i].tick = 0;
      if (++booms[i].frame >= (booms[i].big ? ART_BIGBOOM_FRAMES : ART_BOOM_FRAMES)) booms[i].on = 0;
    }
  }
  for (i = 0; i < MAX_POPS; i++) if (pops[i].timer) pops[i].timer--;
}

/* ------------------------------------------------------------------------
 * CARD CHECK: a microSD self-test that exercises every ABI 1.20 call.
 * One step per frame (the write and read steps in chunks) so the screen
 * keeps showing progress. Results are appended to CARDTEST.LOG.
 * --------------------------------------------------------------------- */
#define CK_FILE_BYTES 32768
#define CK_CHUNK 512
#define CK_LINES 14
enum {
  CK_MOUNT, CK_LIST, CK_WRITE, CK_SIZE, CK_READ, CK_EOF, CK_SEEK, CK_APPEND,
  CK_NAMES, CK_HANDLES, CK_DELETE, CK_LOG, CK_DONE
};
static int ck_step, ck_pass, ck_fail, ck_handle, ck_offset, ck_lines;
static uint32_t ck_ms_write, ck_ms_read;
static char ck_text[CK_LINES][36];
static int ck_ok[CK_LINES];
static uint8_t ck_buf[CK_CHUNK];

static uint8_t ck_pattern(uint32_t i) { return (uint8_t)((i * 131u) ^ (i >> 7) ^ 0x5Au); }

static void ck_line(const char *s, int ok) {
  if (ck_lines >= CK_LINES) return;
  scopy(ck_text[ck_lines], s, 36);
  ck_ok[ck_lines] = ok;
  ck_lines++;
  if (ok == 1) ck_pass++;
  if (ok == 0) ck_fail++;
}
static void ck_result(const char *what, int ok, const char *detail) {
  char line[40];
  line[0] = 0;
  cat(line, ok ? "PASS " : "FAIL ");
  cat(line, what);
  if (detail && detail[0]) { cat(line, " "); cat(line, detail); }
  ck_line(line, ok);
}
static void ck_errname(char *out, int code) {
  static const char NAMES[9][10] = {"OK", "NO CARD", "NAME", "NOT FOUND", "HANDLE", "TOO MANY", "IO", "FULL", "INVALID"};
  int k = -code;
  out[0] = 0;
  if (code >= 0) cat(out, "OK");
  else if (k <= 8) cat(out, NAMES[k]);
  else cat(out, "ERROR");
}
static void ck_rate(char *out, uint32_t bytes, uint32_t ms) {
  char num[12];
  out[0] = 0;
  cat(out, fmt_u(num, bytes / 1024u, 0));
  cat(out, "KB ");
  if (ms == 0) ms = 1;
  cat(out, fmt_u(num, bytes / ms, 0));   /* bytes per ms = KB/s (1000) */
  cat(out, "KB/S");
}

static void card_begin(void) {
  mode = MODE_CARD;
  ck_step = CK_MOUNT;
  ck_pass = ck_fail = ck_lines = 0;
  ck_handle = -1;
  ck_offset = 0;
  ck_ms_write = ck_ms_read = 0;
  phase_t = 0;
}

static void card_step(void) {
  char detail[24], num[12];
  int r, i;
  uint32_t t0;
  switch (ck_step) {
    case CK_MOUNT:
      r = prg32_sd_available();
      sd_ready = r == 1;
      if (!sd_ready) {
        ck_line("NO MICROSD CARD MOUNTED", 0);
        ck_line("INSERT A FAT32 CARD IN A", 2);
        ck_line("PRG32 ESP32-P4 BOARD, OR", 2);
        ck_line("MOUNT IT IN PRG32 SETUP.", 2);
        ck_step = CK_DONE;
        return;
      }
      ck_result("CARD MOUNTED", 1, "");
      ck_step = CK_LIST;
      break;
    case CK_LIST: {
      char name[PRG32_SD_NAME_MAX];
      uint32_t bytes = 0;
      int n = 0;
      while (n < 999 && (r = prg32_sd_list((uint32_t)n, name, sizeof name)) >= 0) { bytes += (uint32_t)r; n++; }
      sd_files = n;
      detail[0] = 0;
      cat(detail, fmt_u(num, (uint32_t)n, 0)); cat(detail, " FILES ");
      cat(detail, fmt_u(num, bytes / 1024u, 0)); cat(detail, "KB");
      ck_result("LIST", r == PRG32_SD_ERR_NOT_FOUND, detail);
      ck_step = CK_WRITE;
      ck_offset = 0;
      break;
    }
    case CK_WRITE:
      if (ck_handle < 0) {
        ck_handle = prg32_sd_open("SDTEST.BIN", PRG32_SD_WRITE);
        if (ck_handle < 0) { ck_errname(detail, ck_handle); ck_result("CREATE", 0, detail); ck_step = CK_LOG; return; }
      }
      for (i = 0; i < 8 && ck_offset < CK_FILE_BYTES; i++) {
        int k;
        for (k = 0; k < CK_CHUNK; k++) ck_buf[k] = ck_pattern((uint32_t)(ck_offset + k));
        t0 = prg32_ticks_ms();
        r = prg32_sd_write(ck_handle, ck_buf, CK_CHUNK);
        ck_ms_write += prg32_ticks_ms() - t0;
        if (r != CK_CHUNK) {
          ck_errname(detail, r);
          ck_result("WRITE", 0, detail);
          prg32_sd_close(ck_handle);
          ck_handle = -1;
          ck_step = CK_DELETE;
          return;
        }
        ck_offset += CK_CHUNK;
      }
      if (ck_offset >= CK_FILE_BYTES) {
        t0 = prg32_ticks_ms();
        r = prg32_sd_close(ck_handle);
        ck_ms_write += prg32_ticks_ms() - t0;
        ck_handle = -1;
        ck_rate(detail, CK_FILE_BYTES, ck_ms_write);
        ck_result("WRITE", r >= 0, detail);
        ck_step = CK_SIZE;
      }
      break;
    case CK_SIZE:
      r = prg32_sd_size("SDTEST.BIN");
      detail[0] = 0;
      cat(detail, fmt_u(num, r < 0 ? 0u : (uint32_t)r, 0));
      cat(detail, " BYTES");
      ck_result("SIZE", r == CK_FILE_BYTES, detail);
      ck_step = CK_READ;
      ck_offset = 0;
      break;
    case CK_READ:
      if (ck_handle < 0) {
        ck_handle = prg32_sd_open("SDTEST.BIN", PRG32_SD_READ);
        if (ck_handle < 0) { ck_errname(detail, ck_handle); ck_result("OPEN", 0, detail); ck_step = CK_DELETE; return; }
      }
      for (i = 0; i < 8 && ck_offset < CK_FILE_BYTES; i++) {
        int k, bad = 0;
        t0 = prg32_ticks_ms();
        r = prg32_sd_read(ck_handle, ck_buf, CK_CHUNK);
        ck_ms_read += prg32_ticks_ms() - t0;
        if (r == CK_CHUNK)
          for (k = 0; k < CK_CHUNK; k++) bad |= ck_buf[k] != ck_pattern((uint32_t)(ck_offset + k));
        if (r != CK_CHUNK || bad) {
          detail[0] = 0;
          cat(detail, bad ? "BAD DATA AT " : "SHORT AT ");
          cat(detail, fmt_u(num, (uint32_t)ck_offset, 0));
          ck_result("VERIFY", 0, detail);
          prg32_sd_close(ck_handle);
          ck_handle = -1;
          ck_step = CK_DELETE;
          return;
        }
        ck_offset += CK_CHUNK;
      }
      if (ck_offset >= CK_FILE_BYTES) {
        ck_rate(detail, CK_FILE_BYTES, ck_ms_read);
        ck_result("VERIFY", 1, detail);
        ck_step = CK_EOF;
      }
      break;
    case CK_EOF: {
      /* At the end but no read past it yet: eof is 0; a read returns 0 and sets it. */
      int before = prg32_sd_eof(ck_handle);
      r = prg32_sd_read(ck_handle, ck_buf, 16);
      ck_result("EOF", before == 0 && r == 0 && prg32_sd_eof(ck_handle) == 1, "ABI 1.20");
      ck_step = CK_SEEK;
      break;
    }
    case CK_SEEK: {
      int ok, k, okdata = 1;
      r = prg32_sd_seek(ck_handle, 12345);
      ok = r >= 0 && prg32_sd_eof(ck_handle) == 0;
      if (ok) {
        r = prg32_sd_read(ck_handle, ck_buf, 64);
        for (k = 0; k < 64; k++) okdata &= ck_buf[k] == ck_pattern((uint32_t)(12345 + k));
        ok = r == 64 && okdata;
      }
      ck_result("SEEK+READ", ok, "");
      prg32_sd_close(ck_handle);
      ck_handle = -1;
      ck_step = CK_APPEND;
      break;
    }
    case CK_APPEND:
      for (i = 0; i < 100; i++) ck_buf[i] = (uint8_t)i;
      r = sd_write_file("SDTEST.BIN", ck_buf, 100, PRG32_SD_APPEND);
      ck_result("APPEND", r == 0 && prg32_sd_size("SDTEST.BIN") == CK_FILE_BYTES + 100, "");
      ck_step = CK_NAMES;
      break;
    case CK_NAMES: {
      int bad = prg32_sd_open("../ESCAPE", PRG32_SD_READ);
      int dev = prg32_sd_open("CON", PRG32_SD_WRITE);
      int missing = prg32_sd_open("MISSING.DAT", PRG32_SD_READ);
      int h = prg32_sd_open("SDTEST.BIN", PRG32_SD_READ);
      int wrong = h >= 0 ? prg32_sd_write(h, ck_buf, 4) : 0;
      if (h >= 0) prg32_sd_close(h);
      if (bad >= 0) prg32_sd_close(bad);
      if (dev >= 0) prg32_sd_close(dev);
      if (missing >= 0) prg32_sd_close(missing);
      ck_result("ERROR CODES", bad == PRG32_SD_ERR_NAME && dev == PRG32_SD_ERR_NAME &&
                missing == PRG32_SD_ERR_NOT_FOUND && wrong == PRG32_SD_ERR_INVALID, "");
      ck_step = CK_HANDLES;
      break;
    }
    case CK_HANDLES: {
      int h[5], k, opened = 0, fifth;
      for (k = 0; k < 4; k++) { h[k] = prg32_sd_open("SDTEST.BIN", PRG32_SD_READ); opened += h[k] >= 0; }
      fifth = prg32_sd_open("SDTEST.BIN", PRG32_SD_READ);
      for (k = 0; k < 4; k++) if (h[k] >= 0) prg32_sd_close(h[k]);
      if (fifth >= 0) prg32_sd_close(fifth);
      detail[0] = 0;
      cat(detail, fmt_u(num, (uint32_t)opened, 0));
      cat(detail, " OPEN");
      ck_result("4 HANDLES", opened == 4 && fifth == PRG32_SD_ERR_TOO_MANY, detail);
      ck_step = CK_DELETE;
      break;
    }
    case CK_DELETE:
      r = prg32_sd_delete("SDTEST.BIN");
      ck_result("DELETE", r >= 0 && prg32_sd_size("SDTEST.BIN") == PRG32_SD_ERR_NOT_FOUND, "");
      ck_step = CK_LOG;
      break;
    case CK_LOG: {
      char line[96];
      line[0] = 0;
      cat(line, "CARD CHECK PASS "); cat(line, fmt_u(num, (uint32_t)ck_pass, 0));
      cat(line, " FAIL "); cat(line, fmt_u(num, (uint32_t)ck_fail, 0));
      cat(line, " WRITE "); cat(line, fmt_u(num, ck_ms_write, 0));
      cat(line, "MS READ "); cat(line, fmt_u(num, ck_ms_read, 0)); cat(line, "MS 32KB\r\n");
      r = sd_write_file("CARDTEST.LOG", line, (uint32_t)text_len(line), PRG32_SD_APPEND);
      ck_result("LOG FILE", r == 0, "CARDTEST.LOG");
      sd_probe();
      ck_step = CK_DONE;
      SFX(OK, 200, PF_CX);
      if (ck_fail) SFX(HIT, 220, PF_CX);
      break;
    }
    default:
      break;
  }
}

/* ------------------------------------------------------------------------
 * Name entry
 * --------------------------------------------------------------------- */
static char entry_name[4] = "AAA";
static int entry_pos;
static const char ENTRY_SET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.- ";

static int entry_index(char c) {
  int i;
  for (i = 0; ENTRY_SET[i]; i++) if (ENTRY_SET[i] == c) return i;
  return 0;
}

static void entry_update(void) {
  int n = (int)sizeof ENTRY_SET - 1, k = entry_index(entry_name[entry_pos]);
  phase_t++;
  if (pressed & PRG32_BTN_UP) { entry_name[entry_pos] = ENTRY_SET[(k + 1) % n]; SFX(MENU, 160, PF_CX); }
  if (pressed & PRG32_BTN_DOWN) { entry_name[entry_pos] = ENTRY_SET[(k + n - 1) % n]; SFX(MENU, 160, PF_CX); }
  if ((pressed & PRG32_BTN_LEFT) && entry_pos > 0) entry_pos--;
  if (pressed & (PRG32_BTN_RIGHT | PRG32_BTN_A)) {
    SFX(SELECT, 180, PF_CX);
    if (++entry_pos >= 3 || (pressed & BTN_MENU)) entry_pos = 3;
  }
  if ((pressed & BTN_MENU) || phase_t > 30 * 40) entry_pos = 3;
  if (entry_pos >= 3) {
    hall_new = hall_insert(entry_name, score, stage);
    persist_game();
    entry_pos = 0;
    mode = MODE_HALL;
    phase_t = 0;
  }
}

/* ------------------------------------------------------------------------
 * Title, hall of fame and the attract cycle
 * --------------------------------------------------------------------- */
enum { M_START, M_SQUAD, M_DUEL, M_LEVEL, M_HALL, M_CARD, M_SOUND, M_COUNT };
static int menu_sel;
static const char *menu_label(int i) {
  if (i == M_START) return "START GAME";
  if (i == M_SQUAD) return "NET SQUADRON";
  if (i == M_DUEL) return "NET DUEL";
  if (i == M_LEVEL) return diff == 0 ? "SKILL: CADET" : diff == 1 ? "SKILL: PILOT" : "SKILL: ACE";
  if (i == M_HALL) return "HALL OF FAME";
  if (i == M_CARD) return "CARD CHECK";
  return sound_on ? "SOUND: ON" : "SOUND: OFF";
}

static void title_enter(void) {
  net_leave();
  mode = MODE_TITLE;
  phase_t = 0;
  demo = 0;
  stage_is_boss = boss.on = 0;
  flash_t = shake_t = 0;
  palette_setup();
  music_play(SONG_TITLE, 0);
  music_volume(MUSIC_TITLE_VOLUME);
  sd_probe();
}

static void title_update(void) {
  phase_t++;
  if (phase_t % 90 == 0) sd_probe_count(0);
  if (pressed & PRG32_BTN_UP) { menu_sel = (menu_sel + M_COUNT - 1) % M_COUNT; SFX(MENU, 160, PF_CX); phase_t = 1; }
  if (pressed & PRG32_BTN_DOWN) { menu_sel = (menu_sel + 1) % M_COUNT; SFX(MENU, 160, PF_CX); phase_t = 1; }
  if (menu_sel == M_LEVEL && (pressed & (PRG32_BTN_LEFT | PRG32_BTN_RIGHT))) {
    diff = (diff + ((pressed & PRG32_BTN_LEFT) ? 2 : 1)) % 3;
    SFX(MENU, 160, PF_CX);
    phase_t = 1;
  }
  if (pressed & (PRG32_BTN_A | BTN_MENU)) {
    SFX(SELECT, 200, PF_CX);
    phase_t = 1;
    switch (menu_sel) {
      case M_START: game_begin(0); return;
      case M_SQUAD: net_enter(NET_SQUAD); return;
      case M_DUEL: net_enter(NET_DUEL); return;
      case M_LEVEL: diff = (diff + 1) % 3; break;
      case M_HALL: mode = MODE_HALL; phase_t = 0; hall_new = -1; music_play(SONG_HALL, 0); return;
      case M_CARD: card_begin(); return;
      default:
        sound_on = !sound_on;
        if (!sound_on) { prg32_audio_mod_stop(); cur_song = -1; }
        else music_play(SONG_TITLE, 1);
        music_volume(MUSIC_TITLE_VOLUME);
        break;
    }
  }
  if (phase_t > 30 * 14) game_begin(1);
}

static void hall_update(void) {
  phase_t++;
  if (phase_t > 20 && (pressed & (PRG32_BTN_A | PRG32_BTN_B | BTN_MENU))) { title_enter(); return; }
  if (phase_t > 30 * 9 && hall_new < 0) title_enter();
  if (phase_t > 30 * 20) title_enter();
}

static void card_update(void) {
  phase_t++;
  if (ck_step != CK_DONE && phase_t > 10) card_step();
  if (ck_step == CK_DONE && (pressed & PRG32_BTN_A)) card_begin();
  if (pressed & PRG32_BTN_B) {
    if (ck_handle >= 0) { prg32_sd_close(ck_handle); ck_handle = -1; }
    prg32_sd_delete("SDTEST.BIN");
    title_enter();
  }
}

/* ------------------------------------------------------------------------
 * PRG32 entry points
 * --------------------------------------------------------------------- */
void spacefall_init(void) {
  art_init();
  palette_setup();
  prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, 4);
  prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, 255);
  hall_defaults();
  stats.games = stats.shots = stats.hits = stats.seconds = stats.best_stage = stats.best_score = 0;
  load_flash();
  load_sd();
  hiscore = hall[0].score;
  stars_init();
  cur_song = -1;
  title_enter();
}

void spacefall_update(void) {
  uint32_t now = prg32_input_read();
  pressed = now & ~buttons;
  buttons = now;
  frame_no++;
  stars_update();
  duck_update();
  net_tick();
  if (sd_note_t) sd_note_t--;
  if (message_t) message_t--;
  switch (mode) {
    case MODE_TITLE: title_update(); break;
    case MODE_HALL: hall_update(); break;
    case MODE_ENTRY: entry_update(); break;
    case MODE_CARD: card_update(); break;
    case MODE_LOBBY: lobby_update(); break;
    case MODE_GAME:
      if (demo) {
        if (pressed) { title_enter(); return; }
        buttons = autopilot();
        pressed = buttons & (PRG32_BTN_A | PRG32_BTN_B);
        if (++demo_t % TOUR_FRAMES == 0 && phase != PH_GAMEOVER && ++tour_idx < TOUR_STOPS) tour_next();
        if (tour_idx >= TOUR_STOPS) { mode = MODE_HALL; phase_t = 0; hall_new = -1; music_play(SONG_HALL, 0); return; }
      } else if (paused) {
        if (pressed & PRG32_BTN_UP) { pause_sel = (pause_sel + 2) % 3; SFX(MENU, 160, PF_CX); }
        if (pressed & PRG32_BTN_DOWN) { pause_sel = (pause_sel + 1) % 3; SFX(MENU, 160, PF_CX); }
        if (pressed & (BTN_MENU | PRG32_BTN_B)) { paused = 0; music_volume(pause_volume); return; }
        if (pressed & PRG32_BTN_A) {
          if (pause_sel == 0) { paused = 0; music_volume(pause_volume); }
          else if (pause_sel == 1) snapshot_request = 1;
          else { paused = 0; title_enter(); }
        }
        if (!net_mode || !paused) return;
        buttons = pressed = 0;            /* a network flight goes on behind the menu */
      } else if ((pressed & PRG32_BTN_D) && phase != PH_REPORT) {
        snapshot_request = 1;   /* D: instant microSD screenshot */
      } else if ((pressed & BTN_MENU) && phase != PH_REPORT) {
        paused = 1;
        pause_sel = 0;
        pause_volume = music_vol;
        duck_t = 0;
        if (!net_mode) music_volume(0);
        SFX(SELECT, 160, PF_CX);
        return;
      }
      game_update();
      break;
    default:
      break;
  }
}

/* ------------------------------------------------------------------------
 * Drawing
 * --------------------------------------------------------------------- */
static void draw_spr(int id, int x, int y, int frame) { prg32_sprite_draw_indexed(x + shx, y + shy, &art_spr[id], (uint32_t)frame); }

static void draw_panels(void) {
  char num[12];
  int i, y;
  /* Panels: dark gradient blocks with bright inner edges. */
  prg32_gfx_rect(0, 0, PF_X, SH, COL_PANEL);
  prg32_gfx_rect(PF_R, 0, SW - PF_R, SH, COL_PANEL);
  for (y = 0; y < SH; y += 8) {
    if ((y / 8) & 1) {
      prg32_gfx_rect(0, y, PF_X - 3, 8, COL_PANEL2);
      prg32_gfx_rect(PF_R + 3, y, SW - PF_R - 3, 8, COL_PANEL2);
    }
  }
  prg32_gfx_rect(PF_X - 3, 0, 1, SH, COL_EDGE2);
  prg32_gfx_rect(PF_X - 2, 0, 2, SH, COL_EDGE);
  prg32_gfx_rect(PF_R, 0, 2, SH, COL_EDGE);
  prg32_gfx_rect(PF_R + 2, 0, 1, SH, COL_EDGE2);

  text(4, 4, "1UP", (frame_no & 32) ? SPR_FONT_RED : SPR_FONT_ORANGE, 1);
  text(0, 15, fmt_u(num, score, 7), SPR_FONT_WHITE, 1);
  text(4, 34, "HIGH", SPR_FONT_RED, 1);
  text(0, 45, fmt_u(num, hiscore, 7), SPR_FONT_YELLOW, 1);

  if (mode == MODE_GAME) {
    text(4, 66, "SHIPS", SPR_FONT_CYAN, 1);
    for (i = 0; i < pl_reserve && i < 6; i++) draw_spr(SPR_PLAYER, 3 + (i % 3) * 17, 78 + (i / 3) * 17, 0);
    for (i = 0; i < pl_bombs; i++) draw_spr(SPR_ITEM, 4 + i * 17, 115, IT_BOMB);
    if (pl_rapid && (pl_rapid > 90 || (pl_rapid & 4))) {
      draw_spr(SPR_ITEM, 4, 131, IT_RAPID);
      prg32_gfx_rect(4, 144, pl_rapid * 14 / POWER_FRAMES, 2, CUBE(5, 3, 0));
    }
    if (pl_spread && (pl_spread > 90 || (pl_spread & 4))) {
      draw_spr(SPR_ITEM, 21, 131, IT_SPREAD);
      prg32_gfx_rect(21, 144, pl_spread * 14 / POWER_FRAMES, 2, CUBE(1, 4, 5));
    }
    if (pl_shield) draw_spr(SPR_ITEM, 38, 131, IT_SHIELD);
    if (net_mode) draw_net_panel();
    if (chain >= 8) {
      char m[3] = "X1";
      m[1] = (char)('0' + chain_mult());
      text(PF_R + 8, 128, "CHAIN", SPR_FONT_ORANGE, 1);
      text(PF_R + 20, 140, m, (frame_no & 8) ? SPR_FONT_YELLOW : SPR_FONT_WHITE, 1);
    }
  }

  text(PF_R + 8, 4, "STAGE", SPR_FONT_CYAN, 1);
  text(PF_R + 20, 15, fmt_u(num, (uint32_t)(stage < 1 ? 1 : stage), 2), SPR_FONT_WHITE, 1);
  {
    /* Stage badges: 20s gold, 10s blue, 5s red, 1s flags. */
    int s = stage < 1 ? 1 : stage, x = PF_R + 6, by = 32, kinds[4] = {20, 10, 5, 1}, k;
    for (k = 0; k < 4; k++) {
      while (s >= kinds[k] && by < 110) {
        draw_spr(SPR_BADGE, x, by, 3 - k);
        s -= kinds[k];
        x += 9;
        if (x > SW - 10) { x = PF_R + 6; by += 14; }
      }
    }
  }
  draw_spr(sd_ready ? (sd_note_t && (frame_no & 4) ? SPR_SD_BUSY : SPR_SD_OK) : SPR_SD_NONE, PF_R + 8, 176, 0);
  text(PF_R + 22, 178, "SD", sd_ready ? SPR_FONT_GREEN : SPR_FONT_GRAY, 1);
  text(PF_R + 6, 160, "MICRO", sd_ready ? SPR_FONT_GREEN : SPR_FONT_GRAY, 0);
}

static void draw_beam(void) {
  enemy_t *w;
  int y, x0, top, i;
  if (beam_owner < 0 || beam_len <= 0) return;
  w = &en[beam_owner];
  x0 = PX(w->x);
  top = PX(w->y) + 7;
  for (y = 0; y < beam_len; y += 2) {
    int half = 5 + y * 26 / 72 + (isin((uint8_t)(y * 9 + frame_no * 12)) >> 11);
    i = ((y / 2) + (int)(frame_no / 2)) & 3;
    if (((y / 2) & 3) == 3) continue;
    prg32_gfx_rect_indexed(x0 - half, top + y, half * 2 + 1, 1, (uint8_t)(PAL_BEAM + i));
  }
}

static void draw_enemy(enemy_t *e) {
  int x = PX(e->x) - 8, y = PX(e->y) - 8;
  int anim = (e->state == E_FORM) ? ((form_t >> 4) & 1) : ((frame_no >> 3) & 1);
  int d = dir_frame(e->heading);
  if (e->type == T_METEOR) draw_spr(SPR_METEOR, x, y, (e->timer >> 3) & 3);
  else if (e->type == T_CAPTIVE) draw_spr(SPR_CAPTIVE, x, y, 2 + d);
  else draw_spr(e->spr, x, y, d * 2 + anim);
  if (e->captive) draw_spr(SPR_CAPTIVE, x, y - 16, 0);
}

static void draw_player(void) {
  int x = PX(pl_x) - 8, f = (frame_no >> 2) & 1;
  if (pl_state == PL_ALIVE) {
    if (!(pl_inv & 4)) {
      draw_spr(SPR_PLAYER, x, PLAYER_TOP, f);
      if (pl_twin) draw_spr(SPR_PLAYER, x + 16, PLAYER_TOP, f);
    }
    if (pl_shield) {
      draw_spr(SPR_SHIELD, x - 4, PLAYER_TOP - 4, 0);
      if (pl_twin) draw_spr(SPR_SHIELD, x + 12, PLAYER_TOP - 4, 0);
    }
  } else if (pl_state == PL_PULLED) {
    draw_spr(SPR_PLAYER, x, PX(pl_pull_y), 2 + ((pl_timer >> 1) & 15));
  } else if (pl_state == PL_HELD) {
    /* already drawn red above the warden */
  }
  if (rescue_on) draw_spr(SPR_PLAYER, PX(rescue_x) - 8, PX(rescue_y) - 8, 2 + ((rescue_spin >> 1) & 15));
}

static void draw_message(void) {
  if (message_t && message[0]) text_c(PF_CX, 116, message, message_font, 1);
}

static void draw_game(void) {
  int i;
  char num[12], buf[40];
  draw_sky(PF_X, PF_W);
  if (shake_t) {
    int k = shake_t > 6 ? 3 : 1;
    shx = (frame_no & 1) ? k : -k;
    shy = (frame_no & 2) ? k - 1 : 1 - k;
  }
  draw_spr(SPR_NEBULA + sector, PF_X + 6 + sector * 16, nebula_y - 46, 0);
  draw_spr(SPR_NEBULA + sector, PF_X + 130 - sector * 14, (nebula_y + 118) % (SH + 50) - 46, 0);
  if (planet_y > -50 && planet_y < SH) draw_spr(sector ? SPR_PLANET1 + sector - 1 : SPR_PLANET, planet_x, planet_y, 0);
  draw_stars(PF_X, PF_R);
  draw_beam();
  draw_boss();
  for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state != E_FREE) draw_enemy(&en[i]);
  for (i = 0; i < MAX_SHOTS; i++) if (shots[i].on) draw_spr(SPR_SHOT, PX(shots[i].x) - 1, PX(shots[i].y) - 4, 0);
  for (i = 0; i < MAX_BULLETS; i++) if (bullets[i].on) draw_spr(SPR_EBULLET, PX(bullets[i].x) - 1, PX(bullets[i].y) - 3, 0);
  for (i = 0; i < MAX_ITEMS; i++)
    if (items[i].on) draw_spr(SPR_ITEM, PX(items[i].x) - 6, PX(items[i].y) - 6 + ((frame_no >> 3) & 1), items[i].kind);
  draw_wingmen();
  draw_player();
  for (i = 0; i < MAX_SPARKS; i++)
    if (sparks[i].life) {
      int sx = PX(sparks[i].x), sy = PX(sparks[i].y), big = sparks[i].life > 6 ? 2 : 1;
      if (sx >= PF_X && sx < PF_R - 1) prg32_gfx_rect_indexed(sx, sy, big, big, (uint8_t)(PAL_STAR + sparks[i].color));
    }
  for (i = 0; i < MAX_BOOMS; i++) {
    if (!booms[i].on) continue;
    if (booms[i].big) draw_spr(SPR_BIGBOOM, booms[i].x - 16, booms[i].y - 16, booms[i].frame);
    else draw_spr(SPR_BOOM, booms[i].x - 8, booms[i].y - 8, booms[i].frame);
  }
  for (i = 0; i < MAX_POPS; i++)
    if (pops[i].timer) text_c(pops[i].x, pops[i].y - 4 - (50 - pops[i].timer) / 5, fmt_u(num, pops[i].value, 0), SPR_FONT_CYAN, 1);
  shx = shy = 0;
  draw_message();
  if (phase == PH_INTRO && !stage_is_boss && (stage - 1) % 5 == 0) {
    static const char SECTORS[4][15] = {"OUTER RIM", "CRIMSON NEBULA", "ICE BELT", "THE STARGATE"};
    buf[0] = 0;
    cat(buf, "SECTOR "); cat(buf, fmt_u(num, (uint32_t)sector + 1, 0));
    text_c(PF_CX, 76, buf, SPR_FONT_ORANGE, 1);
    text_c(PF_CX, 90, SECTORS[sector], SPR_FONT_WHITE, 1);
  }
  if (pl_state == PL_DOWN) {
    text_c(PF_CX, 84, "OUT OF SHIPS", SPR_FONT_RED, 1);
    text_c(PF_CX, 98, "THE SQUADRON FIGHTS ON", SPR_FONT_CYAN, 0);
  }
  if (phase == PH_BONUS_RESULT) {
    buf[0] = 0;
    cat(buf, "HITS "); cat(buf, fmt_u(num, (uint32_t)bonus_hits, 0)); cat(buf, " / 40");
    text_c(PF_CX, 70, buf, SPR_FONT_CYAN, 1);
    if (phase_t > 40) {
      if (bonus_hits == 40) {
        text_c(PF_CX, 90, "PERFECT!", (frame_no & 8) ? SPR_FONT_YELLOW : SPR_FONT_ORANGE, 1);
        text_c(PF_CX, 104, "BONUS 10000", SPR_FONT_YELLOW, 1);
      } else {
        buf[0] = 0;
        cat(buf, "BONUS "); cat(buf, fmt_u(num, (uint32_t)bonus_hits * 100u, 0));
        text_c(PF_CX, 92, buf, SPR_FONT_YELLOW, 1);
      }
    }
  }
  if (phase == PH_CLEAR && phase_t > 20) {
    if (stage % 20 == 0) {
      text_c(PF_CX, 66, "THE STARGATE IS SAFE", (frame_no & 8) ? SPR_FONT_YELLOW : SPR_FONT_ORANGE, 1);
      text_c(PF_CX, 80, "BONUS 50000", SPR_FONT_WHITE, 1);
      text_c(PF_CX, 98, "BUT THEY WILL BE BACK", SPR_FONT_PURPLE, 0);
    } else text_c(PF_CX, 80, stage_is_boss ? "SECTOR CLEAR" : "STAGE CLEAR", SPR_FONT_GREEN, 1);
    if (net_mode == NET_SQUAD && phase_t > 90 && net_behind()) text_c(PF_CX, 98, "WAITING FOR THE SQUADRON", SPR_FONT_CYAN, 0);
  }
  if (phase == PH_GAMEOVER && !net_win) text_c(PF_CX, 96, "GAME OVER", (frame_no & 16) ? SPR_FONT_RED : SPR_FONT_ORANGE, 1);
  if (phase == PH_REPORT) {
    uint32_t acc = shots_fired ? shots_hit * 1000u / shots_fired : 0;
    prg32_gfx_rect(PF_X + 12, 40, PF_W - 24, 110, CUBE(0, 0, 1));
    prg32_gfx_rect(PF_X + 12, 40, PF_W - 24, 2, COL_EDGE);
    prg32_gfx_rect(PF_X + 12, 148, PF_W - 24, 2, COL_EDGE);
    text_c(PF_CX, 50, "FLIGHT REPORT", SPR_FONT_YELLOW, 1);
    text(PF_X + 24, 72, "SHOTS", SPR_FONT_CYAN, 1); text(PF_X + 128, 72, fmt_u(num, shots_fired, 6), SPR_FONT_WHITE, 1);
    text(PF_X + 24, 88, "HITS", SPR_FONT_CYAN, 1); text(PF_X + 128, 88, fmt_u(num, shots_hit, 6), SPR_FONT_WHITE, 1);
    buf[0] = 0; cat(buf, fmt_u(num, acc / 10u, 0)); cat(buf, "."); cat(buf, fmt_u(num, acc % 10u, 0)); cat(buf, "%");
    text(PF_X + 24, 104, "ACCURACY", SPR_FONT_CYAN, 1); text(PF_R - 24 - text_len(buf) * 8, 104, buf, SPR_FONT_WHITE, 1);
    text(PF_X + 24, 120, "STAGE", SPR_FONT_CYAN, 1); text(PF_X + 160, 120, fmt_u(num, (uint32_t)stage, 2), SPR_FONT_WHITE, 1);
    if (net_mode) {
      int place = 1;
      for (i = 0; i < NET_PEERS; i++) place += peers[i].id && peers[i].score > score;
      buf[0] = 0; cat(buf, "PLACE "); cat(buf, fmt_u(num, (uint32_t)place, 0));
      text_c(PF_CX, 156, buf, net_win ? SPR_FONT_YELLOW : SPR_FONT_CYAN, 1);
    } else {
      buf[0] = 0; cat(buf, "BEST CHAIN "); cat(buf, fmt_u(num, (uint32_t)chain_best, 0));
      text_c(PF_CX, 156, buf, SPR_FONT_ORANGE, 1);
    }
    if (phase_t > 40 && (frame_no & 16)) text_c(PF_CX, 136, "PRESS A", SPR_FONT_GRAY, 0);
  }
  if (demo && (frame_no & 32)) text_c(PF_CX, 150, "DEMO PLAY", SPR_FONT_GRAY, 1);
  if (paused && !snapshot_request) {
    prg32_gfx_rect(PF_X + 40, 64, PF_W - 80, 76, CUBE(0, 0, 1));
    prg32_gfx_rect(PF_X + 40, 64, PF_W - 80, 2, COL_EDGE);
    prg32_gfx_rect(PF_X + 40, 138, PF_W - 80, 2, COL_EDGE);
    text_c(PF_CX, 72, "PAUSED", SPR_FONT_YELLOW, 1);
    for (i = 0; i < 3; i++) {
      const char *label = i == 0 ? "RESUME" : i == 1 ? "SNAPSHOT" : "QUIT";
      text_c(PF_CX, 94 + i * 14, label, pause_sel == i ? SPR_FONT_WHITE : SPR_FONT_GRAY, 1);
      if (pause_sel == i) { text(PF_CX - 52, 94 + i * 14, ">", SPR_FONT_RED, 1); text(PF_CX + 44, 94 + i * 14, "<", SPR_FONT_RED, 1); }
    }
  }
}

static void draw_title(void) {
  int i, lx = (SW - ART_LOGO_W) / 2;
  int bob = isin((uint8_t)(frame_no * 3)) >> 11;
  draw_sky(0, SW);
  draw_spr(SPR_PLANET, 230 + (isin((uint8_t)(frame_no / 2)) >> 10), 100, 0);
  draw_stars(0, SW);
  draw_spr(SPR_LOGO, lx, 22 + bob, 0);
  text_c(SW / 2, 62, "- DEFEND THE LAST STARGATE -", SPR_FONT_CYAN, 1);
  /* A small formation parade under the logo. */
  for (i = 0; i < 5; i++) {
    int sp = i == 2 ? SPR_WARDEN : (i & 1) ? SPR_HORNET : SPR_MITE;
    draw_spr(sp, 104 + i * 24, 76 + (isin((uint8_t)(frame_no * 4 + i * 40)) >> 11), ((frame_no >> 4) & 1));
  }
  for (i = 0; i < M_COUNT; i++) {
    int y = 93 + i * 11;
    text_c(SW / 2, y, menu_label(i), menu_sel == i ? SPR_FONT_WHITE : SPR_FONT_GRAY, 1);
    if (menu_sel == i) {
      int w = text_len(menu_label(i)) * 4;
      draw_spr(SPR_PLAYER, SW / 2 - w - 22, y - 4, (frame_no >> 2) & 1);
    }
  }
  {
    char buf[40], num[8];
    buf[0] = 0;
    if (sd_ready) { cat(buf, "MICROSD READY  "); cat(buf, fmt_u(num, (uint32_t)sd_files, 0)); cat(buf, " FILES"); }
    else cat(buf, "NO MICROSD CARD");
    draw_spr(sd_ready ? SPR_SD_OK : SPR_SD_NONE, 76, 166, 0);
    text(92, 168, buf, sd_ready ? SPR_FONT_GREEN : SPR_FONT_GRAY, 1);
  }
  {
    char buf[24], num[12];
    buf[0] = 0;
    cat(buf, "HI "); cat(buf, fmt_u(num, hiscore, 7));
    text(4, 4, buf, SPR_FONT_YELLOW, 1);
  }
  text_c(SW / 2, 186, "ORIGINAL GAME FOR PRG32  2026", SPR_FONT_PURPLE, 0);
}

static void draw_hall(void) {
  int i;
  char num[12], nm[4];
  draw_sky(0, SW);
  draw_stars(0, SW);
  text_c(SW / 2, 14, "HALL OF FAME", SPR_FONT_YELLOW, 1);
  text(48, 40, "RANK  NAME   SCORE   STAGE", SPR_FONT_CYAN, 1);
  for (i = 0; i < HALL_N; i++) {
    int y = 60 + i * 18, f = (i == hall_new && (frame_no & 8)) ? SPR_FONT_GREEN : (i == 0 ? SPR_FONT_ORANGE : SPR_FONT_WHITE);
    nm[0] = hall[i].name[0]; nm[1] = hall[i].name[1]; nm[2] = hall[i].name[2]; nm[3] = 0;
    text(56, y, fmt_u(num, (uint32_t)(i + 1), 0), f, 1);
    text(96, y, nm, f, 1);
    text(144, y, fmt_u(num, hall[i].score, 7), f, 1);
    text(224, y, fmt_u(num, hall[i].stage, 2), f, 1);
    draw_spr(i == 0 ? SPR_WARDEN : i < 3 ? SPR_HORNET : SPR_MITE, 24, y - 4, (frame_no >> 4) & 1);
  }
  {
    char buf[40];
    buf[0] = 0;
    cat(buf, "GAMES "); cat(buf, fmt_u(num, stats.games, 0));
    cat(buf, "   BEST STAGE "); cat(buf, fmt_u(num, stats.best_stage, 0));
    text_c(SW / 2, 160, buf, SPR_FONT_GRAY, 1);
    buf[0] = 0;
    if (stats.shots) {
      uint32_t acc = stats.hits * 100u / stats.shots;
      cat(buf, "LIFETIME ACCURACY "); cat(buf, fmt_u(num, acc, 0)); cat(buf, "%");
    } else cat(buf, sd_ready ? "SCORES SAVED ON MICROSD" : "SCORES SAVED IN FLASH");
    text_c(SW / 2, 174, buf, SPR_FONT_GRAY, 1);
  }
}

static void draw_entry(void) {
  int i;
  char num[12];
  draw_sky(0, SW);
  draw_stars(0, SW);
  text_c(SW / 2, 24, "NEW HIGH SCORE!", (frame_no & 8) ? SPR_FONT_YELLOW : SPR_FONT_ORANGE, 1);
  text_c(SW / 2, 44, fmt_u(num, score, 7), SPR_FONT_WHITE, 1);
  text_c(SW / 2, 70, "ENTER YOUR INITIALS", SPR_FONT_CYAN, 1);
  for (i = 0; i < 3; i++) {
    char c[2];
    int x = SW / 2 - 36 + i * 28;
    c[0] = entry_name[i]; c[1] = 0;
    prg32_gfx_rect(x - 4, 92, 16, 20, i == entry_pos ? CUBE(1, 1, 4) : CUBE(0, 0, 2));
    text(x, 98, c, i == entry_pos ? SPR_FONT_YELLOW : SPR_FONT_WHITE, 1);
  }
  text_c(SW / 2, 130, "UP/DOWN LETTER  A NEXT", SPR_FONT_GRAY, 0);
  text_c(SW / 2, 144, "START OR C TO CONFIRM", SPR_FONT_GRAY, 0);
}

static void draw_card(void) {
  int i;
  char num[12], buf[40];
  draw_sky(0, SW);
  prg32_gfx_rect(16, 8, SW - 32, 184, CUBE(0, 0, 1));
  prg32_gfx_rect(16, 8, SW - 32, 2, COL_EDGE);
  prg32_gfx_rect(16, 190, SW - 32, 2, COL_EDGE);
  draw_spr(ck_step == CK_DONE ? (ck_fail || !sd_ready ? SPR_SD_NONE : SPR_SD_OK) : SPR_SD_BUSY, 28, 14, 0);
  text(44, 16, "MICROSD CARD CHECK", SPR_FONT_YELLOW, 1);
  for (i = 0; i < ck_lines; i++) {
    int f = ck_ok[i] == 1 ? SPR_FONT_GREEN : ck_ok[i] == 0 ? SPR_FONT_RED : SPR_FONT_WHITE;
    text(28, 36 + i * 10, ck_text[i], f, 0);
  }
  if (ck_step == CK_WRITE || ck_step == CK_READ) {
    int w = ck_offset * 200 / CK_FILE_BYTES;
    prg32_gfx_rect(60, 36 + ck_lines * 10 + 2, 200, 6, COL_BAR_BG);
    prg32_gfx_rect(60, 36 + ck_lines * 10 + 2, w, 6, ck_step == CK_WRITE ? COL_RED : COL_BAR);
  }
  if (ck_step == CK_DONE) {
    buf[0] = 0;
    if (sd_ready) {
      cat(buf, fmt_u(num, (uint32_t)ck_pass, 0)); cat(buf, " PASSED  ");
      cat(buf, fmt_u(num, (uint32_t)ck_fail, 0)); cat(buf, " FAILED");
      text_c(SW / 2, 166, buf, ck_fail ? SPR_FONT_RED : SPR_FONT_GREEN, 1);
    }
    text_c(SW / 2, 180, "A: TEST AGAIN   B: BACK", SPR_FONT_GRAY, 0);
  } else {
    text_c(SW / 2, 180, "TESTING... B: CANCEL", SPR_FONT_GRAY, 0);
  }
}

void spacefall_draw(void) {
  palette_cycle();
  switch (mode) {
    case MODE_TITLE: draw_title(); break;
    case MODE_HALL: draw_hall(); break;
    case MODE_ENTRY: draw_entry(); break;
    case MODE_CARD: draw_card(); break;
    case MODE_LOBBY: draw_lobby(); break;
    case MODE_GAME:
      draw_game();
      draw_panels();
      if (snapshot_request) {
        snapshot_request = 0;
        snapshot_save();
      }
      break;
    default:
      break;
  }
}
