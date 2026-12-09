#include <tice.h>
#include <graphx.h>
#include <keypadc.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Fixed-point helpers (24.8 format: 256 subpixels = 1 screen pixel) */
#define FP_SHIFT 8
#define TO_FP(x)   ((x) << FP_SHIFT)
#define FROM_FP(x) ((x) >> FP_SHIFT)

/* Physics constants in fixed-point */
#define GRAVITY        90    /* ~0.35 px/frame^2 */
#define JUMP_VEL      -1700  /* Higher jump (~-6.64 px/frame) */
#define MOVE_SPEED     640   /* 2.5 px/frame */
#define MAX_FALL_SPEED 1536  /* 6.0 px/frame */

/* Hitbox dimensions */
#define PLAYER_W 12
#define PLAYER_H 16
#define ENEMY_W  12
#define ENEMY_H  16
#define CRATE_W  12
#define CRATE_H  12

/* Screen bounds (TI-84 Plus CE is 320x240) */
#define SCREEN_W 320
#define SCREEN_H 240

/* Pool & Gameplay Constants */
#define MAX_BULLETS   36
#define MAX_ENEMIES   12
#define MAX_PARTICLES 40

/* Default graphx palette indices */
#define COL_TRANS   0   /* Transparent key */
#define COL_BG      16  /* Deep temple backdrop */
#define COL_WHITE   255
#define COL_RED     224
#define COL_ORANGE  228
#define COL_GREEN   7
#define COL_YELLOW  231
#define COL_BROWN   107
#define COL_TAN     181
#define COL_BLUE    25
#define COL_SKIN    222
#define COL_DARK    74

typedef enum {
    WEAPON_PISTOL = 0,
    WEAPON_SHOTGUN = 1,
    WEAPON_MG = 2,
    WEAPON_ROCKET = 3
} WeaponType;

typedef enum {
    STATE_TITLE = 0,
    STATE_PLAYING = 1,
    STATE_GAMEOVER = 2
} GameState;

typedef struct {
    int24_t x, y;
    int24_t vx, vy;
    uint8_t life;
    uint8_t damage;
    int24_t knockback;
    bool explosive;
    bool active;
} Bullet;

typedef struct {
    int24_t x, y;
    int24_t vx, vy;
    uint8_t life;
    uint8_t color;
    uint8_t size;
    bool active;
} Particle;

typedef struct {
    int24_t x, y;
    int24_t vx, vy;
    int24_t knockback_vx;
    int24_t move_speed;
    int16_t hp;
    int16_t max_hp;
    uint8_t hit_flash;
    uint8_t jump_cooldown;
    uint8_t anim_timer;
    int8_t facing;
    bool on_ground;
    bool active;
} Enemy;

typedef struct {
    int24_t x, y;
    int24_t vy;
    uint16_t spawn_timer;
    uint8_t bob_timer;
    bool active;
} Crate;

typedef struct {
    int24_t x, y;
    int24_t vx, vy;
    int24_t recoil_vx;
    int16_t hp;
    int16_t ammo;
    uint8_t invuln_timer;
    uint8_t anim_timer;
    uint8_t muzzle_timer;
    uint8_t coyote_timer;   /* Grace frames after walking off a ledge */
    uint8_t jump_buffer;    /* Grace frames before landing */
    uint8_t jumps_left;     /* 2 = ground jump + 1 mid-air double jump */
    bool on_ground;
    int8_t facing;
    WeaponType weapon;
    uint8_t fire_cooldown;
} Player;

typedef struct {
    int16_t x, y, w, h;
    bool one_way;
} Platform;

typedef struct {
    uint16_t wave_num;
    uint8_t to_spawn;
    uint8_t spawn_timer;
    uint8_t wave_delay;
    uint16_t score;
    uint16_t high_score;
    uint8_t shake_timer;
    int8_t shake_mag;
    uint8_t banner_timer;
    char banner_text[24];
} GameSession;

/* Temple arena layout */
#define NUM_PLATFORMS 5
static const Platform arena[NUM_PLATFORMS] = {
    { 0,   224, 320, 16, false }, /* Main floor */
    { 32,  172, 96,  10, true  }, /* Lower-left platform */
    { 192, 172, 96,  10, true  }, /* Lower-right platform */
    { 112, 120, 96,  10, true  }, /* Center platform */
    { 48,  68,  224, 10, true  }  /* Top bridge */
};

static Bullet bullets[MAX_BULLETS];
static Enemy enemies[MAX_ENEMIES];
static Particle particles[MAX_PARTICLES];
static Crate crate;

/* Runtime 16x16 sprites (2 frames each for walk animation) */
static gfx_UninitedSprite(spr_player_r0, 16, 16);
static gfx_UninitedSprite(spr_player_r1, 16, 16);
static gfx_UninitedSprite(spr_player_l0, 16, 16);
static gfx_UninitedSprite(spr_player_l1, 16, 16);
static gfx_UninitedSprite(spr_enemy_r0,  16, 16);
static gfx_UninitedSprite(spr_enemy_r1,  16, 16);
static gfx_UninitedSprite(spr_enemy_l0,  16, 16);
static gfx_UninitedSprite(spr_enemy_l1,  16, 16);
static gfx_UninitedSprite(spr_brick,     16, 16);
static gfx_UninitedSprite(spr_plat,      16, 16);

