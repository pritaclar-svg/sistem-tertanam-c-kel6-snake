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
#define COL_HILITE 0xFC     /* kuning - bingkai ikon mode terpilih */
#define COL_OBST   0x92     /* [PENGEMBANGAN] abu-abu - rintangan */
#define COL_SPECIAL 0x03    /* [PENGEMBANGAN] biru - item pengubah rintangan */

#define ICON_W   28
#define ICON_H   16
#define ICON_A_X 24
#define ICON_B_X 66
#define ICON_C_X 108        /* [PENGEMBANGAN] ikon mode RINTANGAN */
#define ICON_Y   46
#define CRASH_FRAMES 20     /* lama spark sebelum ke layar game over */
#define COL_SPARK    0xFC   /* kuning */

/* [PENGEMBANGAN] Langkah 8 - rintangan di tengah arena (mode RINTANGAN).
   Diblokir per kolom penuh (bukan per-sel acak) supaya tiap kolom yang tidak
   terblokir selalu tembus dari atas ke bawah arena -> pola selalu bisa dilewati. */
#define OBST_X0 14
#define OBST_Y0 10
#define OBST_W  12
#define OBST_H  10

/* [PENGEMBANGAN] Langkah 8 - gambar ikon mode: style 0 dinding (utuh), 1 berlubang (tembus),
   2 rintangan (kotak kecil di tengah); semua diisi mini-ular biar temanya jelas */
static void draw_mode_icon(int x, int y, uint8_t style) {
    int my = y + ICON_H / 2 - 1;
    fb_frame(x, y, ICON_W, ICON_H, COL_WALL);
    if (style == 1) {
        fb_rect(x,            my, 1, 2, COL_BG);
        fb_rect(x + ICON_W-1, my, 1, 2, COL_BG);
    } else if (style == 2) {
        fb_rect(x + ICON_W/2 - 3, y + 3,          2, 2, COL_OBST);
        fb_rect(x + ICON_W/2 + 1, y + 3,          2, 2, COL_OBST);
        fb_rect(x + ICON_W/2 - 1, y + ICON_H - 5, 2, 2, COL_OBST);
    }
    for (int i = 0; i < 5; i++)
        fb_rect(x + 3 + i * 5, my, 2, 2, (i == 4) ? COL_HEAD : COL_SNAKE);
}

/* [PENGEMBANGAN] Langkah 8 - tambah ST_PAUSE untuk layar jeda (tombol P) */
typedef enum { ST_MENU, ST_PLAY, ST_PAUSE, ST_CRASH, ST_GAMEOVER } state_t;

/* [PENGEMBANGAN] Langkah 8 - 3 mode: dinding biasa, tanpa dinding, rintangan */
typedef enum { MODE_NORMAL, MODE_NOWALL, MODE_OBSTACLE, MODE_COUNT } mode_t;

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

    uint8_t mode;           /* [PENGEMBANGAN] Langkah 8 - mode_t: dinding / tanpa dinding / rintangan */
    uint8_t obst_phase;     /* [PENGEMBANGAN] Langkah 8 - pola rintangan aktif, ganti saat makan item khusus */
    uint8_t spec_x, spec_y; /* [PENGEMBANGAN] Langkah 8 - posisi item pengubah rintangan (mode rintangan) */

    /* [PENGEMBANGAN] Langkah 7 - Periferal timer: siklus terpakai game_update() */
    uint32_t upd_cycles_last;  /* siklus pada panggilan game_update() terakhir   */
    uint32_t upd_cycles_max;   /* siklus terbanyak yang pernah tercatat (laporan) */

    uint8_t  crash_x, crash_y;   /* [PENGEMBANGAN] - titik tabrakan buat spark */
    uint16_t crash_timer;
} game_t;

/* ---------- bantuan ---------- */

static uint8_t on_snake(const game_t *g, uint8_t x, uint8_t y) {
    for (uint8_t i = 0; i < g->len; i++)
        if (g->body_x[i] == x && g->body_y[i] == y) return 1;
    return 0;
}

/* [PENGEMBANGAN] Langkah 8 - rintangan hanya aktif di MODE_OBSTACLE, diblokir per kolom
   (col+phase) % 3 == 0, sehingga 2 dari 3 kolom selalu tembus dari atas ke bawah. */
static uint8_t is_obstacle(const game_t *g, uint8_t x, uint8_t y) {
    if (g->mode != MODE_OBSTACLE) return 0;
    if (x < OBST_X0 || x >= OBST_X0 + OBST_W || y < OBST_Y0 || y >= OBST_Y0 + OBST_H) return 0;
    uint8_t col = (uint8_t)(x - OBST_X0);
    return ((col + g->obst_phase) % 3) == 0;
}

