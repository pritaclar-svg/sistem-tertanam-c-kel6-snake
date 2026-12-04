#include "hal.h"
#include <stdint.h>

#define CELL       4
/* [UI] Arena 39x27 sel (156x108 piksel). Sisa layar dipakai baris HUD di atas
   dan bingkai 1 piksel di luar sel, supaya ular tidak pernah menimpa bingkai. */
#define GRID_W     39
#define GRID_H     27
#define ARENA_X    2        /* piksel kiri sel (0,0)  */
#define ARENA_Y    10       /* piksel atas sel (0,0)  */
#define HUD_Y      2        /* baris teks HUD         */
#define MAX_LEN    (GRID_W * GRID_H)
#define MOVE_EVERY 8        /* << UBAH: makin kecil makin cepat ularnya */

#define COL_BG     0x00
#define COL_SNAKE  0x1C     /* << UBAH warna badan ular kalau mau beda */
#define COL_HEAD   0x3D     /* << UBAH warna kepala ular */
#define COL_EYE    0x00
#define COL_FOOD   0xE0
#define COL_STEM   0x14     /* [UI] tangkai apel, hijau tua */
#define COL_WALL   0xFF
#define COL_TEXT   0xFF
#define COL_DIM    0x92     /* [UI] teks keterangan, abu-abu */
#define COL_LINE   0x49     /* [UI] garis pemisah, abu-abu gelap */
#define COL_ACCENT 0xFC     /* [UI] angka & sorotan, kuning */
#define COL_MODE   0x1F     /* [UI] nama mode di HUD, cyan */
#define COL_SHADOW 0x0C     /* [UI] bayangan judul, hijau tua */
#define COL_PANEL  0x01     /* [UI] latar kotak jeda / game over, biru tua */
#define COL_DANGER 0xE0     /* [UI] merah - game over, kepala saat tabrakan */
#define COL_HILITE 0xFC     /* kuning - bingkai ikon mode terpilih */
#define COL_OBST   0x92     /* [PENGEMBANGAN] abu-abu - rintangan */
#define COL_OBST_D 0x49     /* [UI] sisi gelap rintangan (efek timbul) */
#define COL_SPECIAL 0x03    /* [PENGEMBANGAN] biru - item pengubah rintangan */

/* [UI] ikon mode = arena mini 10x6 sel memakai sprite yang sama dengan game:
   bingkai 1 px + jarak 1 px + 10x6 sel 4 px -> 44x28 piksel */
#define ICON_W   44
#define ICON_H   28
#define ICON_A_X 6
#define ICON_B_X 58
#define ICON_C_X 110        /* [PENGEMBANGAN] ikon mode RINTANGAN */
#define ICON_Y   54
#define MENU_HI_Y    96     /* [UI] baris skor tertinggi di menu */
#define MENU_ENTER_Y 105    /* [UI] baris "TEKAN ENTER" (berkedip) */
#define MENU_HINT_Y  113    /* [UI] baris petunjuk tombol */
#define CRASH_FRAMES 20     /* lama spark sebelum ke layar game over */
#define COL_SPARK    0xFC   /* kuning */

/* [PENGEMBANGAN] Langkah 8 - rintangan di tengah arena (mode RINTANGAN).
   Diblokir per kolom penuh (bukan per-sel acak) supaya tiap kolom yang tidak
   terblokir selalu tembus dari atas ke bawah arena -> pola selalu bisa dilewati. */
#define OBST_X0 14
#define OBST_Y0 9
#define OBST_W  12
#define OBST_H  10

#define PX(gx) (ARENA_X + (gx) * CELL)
#define PY(gy) (ARENA_Y + (gy) * CELL)

/* [PENGEMBANGAN] Langkah 8 - tambah ST_PAUSE untuk layar jeda (tombol P) */
typedef enum { ST_MENU, ST_PLAY, ST_PAUSE, ST_CRASH, ST_GAMEOVER } state_t;

/* [PENGEMBANGAN] Langkah 8 - 3 mode: dinding biasa, tanpa dinding, rintangan */
typedef enum { MODE_NORMAL, MODE_NOWALL, MODE_OBSTACLE, MODE_COUNT } mode_t;