/* 16x16 pixel art patterns (0 = transparent) */
static const uint8_t player_art_0[16][16] = {
    {0,0,0,0,0,224,224,224,224,224,0,0,0,0,0,0},
    {0,0,0,0,224,224,224,224,224,224,224,0,0,0,0,0},
    {0,0,0,0,222,222,222,222,255,222,0,0,0,0,0,0},
    {0,0,0,0,222,222,222,222,222,222,0,0,0,0,0,0},
    {0,0,0,0,0,222,222,222,222,0,0,0,0,0,0,0},
    {0,0,0,0,25,25,25,25,25,25,0,0,0,0,0,0},
    {0,0,0,25,25,25,25,25,25,25,25,0,0,0,0,0},
    {0,0,0,25,222,25,25,25,25,222,74,74,74,74,0,0},
    {0,0,0,0,222,25,25,25,25,74,74,74,74,74,74,0},
    {0,0,0,0,0,25,25,25,25,0,0,0,0,0,0,0},
    {0,0,0,0,0,107,107,107,107,0,0,0,0,0,0,0},
    {0,0,0,0,0,25,25,0,25,25,0,0,0,0,0,0},
    {0,0,0,0,0,25,25,0,25,25,0,0,0,0,0,0},
    {0,0,0,0,0,25,25,0,25,25,0,0,0,0,0,0},
    {0,0,0,0,107,107,107,0,107,107,107,0,0,0,0,0},
    {0,0,0,0,107,107,107,0,107,107,107,0,0,0,0,0}
};

/* Stride frame for player */
static const uint8_t player_art_1[16][16] = {
    {0,0,0,0,0,224,224,224,224,224,0,0,0,0,0,0},
    {0,0,0,0,224,224,224,224,224,224,224,0,0,0,0,0},
    {0,0,0,0,222,222,222,222,255,222,0,0,0,0,0,0},
    {0,0,0,0,222,222,222,222,222,222,0,0,0,0,0,0},
    {0,0,0,0,0,222,222,222,222,0,0,0,0,0,0,0},
    {0,0,0,0,25,25,25,25,25,25,0,0,0,0,0,0},
    {0,0,0,25,25,25,25,25,25,25,25,0,0,0,0,0},
    {0,0,0,25,222,25,25,25,25,222,74,74,74,74,0,0},
    {0,0,0,0,222,25,25,25,25,74,74,74,74,74,74,0},
    {0,0,0,0,0,25,25,25,25,0,0,0,0,0,0,0},
    {0,0,0,0,0,107,107,107,107,0,0,0,0,0,0,0},
    {0,0,0,0,25,25,0,0,0,25,25,0,0,0,0,0},
    {0,0,0,25,25,0,0,0,0,0,25,25,0,0,0,0},
    {0,0,107,107,107,0,0,0,0,0,107,107,107,0,0,0},
    {0,0,107,107,107,0,0,0,0,0,107,107,107,0,0,0},
    {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}
};

static const uint8_t enemy_art_0[16][16] = {
    {0,0,0,0,0,7,7,7,7,7,0,0,0,0,0,0},
    {0,0,0,0,7,7,7,7,7,7,7,0,0,0,0,0},
    {0,0,0,0,7,7,224,7,7,224,7,0,0,0,0,0},
    {0,0,0,0,7,7,7,7,7,7,7,0,0,0,0,0},
    {0,0,0,0,0,7,255,7,255,7,0,0,0,0,0,0},
    {0,0,0,0,107,107,107,107,107,107,0,0,0,0,0,0},
    {0,0,0,7,107,107,107,107,107,107,7,0,0,0,0,0},
    {0,0,0,7,7,107,107,107,107,7,7,0,0,0,0,0},
    {0,0,0,7,0,107,107,107,107,0,7,0,0,0,0,0},
    {0,0,0,0,0,107,107,107,107,0,0,0,0,0,0,0},
    {0,0,0,0,0,74,74,74,74,0,0,0,0,0,0,0},
    {0,0,0,0,0,7,7,0,7,7,0,0,0,0,0,0},
    {0,0,0,0,0,7,7,0,7,7,0,0,0,0,0,0},
    {0,0,0,0,0,7,7,0,7,7,0,0,0,0,0,0},
    {0,0,0,0,74,74,74,0,74,74,74,0,0,0,0,0},
    {0,0,0,0,74,74,74,0,74,74,74,0,0,0,0,0}
};

/* Stride frame for enemy */
static const uint8_t enemy_art_1[16][16] = {
    {0,0,0,0,0,7,7,7,7,7,0,0,0,0,0,0},
    {0,0,0,0,7,7,7,7,7,7,7,0,0,0,0,0},
    {0,0,0,0,7,7,224,7,7,224,7,0,0,0,0,0},
    {0,0,0,0,7,7,7,7,7,7,7,0,0,0,0,0},
    {0,0,0,0,0,7,255,7,255,7,0,0,0,0,0,0},
    {0,0,0,0,107,107,107,107,107,107,0,0,0,0,0,0},
    {0,0,0,7,107,107,107,107,107,107,7,0,0,0,0,0},
    {0,0,0,7,7,107,107,107,107,7,7,0,0,0,0,0},
    {0,0,0,7,0,107,107,107,107,0,7,0,0,0,0,0},
    {0,0,0,0,0,107,107,107,107,0,0,0,0,0,0,0},
    {0,0,0,0,0,74,74,74,74,0,0,0,0,0,0,0},
    {0,0,0,0,7,7,0,0,0,7,7,0,0,0,0,0},
    {0,0,0,7,7,0,0,0,0,0,7,7,0,0,0,0},
    {0,0,74,74,74,0,0,0,0,0,74,74,74,0,0,0},
    {0,0,74,74,74,0,0,0,0,0,74,74,74,0,0,0},
    {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}
};

