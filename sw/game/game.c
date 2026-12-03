#include "hal.h"
#include <stdint.h>

#define CELL       4
#define GRID_W     40
#define GRID_H     30
#define MAX_LEN    (GRID_W * GRID_H)
#define MOVE_EVERY 8        /* << UBAH: makin kecil makin cepat ularnya */

#define COL_BG     0x00
#define COL_SNAKE  0x1C     /* << UBAH warna badan ular kalau mau beda */
#define COL_HEAD   0x3D     /* << UBAH warna kepala ular */
#define COL_FOOD   0xE0
#define COL_WALL   0xFF
#define COL_TEXT   0xFF

/* [PENGEMBANGAN] Langkah 8 - tambah ST_PAUSE untuk layar jeda (tombol P) */
typedef enum { ST_MENU, ST_PLAY, ST_PAUSE, ST_GAMEOVER } state_t;

typedef struct {
    state_t state;
    int score1, score2;

    uint8_t body_x[MAX_LEN];
    uint8_t body_y[MAX_LEN];
    uint8_t len;
    int8_t  dx, dy;
    int8_t  next_dx, next_dy;
    uint8_t food_x, food_y;
    uint16_t move_timer;
    uint8_t entered;    /* flag: layar baru dimasuki, gambar sekali saja */

    /* [PENGEMBANGAN] Langkah 8 - fitur bonus Snake (Bagian G.2):
       skor tertinggi bertahan selama board menyala (tidak direset tiap game baru) */
    uint8_t high_score;
    uint8_t no_walls;   /* [PENGEMBANGAN] Langkah 8 - fitur bonus: mode tanpa dinding (tembus ke sisi seberang) */

    /* [PENGEMBANGAN] Langkah 7 - Periferal timer: siklus terpakai game_update() */
    uint32_t upd_cycles_last;  /* siklus pada panggilan game_update() terakhir   */
    uint32_t upd_cycles_max;   /* siklus terbanyak yang pernah tercatat (laporan) */
} game_t;

/* ---------- bantuan ---------- */

static uint8_t on_snake(const game_t *g, uint8_t x, uint8_t y) {
    for (uint8_t i = 0; i < g->len; i++)
        if (g->body_x[i] == x && g->body_y[i] == y) return 1;
    return 0;
}

static void spawn_food(game_t *g) {
    uint8_t x, y;
    do {
        x = rand16() % GRID_W;
        y = rand16() % GRID_H;
    } while (on_snake(g, x, y));
    g->food_x = x;
    g->food_y = y;
}

static void draw_cell(uint8_t gx, uint8_t gy, uint8_t color) {
    fb_rect(gx * CELL, gy * CELL, CELL, CELL, color);
}

/* [PENGEMBANGAN] Langkah 8 - fitur bonus Snake (Bagian G.2):
   "level kecepatan naik seiring skor". Setiap 5 poin, jeda antar gerak
   dikurangi 1 frame, dengan batas bawah supaya ular tetap bisa dikendalikan. */
static uint8_t move_every_for_score(int score) {
    int e = MOVE_EVERY - (score / 5);
    if (e < 3) e = 3;
    return (uint8_t)e;
}

/* ---------- MENU ---------- */

static void draw_menu(const game_t *g) {
    fb_clear(COL_BG);
    fb_text_big(20, 30, "SNAKE", COL_TEXT, 2);
    fb_text(10, 70, "KELOMPOK 6 - SISTEM TERTANAM", COL_TEXT); /* << UBAH: nama kelompok/anggota */
    fb_text(14, 90, "WASD / PANAH UNTUK GERAK", COL_TEXT);
    fb_text(10, 100, "TEKAN ENTER UNTUK MULAI", COL_TEXT);
    /* [PENGEMBANGAN] Langkah 8 - fitur bonus: skor tertinggi selama board menyala */
    fb_text(10, 111, "SKOR TERTINGGI:", COL_TEXT);
    fb_number(96, 111, g->high_score, COL_TEXT);

    /* [PENGEMBANGAN] Langkah 8 - fitur bonus: mode tanpa dinding */
    fb_text(10, 80, g->no_walls ? "MODE: TANPA DINDING (M)" : "MODE: NORMAL (M)", COL_TEXT);
}

/* ---------- PLAY ---------- */

