/*
 * Host tests for Space Fall: the real game code (src/game.c) against the
 * stand-in ABI of tests/host_prg32.h. Builds with AddressSanitizer and
 * UndefinedBehaviorSanitizer from tests/run.sh, and writes the screenshots in
 * build/shots/ that tools/make_store_art.py turns into the store images.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prg32.h"
#include "prg32_audio.h"
#include "prg32_multiplayer.h"
#include "host_prg32.h"
#include "../src/game.c"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *shot_dir = "build/shots";
static void shot(const char *name) {
  char path[256];
  snprintf(path, sizeof path, "%s/%s.ppm", shot_dir, name);
  host_write_ppm(path);
}

static void frame(void) {
  spacefall_update();
  spacefall_draw();
}
static void frames(int n) { while (n-- > 0) frame(); }
static void tap(uint32_t button) {
  host_input = button; frame();
  host_input = 0; frame();
}

static void open_menu(int item) {
  while (menu_sel != item) tap(PRG32_BTN_DOWN);
  tap(PRG32_BTN_A);
}

static void boot(int card) {
  host_sd_reset(card);
  host_input = 0;
  host_palette_reset();
  memset(host_fb, 0, sizeof host_fb);
  mode = MODE_TITLE;
  menu_sel = 0;
  sound_on = 1;
  diff = 1;
  paused = 0;
  net_mode = net_joined = host_mp_joined = host_mp_peers = 0;
  host_mp_available = 1;
  host_analog = 0;
  spacefall_init();
}

static int count_colors(void) {
  static uint8_t seen[256];
  int i, n = 0;
  memset(seen, 0, sizeof seen);
  for (i = 0; i < PRG32_GAME_W * PRG32_GAME_H; i++) if (!seen[host_fb[i]]) { seen[host_fb[i]] = 1; n++; }
  return n;
}

/* ---------------------------------------------------------------- */
static void test_music_and_art(void) {
  int s, k;
  CHECK(memcmp(music_mod + 1080, "M.K.", 4) == 0, "MOD signature");
  CHECK(sizeof music_mod == MUSIC_SIZE, "MOD size %u", (unsigned)sizeof music_mod);
  for (s = 0; s < MUSIC_SONGS; s++) {
    CHECK(music_lengths[s] > 0 && music_lengths[s] <= MUSIC_MAX_ORDERS, "song %d length", s);
    for (k = 0; k < music_lengths[s]; k++)
      CHECK(music_orders[s][k] <= MUSIC_PAD_PATTERN, "song %d order %d", s, k);
  }
  art_init();
  for (s = 0; s < SPR_COUNT; s++) {
    const prg32_indexed_sprite_t *p = &art_spr[s];
    CHECK(p->pixels && p->palette && p->width && p->height && p->frame_count, "sprite %d descriptor", s);
    CHECK(p->palette_count <= (1u << p->bits_per_pixel), "sprite %d palette", s);
  }
}

static void test_boot_without_card(void) {
  int plays = host_mod_plays;
  boot(0);
  frames(90);
  CHECK(mode == MODE_TITLE, "title after boot");
  CHECK(!sd_ready, "no card -> not ready");
  CHECK(host_mod_plays > plays && cur_song == SONG_TITLE, "title music");
  CHECK(host_mod_bad == 0, "every song a valid module");
  CHECK(count_colors() > 20, "title is colourful (%d colours)", count_colors());
  shot("title-nocard");
  /* Flash save survives a reboot without a card. */
  hall_insert("TST", 123456, 9);
  save_flash();
  boot(0);
  CHECK(hall[0].score == 123456 && memcmp(hall[0].name, "TST", 3) == 0, "flash hall of fame restored");
  host_save_size = -1;
}