/* Fast xorshift PRNG */
static uint32_t rng_state = 0x12345678;
static uint32_t next_rand(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static bool check_aabb(int16_t ax, int16_t ay, int16_t aw, int16_t ah,
                       int16_t bx, int16_t by, int16_t bw, int16_t bh) {
    return (ax < bx + bw) && (ax + aw > bx) &&
           (ay < by + bh) && (ay + ah > by);
}

static void trigger_shake(GameSession *s, uint8_t frames, int8_t mag) {
    if (frames > s->shake_timer) s->shake_timer = frames;
    if (mag > s->shake_mag) s->shake_mag = mag;
}

static void show_banner(GameSession *s, const char *msg) {
    strncpy(s->banner_text, msg, sizeof(s->banner_text) - 1);
    s->banner_text[sizeof(s->banner_text) - 1] = '\0';
    s->banner_timer = 75;
}

static void spawn_particles(int24_t x, int24_t y, uint8_t count, uint8_t col1, uint8_t col2, int24_t speed_scale) {
    uint8_t spawned = 0;
    for (uint8_t i = 0; i < MAX_PARTICLES && spawned < count; i++) {
        if (!particles[i].active) {
            int24_t rvx = (int24_t)((int32_t)(next_rand() & 511) - 256);
            int24_t rvy = (int24_t)(-(int32_t)(next_rand() & 511) - 128);
            particles[i].x = x;
            particles[i].y = y;
            particles[i].vx = (rvx * speed_scale) >> 8;
            particles[i].vy = (rvy * speed_scale) >> 8;
            particles[i].life = 12 + (next_rand() & 15);
            particles[i].color = (next_rand() & 1) ? col1 : col2;
            particles[i].size = (next_rand() & 1) ? 2 : 3;
            particles[i].active = true;
            spawned++;
        }
    }
}

static void build_sprites(void) {
    spr_player_r0->width = 16; spr_player_r0->height = 16;
    spr_player_r1->width = 16; spr_player_r1->height = 16;
    spr_enemy_r0->width  = 16; spr_enemy_r0->height  = 16;
    spr_enemy_r1->width  = 16; spr_enemy_r1->height  = 16;
    spr_brick->width     = 16; spr_brick->height     = 16;
    spr_plat->width      = 16; spr_plat->height      = 16;

    memcpy(spr_player_r0->data, player_art_0, 256);
    memcpy(spr_player_r1->data, player_art_1, 256);
    memcpy(spr_enemy_r0->data,  enemy_art_0,  256);
    memcpy(spr_enemy_r1->data,  enemy_art_1,  256);

    gfx_FlipSpriteY(spr_player_r0, spr_player_l0);
    gfx_FlipSpriteY(spr_player_r1, spr_player_l1);
    gfx_FlipSpriteY(spr_enemy_r0,  spr_enemy_l0);
    gfx_FlipSpriteY(spr_enemy_r1,  spr_enemy_l1);

    /* Procedural 16x16 temple brick tile */
    for (uint8_t y = 0; y < 16; y++) {
        for (uint8_t x = 0; x < 16; x++) {
            uint8_t col = COL_BROWN;
            if (y == 0 || y == 8) col = COL_TAN;
            else if (y == 7 || y == 15) col = COL_DARK;
            else if ((y < 8 && x == 0) || (y >= 8 && x == 8)) col = COL_TAN;
            spr_brick->data[y * 16 + x] = col;
        }
    }

    /* Procedural 16x16 one-way stone ledge tile */
    for (uint8_t y = 0; y < 16; y++) {
        for (uint8_t x = 0; x < 16; x++) {
            uint8_t col = COL_TRANS;
            if (y < 2) col = COL_YELLOW;
            else if (y < 8) col = COL_TAN;
            else if (y < 10) col = COL_BROWN;
            spr_plat->data[y * 16 + x] = col;
        }
    }
}

static void init_graphics(void) {
    gfx_Begin();
    gfx_SetDrawBuffer();
    gfx_SetTransparentColor(COL_TRANS);
    build_sprites();
}

static void spawn_crate(void) {
    crate.x = TO_FP(36 + (int16_t)(next_rand() % (SCREEN_W - 84)));
    crate.y = TO_FP(12);
    crate.vy = 0;
    crate.bob_timer = 0;
    crate.active = true;
}

static void update_crate(Player *p, GameSession *s) {
    if (!crate.active) {
        if (crate.spawn_timer > 0) {
            crate.spawn_timer--;
        } else {
            spawn_crate();
        }
        return;
    }

    crate.bob_timer++;
    crate.vy += (GRAVITY >> 1); /* Parachute-like gentle fall */
    if (crate.vy > 512) crate.vy = 512;

    int16_t prev_bottom = FROM_FP(crate.y) + CRATE_H;
    crate.y += crate.vy;
    int16_t cx = FROM_FP(crate.x);
    int16_t cy = FROM_FP(crate.y);

    for (uint8_t i = 0; i < NUM_PLATFORMS; i++) {
        const Platform *plat = &arena[i];
        if (check_aabb(cx, cy, CRATE_W, CRATE_H, plat->x, plat->y, plat->w, plat->h)) {
            if (crate.vy >= 0 && prev_bottom <= plat->y + 4) {
                crate.y = TO_FP(plat->y - CRATE_H);
                crate.vy = 0;
                cy = plat->y - CRATE_H;
            }
        }
    }

    /* Player pickup */
    int16_t px = FROM_FP(p->x);
    int16_t py = FROM_FP(p->y);
    if (check_aabb(cx, cy, CRATE_W, CRATE_H, px, py, PLAYER_W, PLAYER_H)) {
        crate.active = false;
        crate.spawn_timer = 260;
        s->score += 50;

        /* Heal slightly + roll a special weapon */
        p->hp += 15;
        if (p->hp > 100) p->hp = 100;

        uint8_t roll = (uint8_t)(next_rand() % 3);
        if (roll == 0) {
            p->weapon = WEAPON_SHOTGUN;
            p->ammo = 16;
            show_banner(s, "GOT SHOTGUN!");
        } else if (roll == 1) {
            p->weapon = WEAPON_MG;
            p->ammo = 60;
            show_banner(s, "GOT MACHINE GUN!");
        } else {
            p->weapon = WEAPON_ROCKET;
            p->ammo = 6;
            show_banner(s, "GOT ROCKET LAUNCHER!");
        }

        spawn_particles(crate.x + TO_FP(6), crate.y + TO_FP(6), 10, COL_YELLOW, COL_WHITE, 300);
    }
}

static void spawn_bullet(int24_t x, int24_t y, int24_t vx, int24_t vy,
                         uint8_t life, uint8_t damage, int24_t knockback, bool explosive) {
    for (uint8_t i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) {
            bullets[i].x = x;
            bullets[i].y = y;
            bullets[i].vx = vx;
            bullets[i].vy = vy;
            bullets[i].life = life;
            bullets[i].damage = damage;
            bullets[i].knockback = knockback;
            bullets[i].explosive = explosive;
            bullets[i].active = true;
            return;
        }
    }
}

