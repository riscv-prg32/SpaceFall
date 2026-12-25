/*
 * Network play over prg32-multiplayer-1.0. Included by game.c.
 *
 * Every console flies its own fight and publishes one snapshot of itself:
 *
 *   x       ship x (0..511) + 512 * ships in reserve (0..15)
 *   y       squadron: damage this console dealt to the current boss
 *           duel:     meteors sent so far (15-bit counter)
 *   sprite  score / 10
 *   flags   bits 0-2 phase (NP_*), 3-9 stage, 10-12 shots counter,
 *           13 shield, 14 twin ship
 *
 * NET SQUADRON: wingmen on the same stage are seen, their shots hit your
 * aliens too, bosses take everyone's damage, stages wait for the others, and
 * a pilot who ran out of ships returns when the squadron clears a stage.
 * NET DUEL: chains of kills send meteors to every rival; the last pilot
 * flying wins. Each mode has a room of its own.
 */
enum { NP_LOBBY, NP_READY, NP_PLAY, NP_DOWN, NP_OVER };
#define NET_PEERS 7

typedef struct {
  uint32_t id;
  uint32_t score;
  int x, ships, y, phase, stage, shots, shield, twin;
  int bossdmg;      /* most damage seen from this pilot on my boss */
  int fresh;        /* present in this frame's list */
} peer_t;
static peer_t peers[NET_PEERS];
static int net_joined, net_ready, net_count, net_shots, net_attacks, net_incoming, net_in_t;
static int net_rivals, net_alone_t, net_win;

static int net_alive(void) {
  int i, n = 0;
  if (!net_mode) return 0;
  for (i = 0; i < NET_PEERS; i++) n += peers[i].id && peers[i].phase == NP_PLAY;
  return n;
}
static int net_best_stage(void) {
  int i, s = 0;
  for (i = 0; i < NET_PEERS; i++)
    if (peers[i].id && peers[i].phase == NP_PLAY && peers[i].stage > s) s = peers[i].stage;
  return s;
}
static int net_behind(void) {
  int i;
  for (i = 0; i < NET_PEERS; i++)
    if (peers[i].id && peers[i].phase == NP_PLAY && peers[i].stage < stage) return 1;
  return 0;
}
/* The squadron's damage to my boss; one who has passed this stage beat it. */
static int net_team_damage(void) {
  int i, sum = 0;
  if (net_mode != NET_SQUAD) return 0;
  for (i = 0; i < NET_PEERS; i++) {
    peer_t *p = &peers[i];
    if (!p->id) continue;
    if (p->phase == NP_PLAY && p->stage > stage && p->bossdmg > 0) return 30000;
    sum += p->bossdmg;
  }
  return sum;
}
static void net_stage_reset(void) {
  int i;
  for (i = 0; i < NET_PEERS; i++) peers[i].bossdmg = 0;
}

static void net_leave(void) {
  int i;
  if (net_joined) prg32_multiplayer_leave();
  net_joined = net_ready = net_mode = 0;
  for (i = 0; i < NET_PEERS; i++) peers[i].id = 0;
}

static void net_enter(int kind) {
  net_leave();
  net_mode = kind;
  net_count = net_win = 0;
  prg32_multiplayer_init();
  net_joined = prg32_multiplayer_available() &&
               prg32_multiplayer_join(kind == NET_SQUAD ? "spacefall-squad-v2" : "spacefall-duel-v2",
                                      PRG32_MP_FLAG_ENABLE) == 0;
  mode = MODE_LOBBY;
  phase_t = 0;
}

static void net_ally_shot(int x) {
  int i;
  for (i = 0; i < MAX_SHOTS; i++)
    if (!shots[i].on) {
      shots[i].on = 2;
      shots[i].x = FX(clampi(x, PF_X, PF_R)); shots[i].y = FX(PLAYER_TOP - 2); shots[i].vx = 0;
      return;
    }
}

static void net_peer(const prg32_player_state_t *s) {
  peer_t *p = 0;
  int i, isnew = 0, st, shots_n;
  for (i = 0; i < NET_PEERS; i++) if (peers[i].id == s->player_id) p = &peers[i];
  for (i = 0; i < NET_PEERS && !p; i++) if (!peers[i].id) { p = &peers[i]; isnew = 1; }
  if (!p) return;
  st = (s->flags >> 3) & 127;
  shots_n = (s->flags >> 10) & 7;
  if (isnew) {
    p->id = s->player_id;
    p->shots = shots_n;
    p->y = s->y;
    p->bossdmg = 0;
  }
  p->fresh = 1;
  p->phase = s->flags & 7;
  p->stage = st;
  p->x = s->x & 511;
  p->ships = (s->x >> 9) & 15;
  p->score = (uint32_t)s->sprite * 10u;
  p->shield = (s->flags >> 13) & 1;
  p->twin = (s->flags >> 14) & 1;
  if (mode == MODE_GAME && p->phase == NP_PLAY) {
    if (net_mode == NET_SQUAD && st == stage) {
      if (shots_n != p->shots) net_ally_shot(p->x);
      if (stage_is_boss && s->y > p->bossdmg) p->bossdmg = s->y;
    }
    if (net_mode == NET_DUEL) {
      int sent = (s->y - p->y) & 0x7fff;
      if (sent > 0 && sent < 16) net_incoming = clampi(net_incoming + sent, 0, 8);
      if (net_rivals < net_alive()) net_rivals = net_alive();
    }
  }
  p->shots = shots_n;
  p->y = s->y;
}