static void test_boot_with_card(void) {
  const char *txt = "SPACE FALL HALL OF FAME\r\nRANK NAME SCORE   STAGE\r\n1    RAF  0099999 07\r\n2    ACE  0030000 05\r\n";
  uint8_t st[32];
  boot(1);
  host_sd_put("HISCORE.TXT", txt, (uint32_t)strlen(txt));
  memset(st, 0, sizeof st);
  memcpy(st, "SFST", 4);
  put32(st + 4, 7); put32(st + 8, 1000); put32(st + 12, 400); put32(st + 16, 3600); put32(st + 20, 6); put32(st + 24, 99999);
  put32(st + 28, checksum(st, 28));
  host_sd_put("STATS.BIN", st, 32);
  boot(1);
  /* boot() resets the card, so load the files again by hand. */
  host_sd_put("HISCORE.TXT", txt, (uint32_t)strlen(txt));
  host_sd_put("STATS.BIN", st, 32);
  hall_defaults();
  load_sd();
  CHECK(sd_ready && sd_files == 2, "card ready, %d files", sd_files);
  CHECK(hall[0].score == 99999 && memcmp(hall[0].name, "RAF", 3) == 0, "card hall of fame merged");
  CHECK(hall[1].score == 30000 && hall[2].score == 20000, "no duplicate entries");
  CHECK(stats.games == 7 && stats.best_score == 99999, "card stats loaded");
  frames(120);
  shot("title");
}

static void test_card_check(int card) {
  int guard = 0, line;
  boot(card);
  if (card) host_sd_put("README.TXT", "hello", 5);
  open_menu(M_CARD);
  CHECK(mode == MODE_CARD, "card check opened");
  while (ck_step != CK_DONE && guard++ < 600) frame();
  CHECK(ck_step == CK_DONE, "card check finished");
  for (line = 0; line < ck_lines; line++) printf("  %s %s\n", ck_ok[line] == 1 ? "ok  " : ck_ok[line] == 0 ? "FAIL" : "    ", ck_text[line]);
  if (card) {
    CHECK(ck_fail == 0 && ck_pass == 12, "card check all pass (%d pass, %d fail)", ck_pass, ck_fail);
    CHECK(host_sd_get("SDTEST.BIN") == NULL, "test file deleted");
    CHECK(host_sd_get("CARDTEST.LOG") != NULL, "CARDTEST.LOG written");
    CHECK(host_sd_get("README.TXT") != NULL, "other files untouched");
    frames(5);
    shot("card-check");
    tap(PRG32_BTN_A);
    while (ck_step != CK_DONE && guard++ < 1200) frame();
    CHECK(ck_fail == 0, "second run passes too");
    { const host_file_t *f = host_sd_get("CARDTEST.LOG"); CHECK(f && memchr(f->data, '\n', f->size) != f->data + f->size - 1, "log appended twice"); }
  } else {
    CHECK(ck_pass == 0 && ck_fail == 1, "no card reported");
    shot("card-check-nocard");
  }
  {
    int h;
    for (h = 0; h < (int)PRG32_SD_MAX_OPEN; h++) CHECK(!host_handles[h].used, "handle %d left open", h);
  }
  tap(PRG32_BTN_B);
  CHECK(mode == MODE_TITLE, "B returns to title");
}

static void test_card_pulled(void) {
  int guard = 0;
  boot(1);
  open_menu(M_CARD);
  while (ck_step != CK_READ && guard++ < 200) frame();
  host_card = 0;  /* the card comes out in the middle of the test */
  while (ck_step != CK_DONE && guard++ < 600) frame();
  CHECK(ck_step == CK_DONE && ck_fail > 0, "pulled card fails cleanly (%d fail)", ck_fail);
  host_card = 1;
  tap(PRG32_BTN_B);
  { int h; for (h = 0; h < (int)PRG32_SD_MAX_OPEN; h++) CHECK(!host_handles[h].used, "handle %d open after pull", h); }
}