static void detonate_rocket(int16_t rx, int16_t ry, GameSession *s) {
    spawn_particles(TO_FP(rx), TO_FP(ry), 18, COL_ORANGE, COL_YELLOW, 520);
    trigger_shake(s, 8, 4);

    /* Splash damage within 44px radius */
    for (uint8_t e = 0; e < MAX_ENEMIES; e++) {
        Enemy *en = &enemies[e];
        if (!en->active) continue;

        int16_t ex = FROM_FP(en->x) + (ENEMY_W / 2);
        int16_t ey = FROM_FP(en->y) + (ENEMY_H / 2);
        int16_t dx = ex - rx;
        int16_t dy = ey - ry;

        if (dx > -44 && dx < 44 && dy > -44 && dy < 44) {
            en->hp -= 65;
            en->hit_flash = 6;
            en->knockback_vx += (dx >= 0) ? 1280 : -1280;
            en->vy = -768;
            en->on_ground = false;

            if (en->hp <= 0) {
                en->active = false;
                s->score += 100;
                spawn_particles(en->x + TO_FP(6), en->y + TO_FP(8), 10, COL_GREEN, COL_RED, 380);
            }
        }
    }
}

static void spawn_enemy(uint16_t wave_num) {
    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) {
            bool spawn_right = (next_rand() & 1);
            enemies[i].x = spawn_right ? TO_FP(SCREEN_W - ENEMY_W - 8) : TO_FP(8);
            enemies[i].y = TO_FP(24);
            enemies[i].vx = 0;
            enemies[i].vy = 0;
            enemies[i].knockback_vx = 0;
            enemies[i].facing = spawn_right ? -1 : 1;

            int24_t bonus_speed = (int24_t)(wave_num * 24);
            if (bonus_speed > 256) bonus_speed = 256;
            enemies[i].move_speed = 320 + bonus_speed + (int24_t)(next_rand() & 63);

            enemies[i].max_hp = 30 + (int16_t)((wave_num - 1) * 10);
            enemies[i].hp = enemies[i].max_hp;
            enemies[i].hit_flash = 0;
            enemies[i].jump_cooldown = 20;
            enemies[i].anim_timer = 0;
            enemies[i].on_ground = false;
            enemies[i].active = true;
            return;
        }
    }
}

static void start_next_wave(GameSession *s) {
    char buf[24];
    s->wave_num++;
    uint16_t count = 3 + (s->wave_num * 2);
    if (count > 24) count = 24;
    s->to_spawn = (uint8_t)count;
    s->spawn_timer = 15;
    sprintf(buf, "WAVE %u", s->wave_num);
    show_banner(s, buf);
}

static void update_waves(GameSession *s) {
    uint8_t alive = 0;
    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        if (enemies[i].active) alive++;
    }

    if (s->to_spawn > 0) {
        if (s->spawn_timer > 0) {
            s->spawn_timer--;
        } else if (alive < MAX_ENEMIES) {
            spawn_enemy(s->wave_num);
            s->to_spawn--;
            uint8_t delay = (s->wave_num < 6) ? (55 - s->wave_num * 5) : 25;
            s->spawn_timer = delay;
        }
    } else if (alive == 0) {
        if (s->wave_delay > 0) {
            s->wave_delay--;
        } else {
            start_next_wave(s);
            s->wave_delay = 90;
        }
    }
}

