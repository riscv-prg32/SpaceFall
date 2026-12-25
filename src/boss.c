/*
 * Bosses: one closes each five-stage sector. Included by game.c.
 *
 *   HIVE QUEEN    aimed volleys, hatches mites
 *   CRIMSON CLAW  bullet fans, and a dash at the player
 *   FROST EYE     spirals, and a laser that is drawn thin before it burns
 *   GATE TYRANT   volleys, fans, spirals and the laser
 *
 * Below half strength each one attacks more often. In a squadron the damage of
 * every pilot on the same stage counts (see net.c).
 */
#define BOSS_ENTER 90         /* frames of the entrance, when it cannot be hit */
#define LASER_WARN 32
#define LASER_END 78

typedef struct {
  int on, kind, t, hp, hpmax, mine; /* mine: damage dealt by this console */
  int hurt, dying, laser, dash;
  int32_t x, y, vx;
} boss_t;
static boss_t boss;
static uint8_t boss_px[2][960];
static uint16_t boss_white[16];
static const char BOSS_NAMES[4][13] = {"HIVE QUEEN", "CRIMSON CLAW", "FROST EYE", "GATE TYRANT"};

static void boss_begin(int kind) {
  const uint8_t *half = kind == 0 ? art_px_queen : kind == 1 ? art_px_claw : kind == 2 ? art_px_eye : art_px_tyrant;
  int i, hp = 32 + kind * 7 + loop_no * 24;
  art_mirror(boss_px[0], half);
  art_mirror(boss_px[1], half + 480);
  art_spr[SPR_BOSS + kind].pixels = boss_px[0];
  art_spr[SPR_BOSS + kind].width = 48;
  for (i = 0; i < 16; i++) boss_white[i] = CUBE(5, 5, 5);
  boss.on = 1;
  boss.kind = kind;
  boss.t = boss.mine = boss.hurt = boss.dying = boss.laser = boss.dash = 0;
  boss.vx = 0;
  boss.x = FX(PF_CX);
  boss.y = FX(-30);
  hp = hp * (3 + diff) / 4;
  if (net_mode == NET_SQUAD) hp += hp * net_alive() * 6 / 10;
  if (demo) hp = 9;                     /* the tour shows it going down, too */
  boss.hp = boss.hpmax = hp;
}

static void boss_shoot(int angle, int speed) {
  uint8_t a = (uint8_t)angle;
  bullet_add(boss.x, boss.y + FX(12), isin(a) * speed >> 12, icos(a) * speed >> 12);
}

static void boss_hurt(int n) {
  if (!boss.on || boss.dying || boss.t < BOSS_ENTER) return;
  boss.mine += n;
  boss.hurt = 4;
  add_score((uint32_t)n * 10u);
}

static int boss_solid(void) { return boss.on && !boss.dying && boss.t >= BOSS_ENTER; }

static void boss_die(void) {
  int i;
  uint32_t pts = 5000u * (uint32_t)(boss.kind + 1);
  boss.dying = 1;
  boss.laser = 0;
  shots_clear();
  for (i = 0; i < MAX_ENEMIES; i++)
    if (en[i].state != E_FREE) { boom_at(PX(en[i].x), PX(en[i].y), 0); en[i].state = E_FREE; }
  add_score(pts);
  pop_at(PX(boss.x), PX(boss.y), pts);
  prg32_audio_mod_stop();
  cur_song = -1;
  SFX(PBOOM, 255, PX(boss.x));
  flash_t = 10;
}

static void boss_attack(int w, int rage) {
  int p = rage ? 2 : 3, v = bullet_speed() * 3 / 4, i, k = boss.kind;
  if ((k == 0 || k == 3) && w % (p * 26) == 0) {
    int a = angle_to((pl_x - boss.x) >> 4, (FX(PLAYER_CY) - boss.y) >> 4);
    for (i = -1; i <= 1; i++) boss_shoot(a + i * 9, v);
    SFX(EFIRE, 130, PX(boss.x));
  }
  if (k == 0 && w % (p * 60) == p * 30 && count_alive() < 4 + 2 * rage) {
    i = enemy_alloc();
    if (i >= 0) {
      enemy_t *e = &en[i];
      e->type = T_MITE; e->hp = 1; e->slot = 44; e->state = E_ATTACK; e->leader = -1;
      e->captive = 0; e->escorts = 0; e->timer = 0; e->shots_left = 1; e->fire_timer = 20;
      e->turn_dir = 1; e->speed = (int16_t)dive_speed(); e->spr = (uint8_t)enemy_spr(T_MITE);
      e->x = boss.x; e->y = boss.y + FX(14); e->heading = (uint16_t)((w & 1 ? 40 : 216) << 8);
      sfx_dive(i);
    }
  }
  if ((k == 1 || k == 3) && w % (p * 34) == p * 17) {
    for (i = -3; i <= 3; i++) boss_shoot(i * 12, v);
    SFX(EFIRE, 150, PX(boss.x));
  }
  if (k >= 2 && w % (p * 80) < 70 && w % 5 == 0) {
    boss_shoot(w * 5, v * 7 / 8);
    boss_shoot(w * 5 + 128, v * 7 / 8);
    if (w % 10 == 0) SFX(EFIRE, 90, PX(boss.x));
  }
  if (k >= 2 && w % (p * 80) == p * 40 && !boss.laser) { boss.laser = 1; SFX(ALARM, 150, PX(boss.x)); }
  if (k == 1 && w % (p * 75) == p * 60 && !boss.dash) { boss.dash = 1; SFX(ALARM, 150, PX(boss.x)); }
}