static void test_snapshot(void) {
  const host_file_t *f;
  boot(1);
  tap(PRG32_BTN_A);  /* START GAME */
  CHECK(mode == MODE_GAME && !demo, "game started");
  frames(420);
  shot("stage1");
  tap(PRG32_BTN_START);
  CHECK(paused, "paused");
  shot("pause");
  tap(PRG32_BTN_DOWN);
  tap(PRG32_BTN_A);
  f = host_sd_get("SHOT0001.BMP");
  CHECK(f && f->size == 66u + 320u * 240u * 2u, "SHOT0001.BMP %u bytes", f ? f->size : 0);
  if (f) {
    FILE *o = fopen("build/shots/SHOT0001.BMP", "wb");
    CHECK(f->data[0] == 'B' && f->data[1] == 'M' && get32(f->data + 10) == 66 && get32(f->data + 30) == 3, "BMP header");
    if (o) { fwrite(f->data, 1, f->size, o); fclose(o); }
  }
  tap(PRG32_BTN_A);
  CHECK(host_sd_get("SHOT0002.BMP") != NULL, "second snapshot numbered 2");
  tap(PRG32_BTN_B);
  CHECK(!paused, "B resumes");
  tap(PRG32_BTN_D);
  CHECK(!paused && host_sd_get("SHOT0003.BMP") != NULL, "D takes a screenshot during play");
  tap(PRG32_BTN_C);
  CHECK(paused, "C pauses on boards without START");
  tap(PRG32_BTN_DOWN); tap(PRG32_BTN_DOWN);
  tap(PRG32_BTN_A);
  CHECK(mode == MODE_TITLE, "QUIT returns to title");
}

typedef struct { int captured, twin, bonus, max_stage, frames, beams, perfect_bonus; uint32_t score; } run_t;

/* A full game flown by the attract autopilot through the real input path. */
static run_t play_game(uint32_t seed, int card, int shoot_screens) {
  run_t r;
  int guard = 0, shot_beam = 0, shot_twin = 0, shot_bonus = 0, shot_play = 0, shot_over = 0;
  memset(&r, 0, sizeof r);
  boot(card);
  game_begin(0);
  rng_state = seed;
  while (mode == MODE_GAME && guard++ < 30 * 60 * 25) {
    host_input = autopilot();
    if ((host_input & PRG32_BTN_A) && (buttons & PRG32_BTN_A)) host_input &= ~PRG32_BTN_A;
    frame();
    if (pl_state == PL_PULLED || pl_state == PL_HELD) r.captured = 1;
    if (beam_owner >= 0 && beam_len == 0) r.beams++;
    if (pl_twin) r.twin = 1;
    if (stage_is_bonus) r.bonus = 1;
    if (stage > r.max_stage) r.max_stage = stage;
    if (phase == PH_BONUS_RESULT && bonus_hits == 40) r.perfect_bonus = 1;
    if (shoot_screens) {
      if (!shot_play && phase == PH_PLAY && stage == 2 && form_breath && count_alive() > 30) { shot("battle"); shot_play = 1; }
      if (!shot_beam && beam_owner >= 0 && beam_len > 50) { shot("beam"); shot_beam = 1; }
      if (!shot_twin && pl_twin && phase == PH_PLAY && count_divers() > 0) { shot("twin"); shot_twin = 1; }
      if (!shot_bonus && stage_is_bonus && phase == PH_PLAY && count_alive() > 10) { shot("bonus"); shot_bonus = 1; }
      if (!shot_over && phase == PH_GAMEOVER && phase_t == 60) { shot("game-over"); shot_over = 1; }
    }
  }
  r.frames = guard;
  r.score = score;
  host_input = 0;
  return r;
}