static const char *const mode_names[MODE_COUNT] = { "DINDING", "TEMBUS", "RINTANGAN" };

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
    uint8_t start_high;     /* [UI] rekor saat game dimulai, untuk tulisan REKOR BARU */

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

/* [PENGEMBANGAN] Langkah 8 - fitur bonus Snake (Bagian G.2):
   "level kecepatan naik seiring skor". Setiap 5 poin, jeda antar gerak
   dikurangi 1 frame, dengan batas bawah supaya ular tetap bisa dikendalikan. */
static uint8_t move_every_for_score(int score) {
    int e = MOVE_EVERY - (score / 5);
    if (e < 3) e = 3;
    return (uint8_t)e;
}

/* [UI] level 1..6 untuk HUD, mengikuti kecepatan di atas */
static int level_for_score(int score) {
    return 1 + MOVE_EVERY - move_every_for_score(score);
}

/* ---------- gambar: sprite 4x4 ---------- */
/* [UI] Semua sprite memakai koordinat piksel, jadi bisa dipakai di arena
   (lewat PX/PY) maupun sebagai hiasan di menu. */

static const uint8_t SPR_ROUND[4] = { 0x60, 0xF0, 0xF0, 0x60 };   /* kotak sudut bulat */

static void spr_round(int px, int py, uint8_t c) {
    fb_rect(px, py, CELL, CELL, COL_BG);
    fb_sprite(px, py, SPR_ROUND, CELL, CELL, c);
}

/* kepala: kotak penuh + 2 mata di sisi depan sesuai arah gerak */
static void spr_head(int px, int py, int dx, int dy, uint8_t c) {
    fb_rect(px, py, CELL, CELL, c);
    if (dx != 0) {
        int ex = (dx > 0) ? 2 : 1;
        fb_pixel(px + ex, py,     COL_EYE);
        fb_pixel(px + ex, py + 3, COL_EYE);
    } else {
        int ey = (dy > 0) ? 2 : 1;
        fb_pixel(px,     py + ey, COL_EYE);
        fb_pixel(px + 3, py + ey, COL_EYE);
    }
}

static void spr_apple(int px, int py) {
    spr_round(px, py, COL_FOOD);
    fb_pixel(px + 2, py, COL_STEM);
}

static void spr_gem(int px, int py) {
    spr_round(px, py, COL_SPECIAL);
    fb_pixel(px + 1, py + 1, COL_TEXT);   /* kilau */
}

static void spr_block(int px, int py) {
    fb_rect(px, py, CELL, CELL, COL_OBST);
    fb_rect(px + 3, py, 1, CELL, COL_OBST_D);
    fb_rect(px, py + 3, CELL, 1, COL_OBST_D);
}

static void draw_cell(uint8_t gx, uint8_t gy, uint8_t color) {
    fb_rect(PX(gx), PY(gy), CELL, CELL, color);
}

static void draw_head(const game_t *g, uint8_t c) {
    spr_head(PX(g->body_x[0]), PY(g->body_y[0]), g->dx, g->dy, c);
}

/* ---------- gambar: teks ---------- */

static void text_center(int y, const char *s, uint8_t c) {
    fb_text((SCREEN_W - fb_text_width(s, 1)) / 2, y, s, c);
}

static int number_width(int n) {           /* skor selalu 0..99 */
    return (n >= 10) ? 7 : 3;
}

/* [UI] teks berkedip ~1 Hz. Hanya menulis framebuffer saat fasenya berganti,
   bukan tiap frame, supaya tidak membebani game_update(). */
static void blink_center(int y, const char *s, uint8_t c, uint8_t bg) {
    uint32_t f = frame_count();
    if ((f & 31) != 0) return;
    int w = fb_text_width(s, 1);
    int x = (SCREEN_W - w) / 2;
    if (f & 32) fb_rect(x, y, w, 5, bg);
    else        fb_text(x, y, s, c);
}

/* [UI] kotak dialog di atas papan permainan (tanpa fb_clear) */
static void draw_panel(int x, int y, int w, int h, uint8_t border) {
    fb_rect(x, y, w, h, COL_PANEL);
    fb_frame(x, y, w, h, border);
    fb_frame(x + 2, y + 2, w - 4, h - 4, COL_LINE);
}