static void spawn_food(game_t *g) {
    uint8_t x, y;
    do {
        x = rand16() % GRID_W;
        y = rand16() % GRID_H;
    } while (on_snake(g, x, y) || is_obstacle(g, x, y) ||
             (g->mode == MODE_OBSTACLE && x == g->spec_x && y == g->spec_y));
    g->food_x = x;
    g->food_y = y;
}

/* [PENGEMBANGAN] Langkah 8 - item pengubah rintangan (mode rintangan) */
static void spawn_special(game_t *g) {
    uint8_t x, y;
    do {
        x = rand16() % GRID_W;
        y = rand16() % GRID_H;
    } while (on_snake(g, x, y) || is_obstacle(g, x, y) ||
             (x == g->food_x && y == g->food_y));
    g->spec_x = x;
    g->spec_y = y;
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

    const char *t_snake = "SNAKE";
    fb_text_big((SCREEN_W - fb_text_width(t_snake, 2)) / 2, 1, t_snake, COL_TEXT, 2);

    const char *t_team = "KELOMPOK 6";
    fb_text((SCREEN_W - fb_text_width(t_team, 1)) / 2, 15, t_team, COL_TEXT);

    static const char *members[4] = {
        "MUHAMMAD ILHAM WICAKSONO 25090620022",
        "YUDA WASKITO 25090620025",
        "PRITA CLARISA 25090620028",
        "TEGAR FASIHUDDIN ANTORO 25090620030"
    };
    for (int i = 0; i < 4; i++)
        fb_text((SCREEN_W - fb_text_width(members[i], 1)) / 2, 22 + i * 6, members[i], COL_TEXT);

    /* [PENGEMBANGAN] Langkah 8 - selektor 3 mode ikon, pilih pakai A/D atau panah kiri/kanan */
    static const int icon_x[MODE_COUNT] = { ICON_A_X, ICON_B_X, ICON_C_X };
    draw_mode_icon(ICON_A_X, ICON_Y, 0);
    draw_mode_icon(ICON_B_X, ICON_Y, 1);
    draw_mode_icon(ICON_C_X, ICON_Y, 2);
    fb_frame(icon_x[g->mode] - 2, ICON_Y - 2, ICON_W + 4, ICON_H + 4, COL_HILITE);

    static const char *mode_names[MODE_COUNT] = {
        "MODE: DINDING", "MODE: TANPA DINDING", "MODE: RINTANGAN"
    };
    fb_text((SCREEN_W - fb_text_width(mode_names[g->mode], 1)) / 2, 64, mode_names[g->mode], COL_TEXT);

    const char *t_info = "A/D: PILIH   ENTER: MULAI";
    fb_text((SCREEN_W - fb_text_width(t_info, 1)) / 2, 73, t_info, COL_TEXT);

    fb_text(20, 84, "SKOR TERTINGGI:", COL_TEXT);
    fb_number(96, 84, g->high_score, COL_TEXT);
}

/* ---------- PLAY ---------- */

/* [PENGEMBANGAN] Langkah 8 - dipisah dari snake_reset supaya bisa dipanggil ulang
   tanpa reset skor (dipakai saat makan item khusus di mode rintangan) */
static void snake_place(game_t *g, uint8_t cx, uint8_t cy) {
    g->len = 3;
    for (uint8_t i = 0; i < g->len; i++) {
        g->body_x[i] = cx - i;
        g->body_y[i] = cy;
    }
    g->dx = 1; g->dy = 0;
    g->next_dx = 1; g->next_dy = 0;
    g->move_timer = 0;
}

static void snake_reset(game_t *g) {
    g->score1 = 0;
    if (g->mode == MODE_OBSTACLE) {
        /* [PENGEMBANGAN] Langkah 8 - mode rintangan: pola baru + titik aman di luar kotak rintangan */
        g->obst_phase = (uint8_t)(rand16() % 3);
        snake_place(g, 6, GRID_H / 2);
        spawn_special(g);
        spawn_food(g);
    } else {
        snake_place(g, GRID_W / 2, GRID_H / 2);
        spawn_food(g);
    }
}