static void test_full_games(int first) {
  static const uint32_t seeds[] = {1, 0xBEEF, 0x1234567, 42, 777, 0xC0FFEE, 99, 2026};
  int i, any_capture = 0, any_twin = 0, any_bonus = 0;
  for (i = first; i < first + 2; i++) {
    run_t r = play_game(seeds[i], 1, i == 0);
    printf("  seed %08x: score %6u, stage %2d, %5d frames, %d snares%s%s%s%s\n", seeds[i], r.score, r.max_stage, r.frames, r.beams,
           r.captured ? ", captured" : "", r.twin ? ", twin ship" : "", r.bonus ? ", bonus stage" : "",
           r.perfect_bonus ? " (perfect)" : "");
    CHECK(mode != MODE_GAME, "seed %u: game ended", seeds[i]);
    any_capture |= r.captured; any_twin |= r.twin; any_bonus |= r.bonus;
    if (mode == MODE_ENTRY) {
      if (i == 0) { frames(10); shot("name-entry"); }
      tap(PRG32_BTN_UP); tap(PRG32_BTN_A); tap(PRG32_BTN_START);
    }
    CHECK(mode == MODE_HALL, "seed %u: hall after game (mode %d)", seeds[i], mode);
    if (i == 0) { frames(30); shot("hall"); }
    CHECK(host_sd_get("HISCORE.TXT") && host_sd_get("STATS.BIN") && host_sd_get("FLIGHTS.LOG"), "seed %u: card files written", seeds[i]);
    CHECK(stats.games >= 1, "stats counted");
    CHECK(host_save_writes > 0, "flash saved");
  }
  CHECK(any_bonus, "some game reached a bonus stage");
  printf("  capture %d, twin %d, bonus %d\n", any_capture, any_twin, any_bonus);
}

static int try_rescue(uint32_t seed, int *was_captured) {
  /* Fly into a snare on purpose, then shoot the warden that holds the ship
   * while it dives, which returns it as a twin ship. */
  int guard = 0, w = -1, i, rescued = 0, captured = 0;
  boot(1);
  game_begin(0);
  rng_state = seed;
  while (guard++ < 30 * 60 * 15 && !rescued && mode == MODE_GAME && phase != PH_GAMEOVER) {
    int snare = -1, px = PX(pl_x);
    for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state == E_CAPGO || en[i].state == E_BEAM) snare = i;
    host_input = autopilot();
    if (!captured && snare >= 0 && pl_state == PL_ALIVE) {
      int bx = PX(en[snare].x);
      host_input = bx < px - 2 ? PRG32_BTN_LEFT : bx > px + 2 ? PRG32_BTN_RIGHT : 0;
    } else if (w >= 0 && pl_state == PL_ALIVE) {
      int bx = PX(en[w].x), diving = en[w].state == E_ATTACK || en[w].state == E_LOOPBACK;
      if (diving && PX(en[w].y) < PLAYER_TOP - 40) {
        host_input = bx < px - 2 ? PRG32_BTN_LEFT : bx > px + 2 ? PRG32_BTN_RIGHT : 0;
        if ((frame_no & 3) == 0) host_input |= PRG32_BTN_A;
      } else if (iabs(bx - px) < 16) {
        host_input &= ~PRG32_BTN_A;  /* spare the holder while it is in formation */
      }
    }
    if ((host_input & PRG32_BTN_A) && (buttons & PRG32_BTN_A)) host_input &= ~PRG32_BTN_A;
    frame();
    if (w < 0) for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state != E_FREE && en[i].captive) { w = i; captured = 1; }
    if (w >= 0 && (en[w].state == E_FREE || !en[w].captive)) w = -1;
    if (captured == 1 && w >= 0 && pl_state == PL_HELD) { shot("captured"); captured = 2; }
    if (pl_twin) rescued = 1;
  }
  printf("  seed %u: capture %s, rescue %s after %d frames (stage %d)\n", seed, captured ? "yes" : "no", rescued ? "yes" : "no", guard, stage);
  if (rescued) { frames(45); shot("rescue"); }
  host_input = 0;
  *was_captured |= captured != 0;
  return rescued;
}

static void test_rescue(void) {
  uint32_t seed;
  int captured = 0, rescued = 0;
  for (seed = 1; seed <= 12 && !rescued; seed++) rescued = try_rescue(seed, &captured);
  CHECK(captured, "forced capture happened");
  CHECK(rescued, "captured ship rescued as a twin");
}