static void snake_reset(game_t *g) {
    g->len = 3;
    uint8_t cx = GRID_W / 2, cy = GRID_H / 2;
    for (uint8_t i = 0; i < g->len; i++) {
        g->body_x[i] = cx - i;
        g->body_y[i] = cy;
    }
    g->dx = 1; g->dy = 0;
    g->next_dx = 1; g->next_dy = 0;
    g->move_timer = 0;
    g->score1 = 0;
    spawn_food(g);
}

static void draw_play_full(const game_t *g) {
    fb_clear(COL_BG);
    fb_frame(0, 0, GRID_W * CELL, GRID_H * CELL, COL_WALL);
    for (uint8_t i = 0; i < g->len; i++)
        draw_cell(g->body_x[i], g->body_y[i], (i == 0) ? COL_HEAD : COL_SNAKE);
    draw_cell(g->food_x, g->food_y, COL_FOOD);
    score_show(g->score1, 0);
}

static void game_play_input(game_t *g) {
    if ((key_down(KEY_UP) || key_down(KEY_W)) && g->dy == 0)        { g->next_dx = 0; g->next_dy = -1; }
    else if ((key_down(KEY_DOWN) || key_down(KEY_S)) && g->dy == 0) { g->next_dx = 0; g->next_dy = 1; }
    else if ((key_down(KEY_LEFT) || key_down(KEY_A)) && g->dx == 0) { g->next_dx = -1; g->next_dy = 0; }
    else if ((key_down(KEY_RIGHT) || key_down(KEY_D)) && g->dx == 0){ g->next_dx = 1; g->next_dy = 0; }
}

static void game_play_update(game_t *g) {
    g->move_timer++;
    if (g->move_timer < move_every_for_score(g->score1)) return;   /* [PENGEMBANGAN] Langkah 8 */
    g->move_timer = 0;

    g->dx = g->next_dx;
    g->dy = g->next_dy;

    int newx = (int)g->body_x[0] + g->dx;
    int newy = (int)g->body_y[0] + g->dy;

    if (newx < 0 || newx >= GRID_W || newy < 0 || newy >= GRID_H) {
        if (g->no_walls) {                        /* [PENGEMBANGAN] Langkah 8 - tembus ke sisi seberang */
            newx = (newx + GRID_W) % GRID_W;
            newy = (newy + GRID_H) % GRID_H;
        } else {
            g->state = ST_GAMEOVER; g->entered = 0; return;
        }
    }
    if (on_snake(g, (uint8_t)newx, (uint8_t)newy)) {
        g->state = ST_GAMEOVER; g->entered = 0; return;
    }

    uint8_t ate = (newx == g->food_x && newy == g->food_y);
    uint8_t old_tail_x = g->body_x[g->len - 1];
    uint8_t old_tail_y = g->body_y[g->len - 1];

    if (ate && g->len < MAX_LEN) g->len++;

    for (uint8_t i = g->len - 1; i > 0; i--) {
        g->body_x[i] = g->body_x[i - 1];
        g->body_y[i] = g->body_y[i - 1];
    }
    g->body_x[0] = (uint8_t)newx;
    g->body_y[0] = (uint8_t)newy;

    if (!ate) draw_cell(old_tail_x, old_tail_y, COL_BG);
    draw_cell(g->body_x[1], g->body_y[1], COL_SNAKE);
    draw_cell(g->body_x[0], g->body_y[0], COL_HEAD);

    if (ate) {
        g->score1++;
        if (g->score1 > 99) g->score1 = 99;
        if (g->score1 > g->high_score) g->high_score = (uint8_t)g->score1;  /* [PENGEMBANGAN] Langkah 8 */
        score_show(g->score1, 0);
        spawn_food(g);
        draw_cell(g->food_x, g->food_y, COL_FOOD);
    }
}

/* ---------- JEDA ---------- */
/* [PENGEMBANGAN] Langkah 8 - layar jeda (Bagian G.4). Hanya menggambar kotak
   di tengah tanpa fb_clear(), supaya papan permainan di belakangnya tidak
   hilang; saat dilanjutkan, draw_play_full() yang menggambar ulang semuanya. */