/* ---------- MENU ---------- */

/* [UI] bingkai putus-putus: dipakai arena mode TEMBUS dan ikonnya */
static void fb_frame_dashed(int x0, int y0, int w, int h, uint8_t c) {
    for (int x = x0; x < x0 + w; x += 4) {
        fb_rect(x, y0,         2, 1, c);
        fb_rect(x, y0 + h - 1, 2, 1, c);
    }
    for (int y = y0; y < y0 + h; y += 4) {
        fb_rect(x0,         y, 1, 2, c);
        fb_rect(x0 + w - 1, y, 1, 2, c);
    }
}

/* [PENGEMBANGAN] Langkah 8 - [UI] ikon mode berupa cuplikan arena sungguhan:
   DINDING   : bingkai putih utuh, ular menuju apel
   TEMBUS    : bingkai putus-putus, ular keluar di kanan & muncul lagi di kiri
   RINTANGAN : bingkai putih, kolom rintangan, permata biru, ular berbelok */
static void draw_mode_icon(int x, int y, uint8_t style) {
#define IX(c) (x + 2 + (c) * CELL)
#define IY(r) (y + 2 + (r) * CELL)
    if (style == MODE_NOWALL) fb_frame_dashed(x, y, ICON_W, ICON_H, COL_DIM);
    else                      fb_frame(x, y, ICON_W, ICON_H, COL_WALL);

    if (style == MODE_NORMAL) {
        for (int c = 1; c <= 4; c++) spr_round(IX(c), IY(3), COL_SNAKE);
        spr_head(IX(5), IY(3), 1, 0, COL_HEAD);
        spr_apple(IX(8), IY(1));
    } else if (style == MODE_NOWALL) {
        spr_round(IX(8), IY(2), COL_SNAKE);
        spr_round(IX(9), IY(2), COL_SNAKE);
        spr_round(IX(0), IY(2), COL_SNAKE);
        spr_head(IX(1), IY(2), 1, 0, COL_HEAD);
        spr_apple(IX(5), IY(4));
    } else {
        for (int r = 1; r <= 4; r++) {
            spr_block(IX(4), IY(r));
            spr_block(IX(7), IY(r));
        }
        for (int c = 0; c <= 2; c++) spr_round(IX(c), IY(4), COL_SNAKE);
        spr_head(IX(2), IY(3), 0, -1, COL_HEAD);
        spr_gem(IX(5), IY(1));
        spr_apple(IX(9), IY(4));
    }
#undef IX
#undef IY
}

/* [UI] bagian pemilih mode saja, digambar ulang saat A/D ditekan
   (tanpa fb_clear seluruh layar, jadi menu tidak berkedip) */
static void draw_menu_modes(const game_t *g) {
    static const int icon_x[MODE_COUNT] = { ICON_A_X, ICON_B_X, ICON_C_X };
    fb_rect(0, ICON_Y - 2, SCREEN_W, ICON_H + 11, COL_BG);
    for (int i = 0; i < MODE_COUNT; i++) {
        draw_mode_icon(icon_x[i], ICON_Y, (uint8_t)i);
        int w = fb_text_width(mode_names[i], 1);
        fb_text(icon_x[i] + (ICON_W - w) / 2, ICON_Y + ICON_H + 4, mode_names[i],
                (i == g->mode) ? COL_ACCENT : COL_DIM);
    }
    fb_frame(icon_x[g->mode] - 2, ICON_Y - 2, ICON_W + 4, ICON_H + 4, COL_HILITE);
}