static void test_demo_cycle(void) {
  int guard = 0, saw_demo = 0, saw_hall = 0, bosses = 0, sectors = 0;
  boot(1);
  while (guard++ < 30 * 150) {
    frame();
    if (mode == MODE_GAME && demo) {
      saw_demo = 1;
      if (stage_is_boss) bosses |= 1 << boss.kind;
      sectors |= 1 << sector;
      if (demo_t % TOUR_FRAMES == 200) {
        char name[32];
        snprintf(name, sizeof name, "tour-%d-stage%d", tour_idx, stage);
        shot(name);
      }
    }
    if (saw_demo && mode == MODE_HALL) saw_hall = 1;
    if (saw_hall && mode == MODE_TITLE) break;
  }
  CHECK(saw_demo && saw_hall && mode == MODE_TITLE, "title -> demo -> hall -> title");
  CHECK(bosses == 15 && sectors == 15, "the tour shows every boss and sector (%d %d)", bosses, sectors);
  CHECK(host_sd_get("FLIGHTS.LOG") == NULL, "the demo saves nothing");
  CHECK(hiscore == hall[0].score, "the demo leaves the high score alone");
  /* Any key leaves the demo. */
  while (!(mode == MODE_GAME && demo) && guard++ < 30 * 200) frame();
  frames(30);
  tap(PRG32_BTN_B);
  CHECK(mode == MODE_TITLE, "key leaves the demo");
}

static void test_sound_toggle(void) {
  boot(0);
  tap(PRG32_BTN_UP);
  CHECK(menu_sel == M_SOUND, "menu wraps up to SOUND");
  tap(PRG32_BTN_A);
  CHECK(!sound_on && host_music_volume == 0, "sound off");
  tap(PRG32_BTN_A);
  CHECK(sound_on && host_music_volume > 0 && cur_song == SONG_TITLE, "sound on again");
}

/* ---------------- 2.0: sectors, bosses, items, network ---------------- */
static void start_at(int st) {
  boot(0);
  game_begin(0);
  stage = st - 1;
  stage_begin();
  star_speed_q8 = 0;
}

static void test_bosses(void) {
  int k;
  for (k = 0; k < 4; k++) {
    int guard = 0, deaths = 0, was = PL_ALIVE, laser = 0, dash = 0, hits = 0;
    char name[32];
    start_at(5 + k * 5);
    CHECK(stage_is_boss && boss.on && boss.kind == k, "boss %d at stage %d", k, stage);
    while (stage == 5 + k * 5 && mode == MODE_GAME && guard++ < 30 * 240) {
      host_input = autopilot() & ~PRG32_BTN_B;
      if (buttons & PRG32_BTN_A) host_input &= ~PRG32_BTN_A;
      pl_reserve = 3;
      if (pl_state == PL_DEAD && was != PL_DEAD) deaths++;
      was = pl_state;
      frame();
      laser |= boss.laser > LASER_WARN + 10;
      dash |= boss.dash > 30;
      hits = boss.mine > hits ? boss.mine : hits;
      if (boss.laser == LASER_WARN + 20 || (k < 2 && boss.t == 330)) { snprintf(name, sizeof name, "boss%d", k + 1); shot(name); }
      if (boss.dying == 40) { snprintf(name, sizeof name, "boss%d-dying", k + 1); shot(name); }
    }
    host_input = 0;
    printf("  %-12s %d hits, %d s, %d ships lost\n", BOSS_NAMES[k], hits, guard / 30, deaths);
    CHECK(stage == 6 + k * 5, "boss %d can be beaten", k);
    CHECK(k < 2 || laser, "boss %d fires its laser", k);
    CHECK(k != 1 || dash, "the claw dashes");
  }
  /* The entrance and the death cannot be hurt. */
  start_at(5);
  boss_hurt(100);
  CHECK(boss.mine == 0, "no damage during the entrance");
}