static void draw_play_full(const game_t *g) {
    fb_clear(COL_BG);
    fb_frame(0, 0, GRID_W * CELL, GRID_H * CELL, COL_WALL);
    if (g->mode == MODE_OBSTACLE) {   /* [PENGEMBANGAN] Langkah 8 */
        for (uint8_t y = OBST_Y0; y < OBST_Y0 + OBST_H; y++)
            for (uint8_t x = OBST_X0; x < OBST_X0 + OBST_W; x++)
                if (is_obstacle(g, x, y)) draw_cell(x, y, COL_OBST);
        draw_cell(g->spec_x, g->spec_y, COL_SPECIAL);
    }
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

    /* [PENGEMBANGAN] Langkah 8 - mode tanpa dinding: tembus ke sisi seberang.
       Mode normal/rintangan: kena tepi -> ST_CRASH (spark) dulu, baru ke game over. */
    if (newx < 0 || newx >= GRID_W || newy < 0 || newy >= GRID_H) {
        if (g->mode == MODE_NOWALL) {
            newx = (newx + GRID_W) % GRID_W;
            newy = (newy + GRID_H) % GRID_H;
        } else {
            g->crash_x = (uint8_t)(newx < 0 ? 0 : (newx >= GRID_W ? GRID_W - 1 : newx));
            g->crash_y = (uint8_t)(newy < 0 ? 0 : (newy >= GRID_H ? GRID_H - 1 : newy));
            g->crash_timer = CRASH_FRAMES;
            g->state = ST_CRASH; g->entered = 0; return;
        }
    }
    if (on_snake(g, (uint8_t)newx, (uint8_t)newy) ||
        is_obstacle(g, (uint8_t)newx, (uint8_t)newy)) {   /* [PENGEMBANGAN] Langkah 8 - tabrak rintangan */
        g->crash_x = (uint8_t)newx;
        g->crash_y = (uint8_t)newy;
        g->crash_timer = CRASH_FRAMES;
        g->state = ST_CRASH; g->entered = 0; return;
    }

    uint8_t ate = (newx == g->food_x && newy == g->food_y);
    uint8_t ate_special = (g->mode == MODE_OBSTACLE && newx == g->spec_x && newy == g->spec_y); /* [PENGEMBANGAN] Langkah 8 */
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

    /* [PENGEMBANGAN] Langkah 8 - fitur bonus mode rintangan: makan item khusus ->
       pola rintangan ganti, tubuh ular reset ke titik aman, skor TIDAK direset */
    if (ate_special) {
        g->obst_phase = (uint8_t)(rand16() % 3);
        snake_place(g, 6, GRID_H / 2);
        spawn_special(g);
        spawn_food(g);
        draw_play_full(g);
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

/* [PENGEMBANGAN] - percikan kuning di titik tabrakan, dipegang beberapa frame */
static void draw_crash(const game_t *g) {
    int cx = g->crash_x * CELL + CELL / 2;
    int cy = g->crash_y * CELL + CELL / 2;
    fb_pixel(cx,     cy,     COL_SPARK);
    fb_pixel(cx - 3, cy - 3, COL_SPARK);
    fb_pixel(cx + 3, cy - 3, COL_SPARK);
    fb_pixel(cx - 3, cy + 3, COL_SPARK);
    fb_pixel(cx + 3, cy + 3, COL_SPARK);
    fb_pixel(cx - 4, cy,     COL_SPARK);
    fb_pixel(cx + 4, cy,     COL_SPARK);
    fb_pixel(cx,     cy - 4, COL_SPARK);
    fb_pixel(cx,     cy + 4, COL_SPARK);
}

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
    g->mode = MODE_NORMAL;   /* [PENGEMBANGAN] Langkah 8 - default: dinding aktif */
    g->obst_phase = 0;
    g->spec_x = 0; g->spec_y = 0;
    g->upd_cycles_last = 0;
    g->upd_cycles_max = 0;
    g->crash_x = 0; g->crash_y = 0; g->crash_timer = 0;
}

static void game_input(game_t *g) {
    if (g->state == ST_PLAY) game_play_input(g);
}

static void game_update(game_t *g) {
    switch (g->state) {
    case ST_MENU:
        if (!g->entered) { draw_menu(g); g->entered = 1; }
        if (key_pressed(KEY_LEFT) || key_pressed(KEY_A)) {
            if (g->mode > 0) { g->mode--; draw_menu(g); }   /* [PENGEMBANGAN] Langkah 8 - geser ke mode sebelumnya */
        }
        if (key_pressed(KEY_RIGHT) || key_pressed(KEY_D)) {
            if (g->mode < MODE_COUNT - 1) { g->mode++; draw_menu(g); }  /* [PENGEMBANGAN] Langkah 8 - geser ke mode berikutnya */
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
    case ST_CRASH:
        if (!g->entered) { draw_crash(g); g->entered = 1; }
        if (g->crash_timer > 0) g->crash_timer--;
        else { g->state = ST_GAMEOVER; g->entered = 0; }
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