static void draw_menu(const game_t *g) {
    fb_clear(COL_BG);

    /* judul dengan bayangan + hiasan ular mengejar apel */
    const char *t_snake = "SNAKE";
    int tx = (SCREEN_W - fb_text_width(t_snake, 3)) / 2;
    fb_text_big(tx + 1, 3, t_snake, COL_SHADOW, 3);
    fb_text_big(tx,     2, t_snake, COL_SNAKE, 3);
    for (int i = 0; i < 4; i++) spr_round(20 + i * 5, 8, COL_SNAKE);
    spr_head(40, 8, 1, 0, COL_HEAD);
    spr_apple(SCREEN_W - 26, 8);

    text_center(19, "KELOMPOK 6 - KELAS C", COL_ACCENT);

    static const char *const names[4] = {
        "MUHAMMAD ILHAM WICAKSONO", "YUDA WASKITO",
        "PRITA CLARISA", "TEGAR FASIHUDDIN ANTORO"
    };
    static const char *const nims[4] = {
        "25090620022", "25090620025", "25090620028", "25090620030"
    };
    for (int i = 0; i < 4; i++) {
        int wn = fb_text_width(names[i], 1);
        int x  = (SCREEN_W - (wn + 4 + fb_text_width(nims[i], 1))) / 2;
        fb_text(x, 26 + i * 6, names[i], COL_TEXT);
        fb_text(x + wn + 4, 26 + i * 6, nims[i], COL_DIM);
    }

    /* [PENGEMBANGAN] Langkah 8 - selektor 3 mode ikon, pilih pakai A/D atau panah kiri/kanan */
    draw_menu_modes(g);

    const char *t_hi = "SKOR TERTINGGI";
    int wl = fb_text_width(t_hi, 1);
    int hx = (SCREEN_W - (wl + 4 + number_width(g->high_score))) / 2;
    fb_text(hx, MENU_HI_Y, t_hi, COL_DIM);
    fb_number(hx + wl + 4, MENU_HI_Y, g->high_score, COL_ACCENT);

    text_center(MENU_ENTER_Y, "TEKAN ENTER UNTUK MULAI", COL_TEXT);
    text_center(MENU_HINT_Y, "A/D PILIH   WASD GERAK   P JEDA", COL_DIM);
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
    g->start_high = g->high_score;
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

/* [UI] HUD: label digambar sekali, angka digambar ulang saat skor berubah */
static void draw_hud_labels(const game_t *g) {
    fb_text(2,  HUD_Y, "SKOR", COL_DIM);
    fb_text(44, HUD_Y, "HI",   COL_DIM);
    fb_text(72, HUD_Y, "LV",   COL_DIM);
    const char *m = mode_names[g->mode];
    fb_text(SCREEN_W - 2 - fb_text_width(m, 1), HUD_Y, m, COL_MODE);
}

static void draw_hud_values(const game_t *g) {
    fb_rect(20, HUD_Y, 8, 5, COL_BG);
    fb_number(20, HUD_Y, g->score1, COL_ACCENT);
    fb_rect(54, HUD_Y, 8, 5, COL_BG);
    fb_number(54, HUD_Y, g->high_score, COL_ACCENT);
    fb_rect(82, HUD_Y, 3, 5, COL_BG);
    fb_number(82, HUD_Y, level_for_score(g->score1), COL_ACCENT);
}

/* [UI] bingkai arena: utuh (putih) bila dinding mematikan,
   putus-putus abu-abu di mode TEMBUS karena tepinya bisa dilewati */
static void draw_border(const game_t *g) {
    int x0 = ARENA_X - 1, y0 = ARENA_Y - 1;
    int w = GRID_W * CELL + 2, h = GRID_H * CELL + 2;
    if (g->mode == MODE_NOWALL) fb_frame_dashed(x0, y0, w, h, COL_DIM);
    else                        fb_frame(x0, y0, w, h, COL_WALL);
}

static void draw_play_full(const game_t *g) {
    fb_clear(COL_BG);
    draw_hud_labels(g);
    draw_hud_values(g);
    draw_border(g);
    if (g->mode == MODE_OBSTACLE) {   /* [PENGEMBANGAN] Langkah 8 */
        for (uint8_t y = OBST_Y0; y < OBST_Y0 + OBST_H; y++)
            for (uint8_t x = OBST_X0; x < OBST_X0 + OBST_W; x++)
                if (is_obstacle(g, x, y)) spr_block(PX(x), PY(y));
        spr_gem(PX(g->spec_x), PY(g->spec_y));
    }
    for (uint8_t i = 1; i < g->len; i++)
        spr_round(PX(g->body_x[i]), PY(g->body_y[i]), COL_SNAKE);
    draw_head(g, COL_HEAD);
    spr_apple(PX(g->food_x), PY(g->food_y));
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
    spr_round(PX(g->body_x[1]), PY(g->body_y[1]), COL_SNAKE);
    draw_head(g, COL_HEAD);

    if (ate) {
        g->score1++;
        if (g->score1 > 99) g->score1 = 99;
        if (g->score1 > g->high_score) g->high_score = (uint8_t)g->score1;  /* [PENGEMBANGAN] Langkah 8 */
        score_show(g->score1, 0);
        draw_hud_values(g);
        spawn_food(g);
        spr_apple(PX(g->food_x), PY(g->food_y));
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
    draw_panel(34, 40, 92, 40, COL_ACCENT);
    const char *t = "JEDA";
    fb_text_big((SCREEN_W - fb_text_width(t, 2)) / 2, 46, t, COL_ACCENT, 2);
    text_center(61, "P: LANJUT", COL_TEXT);
    text_center(69, "ESC: KE MENU", COL_DIM);
}

/* ---------- GAME OVER ---------- */

/* [PENGEMBANGAN] - percikan kuning di titik tabrakan, dipegang beberapa frame.
   [UI] kepala ular ikut berubah merah. */
static void draw_crash(const game_t *g) {
    draw_head(g, COL_DANGER);
    int cx = PX(g->crash_x) + CELL / 2;
    int cy = PY(g->crash_y) + CELL / 2;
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

#define GO_REKOR_Y 70
#define GO_PROMPT_Y 81

/* [UI] game over berupa kotak di atas papan terakhir, jadi pemain masih
   bisa melihat di mana ularnya menabrak */
static void draw_gameover(const game_t *g) {
    draw_panel(22, 30, 116, 62, COL_DANGER);
    const char *t = "GAME OVER";
    fb_text_big((SCREEN_W - fb_text_width(t, 2)) / 2, 36, t, COL_DANGER, 2);

    fb_text(36, 52, "SKOR", COL_DIM);
    fb_number(124 - number_width(g->score1), 52, g->score1, COL_ACCENT);
    fb_text(36, 60, "TERTINGGI", COL_DIM);        /* [PENGEMBANGAN] Langkah 8 */
    fb_number(124 - number_width(g->high_score), 60, g->high_score, COL_ACCENT);

    if (g->score1 > g->start_high) text_center(GO_REKOR_Y, "REKOR BARU!", COL_ACCENT);
    text_center(GO_PROMPT_Y, "ENTER: KE MENU", COL_TEXT);
}

/* ================== 4 fungsi wajib ================== */

static void game_init(game_t *g) {
    g->state = ST_MENU;
    g->score1 = 0;
    g->score2 = 0;
    g->entered = 0;
    g->high_score = 0;   /* [PENGEMBANGAN] Langkah 8 - reset sekali saat boot saja */
    g->start_high = 0;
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
            if (g->mode > 0) { g->mode--; draw_menu_modes(g); }   /* [PENGEMBANGAN] Langkah 8 - geser ke mode sebelumnya */
        }
        if (key_pressed(KEY_RIGHT) || key_pressed(KEY_D)) {
            if (g->mode < MODE_COUNT - 1) { g->mode++; draw_menu_modes(g); }  /* [PENGEMBANGAN] Langkah 8 - geser ke mode berikutnya */
        }
        blink_center(MENU_ENTER_Y, "TEKAN ENTER UNTUK MULAI", COL_TEXT, COL_BG);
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
        } else if (key_pressed(KEY_ESC)) {         /* [UI] keluar ke menu dari layar jeda */
            g->state = ST_MENU;
            g->entered = 0;
        }
        break;
    case ST_CRASH:
        if (!g->entered) { draw_crash(g); g->entered = 1; }
        if (g->crash_timer > 0) g->crash_timer--;
        else { g->state = ST_GAMEOVER; g->entered = 0; }
        break;
    case ST_GAMEOVER:
        if (!g->entered) { draw_gameover(g); g->entered = 1; }
        if (g->score1 > g->start_high)
            blink_center(GO_REKOR_Y, "REKOR BARU!", COL_ACCENT, COL_PANEL);
        blink_center(GO_PROMPT_Y, "ENTER: KE MENU", COL_TEXT, COL_PANEL);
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