static void test_items(void) {
  int i, n;
  start_at(1);
  frames(150);
  enemies_clear();
  waves_done = 0;
  item_add(pl_x, FX(PLAYER_CY - 2), IT_SPREAD);
  frame();
  CHECK(pl_spread > 0, "spread collected");
  fire();
  for (i = n = 0; i < MAX_SHOTS; i++) n += shots[i].on;
  CHECK(n == 3, "spread fires 3 (%d)", n);
  shots_clear();
  pl_twin = 1;
  fire();
  for (i = n = 0; i < MAX_SHOTS; i++) n += shots[i].on;
  CHECK(n == 6, "a twin ship with spread fires 6 (%d)", n);
  pl_twin = 0;
  pl_inv = 0;
  item_add(pl_x, FX(PLAYER_CY - 2), IT_SHIELD);
  frame();
  CHECK(pl_shield, "shield collected");
  player_hit(0);
  CHECK(pl_state == PL_ALIVE && !pl_shield && pl_inv > 0, "the shield takes one hit");
  player_hit(0);
  CHECK(pl_state == PL_ALIVE, "a moment of safety after the shield breaks");
  pl_inv = 0;
  n = pl_bombs;
  bullet_add(FX(100), FX(50), 0, 100);
  meteor_add(100);
  tap(PRG32_BTN_B);
  for (i = 0; i < MAX_BULLETS; i++) CHECK(!bullets[i].on, "bomb clears bullet %d", i);
  CHECK(pl_bombs == n - 1 && count_alive() == 0, "bomb used, divers gone");
  pl_inv = 0;
  player_hit(0);
  CHECK(pl_state == PL_DEAD, "without a shield a hit kills");
  /* Shots counted never fall below hits. */
  CHECK(shots_fired >= shots_hit, "accuracy at most 100%%");
}

static void test_analog(void) {
  int32_t x0, slow, fast;
  start_at(1);
  frames(100);
  host_analog = 1;
  x0 = pl_x; host_axis = 40; frames(5); slow = pl_x - x0;
  x0 = pl_x; host_axis = 127; frames(5); fast = pl_x - x0;
  CHECK(slow > 0 && fast > slow * 2, "stick speed is proportional (%d, %d)", (int)slow, (int)fast);
  host_axis = 0;
  x0 = pl_x; host_input = PRG32_BTN_LEFT; frames(5);
  CHECK(pl_x < x0, "buttons work beside a centred stick");
  host_input = 0;
  host_analog = 0;
}

static void peer_set(int i, int ph, int st, int x, int y, int shots_n) {
  host_mp_peer[i].player_id = (uint32_t)(10 + i);
  host_mp_peer[i].x = (int16_t)(x + 512 * 2);
  host_mp_peer[i].y = (int16_t)y;
  host_mp_peer[i].sprite = 1234;
  host_mp_peer[i].flags = (uint16_t)(ph | st << 3 | (shots_n & 7) << 10);
}

static void lobby_start(int item) {
  int guard = 0;
  boot(0);
  open_menu(item);
  CHECK(mode == MODE_LOBBY && host_mp_joined, "lobby joined");
  frames(20);
  CHECK((host_mp_me.flags & 7) == NP_LOBBY, "publishes LOBBY");
  tap(PRG32_BTN_A);
  frames(200);
  CHECK(mode == MODE_LOBBY && net_ready, "nobody else: waits");
  tap(PRG32_BTN_A);
  CHECK(net_ready, "pressing A again keeps READY");
  tap(PRG32_BTN_B);
  CHECK(mode == MODE_LOBBY && !net_ready, "B takes READY back");
  tap(PRG32_BTN_A);
  host_mp_peers = 1;
  peer_set(0, NP_LOBBY, 0, 100, 0, 0);
  frames(200);
  CHECK(mode == MODE_LOBBY, "waits for the other to be ready");
  peer_set(0, NP_READY, 0, 100, 0, 0);
  frames(40);
  shot(item == M_SQUAD ? "lobby-squad" : "lobby-duel");
  while (mode == MODE_LOBBY && guard++ < 200) frame();
  CHECK(mode == MODE_GAME && stage == 1, "all ready: launched");
  peer_set(0, NP_PLAY, 1, 100, 0, 0);
  frames(5);
  CHECK((host_mp_me.flags & 7) == NP_PLAY && ((host_mp_me.flags >> 3) & 127) == 1, "publishes PLAY, stage 1");
}