/* Once per frame while in a room: publish, tick, read the others. */
static void net_tick(void) {
  int i, n, ph;
  uint32_t me;
  if (!net_joined) return;
  if (mode == MODE_LOBBY) ph = net_ready ? NP_READY : NP_LOBBY;
  else if (mode != MODE_GAME || phase == PH_GAMEOVER || phase == PH_REPORT) ph = NP_OVER;
  else ph = pl_state == PL_DOWN ? NP_DOWN : NP_PLAY;
  prg32_multiplayer_set_local_state(
      (int16_t)(clampi(PX(pl_x), 0, 511) + 512 * clampi(pl_reserve, 0, 15)),
      (int16_t)((net_mode == NET_SQUAD ? (stage_is_boss ? boss.mine : 0) : net_attacks) & 0x7fff),
      (uint16_t)(score / 10u > 65535u ? 65535u : score / 10u),
      (uint16_t)(ph | clampi(stage, 0, 127) << 3 | (net_shots & 7) << 10 | (pl_shield ? 1 << 13 : 0) |
                 (pl_twin ? 1 << 14 : 0)));
  prg32_multiplayer_set_input(buttons & 0x7fu);
  prg32_multiplayer_tick();
  me = prg32_multiplayer_local_player_id();
  for (i = 0; i < NET_PEERS; i++) peers[i].fresh = 0;
  n = prg32_multiplayer_get_peer_count();
  for (i = 0; i < n; i++) {
    prg32_player_state_t s;
    if (prg32_multiplayer_get_peer(i, &s) == 0 && s.player_id && s.player_id != me) net_peer(&s);
  }
  for (i = 0; i < NET_PEERS; i++) if (!peers[i].fresh) peers[i].id = 0;
}

/* Everyone ready starts the flight; a squadron already flying can be joined. */
static void lobby_update(void) {
  int i, pilots = 0, blocked = 0, flying = 0;
  phase_t++;
  /* A only says ready, so that hammering it cannot cancel; B takes it back. */
  if (pressed & (PRG32_BTN_B | BTN_MENU)) {
    if (!net_ready) { title_enter(); return; }
    net_ready = 0;
    SFX(MENU, 160, PF_CX);
  }
  if ((pressed & PRG32_BTN_A) && net_joined && !net_ready && phase_t > 5) { net_ready = 1; SFX(SELECT, 200, PF_CX); }
  for (i = 0; i < NET_PEERS; i++) {
    peer_t *p = &peers[i];
    if (!p->id || p->phase == NP_OVER) continue;
    pilots++;
    if (p->phase == NP_LOBBY) blocked = 1;
    if (p->phase >= NP_PLAY) { flying = 1; if (net_mode == NET_DUEL && p->stage > 1) blocked = 1; }
  }
  if (net_ready && pilots && prg32_multiplayer_local_player_id() && (!blocked || (flying && net_mode == NET_SQUAD))) {
    if (net_count++ % 30 == 0) SFX(TICK, 200, PF_CX);
    if (net_count > 90) {
      int join_at = net_mode == NET_SQUAD ? net_best_stage() : 0;
      net_ready = net_count = 0;
      net_shots = net_attacks = net_incoming = net_in_t = net_rivals = net_alone_t = net_win = 0;
      game_begin(0);
      if (join_at > 1) { stage = join_at - 1; stage_begin(); }
    }
  } else net_count = 0;
}

/* Duel only: drop what the rivals sent, and notice that they are all gone. */
static void net_duel_update(void) {
  if (net_mode != NET_DUEL) return;
  if (net_in_t > 0) net_in_t--;
  if (net_incoming && net_in_t == 0 && pl_state == PL_ALIVE) {
    net_incoming--;
    net_in_t = 22;
    meteor_add(PX(pl_x) - 24 + rnd_n(48));
    if (message_t == 0) say("INCOMING!", 30, SPR_FONT_RED);
  }
  if (net_rivals && net_alive() == 0 && prg32_multiplayer_local_player_id()) {
    if (++net_alone_t > 45) {
      net_win = 1;
      add_score(10000);
      game_over();
    }
  } else net_alone_t = 0;
}