static void fire_weapon(Player *p, GameSession *s) {
    if (p->fire_cooldown > 0) {
        return;
    }

    int24_t muzzle_x = (p->facing == 1)
        ? (p->x + TO_FP(PLAYER_W + 2))
        : (p->x - TO_FP(6));
    int24_t muzzle_y = p->y + TO_FP(7);

    p->muzzle_timer = 3;

    if (p->weapon == WEAPON_PISTOL) {
        int24_t speed = (p->facing == 1) ? 1792 : -1792;
        int24_t kb = (p->facing == 1) ? 512 : -512;
        spawn_bullet(muzzle_x, muzzle_y, speed, 0, 45, 16, kb, false);
        p->fire_cooldown = 10;
        p->recoil_vx = (p->facing == 1) ? -256 : 256;
    } else if (p->weapon == WEAPON_SHOTGUN) {
        int24_t base_vx = (p->facing == 1) ? 1536 : -1536;
        int24_t kb = (p->facing == 1) ? 448 : -448;
        static const int24_t spread_vy[5] = { -320, -160, 0, 160, 320 };

        for (uint8_t i = 0; i < 5; i++) {
            int24_t vx_jitter = (i % 2 == 0) ? 0 : (p->facing == 1 ? -192 : 192);
            spawn_bullet(muzzle_x, muzzle_y, base_vx + vx_jitter, spread_vy[i], 18, 11, kb, false);
        }

        p->fire_cooldown = 26;
        p->recoil_vx = (p->facing == 1) ? -896 : 896;
        trigger_shake(s, 3, 2);
        p->ammo--;
    } else if (p->weapon == WEAPON_MG) {
        int24_t speed = (p->facing == 1) ? 2048 : -2048;
        int24_t kb = (p->facing == 1) ? 320 : -320;
        int24_t jitter_y = (int24_t)((int32_t)(next_rand() & 127) - 64);
        spawn_bullet(muzzle_x, muzzle_y, speed, jitter_y, 45, 12, kb, false);
        p->fire_cooldown = 4;
        p->recoil_vx = (p->facing == 1) ? -192 : 192;
        p->ammo--;
    } else if (p->weapon == WEAPON_ROCKET) {
        int24_t speed = (p->facing == 1) ? 1408 : -1408;
        int24_t kb = (p->facing == 1) ? 1024 : -1024;
        spawn_bullet(muzzle_x, muzzle_y - TO_FP(1), speed, 0, 60, 40, kb, true);
        p->fire_cooldown = 32;
        p->recoil_vx = (p->facing == 1) ? -1152 : 1152;
        trigger_shake(s, 4, 2);
        p->ammo--;
    }

    if (p->weapon != WEAPON_PISTOL && p->ammo <= 0) {
        p->weapon = WEAPON_PISTOL;
        p->ammo = 0;
    }
}

static void update_bullets(GameSession *s) {
    for (uint8_t i = 0; i < MAX_BULLETS; i++) {
        Bullet *b = &bullets[i];
        if (!b->active) continue;

        b->x += b->vx;
        b->y += b->vy;

        if (b->explosive && (b->life & 1)) {
            spawn_particles(b->x, b->y, 1, COL_WHITE, COL_ORANGE, 90);
        }

        if (b->life > 0) b->life--;

        int16_t bx = FROM_FP(b->x);
        int16_t by = FROM_FP(b->y);

        if (b->life == 0 || bx < 0 || bx > SCREEN_W || by < 0 || by > SCREEN_H) {
            if (b->explosive) detonate_rocket(bx, by, s);
            b->active = false;
            continue;
        }

        for (uint8_t j = 0; j < NUM_PLATFORMS; j++) {
            if (!arena[j].one_way &&
                check_aabb(bx, by, 4, 3,
                           arena[j].x, arena[j].y, arena[j].w, arena[j].h)) {
                if (b->explosive) detonate_rocket(bx, by, s);
                b->active = false;
                break;
            }
        }
        if (!b->active) continue;

        for (uint8_t e = 0; e < MAX_ENEMIES; e++) {
            Enemy *en = &enemies[e];
            if (!en->active) continue;

            int16_t ex = FROM_FP(en->x);
            int16_t ey = FROM_FP(en->y);

            if (check_aabb(bx, by, 4, 3, ex, ey, ENEMY_W, ENEMY_H)) {
                b->active = false;
                if (b->explosive) {
                    detonate_rocket(bx, by, s);
                } else {
                    en->hp -= b->damage;
                    en->hit_flash = 4;
                    en->knockback_vx += b->knockback;
                    en->vy = -384;
                    en->on_ground = false;
                    spawn_particles(b->x, b->y, 3, COL_YELLOW, COL_WHITE, 220);

                    if (en->hp <= 0) {
                        en->active = false;
                        s->score += 100;
                        spawn_particles(en->x + TO_FP(6), en->y + TO_FP(8), 10, COL_GREEN, COL_RED, 380);
                    }
                }
                break;
            }
        }
    }
}

static void update_particles(void) {
    for (uint8_t i = 0; i < MAX_PARTICLES; i++) {
        Particle *pt = &particles[i];
        if (!pt->active) continue;

        pt->x += pt->vx;
        pt->y += pt->vy;
        pt->vy += (GRAVITY >> 1);

        if (pt->life > 0) {
            pt->life--;
        } else {
            pt->active = false;
        }
    }
}