static void draw_pause(const game_t *g) {
    (void)g;
    fb_rect(36, 48, 88, 26, COL_BG);
    fb_frame(36, 48, 88, 26, COL_WALL);
    fb_text_big(48, 53, "JEDA", COL_TEXT, 2);
    fb_text(40, 66, "TEKAN P LAGI", COL_TEXT);
}

/* ---------- GAME OVER ---------- */

static void draw_gameover(const game_t *g) {
    fb_clear(COL_BG);
    fb_text_big(20, 30, "GAME OVER", COL_TEXT, 2);
    fb_text(20, 55, "SKOR:", COL_TEXT);
    fb_number(60, 55, g->score1, COL_TEXT);
    fb_text(20, 65, "TERTINGGI:", COL_TEXT);        /* [PENGEMBANGAN] Langkah 8 */
    fb_number(84, 65, g->high_score, COL_TEXT);
    fb_text(6, 90, "TEKAN ENTER UNTUK ULANG", COL_TEXT);
}

/* ================== 4 fungsi wajib ================== */

static void game_init(game_t *g) {
    g->state = ST_MENU;
    g->score1 = 0;
    g->score2 = 0;
    g->entered = 0;
    g->high_score = 0;   /* [PENGEMBANGAN] Langkah 8 - reset sekali saat boot saja */
    g->no_walls = 0;   /* [PENGEMBANGAN] Langkah 8 - default: dinding aktif */
    g->upd_cycles_last = 0;
    g->upd_cycles_max = 0;
}

static void game_input(game_t *g) {
    if (g->state == ST_PLAY) game_play_input(g);
}

static void game_update(game_t *g) {
    switch (g->state) {
    case ST_MENU:
        if (!g->entered) { draw_menu(g); g->entered = 1; }
        if (key_pressed(KEY_M)) {                 /* [PENGEMBANGAN] Langkah 8 - ganti mode */
            g->no_walls = !g->no_walls;
            draw_menu(g);
        }
        if (key_pressed(KEY_ENTER) || key_pressed(KEY_SPACE)) {
            snake_reset(g);
            g->state = ST_PLAY;
            g->entered = 0;
        }
        break;
    case ST_PLAY:
        if (!g->entered) { draw_play_full(g); g->entered = 1; }
        if (key_pressed(KEY_P)) {                 /* [PENGEMBANGAN] Langkah 8 - jeda */
            g->state = ST_PAUSE;
            g->entered = 0;
            break;
        }
        game_play_update(g);
        break;
    case ST_PAUSE:                                /* [PENGEMBANGAN] Langkah 8 */
        if (!g->entered) { draw_pause(g); g->entered = 1; }
        if (key_pressed(KEY_P)) {
            g->state = ST_PLAY;
            g->entered = 0;                        /* draw_play_full() gambar ulang semuanya */
        }
        break;
    case ST_GAMEOVER:
        if (!g->entered) { draw_gameover(g); g->entered = 1; }
        if (key_pressed(KEY_ENTER) || key_pressed(KEY_SPACE)) {
            g->state = ST_MENU;
            g->entered = 0;
        }
        break;
    }
}

static void game_draw(const game_t *g) {
    (void)g;
    /* Semua gambar dilakukan langsung di game_update() di atas,
       supaya tahu kapan ekor dihapus / makanan baru muncul
       tanpa perlu fb_clear() setiap frame. */
}

int main(void) {
    static game_t g;
    hal_init();
    game_init(&g);
    for (;;) {
        wait_vsync();
        game_input(&g);

        /* [PENGEMBANGAN] Langkah 7 - ukur lama eksekusi game_update() dengan
         * periferal timer (siklus 32 bit). Pengurangan tak bertanda tetap
         * benar walau timer_cycles() sempat overflow di antara t0 dan t1. */
        uint32_t t0 = timer_cycles();
        game_update(&g);
        uint32_t t1 = timer_cycles();
        g.upd_cycles_last = t1 - t0;
        if (g.upd_cycles_last > g.upd_cycles_max)
            g.upd_cycles_max = g.upd_cycles_last;

        game_draw(&g);

        /* SW0 dinaikkan = 7-segment menampilkan siklus terbanyak (heksa),
           SW0 diturunkan = kembali ke tampilan skor seperti biasa. */
        if (sw_read() & 0x0001)
            seg7_hex((uint16_t)g.upd_cycles_max);
        else
            score_show(g.score1, g.score2);
    }
    return 0;
}