static void test_net_squadron(void) {
  int i, n, hp, guard = 0;
  boot(0);
  host_mp_available = 0;
  open_menu(M_SQUAD);
  CHECK(mode == MODE_LOBBY && !net_joined, "no network: a message");
  frames(3);
  shot("lobby-none");
  tap(PRG32_BTN_B);
  CHECK(mode == MODE_TITLE, "and back");

  lobby_start(M_SQUAD);
  CHECK(strcmp(host_mp_room, "spacefall-squad-v2") == 0, "squadron room %s", host_mp_room);
  frames(260);
  peer_set(0, NP_PLAY, 1, 100, 0, 1);
  frame();
  for (i = n = 0; i < MAX_SHOTS; i++) n += shots[i].on == 2;
  CHECK(n == 1, "a wingman's shot flies here too (%d)", n);
  shot("squadron");
  /* Boss: shared damage. */
  stage = 4; stage_begin();
  peer_set(0, NP_PLAY, 5, 100, 0, 1);
  frames(220);
  hp = boss.hp;
  peer_set(0, NP_PLAY, 5, 100, 12, 1);
  frames(2);
  CHECK(boss.hp <= hp - 12 + 0, "the boss takes the wingman's damage (%d -> %d)", hp, boss.hp);
  peer_set(0, NP_PLAY, 6, 100, 0, 1);
  frames(3);
  CHECK(boss.dying > 0, "a wingman already past the boss finished it");
  /* Out of ships while the other flies: down, then back with the stage. */
  frames(120);
  boot(0);
  lobby_start(M_SQUAD);
  frames(150);
  pl_reserve = 0; pl_inv = pl_shield = 0;
  player_hit(0);
  while (pl_state != PL_DOWN && guard++ < 300) frame();
  CHECK(pl_state == PL_DOWN && phase != PH_GAMEOVER, "down, not over");
  frame();
  CHECK((host_mp_me.flags & 7) == NP_DOWN, "publishes DOWN");
  shot("squadron-down");
  peer_set(0, NP_PLAY, 2, 100, 0, 0);
  frames(100);
  CHECK(stage == 2 && pl_state == PL_ALIVE, "revived on the next stage (stage %d state %d)", stage, pl_state);
  /* Everyone down: the flight ends. */
  pl_reserve = 0; pl_inv = pl_shield = 0;
  player_hit(0);
  guard = 0;
  while (pl_state != PL_DOWN && guard++ < 300) frame();
  peer_set(0, NP_DOWN, 2, 100, 0, 0);
  frames(3);
  CHECK(phase == PH_GAMEOVER, "everyone down: game over");
  guard = 0;
  while (mode == MODE_GAME && guard++ < 900) frame();
  CHECK(mode != MODE_GAME, "report and out");
  title_enter();
  CHECK(!host_mp_joined, "the title leaves the room");
  /* Join a squadron already flying. */
  boot(0);
  open_menu(M_SQUAD);
  host_mp_peers = 1;
  peer_set(0, NP_PLAY, 7, 100, 0, 0);
  frames(10);
  tap(PRG32_BTN_A);
  frames(100);
  CHECK(mode == MODE_GAME && stage == 7, "drop-in at stage %d", stage);
}