static void update_enemies(Player *p, GameSession *s) {
    int16_t px = FROM_FP(p->x);
    int16_t py = FROM_FP(p->y);

    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        Enemy *en = &enemies[i];
        if (!en->active) continue;

        if (en->hit_flash > 0) en->hit_flash--;
        if (en->jump_cooldown > 0) en->jump_cooldown--;
        en->anim_timer++;

        int16_t ex = FROM_FP(en->x);
        int16_t ey = FROM_FP(en->y);

        if (ex < px - 4) {
            en->vx = en->move_speed;
            en->facing = 1;
        } else if (ex > px + 4) {
            en->vx = -en->move_speed;
            en->facing = -1;
        } else {
            en->vx = 0;
        }

        bool player_above = (py + 12 < ey);
        bool near_wall = (ex <= 4 && en->vx < 0) || (ex + ENEMY_W >= SCREEN_W - 4 && en->vx > 0);
        if (en->on_ground && en->jump_cooldown == 0 && (player_above || near_wall)) {
            en->vy = JUMP_VEL;
            en->on_ground = false;
            en->jump_cooldown = 35 + (next_rand() & 15);
        }

        bool drop_through = (py > ey + 24) && en->on_ground;

        en->x += en->vx + en->knockback_vx;
        if (en->knockback_vx > 0) {
            en->knockback_vx = (en->knockback_vx > 96) ? (en->knockback_vx - 96) : 0;
        } else if (en->knockback_vx < 0) {
            en->knockback_vx = (en->knockback_vx < -96) ? (en->knockback_vx + 96) : 0;
        }

        ex = FROM_FP(en->x);
        if (ex < 0) {
            en->x = 0;
            ex = 0;
        } else if (ex + ENEMY_W > SCREEN_W) {
            en->x = TO_FP(SCREEN_W - ENEMY_W);
            ex = SCREEN_W - ENEMY_W;
        }

        en->vy += GRAVITY;
        if (en->vy > MAX_FALL_SPEED) en->vy = MAX_FALL_SPEED;

        int16_t prev_bottom = ey + ENEMY_H;
        en->y += en->vy;
        ey = FROM_FP(en->y);
        en->on_ground = false;

        for (uint8_t j = 0; j < NUM_PLATFORMS; j++) {
            const Platform *plat = &arena[j];
            if (plat->one_way && drop_through) continue;

            if (check_aabb(ex, ey, ENEMY_W, ENEMY_H,
                           plat->x, plat->y, plat->w, plat->h)) {
                if (en->vy >= 0 && prev_bottom <= plat->y + 4) {
                    en->y = TO_FP(plat->y - ENEMY_H);
                    en->vy = 0;
                    en->on_ground = true;
                    ey = plat->y - ENEMY_H;
                } else if (!plat->one_way && en->vy < 0) {
                    en->y = TO_FP(plat->y + plat->h);
                    en->vy = 0;
                    ey = plat->y + plat->h;
                }
            }
        }

        if (p->invuln_timer == 0 &&
            check_aabb(ex, ey, ENEMY_W, ENEMY_H, px, py, PLAYER_W, PLAYER_H)) {
            p->hp -= 20;
            if (p->hp < 0) p->hp = 0;
            p->invuln_timer = 45;
            p->recoil_vx = (px < ex) ? -1024 : 1024;
            p->vy = -640;
            p->on_ground = false;
            trigger_shake(s, 6, 3);
            spawn_particles(p->x + TO_FP(6), p->y + TO_FP(8), 8, COL_RED, COL_WHITE, 320);
        }
    }
}

static void update_player(Player *p, GameSession *s, bool jump_pressed, bool jump_held, bool drop_pressed, bool shoot_held) {
    if (p->fire_cooldown > 0) p->fire_cooldown--;
    if (p->invuln_timer > 0) p->invuln_timer--;
    if (p->muzzle_timer > 0) p->muzzle_timer--;
    if (p->coyote_timer > 0) p->coyote_timer--;
    if (p->jump_buffer > 0) p->jump_buffer--;

    /* 1. Horizontal Movement */
    p->vx = 0;
    if (kb_Data[7] & kb_Left) {
        p->vx = -MOVE_SPEED;
        p->facing = -1;
    }
    if (kb_Data[7] & kb_Right) {
        p->vx = MOVE_SPEED;
        p->facing = 1;
    }

    if (p->vx != 0 && p->on_ground) {
        p->anim_timer++;
    } else {
        p->anim_timer = 0;
    }

    p->x += p->vx + p->recoil_vx;

    if (p->recoil_vx > 0) {
        p->recoil_vx = (p->recoil_vx > 96) ? (p->recoil_vx - 96) : 0;
    } else if (p->recoil_vx < 0) {
        p->recoil_vx = (p->recoil_vx < -96) ? (p->recoil_vx + 96) : 0;
    }

    int16_t px = FROM_FP(p->x);
    if (px < 0) {
        p->x = 0;
    } else if (px + PLAYER_W > SCREEN_W) {
        p->x = TO_FP(SCREEN_W - PLAYER_W);
    }

    /* 2. Shooting */
    if (shoot_held) {
        fire_weapon(p, s);
    }

    /* 3. Jump Buffering, Coyote Time & Full-Height Double Jump */
    if (jump_pressed) {
        p->jump_buffer = 6;
    }

    if (p->jump_buffer > 0) {
        if (p->on_ground || p->coyote_timer > 0) {
            /* Ground / Coyote Jump */
            p->vy = JUMP_VEL;
            p->on_ground = false;
            p->coyote_timer = 0;
            p->jump_buffer = 0;
            p->jumps_left = 1;
            spawn_particles(p->x + TO_FP(6), p->y + TO_FP(PLAYER_H), 4, COL_TAN, COL_WHITE, 160);
        } else if (p->jumps_left > 0) {
            /* Mid-Air Double Jump (full height) */
            p->vy = JUMP_VEL;
            p->jump_buffer = 0;
            p->jumps_left--;
            spawn_particles(p->x + TO_FP(6), p->y + TO_FP(PLAYER_H), 6, COL_WHITE, COL_YELLOW, 220);
        }
    }

    /* Variable jump height: release early for a short hop */
    if (!jump_held && p->vy < -450) {
        p->vy >>= 1;
    }

    /* 4. Gravity (snappier descent) */
    p->vy += (p->vy > 0) ? (GRAVITY + 25) : GRAVITY;
    if (p->vy > MAX_FALL_SPEED) {
        p->vy = MAX_FALL_SPEED;
    }

    int16_t prev_bottom = FROM_FP(p->y) + PLAYER_H;
    p->y += p->vy;
    int16_t curr_x = FROM_FP(p->x);
    int16_t curr_y = FROM_FP(p->y);

    bool was_on_ground = p->on_ground;
    p->on_ground = false;

    /* 5. Platform Collision */
    for (uint8_t i = 0; i < NUM_PLATFORMS; i++) {
        const Platform *plat = &arena[i];

        if (plat->one_way && drop_pressed) {
            continue;
        }

        if (check_aabb(curr_x, curr_y, PLAYER_W, PLAYER_H,
                       plat->x, plat->y, plat->w, plat->h)) {
            if (p->vy >= 0 && prev_bottom <= plat->y + 4) {
                p->y = TO_FP(plat->y - PLAYER_H);
                p->vy = 0;
                p->on_ground = true;
                p->jumps_left = 2;
                curr_y = plat->y - PLAYER_H;
            } else if (!plat->one_way && p->vy < 0) {
                p->y = TO_FP(plat->y + plat->h);
                p->vy = 0;
                curr_y = plat->y + plat->h;
            }
        }
    }

    /* Start coyote timer if we just walked off a ledge */
    if (was_on_ground && !p->on_ground && p->vy >= 0) {
        p->coyote_timer = 6;
    }
}