static void boss_update(void) {
  int w, rage, sp;
  int32_t tx, ty;
  if (!boss.on) return;
  boss.t++;
  if (boss.hurt) boss.hurt--;
  if (boss.dying) {
    int a = boss.dying * 37;
    boss.y += 48;
    if (boss.dying % 6 == 1) {
      boom_at(PX(boss.x) + (isin((uint8_t)a) >> 8), PX(boss.y) + (icos((uint8_t)(a * 3)) >> 8), boss.dying % 12 == 1);
      SFX(BOOM, 220, PX(boss.x));
      shake_t = 5;
    }
    if (++boss.dying > 80) {
      boss.on = 0;
      boom_at(PX(boss.x), PX(boss.y), 1);
      sparks_at(boss.x, boss.y, 20);
      SFX(PBOOM, 255, PX(boss.x));
      flash_t = 14; shake_t = 16;
      item_add(boss.x, boss.y, IT_BOMB);
    }
    return;
  }
  if (boss.t < BOSS_ENTER) {
    boss.y += (FX(52) - boss.y) / 18;
    if (boss.t % 30 == 1) SFX(ALARM, 220, PF_CX);
    return;
  }
  boss.hp = boss.hpmax - boss.mine - net_team_damage();
  if (boss.hp <= 0) { boss_die(); return; }
  rage = boss.hp * 2 < boss.hpmax;
  w = boss.t - BOSS_ENTER;
  sp = rage || boss.kind == 1 ? 2 : 1;
  tx = FX(PF_CX) + (isin((uint8_t)(w * sp)) * (66 - sp * 8) >> 4);
  ty = FX(52) + (isin((uint8_t)(w * sp * 2)) * 9 >> 4);
  if (boss.dash) {
    boss.dash++;
    if (boss.dash < 26) { tx = pl_x; ty = FX(44); }              /* takes aim */
    else if (boss.dash < 60) { tx = boss.x; ty = FX(PLAYER_CY - 8); }
    else boss.dash = 0;
  }
  if (boss.laser) {
    tx = boss.x;                                                /* holds still */
    if (++boss.laser > LASER_END) boss.laser = 0;
    if (boss.laser >= LASER_WARN) {
      if (boss.laser % 9 == 5) sfx_follow(SFX_LASER, SFX_LASER_PITCH, 200, PX(boss.x));
      if (pl_state == PL_ALIVE) {
        int half;
        for (half = pl_twin; half >= 0; half--)
          if (iabs(PX(pl_x) + half * 16 - PX(boss.x)) < 11) { player_hit(half); break; }
      }
    }
  }
  boss.vx = (tx - boss.x) / 10;
  boss.x += boss.vx;
  boss.y += (ty - boss.y) / (boss.dash >= 26 ? 7 : 14);
  if (!boss.dash && pl_state == PL_ALIVE && demo < 2) boss_attack(w, rage);
  if (pl_state == PL_ALIVE && PX(boss.y) > PLAYER_TOP - 20 && iabs(PX(boss.x) - PX(pl_x)) < 26) player_hit(0);
}

static void draw_boss(void) {
  int x = PX(boss.x), y = PX(boss.y), i, id = SPR_BOSS + boss.kind, half;
  if (!boss.on) return;
  if (boss.laser) {
    int on = boss.laser >= LASER_WARN;
    if (on || (frame_no & 2)) {
      for (i = 0; i < (on ? 4 : 1); i++) {
        half = on ? 8 - i * 2 : 0;
        prg32_gfx_rect_indexed(x - half, y + 10, half * 2 + 1, SH - y - 10,
                               (uint8_t)(PAL_BEAM + ((i + (int)(frame_no >> 1)) & 3)));
      }
    }
  }
  if (boss.hurt & 2 || (boss.dying && (boss.dying & 4))) {
    prg32_indexed_sprite_t white = art_spr[id];
    white.palette = boss_white;
    prg32_sprite_draw_indexed(x - 24 + shx, y - 20 + shy, &white, 0);
  } else draw_spr(id, x - 24, y - 20, (boss.t >> 3) & 1);
  /* Name and strength across the top of the playfield. */
  if (boss.t < BOSS_ENTER) {
    if (boss.t & 8) text_c(PF_CX, 92, "! WARNING !", SPR_FONT_RED, 1);
    text_c(PF_CX, 106, BOSS_NAMES[boss.kind], SPR_FONT_YELLOW, 1);
  }
  prg32_gfx_rect(PF_X + 22, 4, PF_W - 44, 6, COL_BLACK);
  i = boss.dying || boss.hp <= 0 ? 0 : boss.hp * (PF_W - 46) / boss.hpmax;
  if (boss.t < BOSS_ENTER) i = i * boss.t / BOSS_ENTER;
  if (i > 0) {
    prg32_gfx_rect(PF_X + 23, 5, i, 4, boss.hp * 2 < boss.hpmax ? COL_RED : COL_BAR);
    prg32_gfx_rect(PF_X + 23, 5, i, 1, CUBE(5, 5, 3));
  }
}