static void test_net_duel(void) {
  int i, n, guard = 0;
  lobby_start(M_DUEL);
  CHECK(strcmp(host_mp_room, "spacefall-duel-v2") == 0, "duel room %s", host_mp_room);
  frames(150);
  pl_shield = 1;
  peer_set(0, NP_PLAY, 1, 100, 2, 0);
  frames(8);
  for (i = n = 0; i < MAX_ENEMIES; i++) n += en[i].state == E_FALL;
  CHECK(n >= 1, "the rival's attack arrives (%d)", n);
  frames(10);
  shot("duel");
  n = net_attacks;
  chain = 5;
  for (i = 0; i < MAX_ENEMIES; i++) if (en[i].state != E_FREE) { enemy_destroyed(i); break; }
  CHECK(net_attacks == n + 1, "the sixth kill of a chain attacks");
  /* The menu does not stop a network flight. */
  n = (int)frame_no; i = phase_t + form_t;
  tap(PRG32_BTN_C);
  frames(20);
  CHECK(paused && phase_t + form_t > i, "the duel goes on behind the menu");
  tap(PRG32_BTN_B);
  pl_reserve = 5;
  host_mp_peers = 0;
  while (phase != PH_GAMEOVER && guard++ < 400) { pl_inv = 9; frame(); }
  CHECK(phase == PH_GAMEOVER && net_win, "last pilot wins");
  frames(20);
  shot("duel-win");
}

/* Random keys on random stages, for the sanitizers. */
static void test_fuzz(void) {
  uint32_t r = 12345;
  int round, f;
  for (round = 0; round < 60; round++) {
    start_at(1 + round);
    if (round % 3 == 1) { net_mode = NET_SQUAD; net_joined = host_mp_joined = 1; host_mp_peers = 8; }
    if (round % 3 == 2) { net_mode = NET_DUEL; net_joined = host_mp_joined = 1; host_mp_peers = 8; }
    diff = round % 3;
    for (f = 0; f < 700; f++) {
      int i;
      r = r * 1664525u + 1013904223u;
      if ((f & 3) == 0) host_input = (r >> 12) & (PRG32_BTN_LEFT | PRG32_BTN_RIGHT | PRG32_BTN_A | PRG32_BTN_B);
      if (f % 50 == 0) for (i = 0; i < 8; i++) {
        r = r * 1664525u + 1013904223u;
        host_mp_peer[i].player_id = (r >> 28) + 2;
        host_mp_peer[i].x = (int16_t)(r >> 3); host_mp_peer[i].y = (int16_t)(r >> 9);
        host_mp_peer[i].sprite = (uint16_t)(r >> 5); host_mp_peer[i].flags = (uint16_t)(r >> 11);
      }
      pl_reserve = 2;
      frame();
    }
    CHECK(pl_x >= FX(PF_X) && pl_x <= FX(PF_R), "ship inside the field");
  }
  host_input = 0;
}

/* One argument picks a group, so that tests/run.sh can run them side by side. */
static int want(const char *only, const char *name) {
  if (only && strcmp(only, name) != 0) return 0;
  printf("%s\n", name);
  return 1;
}

int main(int argc, char **argv) {
  const char *only = argc > 2 ? argv[2] : NULL;
  if (argc > 1) shot_dir = argv[1];
  host_palette_reset();
  if (want(only, "basics")) {
    test_music_and_art();
    test_boot_without_card();
    test_boot_with_card();
    test_card_check(1);
    test_card_check(0);
    test_card_pulled();
    test_snapshot();
    test_sound_toggle();
    test_items();
    test_analog();
  }
  if (want(only, "network")) { test_net_squadron(); test_net_duel(); }
  if (want(only, "attract")) test_demo_cycle();
  if (want(only, "bosses")) test_bosses();
  if (want(only, "random")) test_fuzz();
  if (want(only, "games1")) test_full_games(0);
  if (want(only, "games2")) test_full_games(2);
  if (want(only, "games3")) test_full_games(4);
  if (want(only, "games4")) test_full_games(6);
  if (want(only, "rescue")) test_rescue();
  printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