static void render_scene(const Player *p, const GameSession *s, GameState state) {
    char hud_buf[42];
    int16_t sx = 0;
    int16_t sy = 0;

    if (s->shake_timer > 0) {
        sx = (int16_t)((next_rand() % (s->shake_mag * 2 + 1)) - s->shake_mag);
        sy = (int16_t)((next_rand() % (s->shake_mag * 2 + 1)) - s->shake_mag);
    }

    /* 1. Backdrop & Decorative Temple Pillars */
    gfx_FillScreen(COL_BG);
    gfx_SetColor(COL_DARK);
    gfx_FillRectangle(40 + sx, 16 + sy, 16, 208);
    gfx_FillRectangle(264 + sx, 16 + sy, 16, 208);

    /* 2. Solid Floor & One-Way Platforms */
    for (int16_t x = 0; x < SCREEN_W; x += 16) {
        gfx_Sprite(spr_brick, x + sx, 224 + sy);
    }
    for (uint8_t i = 1; i < NUM_PLATFORMS; i++) {
        for (int16_t x = arena[i].x; x < arena[i].x + arena[i].w; x += 16) {
            gfx_TransparentSprite(spr_plat, x + sx, arena[i].y + sy);
        }
    }

    /* 3. Weapon Crate */
    if (crate.active) {
        int16_t cx = FROM_FP(crate.x) + sx;
        int16_t cy = FROM_FP(crate.y) + sy;
        gfx_SetColor(COL_BROWN);
        gfx_FillRectangle(cx, cy, CRATE_W, CRATE_H);
        gfx_SetColor(COL_YELLOW);
        gfx_Rectangle(cx, cy, CRATE_W, CRATE_H);
        gfx_Line(cx, cy, cx + CRATE_W - 1, cy + CRATE_H - 1);
    }

    /* 4. Enemies */
    for (uint8_t i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *en = &enemies[i];
        if (!en->active) continue;

        int16_t ex = FROM_FP(en->x) + sx;
        int16_t ey = FROM_FP(en->y) + sy;

        if (en->hit_flash > 0) {
            gfx_SetColor(COL_WHITE);
            gfx_FillRectangle(ex, ey, ENEMY_W, ENEMY_H);
        } else {
            bool stride = (en->anim_timer & 8) != 0;
            gfx_sprite_t *e_spr = (en->facing == 1)
                ? (stride ? spr_enemy_r1 : spr_enemy_r0)
                : (stride ? spr_enemy_l1 : spr_enemy_l0);
            gfx_TransparentSprite(e_spr, ex - 2, ey);
        }

        if (en->hp < en->max_hp && en->max_hp > 0) {
            int16_t bar_w = (en->hp * ENEMY_W) / en->max_hp;
            gfx_SetColor(COL_RED);
            gfx_FillRectangle(ex, ey - 4, ENEMY_W, 2);
            gfx_SetColor(COL_GREEN);
            gfx_FillRectangle(ex, ey - 4, bar_w, 2);
        }
    }

    /* 5. Bullets & Rockets */
    for (uint8_t i = 0; i < MAX_BULLETS; i++) {
        if (bullets[i].active) {
            int16_t bx = FROM_FP(bullets[i].x) + sx;
            int16_t by = FROM_FP(bullets[i].y) + sy;
            if (bullets[i].explosive) {
                gfx_SetColor(COL_RED);
                gfx_FillRectangle(bx, by, 7, 4);
                gfx_SetColor(COL_YELLOW);
                gfx_FillRectangle(bx + 1, by + 1, 5, 2);
            } else {
                gfx_SetColor(COL_YELLOW);
                gfx_FillRectangle(bx, by, 4, 3);
            }
        }
    }

    /* 6. Particles */
    for (uint8_t i = 0; i < MAX_PARTICLES; i++) {
        if (particles[i].active) {
            gfx_SetColor(particles[i].color);
            gfx_FillRectangle(FROM_FP(particles[i].x) + sx,
                              FROM_FP(particles[i].y) + sy,
                              particles[i].size, particles[i].size);
        }
    }

    /* 7. Player + Muzzle Flash */
    if ((p->invuln_timer & 2) == 0) {
        int16_t px = FROM_FP(p->x) + sx;
        int16_t py = FROM_FP(p->y) + sy;
        bool stride = (p->anim_timer & 8) != 0;
        gfx_sprite_t *p_spr = (p->facing == 1)
            ? (stride ? spr_player_r1 : spr_player_r0)
            : (stride ? spr_player_l1 : spr_player_l0);
        gfx_TransparentSprite(p_spr, px - 2, py);

        if (p->muzzle_timer > 0) {
            gfx_SetColor(COL_YELLOW);
            int16_t fx = (p->facing == 1) ? (px + PLAYER_W + 1) : (px - 6);
            gfx_FillRectangle(fx, py + 6, 5, 4);
        }
    }

    /* 8. HUD */
    gfx_SetTextFGColor(COL_WHITE);
    sprintf(hud_buf, "HP:%d  WAVE:%u  SCORE:%u", p->hp, s->wave_num, s->score);
    gfx_PrintStringXY(hud_buf, 6, 6);

    if (p->weapon == WEAPON_PISTOL) {
        gfx_PrintStringXY("[PISTOL: INF]", 6, 17);
    } else if (p->weapon == WEAPON_SHOTGUN) {
        sprintf(hud_buf, "[SHOTGUN: %d]", p->ammo);
        gfx_PrintStringXY(hud_buf, 6, 17);
    } else if (p->weapon == WEAPON_MG) {
        sprintf(hud_buf, "[MACHINE GUN: %d]", p->ammo);
        gfx_PrintStringXY(hud_buf, 6, 17);
    } else {
        sprintf(hud_buf, "[ROCKET: %d]", p->ammo);
        gfx_PrintStringXY(hud_buf, 6, 17);
    }

    if (s->banner_timer > 0 && state == STATE_PLAYING) {
        gfx_SetTextFGColor(COL_YELLOW);
        gfx_PrintStringXY(s->banner_text, 120, 44);
    }

    /* 9. Title & Game Over Overlays */
    if (state == STATE_TITLE) {
        gfx_SetColor(COL_BG);
        gfx_FillRectangle(56, 74, 208, 86);
        gfx_SetColor(COL_YELLOW);
        gfx_Rectangle(56, 74, 208, 86);
        gfx_SetTextFGColor(COL_YELLOW);
        gfx_PrintStringXY("TEMPLE OF BOOM CE", 92, 86);
        gfx_SetTextFGColor(COL_WHITE);
        gfx_PrintStringXY("[2nd]: Jump (x2) [Alpha]: Fire", 64, 106);
        gfx_PrintStringXY("[Down+2nd]: Drop Platform", 72, 118);
        gfx_SetTextFGColor(COL_GREEN);
        gfx_PrintStringXY("Press [2nd] to Start!", 86, 140);
    } else if (state == STATE_GAMEOVER) {
        gfx_SetColor(COL_BG);
        gfx_FillRectangle(72, 84, 176, 68);
        gfx_SetColor(COL_RED);
        gfx_Rectangle(72, 84, 176, 68);
        gfx_SetTextFGColor(COL_RED);
        gfx_PrintStringXY("GAME OVER", 124, 94);
        gfx_SetTextFGColor(COL_WHITE);
        sprintf(hud_buf, "BEST SCORE: %u", s->high_score);
        gfx_PrintStringXY(hud_buf, 102, 112);
        gfx_SetTextFGColor(COL_GREEN);
        gfx_PrintStringXY("Press [2nd] to Retry", 92, 132);
    }
}