static void draw_wingmen(void) {
  int i;
  char tag[3] = "W1";
  if (net_mode != NET_SQUAD) return;
  for (i = 0; i < NET_PEERS; i++) {
    peer_t *p = &peers[i];
    if (!p->id || p->phase != NP_PLAY || p->stage != stage) continue;
    draw_spr(SPR_ALLY, p->x - 8, PLAYER_TOP, (frame_no >> 2) & 1);
    if (p->twin) draw_spr(SPR_ALLY, p->x + 8, PLAYER_TOP, (frame_no >> 2) & 1);
    if (p->shield) draw_spr(SPR_SHIELD, p->x - 12, PLAYER_TOP - 4, 0);
    tag[1] = (char)('1' + i);
    text(p->x - 8, PLAYER_TOP - 10, tag, SPR_FONT_CYAN, 0);
  }
}

/* Up to three pilots under the ships in the left panel. */
static void draw_net_panel(void) {
  int i, row = 0;
  char num[12], line[12];
  for (i = 0; i < NET_PEERS && row < 3; i++) {
    peer_t *p = &peers[i];
    int f;
    if (!p->id) continue;
    f = p->phase == NP_PLAY ? (net_mode == NET_DUEL ? SPR_FONT_ORANGE : SPR_FONT_CYAN) : SPR_FONT_GRAY;
    line[0] = net_mode == NET_DUEL ? 'R' : 'W'; line[1] = (char)('1' + i); line[2] = 0;
    cat(line, " S"); cat(line, fmt_u(num, (uint32_t)p->stage, 2));
    text(2, 149 + row * 17, line, f, 0);
    text(0, 157 + row * 17, fmt_u(num, p->score, 6), SPR_FONT_WHITE, 0);
    row++;
  }
}

static void draw_lobby(void) {
  int i, y = 82;
  char line[32], num[8];
  uint32_t me = net_joined ? prg32_multiplayer_local_player_id() : 0;
  draw_sky(0, SW);
  draw_stars(0, SW);
  text_c(SW / 2, 14, net_mode == NET_SQUAD ? "NET SQUADRON" : "NET DUEL", SPR_FONT_YELLOW, 1);
  text_c(SW / 2, 30, net_mode == NET_SQUAD ? "FLY TOGETHER, SHARE EVERY BOSS" : "KILL CHAINS SEND METEORS", SPR_FONT_CYAN, 0);
  text_c(SW / 2, 42, net_mode == NET_SQUAD ? "CLEAR A STAGE TO BRING PILOTS BACK" : "THE LAST PILOT FLYING WINS", SPR_FONT_CYAN, 0);
  if (!net_joined) {
    text_c(SW / 2, 90, "NO MULTIPLAYER ON THIS CONSOLE", SPR_FONT_RED, 1);
    text_c(SW / 2, 180, "B: BACK", SPR_FONT_GRAY, 0);
    return;
  }
  if (!me) {
    text_c(SW / 2, 62, (frame_no & 16) ? "CALLING THE ROOM..." : "CALLING THE ROOM", SPR_FONT_ORANGE, 1);
    text_c(SW / 2, 166, "SET WI-FI AND SERVER IN PRG32 SETUP", SPR_FONT_GRAY, 0);
  } else {
    draw_spr(SPR_PLAYER, 72, y - 12, (frame_no >> 2) & 1);
    text(96, y - 8, "YOU", SPR_FONT_WHITE, 1);
    text(168, y - 8, net_ready ? "READY" : "PRESS A", net_ready ? SPR_FONT_GREEN : SPR_FONT_ORANGE, 1);
  }
  for (i = 0; i < NET_PEERS && y < 150; i++) {
    peer_t *p = &peers[i];
    int ph = p->phase;
    if (!p->id) continue;
    y += 16;
    draw_spr(net_mode == NET_DUEL ? SPR_CAPTIVE : SPR_ALLY, 72, y - 12, 0);
    line[0] = 0;
    cat(line, net_mode == NET_DUEL ? "RIVAL " : "WING "); cat(line, fmt_u(num, (uint32_t)(i + 1), 0));
    text(96, y - 8, line, SPR_FONT_WHITE, 1);
    text(168, y - 8, ph == NP_LOBBY ? "IN LOBBY" : ph == NP_READY ? "READY" : ph == NP_OVER ? "LANDED" : "FLYING",
         ph == NP_READY ? SPR_FONT_GREEN : SPR_FONT_GRAY, 1);
  }
  if (net_count) {
    line[0] = 0;
    cat(line, "LAUNCH IN "); cat(line, fmt_u(num, (uint32_t)(3 - (net_count - 1) / 30), 0));
    text_c(SW / 2, 166, line, SPR_FONT_YELLOW, 1);
  } else if (me && y == 82) text_c(SW / 2, 166, "WAITING FOR OTHER PILOTS", SPR_FONT_GRAY, 0);
  text_c(SW / 2, 180, net_ready ? "B: NOT READY" : "A: READY   B: BACK", SPR_FONT_GRAY, 0);
}