static void reset_game(Player *p, GameSession *s) {
    *p = (Player){
        .x = TO_FP(154),
        .y = TO_FP(80),
        .vx = 0,
        .vy = 0,
        .recoil_vx = 0,
        .hp = 100,
        .ammo = 0,
        .invuln_timer = 0,
        .anim_timer = 0,
        .muzzle_timer = 0,
        .coyote_timer = 0,
        .jump_buffer = 0,
        .jumps_left = 2,
        .on_ground = false,
        .facing = 1,
        .weapon = WEAPON_PISTOL,
        .fire_cooldown = 0
    };

    for (uint8_t i = 0; i < MAX_BULLETS; i++) bullets[i].active = false;
    for (uint8_t i = 0; i < MAX_ENEMIES; i++) enemies[i].active = false;
    for (uint8_t i = 0; i < MAX_PARTICLES; i++) particles[i].active = false;

    crate.active = false;
    crate.spawn_timer = 90;

    s->wave_num = 0;
    s->to_spawn = 0;
    s->spawn_timer = 0;
    s->wave_delay = 30;
    s->score = 0;
    s->shake_timer = 0;
    s->shake_mag = 0;
    s->banner_timer = 0;
}

int main(void) {
    Player player;
    GameSession session = { .high_score = 0 };
    GameState state = STATE_TITLE;
    bool prev_jump = false;

    rng_state ^= rtc_Time();
    reset_game(&player, &session);
    init_graphics();

    while (true) {
        kb_Scan();

        if (kb_Data[6] & kb_Clear) {
            break;
        }

        bool curr_jump = (kb_Data[1] & kb_2nd) || (kb_Data[7] & kb_Up);
        bool jump_pressed = curr_jump && !prev_jump;
        prev_jump = curr_jump;

        if (session.shake_timer > 0) session.shake_timer--;
        if (session.banner_timer > 0) session.banner_timer--;

        if (state == STATE_TITLE) {
            if (jump_pressed) {
                reset_game(&player, &session);
                state = STATE_PLAYING;
            }
        } else if (state == STATE_PLAYING) {
            bool drop_pressed = (kb_Data[7] & kb_Down) && jump_pressed;
            if (drop_pressed) {
                jump_pressed = false;
            }

            bool shoot_held = (kb_Data[2] & kb_Alpha);

            update_waves(&session);
            update_crate(&player, &session);
            update_player(&player, &session, jump_pressed, curr_jump, drop_pressed, shoot_held);
            update_bullets(&session);
            update_enemies(&player, &session);
            update_particles();

            if (player.hp <= 0) {
                if (session.score > session.high_score) {
                    session.high_score = session.score;
                }
                state = STATE_GAMEOVER;
            }
        } else if (state == STATE_GAMEOVER) {
            update_particles();
            if (jump_pressed) {
                reset_game(&player, &session);
                state = STATE_PLAYING;
            }
        }

        render_scene(&player, &session, state);
        gfx_SwapDraw();
    }

    gfx_End();
    return 0;
}