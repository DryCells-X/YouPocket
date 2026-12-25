/* YouPocket - cari dan putar dari PSP (MJPEG + PCM) */
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspaudio.h>
#include <psputility.h>
#include <pspsdk.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <jpeglib.h>
#include "lang.h"
#include "font.h"
#include "images.h"
#include "images_ui.h"
#include "kontrol.h"

PSP_MODULE_INFO("YouPocket", 0, 1, 4);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

#define VERSI     "1.9"
#define SAMPLES   2944
#define AUDIO_LEN (SAMPLES * 4)
#define MAX_JPEG  (256 * 1024)
#define print     pspDebugScreenPrintf
/* urutan tab */
enum { P_HOME, P_FIND, P_LIB, P_SET, P_COUNT };
#define P_MUSIC (-1)

static volatile int running = 1;

/* file disimpan di data/; lokasi lama (di sebelah EBOOT) masih bisa dibaca */
static FILE *baca(const char *path) {
    FILE *f = fopen(path, "r");
    return f ? f : fopen(path + 5, "r");        /* 5 = panjang "data/" */
}
static FILE *tulis(const char *path) {
    sceIoMkdir("data", 0777);
    return fopen(path, "w");
}
static volatile int music_sel = 2, music_hold;
static unsigned char jpg[MAX_JPEG];
static unsigned char audio[2][AUDIO_LEN] __attribute__((aligned(64)));
static unsigned int *vram[2] = { (unsigned int *)0x44000000, (unsigned int *)0x44088000 };
static int back = 1, port = 8000, channel;
static char ip[64] = "127.0.0.1";
static char query[64], last[64];
static int count, at_end;
static int sponsor = 1, speed, music_mode, pl_mode, jump = -1;
static const int speed4[4] = { 4, 5, 6, 8 };
/* detik video yang sudah diputar sebanyak frames */
static int elapsed(int frames) { return (int)((long long)frames * SAMPLES * speed4[speed] / (44100 * 4)); }
static void menu(const char *head, const char **item, int n, int sel);
static int confirm(const char *what);
static int got;
static int subtitle, sub_en, sub_size, seek_sub, pill_y = 252;
static int slide;                    /* arah transisi tab: 1, -1, atau 0 */
static unsigned int old_screen[512 * 272], new_screen[512 * 272];
static int volume = 10, vol_show;    /* 0..10, sisa frame indikator */
static int start_at, hemat, hemat_awal, otomatis = 1;
static int sub_n, sub_i, replaced, play_all, auto_start;
static int lompat = 10, tidur;       /* detik, menit */
static u64 tidur_habis;
static unsigned int held = 0xFFFFFFFF;
static int click_ch;
static short klik[10][4096 * 2] __attribute__((aligned(64)));
static int sfx_kb;                      /* 1 = sedang di keyboard */
static char sub_code[12] = "id";
static void sfx(int n) { sceAudioOutputPanned(click_ch, 0x3000, 0x3000, klik[n]); }
/* sinus lembut (hampiran parabola), fase 0..65535 */
static int wave(unsigned int ph) {
    int x = (int)(ph & 0x7FFF), y = (int)(((long long)x * (0x8000 - x)) >> 13);   /* 0..32768 */
    return (ph & 0x8000) ? -y : y;
}
/* "swoosh": desis lembut yang naik lalu hilang */
static void make_swoosh(void) {
    unsigned int r = 12345;
    int i, low = 0, low2 = 0;
    for (i = 0; i < 4096; i++) {
        int env = i < 2048 ? i : 4095 - i;            /* 0..2047..0 */
        int k = 8 + i / 40, v;                        /* saringan makin terbuka */
        r = r * 1103515245u + 12345u;
        low += ((int)((r >> 16) & 0x7FFF) - 16384 - low) * k / 256;
        low2 += (low - low2) * k / 256;
        v = low2 * env / 2048 * 2 / 3;
        klik[9][2 * i] = v * (4096 - i) / 4096 + v / 4;
        klik[9][2 * i + 1] = v * i / 4096 + v / 4;
    }
}
/* nada seperti ketukan kaca: serangan halus, meluruh pelan; {hz, mulai ms} */
static void make_sfx(void) {
    static const short note[9][6] = {
        { 1320,0 }, { 880,0, 1320,22 }, { 740,0, 494,28 }, { 1050,0 }, { 620,0 },
        { 420,0 }, { 660,0, 990,25, 1320,50 }, { 1046,0, 1568,35 }, { 330,0, 262,40 } };
    static const short len[9] = { 35, 80, 80, 28, 40, 40, 92, 92, 92 };     /* ms */
    static const short amp[9] = { 2200, 4200, 3800, 2600, 2600, 2600, 3800, 4200, 3600 };
    int t, n, i;
    for (t = 0; t < 9; t++)
        for (n = 0; n < 6 && note[t][n]; n += 2) {
            int start = note[t][n + 1] * 441 / 10, total = len[t] * 441 / 10 - start;
            unsigned int ph = 0, step = note[t][n] * 65536 / 44100;
            for (i = 0; i < total && start + i < 4096; i++, ph += step) {
                int left = (total - i) * 1024 / total;                       /* 1024..0 */
                int env = (left * left) >> 10;
                int v;
                if (i < 90) env = env * i / 90;                              /* tanpa bunyi "klik" */
                v = (wave(ph) * 4 + wave(ph * 2)) / 5;                       /* sedikit harmonik */
                v = (int)(((long long)v * amp[t] >> 15) * env >> 10);
                klik[t][2 * (start + i)] += v;
                klik[t][2 * (start + i) + 1] += v;
            }
        }
}
static void beep(unsigned int hit);
static int tab, ax, ay, moving, click_ch;

static void fill(int x, int y, int w, int h, unsigned int col);

static int exit_cb(int a, int b, void *c) { running = 0; return 0; }
static int cb_thread(SceSize args, void *argp) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", exit_cb, NULL));
    sceKernelSleepThreadCB();
    return 0;
}

struct err_mgr { struct jpeg_error_mgr pub; jmp_buf jump; };
static void on_jpeg_error(j_common_ptr c) { longjmp(((struct err_mgr *)c->err)->jump, 1); }

static void overlay(int index, int frames, int paused);
static void save_settings(void);
static void seek_anim(void);
static unsigned int seek_len;          /* gambar terakhir, ditahan saat melompat */
static int seek_dir, seek_tick, seek_idx, seek_by;
#define JEDA_LOMPAT 700000              /* mikrodetik setelah tekan terakhir */

static void volume_box(void);
static void nosub_box(void);
static int nosub_show;                  /* sisa frame peringatan subtitle */

static void show_frame(unsigned char *data, int len, int index, int frames, int paused) {
    struct jpeg_decompress_struct d;
    struct err_mgr err;
    static unsigned char line[480 * 3];

    d.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = on_jpeg_error;
    if (setjmp(err.jump)) { jpeg_destroy_decompress(&d); return; }
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, data, len);
    jpeg_read_header(&d, TRUE);
    d.out_color_space = JCS_RGB;
    d.dct_method = JDCT_IFAST;
    d.do_fancy_upsampling = FALSE;
    jpeg_start_decompress(&d);
    if (d.output_width <= 480 && d.output_height <= 272) {
        int ox = (480 - d.output_width) / 2, oy = (272 - d.output_height) / 2;
        memset(vram[back], 0, 512 * 272 * 4);
        if (d.output_width == 320 && d.output_height == 180) {
            while (d.output_scanline < 180) {
                int y = d.output_scanline, dy, x;
                unsigned char *row = line;
                jpeg_read_scanlines(&d, &row, 1);
                for (dy = y * 3 / 2; dy < (y + 1) * 3 / 2; dy++)
                    for (x = 0; x < 480; x++) {
                        unsigned char *s = line + (x * 2 / 3) * 3;
                        vram[back][(1 + dy) * 512 + x] = 0xFF000000u | (s[2] << 16) | (s[1] << 8) | s[0];
                    }
            }
        } else         while (d.output_scanline < d.output_height) {
            unsigned int *dst = vram[back] + (oy + d.output_scanline) * 512 + ox;
            unsigned char *row = line, *s = line;
            unsigned int x;
            jpeg_read_scanlines(&d, &row, 1);
            for (x = 0; x < d.output_width; x++, s += 3)
                dst[x] = 0xFF000000u | (s[2] << 16) | (s[1] << 8) | s[0];
        }
        jpeg_finish_decompress(&d);
        if (frames >= 0) overlay(index, frames, paused);
        else if (frames == -2) seek_anim();
        if (vol_show > 0) volume_box();
        if (nosub_show > 0) nosub_box();
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(vram[back], 512, PSP_DISPLAY_PIXEL_FORMAT_8888,
                              PSP_DISPLAY_SETBUF_IMMEDIATE);
        back ^= 1;
    }
    jpeg_destroy_decompress(&d);
}

static int recv_all(int s, void *buf, int len) {
    char *p = buf;
    while (len > 0) {
        int n = (int)sceNetInetRecv(s, p, len, 0);
        if (n <= 0 || n > len) return 0;
        p += n;
        len -= n;
    }
    return 1;
}

/* sambung ke server dan kirim satu baris perintah */
static u64 load_t0;
static int load_done, load_shown;
static int request(const char *cmd) {
    load_t0 = sceKernelGetSystemTimeWide();
    load_done = load_shown = 0;
    struct sockaddr_in a;
    int s = sceNetInetSocket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr(ip);
    if (sceNetInetConnect(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
        sceNetInetClose(s);
        return -1;
    }
    sceNetInetSend(s, cmd, strlen(cmd), 0);
    return s;
}

/* tunggu tombol yang baru ditekan */
static unsigned int key(void) {
    SceCtrlData pad;
    while (running) {
        unsigned int hit;
        sceCtrlReadBufferPositive(&pad, 1);
        hit = pad.Buttons & ~held;
        held = pad.Buttons;
        if (hit) { beep(hit); return hit; }
    }
    return 0;
}

/* ---------- tampilan ---------- */
#define WHITE 0xFFFFFFFFu
#define GREY  0xFFAA9999u
#define CARD  0xFF3A2826u
static unsigned int ACC = 0xFFC8B400u;
static const unsigned int tema_warna[4] = { 0xFFC8B400u, 0xFF5050E6u, 0xFF55AA44u, 0xFFCC6699u };
static int tema;
#define MAX_ITEMS 150
#define TW 128
#define TH 72
static void ask(const char *action, char *out);
static char name[MAX_ITEMS][161], dur[MAX_ITEMS][9];
static unsigned int thumb[MAX_ITEMS][TW * TH];
static char chan_of[MAX_ITEMS][48], age_of[MAX_ITEMS][40];

static void rect(int x, int y, int w, int h, unsigned int c) {
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) {
            int cx = i - x < w - 1 - (i - x) ? i - x : w - 1 - (i - x);
            int cy = j - y < h - 1 - (j - y) ? j - y : h - 1 - (j - y);
            if (cx + cy >= 3) vram[back][j * 512 + i] = c;  /* sudut tumpul */
        }
}

/* baca satu huruf UTF-8 */
static unsigned int next_cp(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned int cp = *p++;
    int extra = cp >= 0xE0 ? 2 : cp >= 0xC0 ? 1 : 0;
    if (extra) cp &= 0x3F >> extra;
    while (extra-- && (*p & 0xC0) == 0x80) cp = (cp << 6) | (*p++ & 0x3F);
    *s = (const char *)p;
    return cp;
}

static int glyph(unsigned int cp) {
    int lo = 0, hi = (int)(sizeof(GLYPH) / sizeof(GLYPH[0])) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (GLYPH[mid].cp == cp) return mid;
        if (GLYPH[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static int width(const char *s) {
    int w = 0;
    while (*s) {
        unsigned int cp = next_cp(&s);
        int g = cp < 128 ? -1 : glyph(cp);
        w += g < 0 ? 7 : GLYPH[g].w;
    }
    return w;
}

static unsigned char prog[MAX_ITEMS];

static int clip_l = 0, clip_r = 0;      /* clip_r > 0: hanya huruf utuh di [clip_l, clip_r) */
static void text(int x, int y, unsigned int c, const char *s) {
    while (*s && x < (clip_r ? clip_r : 468)) {
        unsigned int cp = next_cp(&s);
        int g, i, j, w;
        g = cp < 128 ? -1 : glyph(cp);
        w = g < 0 ? 7 : GLYPH[g].w;
        if (clip_r && (x < clip_l || x + w > clip_r)) { x += w; continue; }
        if (cp < 128) { pspDebugScreenPutChar(x, y, c, cp); x += 7; continue; }
        if (g < 0) { x += 7; continue; }
        for (j = 0; j < 14 && y - 3 + j < 272; j++)
            for (i = 0; i < GLYPH[g].w; i++)
                if (GLYPH[g].row[j] & (1 << i)) vram[back][(y - 3 + j) * 512 + x + i] = c;
        x += GLYPH[g].w;
    }
}

/* ikon tombol: 0 silang, 1 bulat, 2 kotak, 3 segitiga */
static void draw_tint(const Image_ *m, int x, int y, unsigned int tint) {
    int i, j, k;
    for (j = 0; j < m->h; j++)
        for (i = 0; i < m->w; i++) {
            unsigned int s = m->p[j * m->w + i], a = s >> 24, *d, out = 0xFF000000u;
            if (!a) continue;
            if (tint) s = tint;
            d = &vram[back][(y + j) * 512 + x + i];
            for (k = 0; k < 24; k += 8)
                out |= ((((s >> k) & 255) * a + ((*d >> k) & 255) * (255 - a)) / 255) << k;
            *d = out;
        }
}

static void draw(const Image_ *m, int x, int y) { draw_tint(m, x, y, 0); }

/* X O kotak segitiga warna asli; tombol lain mengikuti tema */
static int button(const Image_ *m, int x, int y) {
    int face = m == &UI_BTN_X || m == &UI_BTN_O || m == &UI_BTN_SQUARE || m == &UI_BTN_TRIANGLE;
    draw_tint(m, x, y, face ? 0 : ACC);
    return x + m->w + 3;
}

static void icon(int x, int y, int type, const char *label) {
    const Image_ *m[4] = { &UI_BTN_X, &UI_BTN_O, &UI_BTN_SQUARE, &UI_BTN_TRIANGLE };
    draw(m[type], x - 9, y - 9);
    text(x + 13, y - 3, WHITE, label);
}

static void logo(int x, int y, int s) {
    draw_tint(s > 2 ? &UI_LOGO_BIG : &UI_LOGO_SMALL, x, y, ACC);
}

static void backdrop(void) {
    int x, y;
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    for (y = 0; y < 272; y++) {
        unsigned int c = 0xFF000000u | ((34 - y / 12) << 16) | (14 << 8) | (16 + y / 24);
        for (x = 0; x < 480; x++) vram[back][y * 512 + x] = c;
    }
}

/* header bersama. sub == 0: tab; selain itu judul layar dalam kotak bergaya tab aktif
   (sub kosong memakai nama tab yang sedang dibuka). */
static void begin(const char *sub) {
    static const int names[P_COUNT] = { T_HOME, T_FIND, T_LIBRARY, T_SETTINGS };
    const Image_ *img[P_COUNT] = { &UI_TAB_HOME, &UI_TAB_SEARCH, &UI_TAB_LIBRARY, &UI_TAB_SETTINGS };
    int i;
    backdrop();
    logo(5, 5, 2);
    if (sub) {
        const char *s = *sub ? sub : TR[names[tab]][lang];
        int w = width(s) + 16;
        w = w < 102 ? 102 : w > 434 ? 434 : w;
        rect(33, 5, w, 20, ACC);
        clip_l = 41; clip_r = 33 + w - 8;
        text(w > width(s) + 16 ? 33 + (w - width(s)) / 2 : 41, 11, WHITE, s);
        clip_l = clip_r = 0;
        return;
    }
    for (i = 0; i < P_COUNT; i++) {             /* empat kotak 104 px, berpusat di x = 240 */
        const char *s = TR[names[i]][lang];
        int bx = 32 + i * 104, w = 20 + width(s), label = w <= 100;
        int x = bx + 52 - (label ? w : 16) / 2;
        if (i == tab) rect(bx + 1, 5, 102, 20, ACC);
        draw_tint(img[i], x, 7, i == tab ? WHITE : ACC);
        if (label) text(x + 20, 11, i == tab ? WHITE : GREY, s);
    }
}

static int pill(int x, const char *key_name, const char *label) {
    if (!strcmp(key_name, "L/R")) x = button(&UI_BTN_R, button(&UI_BTN_L, x, pill_y), pill_y);
    else if (!strcmp(key_name, "START")) x = button(&UI_BTN_START, x, pill_y);
    else x = button(!strcmp(key_name, "X") ? &UI_BTN_X : !strcmp(key_name, "O") ? &UI_BTN_O :
                    !strcmp(key_name, "[]") ? &UI_BTN_SQUARE :
                    !strcmp(key_name, "SELECT") ? &UI_BTN_SELECT :
                    &UI_BTN_TRIANGLE, x, pill_y);
    text(x + 1, pill_y + 6, WHITE, label);
    return x + width(label) + 12;
}

/* geser sorotan sedikit demi sedikit ke tujuan */
/* footer bersama: satu baris, posisi sama di semua layar.
   drop > 0: label boleh disembunyikan bila sempit, angka terbesar lebih dulu. */
#define FOOT_Y 250
#define FOOT_R 468              /* text() berhenti di x 468 */
typedef struct { const char *key, *label; int drop; } Tombol;

static int key_width(const char *k) {
    if (!strcmp(k, "L/R")) return UI_BTN_L.w + UI_BTN_R.w + 6;
    if (!strcmp(k, "START")) return UI_BTN_START.w + 3;
    if (!strcmp(k, "SELECT")) return UI_BTN_SELECT.w + 3;
    return UI_BTN_X.w + 3;
}

static void footer(Tombol *t, int n) {
    int i, x = 8, old = pill_y;
    for (;;) {
        int w = 8 - 11, pick = -1;          /* jarak setelah tombol terakhir tidak dihitung */
        for (i = 0; i < n; i++) {
            w += key_width(t[i].key) + width(t[i].label) + 12;
            if (t[i].drop && *t[i].label && (pick < 0 || t[i].drop > t[pick].drop)) pick = i;
        }
        if (w <= FOOT_R || pick < 0) break;
        t[pick].label = "";
    }
    pill_y = FOOT_Y;
    for (i = 0; i < n; i++) x = pill(x, t[i].key, t[i].label);
    pill_y = old;
}
#define FOOTER(...) do { Tombol t_[] = { __VA_ARGS__ }; footer(t_, sizeof(t_) / sizeof(t_[0])); } while (0)

static void glide(int tx, int ty) {
    moving = ax != tx || ay != ty;
    ax += (tx - ax) / 2; ay += (ty - ay) / 2;
    if (tx - ax < 2 && ax - tx < 2) ax = tx;
    if (ty - ay < 2 && ay - ty < 2) ay = ty;
}

static unsigned int input(void) {
    SceCtrlData pad;
    unsigned int hit;
    if (!moving) return key();
    sceCtrlPeekBufferPositive(&pad, 1);
    hit = pad.Buttons & ~held;
    held = pad.Buttons;
    if (hit) beep(hit);
    return hit;
}

static int switch_tab(unsigned int k) {
    if (!(k & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) return 0;
    tab = (tab + ((k & PSP_CTRL_RTRIGGER) ? 1 : P_COUNT - 1)) % P_COUNT;
    slide = (k & PSP_CTRL_RTRIGGER) ? 1 : -1;
    memcpy(old_screen, vram[back ^ 1], sizeof(old_screen));   /* layar yang sedang tampil */
    return 1;
}

/* geser isi layar lama keluar, isi baru masuk; bilah tab tetap diam */
static void slide_in(void) {
    int f, y;
    memcpy(new_screen, vram[back], sizeof(new_screen));
    for (f = 1; f < 12; f++) {
        int rest = 12 - f, off = 480 - 480 * rest * rest / 144;
        memcpy(vram[back], new_screen, 30 * 512 * 4);
        for (y = 30; y < 272; y++) {
            unsigned int *d = vram[back] + y * 512;
            const unsigned int *o = old_screen + y * 512, *n = new_screen + y * 512;
            if (slide > 0) {
                memcpy(d, o + off, (480 - off) * 4);
                memcpy(d + 480 - off, n, off * 4);
            } else {
                memcpy(d, n + 480 - off, off * 4);
                memcpy(d + off, o, (480 - off) * 4);
            }
        }
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(vram[back], 512, PSP_DISPLAY_PIXEL_FORMAT_8888,
                              PSP_DISPLAY_SETBUF_NEXTFRAME);
        back ^= 1;
    }
    memcpy(vram[back], new_screen, sizeof(new_screen));
    slide = 0;
}

static const char *toast_text;
static u64 toast_end;
static int toast_on(void) { return toast_text && sceKernelGetSystemTimeWide() < toast_end; }
static void toast(const char *m) { toast_text = m; toast_end = sceKernelGetSystemTimeWide() + 1500000; sfx(7); }

static void flip(void) {
    if (slide) slide_in();
    if (toast_on()) {
        int w = width(toast_text) + 28;
        fill(240 - w / 2, 208, w, 22, WHITE);
        text(254 - w / 2, 215, 0xFF201010u, toast_text);
    }
    sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf(vram[back], 512, PSP_DISPLAY_PIXEL_FORMAT_8888,
                          PSP_DISPLAY_SETBUF_NEXTFRAME);
    back ^= 1;
}

/* salin layar yang sedang tampil, digelapkan */
static void snapshot(unsigned int *dst) {
    int i;
    const unsigned int *src = vram[back ^ 1];
    for (i = 0; i < 512 * 272; i++) dst[i] = 0xFF000000u | ((src[i] >> 2) & 0x3F3F3F);
}

/* kotak gelap tembus pandang bersudut tumpul; a = 0..256 */
static void shade(int x, int y, int w, int h, unsigned int col, int a) {
    int i, j, k;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            int cx = i < w - 1 - i ? i : w - 1 - i, cy = j < h - 1 - j ? j : h - 1 - j;
            unsigned int *d = &vram[back][(y + j) * 512 + x + i], out = 0xFF000000u;
            if (cx + cy < 3) continue;
            for (k = 0; k < 24; k += 8)
                out |= ((((col >> k) & 255) * a + ((*d >> k) & 255) * (256 - a)) >> 8) << k;
            *d = out;
        }
}

/* teks rata tengah, dipotong di spasi bila bisa (huruf Jepang: di mana saja) */
static int wrap_center(int cx, int y, int w, int lines, unsigned int col, const char *s) {
    char line[200];
    int used = 0;
    while (*s && lines--) {
        int len = 0, space = 0;
        while (*s == ' ') s++;
        while (s[len]) {
            const char *p = s + len;
            int next;
            next_cp(&p);
            next = p - s;
            if (next > 190) break;
            memcpy(line, s, next);
            line[next] = 0;
            if (width(line) > w) break;
            len = next;
            if (s[len] == ' ') space = len;
        }
        if (s[len] && s[len] != ' ' && space) len = space;
        if (!len) break;
        memcpy(line, s, len);
        line[len] = 0;
        if (col) text(cx - width(line) / 2, y, col, line);    /* col 0: hanya menghitung baris */
        s += len;
        y += 16;
        used++;
    }
    return used;
}

/* satu dialog untuk semua: ikon, satu kalimat, sampai tiga tombol */
static void dialog(const Image_ *ic, const char *body, int n, const int *type, const char *const *label) {
    int i, x, total = 0, lines, w, h, top, body_y, button_y;
    snapshot(new_screen);
    memcpy(vram[back], new_screen, sizeof(new_screen));
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    for (i = 0; i < n; i++) total += 22 + width(label[i]);
    total += (n - 1) * 20;
    w = total + 32;
    w = w < 340 ? 340 : w > 464 ? 464 : w;
    lines = wrap_center(240, 0, 310, 4, 0, body);
    h = ic->h + lines * 16 + 56;            /* tinggi kartu mengikuti isi */
    top = (272 - h) / 2;
    body_y = top + ic->h + 20;
    button_y = top + h - 20;
    rect(240 - w / 2, top, w, h, CARD);
    fill(243 - w / 2, top, w - 6, 2, ACC);
    draw_tint(ic, 240 - ic->w / 2, top + 10, ACC);
    wrap_center(240, body_y, 310, 4, WHITE, body);
    for (i = 0, x = 240 - total / 2; i < n; i++) {
        icon(x + 9, button_y, type[i], label[i]);
        x += 22 + width(label[i]) + 20;
    }
    flip();
}

static void notice(const char *head, const char *body) {
    begin("");
    rect(30, 100, 420, 60, CARD);
    text(44, 112, ACC, head);
    text(44, 136, WHITE, body);
    flip();
}

static void message(const char *m) {
    int bad = m == _(NO_SERVER) || m == _(PLAY_FAILED) || m == _(FAILED) || m == _(SAVE_FAIL) || m == _(NO_SUB) ||
              m == _(E_BOT) || m == _(E_YTDLP) || m == _(E_NET) || m == _(E_GONE) || m == _(NET_FAIL);
    int empty = m == _(EMPTY) || m == _(EMPTY_TAB) || m == _(NO_FOLLOW);
    int type = 1;
    const char *label = _(BACK);
    sfx(bad ? 8 : 7);
    dialog(bad ? &UI_DLG_ERROR : empty ? &UI_EMPTY : &UI_DLG_OK, m, 1, &type, &label);
    while (running && !(key() & PSP_CTRL_CIRCLE)) {}
}

/* server belum jalan: tampilkan petunjuk dan coba terus. 1 = tersambung, 0 = batal */
static int wait_server(void) {
    SceCtrlData pad;
    unsigned int hit;
    int i, s;
    while (running) {
        begin("");
        rect(30, 74, 420, 112, CARD);
        text(44, 88, ACC, _(NO_SERVER));
        text(44, 116, WHITE, _(TYPE_CMD));
        text(44, 138, GREY, _(AUTO_CONN));
        pill_y = 164;
        pill(pill(44, "X", _(RETRY)), "O", _(CANCEL));
        pill_y = 252;
        flip();
        for (i = 0; i < 40 && running; i++) {          /* ulang tiap 2 detik */
            sceCtrlPeekBufferPositive(&pad, 1);
            hit = pad.Buttons & ~held;
            held = pad.Buttons;
            if (hit & PSP_CTRL_CIRCLE) return 0;
            if (hit & PSP_CTRL_CROSS) break;
            sceKernelDelayThread(50 * 1000);
        }
        s = request("C versi\n");
        if (s >= 0) {
            char cmd[16], reply[64];
            sceNetInetClose(s);
            sprintf(cmd, "C bahasa %d\n", lang);
            s = request(cmd);
            if (s >= 0) { recv_all(s, reply, 64); sceNetInetClose(s); }
            return 1;
        }
    }
    return 0;
}
static void fill(int x, int y, int w, int h, unsigned int col);

/* terima tanpa memblokir, sambil menampilkan kemajuan */
/* musik latar: satu lagu diulang, memudar saat memutar video */
static const char *music_name[4] = { "OFF", "Refreshments", "Lofi Loop", "Night Lofi" };
static int music_thread(SceSize args, void *argp) {
    static short in[1024], out[2][4096] __attribute__((aligned(64)));
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 2048, PSP_AUDIO_FORMAT_STEREO);
    int open = 0, vol = 0, b = 0, i, n;
    FILE *f = NULL;
    while (running) {
        int want = music_hold || !music_sel ? 0 : 0x5000;
        if (music_sel != open) {
            char file[24];
            if (f) fclose(f);
            open = music_sel; f = NULL;
            if (open) { sprintf(file, "musik/music%d.raw", open); f = fopen(file, "rb");
                        if (!f) f = fopen(file + 6, "rb"); }    /* belum dipindah */
        }
        vol += want > vol ? 0x800 : want < vol ? -0x800 : 0;
        if (!f || (!vol && !want)) { sceKernelDelayThread(50 * 1000); continue; }
        n = fread(in, 2, 1024, f);
        if (n < 1024) { fseek(f, 0, SEEK_SET); memset(in + n, 0, (1024 - n) * 2); }
        for (i = 0; i < 1024; i++)
            out[b][4 * i] = out[b][4 * i + 1] = out[b][4 * i + 2] = out[b][4 * i + 3] = in[i];
        sceAudioOutputPannedBlocking(ch, vol, vol, out[b]);
        b ^= 1;
    }
    return 0;
}

/* sfx: geser, pilih (nada naik), kembali (nada turun) */
static void beep(unsigned int hit) {
    if (hit & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) sfx(9);
    else if (hit & PSP_CTRL_CIRCLE) sfx(2);
    else if (hit & PSP_CTRL_CROSS) sfx(sfx_kb ? 3 : 1);
    else if (sfx_kb && (hit & PSP_CTRL_SQUARE)) sfx(4);
    else if (sfx_kb && (hit & PSP_CTRL_TRIANGLE)) sfx(5);
    else if (sfx_kb && (hit & PSP_CTRL_START)) sfx(6);
    else sfx(0);
}

static void spinner(int cx, int cy, int t) {
    static const signed char r[8][2] = { {0,-16}, {11,-11}, {16,0}, {11,11}, {0,16}, {-11,11}, {-16,0}, {-11,-11} };
    int i;
    for (i = 0; i < 8; i++) {
        int lit = (t - i) & 7;
        rect(cx - 3 + r[i][0], cy - 3 + r[i][1], 7, 7, lit == 0 ? WHITE : lit < 3 ? ACC : CARD);
    }
}
static int art_n = -1;                  /* thumbnail di layar muat */
static int wrap_center(int cx, int y, int w, int lines, unsigned int col, const char *s);
static void big_art(int x, int y, int w, int h);
static int skel, quiet;
static int tunggu_bahasa;                /* memuat Beranda setelah ganti bahasa */
static unsigned int pindah_tab;          /* L/R ditekan saat Beranda memuat */
/* progress bar: perkiraan dari waktu tunggu, lalu dari jumlah kartu yang sudah datang */
static void load_screen(int t) {
    int ms = (int)((sceKernelGetSystemTimeWide() - load_t0) / 1000);
    int p = 85 * ms / (ms + 2000);
    char n[8];
    (void)t;
    if (load_done && 85 + load_done * 15 / 100 > p) p = 85 + load_done * 15 / 100;
    if (p < load_shown) p = load_shown;          /* tidak pernah mundur */
    load_shown = p;
    begin(skel == 1 ? 0 : "");
    if (!skel && art_n >= 0) {
        big_art(144, 50, 192, 108);
        wrap_center(240, 166, 440, 1, WHITE, name[art_n]);
        wrap_center(240, 181, 440, 1, GREY, chan_of[art_n]);
    } else logo(168, 66, 3);
    if (skel == 1) FOOTER({ "L/R", "Tab", 0 });
    fill(100, 196, 280, 8, CARD);
    fill(100, 196, 280 * p / 100, 8, ACC);
    sprintf(n, "%d%%", p);
    text(240 - width(n) / 2, 212, WHITE, n);
    if (tunggu_bahasa) text(240 - width(_(NEW_TIPS)) / 2, 230, GREY, _(NEW_TIPS));    /* di bawah logo */
    else if (ms > 5000) text(240 - width(_(PLEASE_WAIT)) / 2, 230, GREY, _(PLEASE_WAIT));
    flip();
}

static int recv_wait(int s, void *buf, int len) {
    char *p = buf, info[64];
    int idle = 0, lr_siap = 0;
    SceCtrlData pad;
    while (len > 0) {
        int n = (int)sceNetInetRecv(s, p, len, 0x80);  /* MSG_DONTWAIT */
        if (n > 0 && n <= len) { p += n; len -= n; got += n; idle = 0; continue; }
        if (n == 0) return 0;
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_CIRCLE) return 0;
        {                               /* hanya tekanan baru, bukan sisa dari pindah tab */
            unsigned int lr = pad.Buttons & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER);
            if (!lr) lr_siap = 1;
            else if (lr_siap && skel == 1) { pindah_tab = lr; return 0; }
        }
        if (seek_len) {
            if (idle % 2 == 0) { seek_tick = idle; show_frame(jpg, seek_len, seek_idx, -2, 0); }
        } else if (!quiet) load_screen(idle);
        if (++idle > 20 * 90) return 0;
        sceKernelDelayThread(50 * 1000);
    }
    return 1;
}

/* kotak bersudut tajam, untuk bentuk kecil */
static void fill(int x, int y, int w, int h, unsigned int col) {
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) vram[back][j * 512 + i] = col;
}

/* segitiga: dir 1 ke kanan, -1 ke kiri; tinggi 17 */
static void arrow(int x, int y, int dir, unsigned int col) {
    int j;
    for (j = 0; j < 17; j++) {
        int w = (j < 9 ? j : 16 - j) + 2;
        fill(dir > 0 ? x : x + 10 - w, y + j, w, 1, col);
    }
}

static void nosub_box(void) {
    const char *s = _(NO_SUB);
    int w = width(s) + 24;
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    rect(240 - w / 2, 14, w, 24, CARD);
    text(252 - w / 2, 22, WHITE, s);
}

static void volume_box(void) {
    char t[48];
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    rect(160, 36, 160, 40, CARD);
    sprintf(t, "%s %d%%", _(VOLUME), volume * 10);
    text(240 - width(t) / 2, 44, WHITE, t);
    fill(176, 63, 128, 4, GREY);
    fill(176, 63, 128 * volume / 10, 4, ACC);
}

static void seek_anim(void) {
    char t[16];
    int i, p = (seek_tick / 2) % 3;
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    rect(180, 100, 120, 72, CARD);
    for (i = 0; i < 3; i++) {
        unsigned int col = i == (seek_dir < 0 ? 2 - p : p) ? ACC : GREY;
        if (seek_dir) arrow(215 + i * 20, 112, seek_dir, col);
        else rect(214 + i * 20, 116, 10, 10, col);
    }
    if (seek_dir) sprintf(t, "%c%ds", seek_dir > 0 ? '+' : '-', seek_by);
    else if (seek_sub == 2) sprintf(t, "SponsorBlock");
    else if (seek_sub) sprintf(t, "Sub %s", subtitle ? sub_code : "OFF");
    else sprintf(t, "%s", hemat ? "180p" : "272p");
    text(240 - width(t) / 2, 137, WHITE, t);
    icon(220, 160, 1, _(CANCEL));
}

static int seconds(const char *s) {
    int m = 0, d = 0;
    return sscanf(s, "%d:%d", &m, &d) == 2 ? m * 60 + d : 0;
}

/* avatar bulat; tanpa gambar: warna dari nama + huruf awal, atau ikon putar */
static void avatar_draw(int x, int y, const char *who, const unsigned int *pix) {
    static const unsigned int pal[6] = { 0xFF8A4A5Au, 0xFFA05090u, 0xFF4A6AB0u, 0xFF4A8A4Au, 0xFF9A7A30u, 0xFF5050A0u };
    const char *s = who;
    unsigned int hash = 5381, col, cp;
    int u, v;
    while (*s) hash = hash * 33 + (unsigned char)*s++;
    col = pal[hash % 6];
    for (v = 0; v < 32; v++)
        for (u = 0; u < 32; u++)
            if ((2 * u - 31) * (2 * u - 31) + (2 * v - 31) * (2 * v - 31) <= 32 * 32)
                vram[back][(y + v) * 512 + x + u] = pix ? pix[v * 32 + u] : col;
    if (pix) return;
    for (s = who; *s;) {
        const char *p = s;
        cp = next_cp(&s);
        if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
            (cp >= 0xC0 && !(cp >= 0x2000 && cp <= 0x303F) && glyph(cp) >= 0)) {
            char one[5] = { 0 };
            memcpy(one, p, s - p);
            if (cp >= 'a' && cp <= 'z') one[0] -= 32;
            text(x + 16 - width(one) / 2, y + 12, WHITE, one);
            return;
        }
    }
    for (v = 0; v < 13; v++) fill(x + 12, y + 10 + v, v < 7 ? v + 4 : 16 - v, 1, WHITE);   /* ikon putar */
}

/* info video yang diputar (avatar, bab, sponsor), diambil sambil video berjalan */
#define MAX_BAB 60
#define MAX_SEG 20
static struct {
    int has_ava, nbab, nseg;
    unsigned int ava[32 * 32];
    int bab[MAX_BAB], seg[MAX_SEG][2];
    char judul[MAX_BAB][64];
} vinfo;
static unsigned char info_buf[12 * 1024];
static int info_s = -1, info_len;
static char info_for[161];

static void info_close(void) {
    if (info_s >= 0) sceNetInetClose(info_s);
    info_s = -1;
}

static void info_start(int index) {
    char cmd[16];
    if (!strcmp(info_for, name[index])) return;       /* sudah ada, mis. setelah melompat */
    info_close();
    memset(&vinfo, 0, sizeof(vinfo));
    info_for[0] = 0;
    info_len = 0;
    sprintf(cmd, "I %d\n", index);
    info_s = request(cmd);
}

static void info_parse(void) {
    char *p = (char *)info_buf + 1, *next;
    int i;
    if (info_len < 1) return;
    if (info_buf[0]) {
        if (info_len < 1 + 32 * 32 * 3) return;
        for (i = 0; i < 32 * 32; i++) {
            const unsigned char *c = info_buf + 1 + i * 3;
            vinfo.ava[i] = 0xFF000000u | (c[2] << 16) | (c[1] << 8) | c[0];
        }
        vinfo.has_ava = 1;
        p += 32 * 32 * 3;
    }
    for (; (next = strchr(p, '\n')); p = next + 1) {
        int a = 0, b = 0;
        *next = 0;
        if (p[0] == 'B' && vinfo.nbab < MAX_BAB) {
            char *t = strrchr(p, '\t');
            if (sscanf(p + 2, "%d", &a) != 1 || !t) continue;
            vinfo.bab[vinfo.nbab] = a;
            snprintf(vinfo.judul[vinfo.nbab++], 64, "%s", t + 1);
        } else if (p[0] == 'S' && vinfo.nseg < MAX_SEG && sscanf(p + 2, "%d %d", &a, &b) == 2) {
            vinfo.seg[vinfo.nseg][0] = a;
            vinfo.seg[vinfo.nseg++][1] = b;
        }
    }
}

/* baca yang sudah datang tanpa menunggu; 1 = info baru saja lengkap */
static int info_poll(int index) {
    int n = 1, room;
    if (info_s < 0) return 0;
    while ((room = (int)sizeof(info_buf) - 1 - info_len) > 0) {
        n = (int)sceNetInetRecv(info_s, info_buf + info_len, room, 0x80);
        if (n == 0) break;
        if (n < 0 || n > room) return 0;
        info_len += n;
    }
    info_close();
    info_buf[info_len] = 0;
    info_parse();
    snprintf(info_for, sizeof(info_for), "%s", name[index]);
    return 1;
}

/* panel kontrol melayang di atas video: 30,160 ukuran 420x102 */
static void overlay(int index, int frames, int paused) {
    int now = start_at + elapsed(frames), total = seconds(dur[index]);
    int i, cur = -1, tw;
    char t[32];
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    shade(30, 160, 420, 102, 0xFF2A1C16u, 225);
    avatar_draw(42, 170, chan_of[index], vinfo.has_ava ? vinfo.ava : NULL);
    clip_l = 84; clip_r = 440;
    text(84, 172, WHITE, name[index]);
    text(84, 188, GREY, chan_of[index]);
    if (total) sprintf(t, "%d:%02d / %s", now / 60, now % 60, dur[index]);
    else sprintf(t, "%s", dur[index]);
    tw = width(t);
    for (i = 0; i < vinfo.nbab; i++)
        if (vinfo.bab[i] <= now) cur = i;
    if (cur >= 0) {
        clip_r = 430 - tw;
        text(84, 204, ACC, vinfo.judul[cur]);
    }
    clip_l = clip_r = 0;
    text(438 - tw, 204, WHITE, t);
    fill(42, 218, 396, 6, GREY);
    if (total) {
        fill(42, 218, 396 * (now < total ? now : total) / total, 6, ACC);
        for (i = 0; sponsor && i < vinfo.nseg; i++) {
            int a = vinfo.seg[i][0], b = vinfo.seg[i][1], x, w;
            if (a < 0 || a >= total || b <= a) continue;
            if (b > total) b = total;
            x = 42 + (int)(396LL * a / total);
            w = (int)(396LL * (b - a) / total);
            if (w < 2) w = 2;
            fill(x - 1, 216, w + 2, 10, 0xFF000000u);   /* tepi gelap agar terbaca di semua tema */
            fill(x, 217, w, 8, 0xFF00D0FFu);            /* kuning (ABGR), beda dari keempat warna tema */
        }
        for (i = 0; i < vinfo.nbab; i++)
            if (vinfo.bab[i] > 0 && vinfo.bab[i] < total)
                fill(42 + (int)(396LL * vinfo.bab[i] / total), 218, 2, 6, WHITE);
    }
    if (total) {                                /* video LIVE tidak bisa dilompati */
        button(&UI_BTN_RIGHT, button(&UI_BTN_LEFT, 42, 234), 234);
        sprintf(t, "%ds", lompat);
        text(86, 240, GREY, t);
    }
    button(&UI_BTN_L, 138, 234);
    draw_tint(&UI_IC_PREV, 176, 233, ACC);
    draw_tint(paused ? &UI_IC_PLAY : &UI_IC_PAUSE, 210, 228, ACC);
    draw_tint(&UI_IC_NEXT, 254, 233, ACC);
    button(&UI_BTN_R, 284, 234);
    button(&UI_BTN_SQUARE, 320, 234);
    text(342, 240, GREY, hemat ? "180p" : "272p");
    button(&UI_BTN_START, 376, 234);
    if (415 + width(_(MENU)) <= 446) text(415, 240, WHITE, _(MENU));
}

static int got;
static void ask(const char *action, char *out);

/* alasan kegagalan menurut server; fallback jika tidak diketahui */
static const char *reason(const char *fallback) {
    char r[128];
    ask("galat", r);
    if (!strcmp(r, "bot")) return _(E_BOT);
    if (!strcmp(r, "ytdlp")) return _(E_YTDLP);
    if (!strcmp(r, "net")) return _(E_NET);
    if (!strcmp(r, "gone")) return _(E_GONE);
    return fallback;
}

/* tunggu X dan O dilepas supaya tidak terbaca dua kali */
static void release(void) {
    SceCtrlData pad;
    do {
        sceDisplayWaitVblankStart();
        sceCtrlPeekBufferPositive(&pad, 1);
    } while (running && (pad.Buttons & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS | PSP_CTRL_SQUARE)));
    held = pad.Buttons;
}

/* menu yang isinya dari server. Hasil: nilai baris terpilih, -1 jika batal */
static int server_menu(const char *cmd, const char *title) {
    static char buf[8192];
    static const char *item[40];
    int value[40], len = 0, n = 0, sel = 0, top, s;
    char *p, *t;
    s = request(cmd);
    if (s < 0) { message(_(NO_SERVER)); return -1; }
    got = 0;
    while (len < (int)sizeof(buf) - 1 && recv_wait(s, buf + len, 1)) len++;
    sceNetInetClose(s);
    buf[len] = 0;
    for (p = strtok(buf, "\n"); p && n < 40; p = strtok(NULL, "\n")) {
        if (!(t = strchr(p, '\t'))) continue;
        *t++ = 0;
        value[n] = atoi(p);
        item[n++] = t;
    }
    release();
    if (!n) { message(reason(_(EMPTY_TAB))); release(); return -1; }
    while (running) {
        unsigned int k;
        top = sel / 10 * 10;
        menu(title, item + top, n - top < 10 ? n - top : 10, sel - top);
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + n - 1) % n;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % n;
        if (k & PSP_CTRL_CIRCLE) { release(); return -1; }
        if (k & PSP_CTRL_CROSS) { release(); return value[sel]; }
    }
    return -1;
}

static const char *wrap(int x, int y, int w, int lines, unsigned int col, const char *s);

static void follow(int index) {
    char cmd[24], reply[128];
    sprintf(cmd, "ikuti %d", index);
    notice(_(FOLLOW), _(PLEASE_WAIT));
    ask(cmd, reply);
    message(!strcmp(reply, "IKUT") ? _(FOLLOWED) : !strcmp(reply, "SUDAH") ? _(ALREADY) : reason(_(FAILED)));
}

/* daftar pilihan di tengah layar; hasil nomor yang dipilih atau -1 */
static int pick(const char *head, const char *const *item, int n, int cur) {
    static unsigned int behind[512 * 272];
    int sel = cur >= 0 && cur < n ? cur : 0, i;
    int step = n > 5 ? 190 / n : 34;
    snapshot(behind);
    release();
    while (running) {
        unsigned int k;
        memcpy(vram[back], behind, sizeof(behind));
        pspDebugScreenSetBase((u32 *)vram[back]);
        pspDebugScreenEnableBackColor(0);
        rect(100, 18, 280, 236, CARD);
        text(114, 28, ACC, head);
        for (i = 0; i < n; i++) {
            int y = 44 + i * step;
            if (i == sel) rect(108, y, 264, step - 2, ACC);
            text(120, y + (step - 2) / 2 - 4, WHITE, item[i]);
            if (i == cur) draw_tint(&UI_UI_CHECK, 348, y + (step - 2) / 2 - 7, i == sel ? WHITE : ACC);
        }
        icon(130, 242, 0, _(SELECT_));
        icon(270, 242, 1, _(CANCEL));
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + n - 1) % n;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % n;
        if (k & PSP_CTRL_CROSS) { release(); return sel; }
        if (k & PSP_CTRL_CIRCLE) break;
    }
    release();
    return -1;
}

/* daftar subtitle video ini; hasil jumlah baris (baris 0 = mati) */
static int load_subs(int index, char *buf, int size, char **code, const char **label) {
    char cmd[16], *p, *t;
    int s, len = 0, n = 1;
    code[0] = "";
    label[0] = _(OFF);
    sprintf(cmd, "L %d\n", index);
    s = request(cmd);
    if (s < 0) return 1;
    got = 0;
    quiet = 1;
    while (len < size - 1 && recv_wait(s, buf + len, 1)) len++;
    quiet = 0;
    sceNetInetClose(s);
    buf[len] = 0;
    for (p = strtok(buf, "\n"); p && n < 8; p = strtok(NULL, "\n")) {
        if (!(t = strchr(p, '\t'))) continue;
        *t++ = 0;
        code[n] = p;
        label[n++] = t;
    }
    return n;
}

#define START_ROWS 7
static void start_panel(const unsigned int *behind, int sel, const char *const *value) {
    static const int names[START_ROWS] = { -1, T_SPEED, -2, T_MUSIC_MODE, T_CHAPTERS, T_RELATED, T_FOLLOW };
    const Image_ *ic[START_ROWS] = { &UI_MENU_SUB, &UI_MENU_SPEED, &UI_MENU_SPONSOR, &UI_TAB_MUSIC,
                                     &UI_MENU_CHAPTER, &UI_MENU_RELATED, &UI_OPT_FOLLOW };
    int i;
    memcpy(vram[back], behind, 512 * 272 * 4);
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    fill(216, 0, 264, 272, CARD);
    fill(216, 0, 2, 272, ACC);
    text(232, 14, ACC, _(MENU));
    for (i = 0; i < START_ROWS; i++) {
        int y = 34 + i * 30, vw = value[i] ? width(value[i]) : 0;
        if (i == sel) rect(224, y, 250, 28, ACC);
        draw_tint(ic[i], 232, y + 7, i == sel ? WHITE : ACC);
        clip_l = 254; clip_r = 462 - vw;
        text(254, y + 10, WHITE, names[i] == -1 ? "Subtitle" : names[i] == -2 ? "SponsorBlock" : TR[names[i]][lang]);
        clip_l = clip_r = 0;
        if (value[i]) text(468 - vw, y + 10, i == sel ? WHITE : GREY, value[i]);
    }
    icon(240, 256, 0, _(SELECT_));
    icon(370, 256, 1, _(BACK));
}

/* Menu START. 0 = lanjut, 1 = putar ulang dari *now, 2 = video terkait */
static int options(int index, int *now) {
    static const char *rate[4] = { "1x", "1.25x", "1.5x", "2x" };
    static char list[256];
    char *code[8], cmd[24];
    const char *label[8], *value[START_ROWS] = { "...", 0, 0, 0, 0, 0, 0 };
    int sel = 0, sec, result = 0, n = 1, cur = 0, i;
    int old_speed = speed, old_music = music_mode, old_sponsor = sponsor, old_sub = subtitle;
    char old_code[sizeof(sub_code)];
    strcpy(old_code, sub_code);
    release();
    snapshot(old_screen);               /* video tetap terlihat redup di kiri */
    value[1] = rate[speed];
    value[2] = sponsor ? _(ON) : _(OFF);
    value[3] = music_mode ? _(ON) : _(OFF);
    start_panel(old_screen, sel, value);
    flip();
    n = load_subs(index, list, sizeof(list), code, label);
    if (subtitle)
        for (i = 1; i < n; i++)
            if (!strcmp(code[i], sub_code)) cur = i;
    while (running) {
        unsigned int k;
        int dir;
        value[0] = n == 1 ? _(NONE) : label[cur];
        value[1] = rate[speed];
        value[2] = sponsor ? _(ON) : _(OFF);
        value[3] = music_mode ? _(ON) : _(OFF);
        start_panel(old_screen, sel, value);
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + START_ROWS - 1) % START_ROWS;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % START_ROWS;
        if (k & (PSP_CTRL_CIRCLE | PSP_CTRL_START)) break;
        dir = k & PSP_CTRL_LEFT ? -1 : k & (PSP_CTRL_RIGHT | PSP_CTRL_CROSS) ? 1 : 0;
        if (sel == 0 && dir && n > 1) {
            int c = (cur + n + dir) % n;
            if (k & PSP_CTRL_CROSS) c = pick("Subtitle", label, n, cur);
            if (c >= 0) {
                cur = c;
                subtitle = c > 0;
                if (c) snprintf(sub_code, sizeof(sub_code), "%s", code[c]);
            }
        }
        else if (sel == 1 && dir) speed = (speed + 4 + dir) % 4;
        else if (sel == 2 && dir) sponsor = !sponsor;
        else if (sel == 3 && dir) music_mode = !music_mode;
        else if (!(k & PSP_CTRL_CROSS)) continue;
        else if (sel == 4) {
            sprintf(cmd, "M bab %d\n", index);
            sec = server_menu(cmd, _(CHAPTERS));
            if (sec >= 0) { *now = sec; result = 1; break; }
        }
        else if (sel == 5) { release(); result = 2; break; }
        else if (sel == 6) { follow(index); release(); }
    }
    release();
    seek_sub = subtitle != old_sub || (subtitle && strcmp(old_code, sub_code));
    if (!result && (seek_sub || speed != old_speed || music_mode != old_music || sponsor != old_sponsor)) result = 1;
    save_settings();
    return result;
}

#define UI_HIDE_US 3000000
/* hasil: nomor video berikutnya, atau -1 untuk kembali ke daftar */
static int play(int index) {
    SceCtrlData pad;
    char cmd[48];
    int now, s, ab = 0, frames = 0, paused = 0, next = -1, stopped = 0;
    u64 ui_until = 0;                   /* kontrol terlihat sampai waktu ini */
    int tumpuk = 0;                     /* total lompatan yang belum dijalankan */
    u64 tumpuk_at = 0;
    unsigned int len = 0, shown = 0;

    seek_idx = index;
    music_hold = 1;
    if (!seek_len) { art_n = index; load_screen(0); }
    sprintf(cmd, "P %d %d %d %s\n", index, start_at, hemat | subtitle * 2 | sub_size * 4 | sponsor * 16 | speed * 32 | music_mode * 128, sub_code);
    s = request(cmd);
    if (s >= 0) info_start(index);
    if (s < 0) {                      /* daftar di server hilang, muat ulang */
        seek_len = 0;
        if (wait_server()) count = at_end = 0;
        return -1;
    }
    sceCtrlPeekBufferPositive(&pad, 1);
    held = pad.Buttons;
    got = 0;
    while (running) {
        unsigned int hit;
        sceCtrlPeekBufferPositive(&pad, 1);
        hit = pad.Buttons & ~held;
        held = pad.Buttons;
        if ((hit & PSP_CTRL_CIRCLE) && tumpuk) {      /* O membatalkan lompatan */
            tumpuk = 0; hit &= ~PSP_CTRL_CIRCLE;
            if (paused) show_frame(jpg, shown, index, frames, 1);
        }
        if (hit & PSP_CTRL_CIRCLE) { stopped = 1; break; }
        if (hit & ~PSP_CTRL_TRIANGLE) ui_until = sceKernelGetSystemTimeWide() + UI_HIDE_US;
        if (tidur_habis && sceKernelGetSystemTimeWide() >= tidur_habis) {
            tidur = 0; tidur_habis = 0; stopped = 1; next = -1;
            break;
        }
        now = start_at + elapsed(frames);
        if ((hit & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) && seconds(dur[index])) {
            tumpuk += (hit & PSP_CTRL_RIGHT) ? lompat : -lompat;
            if (now + tumpuk > seconds(dur[index]) - 5) tumpuk = seconds(dur[index]) - 5 - now;
            if (now + tumpuk < 0) tumpuk = -now;
            tumpuk_at = sceKernelGetSystemTimeWide() + JEDA_LOMPAT;
            seek_dir = tumpuk < 0 ? -1 : 1;
            seek_by = tumpuk < 0 ? -tumpuk : tumpuk;
            seek_tick = frames;
            if (paused && shown) show_frame(jpg, shown, index, tumpuk ? -2 : frames, 1);
        }
        if (tumpuk && sceKernelGetSystemTimeWide() >= tumpuk_at) {
            start_at = now + tumpuk > 0 ? now + tumpuk : 0;
            if (shown) seek_len = shown;
            next = index;                     /* putar ulang dari posisi baru */
            break;
        }
        if (hit & (PSP_CTRL_UP | PSP_CTRL_DOWN)) {
            volume += (hit & PSP_CTRL_UP) ? 1 : -1;
            volume = volume < 0 ? 0 : volume > 10 ? 10 : volume;
            vol_show = 30;
            if (paused) show_frame(jpg, shown, index, frames, 1);
        }
        if (hit & PSP_CTRL_START) {
            int r;
            now = start_at + elapsed(frames);
            seek_len = 0;
            if (shown) show_frame(jpg, shown, index, -1, paused);    /* latar tanpa kartu */
            r = options(index, &now);
            ui_until = sceKernelGetSystemTimeWide() + UI_HIDE_US;
            if (r == 2) { jump = index; stopped = 1; break; }
            if (!r) {
                if (shown) show_frame(jpg, shown, index, frames, paused);
                continue;
            }
            start_at = seconds(dur[index]) ? now : 0;
            seek_dir = 0;
            if (shown) seek_len = shown;
            next = index;
            break;
        }
        if (hit & PSP_CTRL_SQUARE) {
            seek_sub = 0;
            hemat = !hemat;
            seek_dir = 0;
            if (shown) seek_len = shown;
            start_at = seconds(dur[index]) ? now : 0;
            next = index;
            break;
        }
        if (hit & PSP_CTRL_RTRIGGER) { next = index + 1; break; }
        if (hit & PSP_CTRL_LTRIGGER) { next = (index + count - 1) % count; break; }
        if (hit & PSP_CTRL_TRIANGLE)
            ui_until = sceKernelGetSystemTimeWide() < ui_until ? 0 : sceKernelGetSystemTimeWide() + UI_HIDE_US;
        if ((hit & PSP_CTRL_CROSS) && frames) {
            paused = !paused;
            if (paused) show_frame(jpg, shown, index, frames, 1);
        }
        if (info_poll(index) && paused && shown) show_frame(jpg, shown, index, frames, 1);
        if (paused) { sceDisplayWaitVblankStart(); continue; }

        /* paket pertama ditunggu lama, jadi bisa dibatalkan */
        if (!(frames ? recv_all(s, &len, 4) : recv_wait(s, &len, 4))) {
            sceCtrlPeekBufferPositive(&pad, 1);
            stopped = (pad.Buttons & PSP_CTRL_CIRCLE) != 0;
            held = pad.Buttons;
            break;
        }
        if (len == 0) {                       /* video habis: lanjut otomatis */
            if (frames && (otomatis || play_all || !strcmp(last, "@q"))) next = index + 1;
            break;
        }
        if (len == 0xFFFFFFFEu) {             /* lewati sponsor */
            unsigned int to;
            if (!recv_all(s, &to, 4)) break;
            start_at = to;
            seek_dir = 0; seek_sub = 2;
            if (shown) seek_len = shown;
            next = index;
            break;
        }
        if (len == 0xFFFFFFFFu) { nosub_show = 75; continue; }   /* tanpa subtitle */
        if (len > MAX_JPEG) break;
        if (!recv_all(s, jpg, len) || !recv_all(s, audio[ab], AUDIO_LEN)) break;
        shown = len;
        seek_len = 0;
        frames++;
        if (frames == 1) ui_until = sceKernelGetSystemTimeWide() + UI_HIDE_US;
        seek_tick = frames;
        show_frame(jpg, len, index, tumpuk ? -2 : sceKernelGetSystemTimeWide() < ui_until ? frames : -1, 0);
        if (vol_show) vol_show--;
        if (nosub_show) nosub_show--;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX / 10 * volume,
                                     PSP_AUDIO_VOLUME_MAX / 10 * volume, audio[ab]);
        ab ^= 1;
    }
    sceNetInetClose(s);
    if (next != index) info_close();
    vol_show = 0;
    nosub_show = 0;
    save_settings();
    if (next != index) seek_len = 0;
    if (frames && seconds(dur[index])) {
        now = start_at + elapsed(frames);
        prog[index] = now > seconds(dur[index]) - 20 ? 0 : now * 100 / seconds(dur[index]);
    }
    if (!frames && !stopped && next < 0) message(reason(_(PLAY_FAILED)));
    return next;
}

static void draw_thumb(unsigned int *dst, unsigned char *data, int len) {
    struct jpeg_decompress_struct d;
    struct err_mgr err;
    unsigned char line[TW * 3], *row = line;
    unsigned int x, y;
    d.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = on_jpeg_error;
    if (setjmp(err.jump)) { jpeg_destroy_decompress(&d); return; }
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, data, len);
    jpeg_read_header(&d, TRUE);
    d.out_color_space = JCS_RGB;
    jpeg_start_decompress(&d);
    if (d.output_width == TW && d.output_height == TH) {
        while ((y = d.output_scanline) < TH) {
            jpeg_read_scanlines(&d, &row, 1);
            for (x = 0; x < TW; x++)
                dst[y * TW + x] = 0xFF000000u | (line[x*3+2] << 16) | (line[x*3+1] << 8) | line[x*3];
        }
        jpeg_finish_decompress(&d);
    }
    jpeg_destroy_decompress(&d);
}

static const char *sub_name[4];
static char chan_title[64];

static void draw_subtabs(void) {
    int i, w;
    if (!sub_n) return;
    w = 408 / sub_n;
    text(10, 34, GREY, "L");
    text(463, 34, GREY, "R");
    for (i = 0; i < sub_n; i++) {
        int x = 36 + i * w;
        if (i == sub_i) rect(x, 30, w - 4, 16, ACC);
        text(x + (w - 4) / 2 - width(sub_name[i]) / 2, 34, i == sub_i ? WHITE : GREY, sub_name[i]);
    }
}

/* 30 kartu pertama Home, Musik, dan Following disimpan supaya tidak dimuat ulang */
#define KEEP 30
static struct kept {
    int n, end;
    char name[KEEP][161], dur[KEEP][9], chan[KEEP][48], age[KEEP][40];
    unsigned char prog[KEEP];
    unsigned int thumb[KEEP][TW * TH];
} kept[3];
static const char *kept_key[3] = { "@home", "@music", "@subs" };

static int kept_slot(const char *key) {
    int i;
    for (i = 0; i < 3; i++) if (!strcmp(key, kept_key[i])) return i;
    return -1;
}
static void kept_drop(const char *key) { int i = kept_slot(key); if (i >= 0) kept[i].n = 0; }

static void kept_save(void) {
    int i = kept_slot(last), n = count < KEEP ? count : KEEP;
    if (i < 0 || !n) return;
    kept[i].n = n;
    kept[i].end = at_end && count <= KEEP;
    memcpy(kept[i].name, name, n * sizeof(name[0]));
    memcpy(kept[i].dur, dur, n * sizeof(dur[0]));
    memcpy(kept[i].prog, prog, n);
    memcpy(kept[i].chan, chan_of, n * sizeof(chan_of[0]));
    memcpy(kept[i].age, age_of, n * sizeof(age_of[0]));
    memcpy(kept[i].thumb, thumb, n * sizeof(thumb[0]));
}

static int kept_load(void) {
    char cmd[32], reply[128];
    int i = kept_slot(last), n;
    if (i < 0 || !(n = kept[i].n)) return 0;
    sprintf(cmd, "pakai %s", last);
    quiet = 1;
    ask(cmd, reply);              /* server harus memakai daftar yang sama */
    quiet = 0;
    if (strcmp(reply, "OK")) return 0;
    memcpy(name, kept[i].name, n * sizeof(name[0]));
    memcpy(dur, kept[i].dur, n * sizeof(dur[0]));
    memcpy(prog, kept[i].prog, n);
    memcpy(chan_of, kept[i].chan, n * sizeof(chan_of[0]));
    memcpy(age_of, kept[i].age, n * sizeof(age_of[0]));
    memcpy(thumb, kept[i].thumb, n * sizeof(thumb[0]));
    count = n;
    at_end = kept[i].end;
    return 1;
}

/* ambil satu halaman hasil, mulai dari nomor count */
static void fetch(void) {
    art_n = -1;
    char cmd[96];
    unsigned char n = 0;
    unsigned int len;
    int s, i;

    if (at_end || count >= MAX_ITEMS) return;
    if (!count && kept_load()) return;
    sprintf(cmd, "T %d %s\n", count, last);
    s = request(cmd);
    if (s < 0) {
        if (!wait_server()) return;
        count = at_end = 0;             /* server baru: ambil dari awal */
        sprintf(cmd, "T 0 %s\n", last);
        if ((s = request(cmd)) < 0) return;
    }
    got = 0;
    if (!count) skel = tunggu_bahasa ? 2 : sub_n ? 3 : !strcmp(last, "@home") ? 1 : 2;
    if (recv_wait(s, &n, 1)) {
        if (n == 0) at_end = 1;
        for (i = 0; i < n && count < MAX_ITEMS; i++) {
            memset(name[count], 0, sizeof(name[0]));
            memset(dur[count], 0, sizeof(dur[0]));
            memset(thumb[count], 0, sizeof(thumb[0]));
            if (!recv_wait(s, name[count], 160) || !recv_wait(s, dur[count], 8) || !recv_wait(s, &prog[count], 1) ||
                !recv_wait(s, chan_of[count], 48) || !recv_wait(s, age_of[count], 40) ||
                !recv_wait(s, &len, 4) || len > MAX_JPEG || !recv_wait(s, jpg, len)) break;
            if (len) draw_thumb(thumb[count], jpg, len);
            count++;
            load_done = (i + 1) * 100 / n;
        }
    }
    skel = 0;
    sceNetInetClose(s);
    if (pindah_tab) { count = at_end = 0; return; }   /* dibatalkan: jangan simpan sebagian */
    kept_save();
}

static int choose(const char *head, const char *what, const char *yes, const char *no);

static int is_soon(int index) { return !strcmp(dur[index], "SOON"); }

/* tanya server apakah premiere sudah tayang. 1 = boleh diputar, 0 = dialog sudah ditampilkan */
static int premiere(int index) {
    char cmd[24], reply[128], what[192], unit = 0;
    int n = 0, type = 1;
    const char *label = "OK";
    sprintf(cmd, "tayang %d", index);
    notice("YouPocket", _(PLEASE_WAIT));
    quiet = 1; ask(cmd, reply); quiet = 0;
    if (!strncmp(reply, "0 ", 2)) {
        snprintf(dur[index], sizeof(dur[0]), "%.8s", reply + 2);
        return 1;
    }
    if (!strcmp(reply, _(NO_SERVER))) { message(_(NO_SERVER)); return 0; }
    if (!strcmp(reply, _(R_NO_REPLY))) { message(_(R_NO_REPLY)); return 0; }
    if (sscanf(reply, "%d %c", &n, &unit) == 2 && n > 0)
        snprintf(what, sizeof(what), unit == 'm' ? _(PREM_M) : unit == 'h' ? _(PREM_H) : _(PREM_D), n);
    else snprintf(what, sizeof(what), "%s", _(PREM_X));
    sfx(7);
    dialog(&UI_DLG_PREMIERE, what, 1, &type, &label);
    while (running && !(key() & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS))) {}
    release();
    return 0;
}

/* detik awal: posisi tersimpan jika dipilih lanjutkan, selain itu 0 */
static int resume_at(int index) {
    char cmd[24], reply[128], what[64];
    int sec = 0;
    sprintf(cmd, "posisi %d", index);
    ask(cmd, reply);
    if (sscanf(reply, "%d", &sec) != 1 || sec <= 0) return 0;
    sprintf(what, _(RESUME_Q), sec / 60, sec % 60);
    {
        static const int type[3] = { 0, 2, 1 };
        const char *label[3] = { _(RESUME), _(RESTART), _(CANCEL) };
        dialog(&UI_DLG_CONFIRM, what, 3, type, label);
    }
    while (running) {
        unsigned int k = key();
        if (k & PSP_CTRL_CROSS) return sec;
        if (k & PSP_CTRL_SQUARE) return 0;
        if (k & PSP_CTRL_CIRCLE) return -1;
    }
    return -1;
}

static int results(void);
static void keyboard(void);
static void open_list(const char *what);
static void remember_search(const char *q);
static void search(void);

static void picture(int x, int y, int w, int h, int n) {
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            vram[back][(y + j) * 512 + x + i] = thumb[n][(j * TH / h) * TW + i * TW / w];
    if (prog[n]) { fill(x, y + h - 4, w, 4, GREY); fill(x, y + h - 4, w * prog[n] / 100, 4, ACC); }
}

/* teks beberapa baris dalam lebar tertentu; dipotong di spasi, "..." bila tidak muat.
   Mengembalikan sisa teks yang tidak tampil. */
static const char *wrap(int x, int y, int w, int lines, unsigned int col, const char *s) {
    char line[200];
    while (*s && lines--) {
        const char *start, *p, *rest;
        int len = 0, space = 0;
        while (*s == ' ') s++;
        start = s;
        while (*s) {
            p = s;
            next_cp(&p);
            memcpy(line + len, s, p - s);
            line[len + (p - s)] = 0;
            if (width(line) > w || len > 180) break;
            if (*s == ' ') space = len;
            len += p - s;
            s = p;
        }
        if (*s && *s != ' ' && space) { len = space; s = start + space; }
        line[len] = 0;
        for (rest = s; *rest == ' '; rest++) {}
        if (!lines && *rest && col) {          /* baris terakhir: beri tempat untuk "..." */
            int full = len;
            while (len && width(line) + width("...") > w) {
                do len--; while (len && ((unsigned char)line[len] & 0xC0) == 0x80);
                line[len] = 0;
            }
            if (len < full && start[len] != ' ') {    /* jangan berhenti di tengah kata */
                int i = len;
                while (i && line[i - 1] != ' ') i--;
                if (i) len = i;
            }
            while (len && line[len - 1] == ' ') len--;
            strcpy(line + len, "...");
        }
        if (col) text(x, y, col, line);
        y += 14;
    }
    while (*s == ' ') s++;
    return s;
}

/* judul panjang di kartu terpilih berjalan; 1 = sedang berjalan (layar perlu digambar terus) */
static int title(int x, int y, int w, const char *s, int focus, int ms) {
    int period, off;
    if (!focus || !*wrap(x, y, w, 2, 0, s)) { wrap(x, y, w, 2, WHITE, s); return 0; }
    period = width(s) + 40;
    off = ms > 600 ? (ms - 600) * 3 / 100 % period : 0;     /* 30 piksel/detik */
    clip_l = x; clip_r = x + w;
    text(x - off, y + 6, WHITE, s);
    text(x - off + period, y + 6, WHITE, s);
    clip_l = clip_r = 0;
    return 1;
}

static int send_d(int index, int height) {
    char cmd[24];
    unsigned char r = 2;
    int s;
    sprintf(cmd, "D %d %d\n", index, height);
    s = request(cmd);
    if (s >= 0) { got = 0; recv_wait(s, &r, 1); sceNetInetClose(s); }
    return r;
}

static void download(int index) {
    int r = send_d(index, 0), h = 0;
    if (r == 4) {                        /* belum ada: tanya resolusi */
        static const int type[3] = { 0, 2, 1 };
        const char *label[3] = { "360p", "240p", _(CANCEL) };
        char what[80];
        const char *end = name[index];
        while (*end) {                   /* judul panjang dipotong tanpa memenggal huruf */
            const char *p = end;
            next_cp(&p);
            if (p - name[index] > 70) break;
            end = p;
        }
        snprintf(what, sizeof(what), "%.*s%s", (int)(end - name[index]), name[index], *end ? "..." : "");
        dialog(&UI_DLG_DOWNLOAD, what, 3, type, label);
        while (running && !h) {
            unsigned int k = key();
            if (k & PSP_CTRL_CROSS) h = 360;
            if (k & PSP_CTRL_SQUARE) h = 240;
            if (k & PSP_CTRL_CIRCLE) return;
        }
        r = send_d(index, h);
    }
    message(r == 1 ? _(DL_START) : r == 0 ? _(DL_REMOVED) : r == 3 ? _(DL_BUSY) : _(FAILED));
}

static void queue(int index) {
    char cmd[16];
    unsigned char r = 2;
    int s;
    sprintf(cmd, "Q %d\n", index);
    s = request(cmd);
    if (s >= 0) { got = 0; recv_wait(s, &r, 1); sceNetInetClose(s); }
    message(r == 1 ? _(Q_ADD) : r == 0 ? _(Q_DEL) : _(FAILED));
}

/* panel dari bawah; hasil nomor pilihan atau -1 */
static int sheet(const char *title, const char **item, int n, const Image_ *const *icons) {
    int sel = 0, i, p, top = 248 - 30 - n * 19;
    memcpy(new_screen, vram[back ^ 1], sizeof(new_screen));
    for (i = 0; i < 512 * 272; i++) new_screen[i] = 0xFF000000u | ((new_screen[i] >> 2) & 0x3F3F3F);
    for (p = 1; running;) {
        int y = 272 - (272 - top) * p / 6;
        unsigned int k;
        memcpy(vram[back], new_screen, sizeof(new_screen));
        pspDebugScreenSetBase((u32 *)vram[back]);
        fill(0, y, 480, 272 - y, CARD);
        fill(0, y, 480, 2, ACC);
        if (p == 6) {
            wrap(14, top + 9, 450, 1, WHITE, title);
            for (i = 0; i < n; i++) {
                if (i == sel) rect(12, top + 26 + i * 19, 456, 18, ACC);
                if (icons) draw_tint(icons[i], 22, top + 28 + i * 19, i == sel ? WHITE : ACC);
                text(icons ? 44 : 22, top + 31 + i * 19, WHITE, item[i]);
            }
            icon(20, 260, 0, _(SELECT_));
            icon(150, 260, 1, _(BACK));
        }
        flip();
        if (p < 6) { p++; continue; }
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + n - 1) % n;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % n;
        if (k & PSP_CTRL_CROSS) return sel;
        if (k & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) break;
    }
    return -1;
}

static void big_art(int x, int y, int w, int h) { picture(x, y, w, h, art_n); }
#define PEND_MAX (192 * 1024)
static unsigned char pend_buf[PEND_MAX];
static int pend = -1, pend_len;

static void pend_cancel(void) {
    if (pend >= 0) sceNetInetClose(pend);
    pend = -1;
}

static void pend_start(void) {
    char cmd[96];
    if (pend >= 0 || at_end || count >= MAX_ITEMS) return;
    sprintf(cmd, "T %d %s\n", count, last);
    pend = request(cmd);
    pend_len = 0;
}

/* baca yang sudah datang; setelah server menutup sambungan, urai */
static void pend_poll(void) {
    unsigned char *p = pend_buf + 1, *end;
    unsigned int len;
    int i, n, room;
    if (pend < 0) return;
    while ((room = PEND_MAX - pend_len) > 0) {
        n = (int)sceNetInetRecv(pend, pend_buf + pend_len, room, 0x80);
        if (n == 0) break;
        if (n < 0 || n > room) return;
        pend_len += n;
    }
    pend_cancel();
    if (!pend_len) return;
    if (!pend_buf[0]) at_end = 1;
    end = pend_buf + pend_len;
    for (i = 0; i < pend_buf[0] && count < MAX_ITEMS && p + 261 <= end; i++) {
        memcpy(name[count], p, 160);
        memcpy(dur[count], p + 160, 8);
        prog[count] = p[168];
        memcpy(chan_of[count], p + 169, 48);
        memcpy(age_of[count], p + 217, 40);
        memcpy(&len, p + 257, 4);
        p += 261;
        if (len > MAX_JPEG || len > (unsigned int)(end - p)) break;
        memset(thumb[count], 0, sizeof(thumb[0]));
        if (len) draw_thumb(thumb[count], p, len);
        p += len;
        count++;
    }
}

static int follow_list;     /* 1 = "Video terbaru": satu kolom, kiri/kanan ganti halaman */
/* 0 = kembali/pindah tab, 1 = sub-tab kanan, -1 = sub-tab kiri */
static int results(void) {
    int sel = 0, i;
    int root = !strcmp(last, "@home");   /* isi tab */
    int shown_sel = -1;
    u64 sel_t0 = 0;
    ax = ay = 40;
    while (running && count) {
        unsigned int k;
        int base, tick = sceKernelGetSystemTimeWide() / 80000;
        sfx_kb = 0;
        pend_poll();
        if (sel >= count && pend < 0) sel = count - 1;
        int cols = follow_list ? 1 : 2, n = cols * 3, cw = follow_list ? 464 : 228;
        int top = sub_n ? 50 : 36, step = sub_n ? 64 : 70, run = 0, ms;
        base = sel / n * n;
        int i_sel = sel - base;
        if (sel != shown_sel) { shown_sel = sel; sel_t0 = sceKernelGetSystemTimeWide(); }
        ms = (int)((sceKernelGetSystemTimeWide() - sel_t0) / 1000);
        glide(6 + (i_sel % cols) * 236, top + (i_sel / cols) * step - 2);
        if (pend >= 0 || toast_on()) moving = 1;
        begin(root ? 0 : sub_n ? "" : !strcmp(last, "@his") ? _(HISTORY)
                  : !strcmp(last, "@res") ? _(CONTINUE_W) : !strcmp(last, "@off") ? _(OFFLINE)
                  : !strcmp(last, "@ch") ? chan_title : !strcmp(last, "@q") ? _(QUEUE)
                  : !strcmp(last, "@subs") ? _(FOLLOWING) : !strcmp(last, "@rel") ? _(RELATED)
                  : !strcmp(last, "@pl") ? "Playlist" : !strcmp(last, "@live") ? _(LIVE_TAB) : last);
        draw_subtabs();
        rect(ax, ay, cw + 4, 66, ACC);
        for (i = 0; i < n && base + i < count; i++) {
            int cx = 8 + (i % cols) * 236, cy = top + (i / cols) * step, v = base + i;
            int tw = cw - 98, dw = width(dur[v]) + 6, dx = cx + 88 - dw;
            rect(cx, cy, cw, 62, CARD);
            picture(cx + 3, cy + 7, 85, 48, v);
            run |= title(cx + 94, cy + 5, tw, name[v], v == sel, ms);
            clip_l = cx + 94; clip_r = cx + 94 + tw;
            text(cx + 94, cy + 35, GREY, chan_of[v]);
            {
                const char *sisa = strstr(age_of[v], " - ");   /* server: "BARU - 5 jam lalu" */
                if (sisa) {
                    int lw = width(_(NEW)) + 6;
                    fill(cx + 94, cy + 46, lw, 13, ACC);
                    text(cx + 97, cy + 49, 0xFF220E10u, _(NEW));
                    text(cx + 100 + lw, cy + 49, GREY, sisa + 3);
                } else text(cx + 94, cy + 49, GREY, age_of[v]);
            }
            clip_l = clip_r = 0;
            fill(dx, cy + 38, dw, 13, !strcmp(dur[v], "LIVE") ? 0xFF2828C6u : is_soon(v) ? 0xFF20A8F0u : 0xFF000000u);
            text(dx + 3, cy + 41, is_soon(v) ? 0xFF101820u : WHITE, dur[v]);
        }
        for (i = count > base ? count - base : 0; pend >= 0 && i < n; i++) {
            int cx = 8 + (i % cols) * 236, cy = top + (i / cols) * step, h = (tick * 4) % 48;
            rect(cx, cy, cw, 62, CARD);
            fill(cx + 3, cy + 7, 85, 48, 0xFF2A1C1Cu);
            fill(cx + 3, cy + 55 - h, 85, h, GREY);
            fill(cx + 94, cy + 16, 120, 6, GREY);
            fill(cx + 94, cy + 32, 80, 6, GREY);
        }
        if (run) moving = 1;
        {
            Tombol t[6] = { { "X", _(PLAY), 1 }, { "/\\", _(OPTIONS_BTN), 4 }, { "[]", _(SAVE_BTN), 3 } };
            int m = 3;
            if (!root) t[m++] = (Tombol){ "O", _(BACK), 9 };
            if (root || sub_n) t[m++] = (Tombol){ "L/R", "Tab", 8 };
            t[m++] = (Tombol){ "START", !strcmp(last, "@ch") ? _(RELOAD) : _(NEW), 2 };
            footer(t, m);
        }
        flip();
        k = auto_start ? PSP_CTRL_CROSS : input();
        if (root && switch_tab(k)) break;
        if (sub_n && (k & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER |
                           (follow_list ? PSP_CTRL_LEFT | PSP_CTRL_RIGHT : 0)))) {
            pend_cancel();
            return (k & (PSP_CTRL_RTRIGGER | PSP_CTRL_RIGHT)) ? 1 : -1;
        }
        if (sel >= count) k &= PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_CIRCLE;
        if (k & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE | PSP_CTRL_START)) pend_cancel();
        if (k & PSP_CTRL_SQUARE) {
            char cmd[24], reply[128];
            sprintf(cmd, "fav %d", sel);
            quiet = 1; ask(cmd, reply); quiet = 0;
            toast(!strcmp(reply, "SIMPAN") ? _(SAVED_OK) : !strcmp(reply, "LEPAS") ? _(REMOVED_OK) : _(FAILED));
            if (!strncmp(last, "@fav", 4)) { count = at_end = 0; fetch(); sel = 0; }
            continue;
        }
        if (k & PSP_CTRL_TRIANGLE) {
            const char *item[5];
            char cmd[24], reply[128];
            int off = !strcmp(last, "@off"), c;
            item[0] = _(CHANNEL); item[1] = off ? _(DELETE) : _(DOWNLOAD);
            item[2] = _(QUEUE_TAB); item[3] = _(FOLLOW_SHORT); item[4] = _(TO_MUSIC);
            {
                const Image_ *ic[5] = { &UI_OPT_CHANNEL, &UI_OPT_DOWNLOAD, &UI_OPT_QUEUE,
                                        &UI_OPT_FOLLOW, &UI_OPT_MOVE };
                c = sheet(name[sel], item, 5, ic);
            }
            release();
            if (c == 0) {
                sprintf(cmd, "nama %d", sel);
                quiet = 1; ask(cmd, chan_title); quiet = 0;
                sprintf(query, "@ch %d", sel);
                strcpy(last, query);
                query[0] = 0;
                count = at_end = sel = 0;
                sub_n = 0; follow_list = 0; replaced = 1; root = 0;
                fetch();
                strcpy(last, "@ch");
            } else if (c == 1) {
                if (!off && is_soon(sel) && !premiere(sel)) continue;
                download(sel);
                if (off) { count = at_end = 0; fetch(); sel = 0; }
            } else if (c == 2) {
                queue(sel);
                if (!strcmp(last, "@q")) { count = at_end = 0; fetch(); sel = 0; }
            } else if (c == 3) {
                follow(sel);
                kept_drop("@subs");
            } else if (c == 4) {
                sprintf(cmd, "pindah %d", sel);
                quiet = 1; ask(cmd, reply); quiet = 0;
                toast(!strcmp(reply, "MUSIK") ? _(IN_MUSIC) : !strcmp(reply, "VIDEO") ? _(IN_VIDEO) : _(FAILED));
                if (!strncmp(last, "@fav", 4)) { count = at_end = 0; fetch(); sel = 0; }
            }
            continue;
        }
        if ((k & PSP_CTRL_LEFT) && sel > 0) sel--;
        if (k & PSP_CTRL_UP) sel = sel - cols > 0 ? sel - cols : 0;
        if (k & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) {
            sel += (k & PSP_CTRL_RIGHT) ? 1 : cols;
            if (sel >= count - 1) pend_start();
            if (sel >= count + (pend >= 0 ? n : 0)) sel = count + (pend >= 0 ? n : 0) - 1;
        }
        if (k & PSP_CTRL_CROSS) {
            int v;
            if (auto_start) {                  /* putar semua: lewati yang belum tayang */
                for (v = sel; v < count && is_soon(v); v++) {}
                if (v < count) sel = v;
            }
            if (is_soon(sel) && !premiere(sel)) { auto_start = 0; continue; }
            v = sel;
            start_at = auto_start ? 0 : resume_at(sel);
            auto_start = 0;
            if (start_at < 0) continue;
            {
                int f, x0 = 11 + (i_sel % cols) * 236, y0 = top + (i_sel / cols) * step + 7;
                music_hold = 1;
                art_n = sel;
                for (f = 1; f <= 12 && running; f++) {
                    begin("");
                    big_art(x0 + (144 - x0) * f / 12, y0 + (50 - y0) * f / 12, 85 + 107 * f / 12, 48 + 60 * f / 12);
                    flip();
                    sceKernelDelayThread(16 * 1000);
                }
            }
            hemat = hemat_awal;
            while (v >= 0 && running) {
                sel = v;
                v = play(sel);
                if (jump >= 0) v = -1;
                if (v != sel) start_at = 0;
                {                              /* premiere yang belum tayang dilewati */
                    int back_dir = v >= 0 && v != sel + 1 && v == (sel + count - 1) % count;
                    while (v >= 0 && v != sel) {
                        if (v >= count) { fetch(); if (v >= count) { v = -1; break; } }
                        if (!is_soon(v)) break;
                        v = back_dir ? (v + count - 1) % count : v + 1;
                    }
                }
            }
            music_hold = 0;
            play_all = 0;
            if (jump >= 0) {                  /* pindah ke video terkait */
                sprintf(query, "@rel %d", jump);
                jump = -1;
                strcpy(last, query);
                query[0] = 0;
                count = at_end = sel = 0;
                sub_n = 0; follow_list = 0;
                fetch();
                strcpy(last, "@rel");
                root = 0;
                replaced = 1;
                continue;
            }
        }
        if (k & PSP_CTRL_START) {
            char reply[128];
            if (root) { notice(_(HOME), _(NEW_TIPS)); ask("segar", reply); }
            else if (!strcmp(last, "@music")) { notice(_(MUSIC), _(NEW_TIPS)); ask("segar_musik", reply); }
            kept_drop(last);
            int lama = count, lama_end = at_end, lama_sel = sel;
            count = at_end = sel = 0;
            if (root) break;
            fetch();
            if (!count && !strcmp(last, "@ch")) {   /* gagal: pakai lagi daftar lama */
                count = lama; at_end = lama_end; sel = lama_sel;
                message(reason(_(FAILED)));
            }
            continue;
        }
        if (!root && (k & PSP_CTRL_CIRCLE)) break;
    }
    pend_cancel();
    return 0;
}

static void search(void) {
    strcpy(last, query);
    count = 0;
    at_end = 0;
    fetch();
    if (count) results();
    else message(reason(_(EMPTY)));
}

static void menu(const char *head, const char **item, int n, int sel);

/* buka daftar video khusus; "@rel 3" dikirim sekali, lalu disebut "@rel" */
static void open_list(const char *what) {
    char *space;
    strcpy(last, what);
    count = at_end = 0;
    fetch();
    if ((space = strchr(last, ' '))) *space = 0;
    if (!strcmp(last, "@plx")) strcpy(last, "@pl");
    if (count) results();
    else message(reason(_(EMPTY)));
}

/* ambil ulang daftar playlist sampai nomor sel tersedia */
static void load_playlists(const char *what, int sel) {
    strcpy(last, what);
    count = at_end = 0;
    do fetch(); while (running && !at_end && count && count <= sel && count < MAX_ITEMS);
}

/* layar kosong: -1/1 = ganti sub-tab, 2 = muat ulang, 3 = SELECT, 0 = kembali */
static int empty_view(const char *hint) {
    begin(sub_n ? "" : 0);
    draw_subtabs();
    draw_tint(&UI_EMPTY, 212, 82, ACC);
    text(240 - width(_(EMPTY_TAB)) / 2, 150, WHITE, _(EMPTY_TAB));
    wrap(40, 172, 400, 2, GREY, hint);
    FOOTER({ "O", _(BACK), 9 }, { "L/R", "Tab", 8 }, { "START", _(NEW), 2 });
    flip();
    while (running) {
        unsigned int k = key();
        if (k & PSP_CTRL_LTRIGGER) return -1;
        if (k & PSP_CTRL_RTRIGGER) return 1;
        if (sub_n == 2 && (k & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))) return 1;   /* Following */
        if (k & PSP_CTRL_START) return 2;
        if (k & PSP_CTRL_SELECT) return 3;
        if (k & PSP_CTRL_CIRCLE) break;
    }
    return 0;
}

/* kisi 3x2 kartu playlist dengan thumbnail gabungan 4 video */
static int playlist_screen(const char *what) {
    int sel = 0, i, own = tab, subs = sub_n;
    int saved = !strcmp(what, "@plsaved"), music = !strcmp(what, "@plm");
    int top = subs ? 48 : 34;
    load_playlists(what, 0);
    ax = 6; ay = top;
    while (running && tab == own) {
        unsigned int k;
        int base;
        sfx_kb = 0;
        if (!count) {
            int r = empty_view(saved ? _(NO_SAVED_PL) : reason(_(EMPTY)));
            if (r == 2) { load_playlists(what, 0); continue; }
            if (r == 3 && music) { pl_mode = 1; query[0] = 0; tab = P_FIND; return 0; }
            if (r == 3) continue;
            return r;
        }
        if (sel >= count) sel = count - 1;
        base = sel / 6 * 6;
        glide(6 + (sel % 3) * 158, top + (sel - base) / 3 * 100);
        if (toast_on()) moving = 1;
        begin(subs ? "" : "Playlist");
        draw_subtabs();
        rect(ax - 2, ay - 2, 156, 102, ACC);
        for (i = 0; i < 6 && base + i < count; i++) {
            int cx = 6 + (i % 3) * 158, cy = top + (i / 3) * 100;
            char t[32];
            rect(cx, cy, 152, 98, CARD);
            picture(cx + 12, cy + 2, 128, 70, base + i);
            fill(cx + 75, cy + 2, 2, 70, CARD);          /* garis pemisah 4 gambar */
            fill(cx + 12, cy + 36, 128, 2, CARD);
            wrap(cx + 6, cy + 74, 140, 1, WHITE, name[base + i]);
            snprintf(t, sizeof(t), "%s video", dur[base + i]);
            text(cx + 6, cy + 87, GREY, t);
        }
        {
            Tombol t[5] = { { "X", _(OPEN), 1 }, { "/\\", _(OPTIONS_BTN), 4 }, { "[]", _(SAVE_BTN), 3 },
                            { "O", _(BACK), 9 }, { "SELECT", _(FIND), 2 } };
            footer(t, music ? 5 : 4);
        }
        flip();
        k = input();
        if (subs && (k & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) return (k & PSP_CTRL_RTRIGGER) ? 1 : -1;
        if (!subs && switch_tab(k)) return 0;
        if (k & PSP_CTRL_CIRCLE) return 0;
        if (music && (k & PSP_CTRL_SELECT)) { pl_mode = 1; query[0] = 0; tab = P_FIND; return 0; }
        if (k & PSP_CTRL_START) { load_playlists(what, 0); sel = 0; continue; }
        if ((k & PSP_CTRL_LEFT) && sel > 0) sel--;
        if (k & PSP_CTRL_UP) sel = sel >= 3 ? sel - 3 : 0;
        if (k & (PSP_CTRL_RIGHT | PSP_CTRL_DOWN)) {
            sel += (k & PSP_CTRL_RIGHT) ? 1 : 3;
            if (sel >= count && !at_end) fetch();
            if (sel >= count) sel = count - 1;
        }
        if (k & (PSP_CTRL_CROSS | PSP_CTRL_TRIANGLE)) {
            int c = 0;
            char go[16];
            if (k & PSP_CTRL_TRIANGLE) {
                const char *item[4];
                item[0] = _(OPEN); item[1] = _(PLAY_ALL); item[2] = _(SHUFFLE); item[3] = _(TO_MUSIC);
                c = sheet(name[sel], item, 4, NULL);
                release();
                if (c < 0) continue;
            }
            if (c == 3) {
                char cmd[24], reply[128];
                sprintf(cmd, "pindahpl %d", sel);
                quiet = 1; ask(cmd, reply); quiet = 0;
                toast(!strcmp(reply, "MUSIK") ? _(IN_MUSIC) : !strcmp(reply, "VIDEO") ? _(IN_VIDEO) : _(FAILED));
                load_playlists(what, sel);
                continue;
            }
            sprintf(go, "%s %d", c == 2 ? "@plx" : "@pl", sel);
            play_all = auto_start = c > 0;
            sub_n = 0;
            open_list(go);
            sub_n = subs;
            play_all = auto_start = 0;
            if (tab != own) return 0;
            load_playlists(what, sel);
            release();
        }
        if (k & PSP_CTRL_SQUARE) {
            char cmd[24], reply[128];
            sprintf(cmd, "simpan %d", sel);
            quiet = 1; ask(cmd, reply); quiet = 0;
            toast(!strcmp(reply, "SIMPAN") ? _(PL_SAVED) : !strcmp(reply, "LEPAS") ? _(PL_REMOVED) : _(FAILED));
            if (saved) load_playlists(what, sel);
        }
    }
    return 0;
}

/* cari sesuai mode di layar Cari */
static void do_search(void) {
    if (pl_mode) {
        char what[64];
        snprintf(what, sizeof(what), "@plq %s", query);
        playlist_screen(what);
    } else {
        remember_search(query);
        search();
    }
}

static void section(int music) {
    static const char *mkey[3] = { "@music", "@favm", "@plm" };
    static const char *skey[4] = { "@plsaved", "@off", "@q", "@favv" };
    int n = music ? 3 : 4, r;
    sub_i = 0;
    while (running && tab == P_LIB) {
        const char *what = music ? mkey[sub_i] : skey[sub_i];
        sub_n = n;
        if (music) { sub_name[0] = _(FOR_YOU); sub_name[1] = _(FAVORITES); sub_name[2] = _(PL_MUSIC); }
        else { sub_name[0] = "Playlist"; sub_name[1] = _(DL_TAB); sub_name[2] = _(QUEUE_TAB); sub_name[3] = _(FAVORITES); }
        replaced = 0;
        release();
        if (!strncmp(what, "@pl", 3)) r = playlist_screen(what);
        else {
            strcpy(last, what);
            count = at_end = 0;
            fetch();
            if (count) {
                r = results();
                if (!r && (replaced || !count)) continue;
            } else {
                r = empty_view(reason(_(EMPTY)));
                if (r == 2 || r == 3) { if (r == 2 && sub_i == 0 && music) kept_drop("@music"); continue; }
            }
        }
        if (!r) break;
        sub_i = (sub_i + r + n) % n;
    }
    sub_n = 0;
    release();
}

static void more(void) {
    static const Image_ *const ic[4] = { &UI_MORE_CHANNEL, &UI_MORE_PLAYLIST, &UI_MORE_STATS, &UI_MORE_DOWNLOAD };
    const char *item[4];
    int sel = 0, n, i, tick = 0, percent = -1;
    SceCtrlData pad;
    release();
    while (running && tab == P_LIB) {
        unsigned int k = 0;
        item[0] = _(SUBS_MANAGE); item[1] = _(PLAYLIST_FIND);
        item[2] = _(STATS); item[3] = _(DOWNLOADS);
        if (tick % 40 == 0) {                        /* kemajuan unduhan tiap 2 detik */
            char reply[128];
            quiet = 1; ask("unduh", reply); quiet = 0;
            if (sscanf(reply, "%d", &percent) != 1) percent = -1;
        }
        begin(_(MORE));
        for (i = 0; i < 4; i++) {
            int y = 36 + i * 48;
            rect(12, y, 456, 42, i == sel ? ACC : CARD);
            draw_tint(ic[i], 26, y + 11, i == sel ? WHITE : ACC);
            text(58, y + 17, WHITE, item[i]);
            if (i == 3 && percent >= 0) {
                char t[8];
                sprintf(t, "%d%%", percent);
                fill(230, y + 18, 180, 6, GREY);
                fill(230, y + 18, 180 * percent / 100, 6, i == sel ? WHITE : ACC);
                text(454 - width(t), y + 17, WHITE, t);
            }
        }
        icon(20, 260, 0, _(SELECT_));
        icon(150, 260, 1, _(BACK));
        flip();
        for (tick++; running && !k && tick % 10; tick++) {       /* tunggu tombol, maks 0,5 detik */
            sceCtrlPeekBufferPositive(&pad, 1);
            k = pad.Buttons & ~held;
            held = pad.Buttons;
            if (k) beep(k);
            else sceKernelDelayThread(50 * 1000);
        }
        if (k & PSP_CTRL_UP) sel = (sel + 3) % 4;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % 4;
        if (k & PSP_CTRL_CIRCLE) break;
        if (!(k & PSP_CTRL_CROSS)) continue;
        if (sel == 0) {
            n = server_menu("M subs\n", _(SUBS_MANAGE));
            if (n >= 0 && confirm(_(Q_UNFOLLOW))) {
                kept_drop("@subs");
                char act[24], reply[128];
                sprintf(act, "berhenti %d", n);
                ask(act, reply);
            }
        }
        else if (sel == 1) { pl_mode = 1; tab = P_FIND; query[0] = 0; }
        else if (sel == 2) server_menu("M stat\n", _(STATS));
        else server_menu("M dl\n", _(DOWNLOADS));
        release();
        tick = 0;
    }
    release();
}

#define MAX_CARI 8
static int load_searches(char list[MAX_CARI][64]) {
    int n = 0;
    FILE *f = baca("data/cari.txt");
    if (!f) return 0;
    while (n < MAX_CARI && fgets(list[n], 64, f)) {
        list[n][strcspn(list[n], "\r\n")] = 0;
        if (list[n][0]) n++;
    }
    fclose(f);
    return n;
}

static void remember_search(const char *q) {
    char list[MAX_CARI][64];
    int i, n = load_searches(list), kept = 1;
    FILE *f = tulis("data/cari.txt");
    if (!f) return;
    fprintf(f, "%s\n", q);
    for (i = 0; i < n && kept < MAX_CARI; i++)
        if (strcmp(list[i], q)) { fprintf(f, "%s\n", list[i]); kept++; }
    fclose(f);
}

static void keyboard(void) {
    static const char *row[4] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.&'" };
    static char list[MAX_CARI][64];
    int x = 0, y = 0, i, j, h = 0, first = 0;   /* y: -2 mode, -1 riwayat, 0..3 tombol */
    int n = load_searches(list);
    ax = 19; ay = 86;
    while (running) {
        unsigned int k;
        int len = strlen(query);
        const char *tail = query + (len > 34 ? len - 34 : 0);
        char c[2] = { 0, 0 };
        begin(0);
        glide(19 + x * 44, 86 + (y < 0 ? 0 : y) * 36);
        rect(16, 30, 280, 24, CARD);
        text(28, 38, len ? WHITE : GREY, len ? tail : pl_mode ? _(PLAYLIST_FIND) : _(TYPE_TITLE));
        if (len) rect(28 + width(tail), 37, 2, 10, ACC);
        if (y == -2) rect(302, 28, 164, 28, WHITE);
        rect(304, 30, 160, 24, CARD);
        rect(pl_mode ? 385 : 307, 33, 76, 18, ACC);
        text(345 - width("Video") / 2, 38, WHITE, "Video");
        text(423 - width("Playlist") / 2, 38, WHITE, "Playlist");
        if (n) {                                   /* riwayat pencarian, mendatar */
            int cx;
            if (h < first) first = h;
            while (first < h) {                    /* geser sampai pilihan terlihat */
                for (i = first, cx = 38; i <= h; i++) cx += (width(list[i]) > 130 ? 130 : width(list[i])) + 22;
                if (cx <= 470) break;
                first++;
            }
            draw_tint(&UI_SEARCH_HISTORY, 18, 62, ACC);
            for (i = first, cx = 38; i < n; i++) {
                int w = width(list[i]) > 130 ? 130 : width(list[i]);
                if (cx + w + 16 > 464) break;
                rect(cx, 58, w + 16, 22, y == -1 && i == h ? ACC : CARD);
                clip_l = cx + 8; clip_r = cx + 8 + w;
                text(cx + 8, 65, WHITE, list[i]);
                clip_l = clip_r = 0;
                cx += w + 22;
            }
        } else text(18, 65, GREY, _(NO_RECENT));
        if (y >= 0) rect(ax, ay, 44, 36, ACC);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 10; i++) {
                rect(21 + i * 44, 88 + j * 36, 40, 32, CARD);
                c[0] = row[j][i];
                text(38 + i * 44, 100 + j * 36, WHITE, c);
            }
        if (y < 0)
            FOOTER({ "X", y == -2 ? "" : _(FIND), 1 }, { "O", _(BACK), 6 },
                   { "SELECT", "Video / Playlist", 7 }, { "L/R", "Tab", 8 });
        else
            FOOTER({ "X", _(TYPE), 1 }, { "[]", _(DELETE), 3 }, { "/\\", _(SPACE), 4 },
                   { "START", _(FIND), 2 }, { "SELECT", "Video / Playlist", 7 }, { "L/R", "Tab", 8 });
        flip();
        sfx_kb = y >= 0;
        k = input();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_LEFT) {
            if (y >= 0) x = (x + 9) % 10;
            else if (y == -1) h = (h + n - 1) % n;
        }
        if (k & PSP_CTRL_RIGHT) {
            if (y >= 0) x = (x + 1) % 10;
            else if (y == -1) h = (h + 1) % n;
        }
        if (k & PSP_CTRL_UP) { y = y == -2 ? 3 : y - 1; if (y == -1 && !n) y = -2; }
        if (k & PSP_CTRL_DOWN) { y = y == 3 ? -2 : y + 1; if (y == -1 && !n) y = 0; }
        if (k & PSP_CTRL_SELECT) pl_mode = !pl_mode;
        if (k & PSP_CTRL_CROSS) {
            if (y == -2) pl_mode = !pl_mode;
            else if (y == -1) strcpy(query, list[h]);
            else if (len < 50) { query[len] = row[y][x]; query[len + 1] = 0; }
        }
        if ((k & PSP_CTRL_TRIANGLE) && len && len < 50) strcat(query, " ");
        if ((k & PSP_CTRL_SQUARE) && len) query[strlen(query) - 1] = 0;
        if (query[0] && ((k & PSP_CTRL_START) || ((k & PSP_CTRL_CROSS) && y == -1))) {
            do_search();
            release();
            n = load_searches(list);
            h = first = 0;
            if (y == -1 && !n) y = 0;
        }
        if (tab != P_FIND) return;
        if (k & PSP_CTRL_CIRCLE) { tab = P_HOME; return; }
    }
}

static void save_settings(void) {
    FILE *f = tulis("data/setting.txt");
    if (f) { fprintf(f, "%d %d %d %d %d %d %d %d %d %s %d %d\n", hemat_awal, otomatis, lompat, tema, lang, volume, sub_en,
                   subtitle, sub_size, sub_code, sponsor, speed); fclose(f); }
}

/* balasan server (bahasa Indonesia) -> bahasa terpilih */
static void translate(char *out) {
    static const struct { const char *start; int id; } map[] = {
        { "Riwayat sudah", T_R_HIST }, { "Saran diperbarui", T_R_REFRESH },
        { "Gagal memperbarui", T_R_REFRESH_FAIL }, { "Update terlalu", T_R_UPD_SLOW },
        { "Update gagal", T_R_UPD_FAIL }, { "yt-dlp sudah", T_R_UPD_SAME },
        { "Belum ada cookies", T_R_CK_NONE }, { "Cookies terpasang", T_R_CK_OK },
        { "Cookies kedaluwarsa", T_R_CK_OLD }, { "Cookies rusak", T_R_CK_BROKEN }, { "cookies.txt tidak berisi", T_R_CK_BAD },
        { "Berhasil. Hapus", T_R_CK_IMPORTED }, { "cookies.txt tidak ada", T_R_CK_MISSING },
        { "Cookies di YouPocket", T_R_CK_DELETED } };
    int i;
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
        if (!strncmp(out, map[i].start, strlen(map[i].start))) {
            snprintf(out, 128, "%s", TR[map[i].id][lang]);
            return;
        }
    if (strstr(out, "Restart youpocket")) snprintf(out, 128, "%s", _(R_UPD_DONE));
}

/* kirim perintah akun/versi, balasan teks 64 byte */
static void ask(const char *action, char *out) {
    char cmd[24];
    int s;
    strcpy(out, _(NO_SERVER));
    sprintf(cmd, "C %s\n", action);
    s = request(cmd);
    if (s < 0) return;
    got = 0;
    if (!recv_wait(s, out, 64)) strcpy(out, _(R_NO_REPLY));
    out[63] = 0;
    sceNetInetClose(s);
    translate(out);
}

static void menu(const char *head, const char **item, int n, int sel) {
    int i;
    begin(head);
    for (i = 0; i < n; i++) {
        int step = n > 12 ? 16 : n > 11 ? 17 : n > 10 ? 19 : 21, y = 38 + i * step;
        if (i == sel) rect(17, y - 2, 446, step + 2, ACC);
        rect(20, y, 440, step - 2, CARD);
        text(34, y + (step > 19 ? 6 : step > 17 ? 5 : step > 16 ? 4 : 3), WHITE, item[i]);
    }
    fill(0, 248, 480, 24, CARD);
    icon(20, 260, 0, _(SELECT_));
    icon(150, 260, 1, _(BACK));
}

static int choose(const char *head, const char *what, const char *yes, const char *no) {
    static const int type[2] = { 0, 1 };
    const char *label[2];
    (void)head;
    label[0] = yes;
    label[1] = no;
    dialog(&UI_DLG_CONFIRM, what, 2, type, label);
    while (running) {
        unsigned int k = key();
        if (k & PSP_CTRL_CROSS) return 1;
        if (k & PSP_CTRL_CIRCLE) return 0;
    }
    return 0;
}

static int confirm(const char *what) { return choose(_(SURE), what, _(YES), _(CANCEL)); }

static void akun(void) {
    const char *item[3] = { _(COOKIE_CHECK), _(COOKIE_IMPORT), _(COOKIE_DELETE) };
    static const char *action[3] = { "cek", "impor", "hapus" };
    char reply[128];
    int sel = 0;
    while (running) {
        unsigned int k;
        menu(_(ACCOUNT), item, 3, sel);
        text(20, 170, GREY, _(BURNER));
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + 2) % 3;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % 3;
        if ((k & PSP_CTRL_CROSS) && (sel != 2 || confirm(_(Q_COOKIE)))) {
            ask(action[sel], reply);
            message(reply);
        }
        if (k & PSP_CTRL_CIRCLE) return;
    }
}

static void about(void) {
    char reply[128], ver[64];
    int ok;
    ask("versi", reply);
    ok = !strncmp(reply, "Server ", 7);
    begin(_(ABOUT));
    rect(60, 44, 360, 196, CARD);
    draw_tint(&UI_LOGO_SMALL, 228, 68, ACC);
    sprintf(ver, "YouPocket %s " VERSI, _(VERSION));
    wrap_center(240, 106, 340, 1, WHITE, ver);
    rect(236 - width(reply) / 2 - 8, 140, 8, 8, ok ? 0xFF55CC55u : 0xFF4040E0u);
    text(240 - width(reply) / 2 + 4, 140, GREY, reply);
    wrap_center(240, 180, 340, 1, ACC, "github.com/DryCells-X/YouPocket");
    icon(30, 260, 1, _(BACK));
    flip();
    while (running && !(key() & PSP_CTRL_CIRCLE)) {}
    release();
}

static void send_lang(void) {
    char cmd[16], reply[128];
    sprintf(cmd, "bahasa %d", lang);
    ask(cmd, reply);
    kept_drop("@home"); kept_drop("@music"); kept_drop("@subs");   /* daftar bahasa lama */
    /* muat Beranda sekarang juga, supaya sudah siap saat dibuka. O membatalkan. */
    strcpy(last, "@home");
    count = at_end = 0;
    tunggu_bahasa = 1;
    fetch();
    tunggu_bahasa = 0;
    release();
}

/* urutan baris Pengaturan; angka negatif = judul kelompok */
enum { S_QUALITY, S_AUTOPLAY, S_SKIP, S_SLEEP, S_SUBSIZE, S_LANG, S_THEME, S_MUSIC, S_ACCOUNT, S_HISTORY,
       S_UPDATE, S_ABOUT, S_EXIT, S_COUNT };

static void settings(void) {
    static const int colors[4] = { T_BLUE, T_RED, T_GREEN, T_PURPLE };
    static const int sizes[3] = { T_SIZE_MEDIUM, T_SIZE_SMALL, T_SIZE_LARGE };
    static const int layout[] = { -T_G_PLAY, S_QUALITY, S_AUTOPLAY, S_SKIP, S_SLEEP, S_SUBSIZE,
                                  -T_G_LOOK, S_LANG, S_THEME, S_MUSIC,
                                  -T_G_DATA, S_ACCOUNT, S_HISTORY, S_UPDATE,
                                  -T_G_OTHER, S_ABOUT, S_EXIT };
    static const int titles[S_COUNT] = { T_QUALITY, T_AUTOPLAY, T_SKIP, T_SLEEP, T_SUB_SIZE, T_LANGUAGE, T_THEME,
                                         T_BG_MUSIC, T_ACCOUNT, T_CLEAR_HISTORY, T_UPDATE, T_ABOUT, T_EXIT };
    static const int steps[3] = { 10, 30, 60 }, sleeps[4] = { 0, 15, 30, 60 };
    const int rows = sizeof(layout) / sizeof(layout[0]);
    char reply[128];
    int sel = 0, scroll = 0;
    while (running) {
        unsigned int k;
        int i, y, total = 0, top = 0, bottom = 0, id = 0, seen = 0;
        for (i = 0; i < rows; i++) {                  /* posisi baris terpilih */
            int h = layout[i] < 0 ? 20 : 33;
            if (layout[i] >= 0 && seen++ == sel) {
                id = layout[i];
                top = layout[i - 1] < 0 ? total - 20 : total;    /* ikutkan judul kelompok */
                bottom = total + h;
            }
            total += h;
        }
        if (top < scroll) scroll = top;
        if (bottom > scroll + 212) scroll = bottom - 212;
        begin(0);
        for (i = 0, y = 34 - scroll; i < rows; i++) {
            int r = layout[i], h = r < 0 ? 20 : 33;
            if (y >= 34 && y + h - 3 <= 248) {
                if (r < 0) text(16, y + 7, ACC, TR[-r][lang]);
                else {
                    char value[48] = "";
                    if (r == S_QUALITY) sprintf(value, "%s", hemat_awal ? "180p" : "272p");
                    else if (r == S_AUTOPLAY) sprintf(value, "%s", otomatis ? _(ON) : _(OFF));
                    else if (r == S_SKIP) sprintf(value, "%d s", lompat);
                    else if (r == S_SLEEP && tidur) sprintf(value, "%d %s", tidur, _(MINUTES));
                    else if (r == S_SLEEP) sprintf(value, "%s", _(OFF));
                    else if (r == S_SUBSIZE) sprintf(value, "%s", TR[sizes[sub_size]][lang]);
                    else if (r == S_LANG) snprintf(value, sizeof(value), "%s", LANG_NAME[lang]);
                    else if (r == S_THEME) sprintf(value, "%s", TR[colors[tema]][lang]);
                    else if (r == S_MUSIC) sprintf(value, "%s", music_name[music_sel]);
                    else if (r == S_ABOUT) sprintf(value, VERSI);
                    rect(12, y, 456, 30, r == id ? ACC : CARD);
                    text(24, y + 11, WHITE, TR[titles[r]][lang]);
                    text(456 - width(value), y + 11, r == id ? WHITE : GREY, value);
                }
            }
            y += h;
        }
        fill(473, 34, 3, 212, CARD);                  /* posisi gulir */
        fill(473, 34 + 212 * scroll / total, 3, 212 * 212 / total, ACC);
        icon(20, 260, 0, _(SELECT_));
        icon(150, 260, 1, _(BACK));
        flip();
        k = key();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_UP) sel = (sel + S_COUNT - 1) % S_COUNT;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % S_COUNT;
        if (k & PSP_CTRL_CIRCLE) { tab = P_HOME; return; }
        if (!(k & PSP_CTRL_CROSS)) continue;
        if (id == S_LANG) {
            int c = pick(_(LANGUAGE), LANG_NAME, LANG_COUNT, lang);
            if (c >= 0 && c != lang) { lang = c; save_settings(); send_lang(); }
        }
        else if (id == S_THEME) {
            const char *item[4];
            int c;
            for (i = 0; i < 4; i++) item[i] = TR[colors[i]][lang];
            c = pick(_(THEME), item, 4, tema);
            if (c >= 0) { tema = c; ACC = tema_warna[tema]; save_settings(); }
        }
        else if (id == S_MUSIC) {
            int c = pick(_(BG_MUSIC), music_name, 4, music_sel);
            if (c >= 0) {
                FILE *m = tulis("data/music.txt");
                music_sel = c;
                if (m) { fprintf(m, "%d", music_sel); fclose(m); }
            }
        }
        else if (id == S_SLEEP) {
            char label[4][24];
            const char *item[4];
            int c, cur = 0;
            for (i = 0; i < 4; i++) {
                if (sleeps[i]) sprintf(label[i], "%d %s", sleeps[i], _(MINUTES));
                else sprintf(label[i], "%s", _(OFF));
                item[i] = label[i];
                if (sleeps[i] == tidur) cur = i;
            }
            c = pick(_(SLEEP), item, 4, cur);
            if (c >= 0) {
                tidur = sleeps[c];
                tidur_habis = tidur ? sceKernelGetSystemTimeWide() + (u64)tidur * 60 * 1000000 : 0;
            }
        }
        else if (id == S_SKIP) {
            static const char *const item[3] = { "10 s", "30 s", "60 s" };
            int c = pick(_(SKIP), item, 3, lompat == 30 ? 1 : lompat == 60 ? 2 : 0);
            if (c >= 0) { lompat = steps[c]; save_settings(); }
        }
        else if (id == S_ACCOUNT) { akun(); release(); }
        else if (id == S_QUALITY) { hemat_awal = !hemat_awal; save_settings(); }
        else if (id == S_AUTOPLAY) { otomatis = !otomatis; save_settings(); }
        else if (id == S_SUBSIZE) { sub_size = sub_size == 1 ? 0 : sub_size == 0 ? 2 : 1; save_settings(); }
        else if (id == S_HISTORY) {
            if (confirm(_(Q_HISTORY))) {
                ask("riwayat", reply);
                remove("data/cari.txt");
                    remove("cari.txt");
                if (!strcmp(last, "@his")) count = 0;
                message(reply);
            }
        }
        else if (id == S_UPDATE) {
            if (confirm(_(Q_UPDATE))) { ask("update", reply); message(reply); }
        }
        else if (id == S_EXIT) running = 0;
        else about();
    }
}

static int confirm(const char *what);
static void open_list(const char *what);

/* halaman Diikuti: "Video terbaru" (semua channel, urut tanggal) dan "Channel" */
#define MAX_CH 40
static char ch_name[MAX_CH][64], ch_age[MAX_CH][40];
static unsigned char ch_id[MAX_CH], ch_has[MAX_CH];
static unsigned int ch_ava[MAX_CH][32 * 32];

/* jumlah channel, atau -1 jika server tidak terjangkau / dibatalkan */
static int load_channels(void) {
    static unsigned char raw[32 * 32 * 3];
    unsigned char n = 0;
    int s, i, j;
    art_n = -1;
    s = request("F\n");
    if (s < 0) return -1;
    got = 0;
    if (!recv_wait(s, &n, 1)) { sceNetInetClose(s); return -1; }
    for (i = 0; i < n && i < MAX_CH; i++) {
        if (!recv_wait(s, &ch_id[i], 1) || !recv_wait(s, ch_name[i], 64) || !recv_wait(s, ch_age[i], 40) ||
            !recv_wait(s, &ch_has[i], 1)) break;
        ch_name[i][63] = ch_age[i][39] = 0;
        if (ch_has[i]) {
            if (!recv_wait(s, raw, sizeof(raw))) break;
            for (j = 0; j < 32 * 32; j++)
                ch_ava[i][j] = 0xFF000000u | (raw[j * 3 + 2] << 16) | (raw[j * 3 + 1] << 8) | raw[j * 3];
        }
    }
    sceNetInetClose(s);
    return i;
}

static void following(void) {
    char act[24], reply[128], line[128];
    int n = 0, sel = 0, seg = 0, i, loaded = 0;
    release();
    while (running) {
        unsigned int k;
        sub_name[0] = _(NEWEST); sub_name[1] = _(CHANNEL);
        sub_n = 2; sub_i = seg;
        if (!seg) {                                   /* 4 video terbaru tiap channel */
            int r;
            strcpy(last, "@subs");
            count = at_end = 0;
            fetch();
            replaced = 0;
            if (count) {
                follow_list = 1;
                r = results();
                follow_list = 0;
                if (!r && replaced) continue;         /* kembali dari channel / terkait */
            } else {
                r = empty_view(reason(_(NO_FOLLOW)));
                if (r == 2 || r == 3) continue;
            }
            if (!r) break;
            seg = 1;
            continue;
        }
        if (!loaded) {
            n = load_channels();
            if (n < 0) { message(_(NO_SERVER)); break; }
            loaded = 1;
        }
        if (sel >= n) sel = n ? n - 1 : 0;
        begin("");
        draw_subtabs();
        for (i = sel / 4 * 4; i < n && i < sel / 4 * 4 + 4; i++) {
            int y = 52 + (i % 4) * 48;
            if (i == sel) rect(6, y - 2, 468, 48, ACC);
            rect(8, y, 464, 44, CARD);
            avatar_draw(16, y + 6, ch_name[i], ch_has[i] ? ch_ava[i] : NULL);
            text(58, y + 11, WHITE, ch_name[i]);
            if (ch_age[i][0]) {
                snprintf(line, sizeof(line), "%s: %s", _(LAST_UP), ch_age[i]);
                text(58, y + 28, GREY, line);
            }
        }
        if (!n) {
            draw_tint(&UI_EMPTY, 212, 92, ACC);
            text(240 - width(_(NO_FOLLOW)) / 2, 164, GREY, _(NO_FOLLOW));
        }
        FOOTER({ "X", _(OPEN), 1 }, { "[]", _(UNFOLLOW), 2 }, { "O", _(BACK), 9 }, { "L/R", "Tab", 8 });
        flip();
        k = key();
        if (k & PSP_CTRL_CIRCLE) break;
        if (k & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) { seg = 0; release(); continue; }
        if (!n) continue;
        if (k & PSP_CTRL_UP) sel = (sel + n - 1) % n;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % n;
        if ((k & PSP_CTRL_SQUARE) && confirm(_(Q_UNFOLLOW))) {
            sprintf(act, "berhenti %d", ch_id[sel]);
            ask(act, reply);
            kept_drop("@subs");
            loaded = 0;
        } else if (k & PSP_CTRL_CROSS) {
            sprintf(act, "buka %d", ch_id[sel]);
            snprintf(chan_title, sizeof(chan_title), "%s", ch_name[sel]);
            ask(act, reply);
            sub_n = 0;
            if (!strcmp(reply, "OK")) open_list("@ch");
            else message(reason(_(FAILED)));
            release();
        }
    }
    sub_n = 0;
    release();
}

/* ikon koleksi: hati, jam, putar, antrean, gamepad, pustaka */
static void library(void) {
    int sel = 0, i;
    ax = 8; ay = 34;
    while (running && tab == P_LIB) {
        const char *title[6];
        unsigned int k;
        title[0] = _(FOLLOWING); title[1] = _(HISTORY); title[2] = _(CONTINUE_W);
        title[3] = _(MUSIC); title[4] = _(VAULT); title[5] = _(LIVE_TAB);
        glide(8 + (sel % 3) * 156, 34 + (sel / 3) * 108);
        begin(0);
        rect(ax, ay, 152, 104, WHITE);
        for (i = 0; i < 6; i++) {
            int x = 11 + (i % 3) * 156, y = 37 + (i / 3) * 108;
            rect(x, y, 146, 98, CARD);
            {
                const Image_ *m[6] = { &UI_LIB_FAVORITE, &UI_LIB_HISTORY, &UI_LIB_CONTINUE,
                                       &UI_LIB_LOFI, &UI_LIB_VAULT, &UI_LIB_LIVE };
                draw_tint(m[i], x + 49, y + 16, ACC);
            }
            text(x + 73 - width(title[i]) / 2, y + 76, WHITE, title[i]);
        }
        FOOTER({ "X", _(OPEN), 1 }, { "[]", _(MORE), 2 }, { "L/R", "Tab", 8 });
        flip();
        k = input();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_LEFT) sel = (sel + 5) % 6;
        if (k & PSP_CTRL_RIGHT) sel = (sel + 1) % 6;
        if (k & (PSP_CTRL_UP | PSP_CTRL_DOWN)) sel = (sel + 3) % 6;
        if (k & PSP_CTRL_CROSS) {
            if (sel == 0) following();
            else if (sel == 1) open_list("@his");
            else if (sel == 2) open_list("@res");
            else if (sel == 3) section(1);
            else if (sel == 4) section(0);
            else open_list("@live");
            ax = 8; ay = 34;
        }
        if (k & PSP_CTRL_CIRCLE) tab = P_HOME;
        if (k & PSP_CTRL_SQUARE) more();
    }
}

static void app(void) {
    while (running) {
        moving = 0;
        if (tab == P_FIND) keyboard();
        else if (tab == P_LIB) library();
        else if (tab == P_SET) settings();
        else {
            const char *want = tab == P_MUSIC ? "@music" : "@home";
            if (strcmp(last, want) || !count) {
                strcpy(last, want);
                count = 0;
                at_end = 0;
                fetch();
            }
            if (pindah_tab) {
                SceCtrlData pad;
                switch_tab(pindah_tab);
                pindah_tab = 0;
                do {                    /* tunggu L/R dilepas supaya tidak pindah dua kali */
                    sceDisplayWaitVblankStart();
                    sceCtrlPeekBufferPositive(&pad, 1);
                } while (running && (pad.Buttons & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)));
                held = pad.Buttons;
                continue;
            }
            if (count) { results(); continue; }
            {
                const char *why = reason(_(CHECK_NET));
                begin(0);
                draw_tint(&UI_EMPTY, 212, 46, ACC);
                text(44, 110, ACC, tab == P_MUSIC ? _(EMPTY) : _(HOME_EMPTY));
                text(44, 132, WHITE, why);
            }
            FOOTER({ "X", _(RETRY), 1 }, { "L/R", "Tab", 8 });
            flip();
            switch_tab(key());
        }
    }
}

/* ---------- pembuka: jingle 5 detik + animasi ---------- */
#define INTRO_US 5000000
static u64 intro_start;

/* jingle dibuat langsung oleh kode, tidak butuh file tambahan */
static int jingle_thread(SceSize args, void *argp) {
    static const short note[11][2] = { {523,0}, {659,350}, {784,700}, {1046,1050}, {880,1750},
        {784,2100}, {988,2450}, {523,3150}, {659,3150}, {784,3150}, {1046,3150} };
    static short out[2][2048] __attribute__((aligned(64)));
    unsigned int ph[11] = { 0 };
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 1024, PSP_AUDIO_FORMAT_STEREO);
    int t = 0, b = 0, i, n;
    while (ch >= 0 && running && t < 220500) {
        for (i = 0; i < 1024; i++, t++) {
            int mix = 0;
            for (n = 0; n < 11; n++) {
                int age = t - note[n][1] * 441 / 10, total = n < 7 ? 52920 : 81585, left, env;
                if (age < 0 || age >= total) continue;
                left = (int)((long long)(total - age) * 1024 / total);
                env = (left * left) >> 10;
                if (age < 400) env = env * age / 400;
                mix += (((wave(ph[n]) * 5 + wave(ph[n] * 2)) / 6) * 4200 >> 15) * env >> 10;
                ph[n] += note[n][0] * 65536 / 44100;
            }
            out[b][2 * i] = out[b][2 * i + 1] = mix;
        }
        sceAudioOutputPannedBlocking(ch, 0x6000, 0x6000, out[b]);
        b ^= 1;
    }
    if (ch >= 0) { sceKernelDelayThread(50 * 1000); sceAudioChRelease(ch); }
    return 0;
}

/* warna a -> b, k = 0..256 */
static unsigned int mix_color(unsigned int a, unsigned int b, int k) {
    unsigned int out = 0xFF000000u;
    int i;
    k = k < 0 ? 0 : k > 256 ? 256 : k;
    for (i = 0; i < 24; i += 8)
        out |= ((((a >> i) & 255) * (256 - k) + ((b >> i) & 255) * k) >> 8) << i;
    return out;
}

static void splash(const char *status) {
    const unsigned int bg = 0xFF1A0E10u;
    int ms = (int)((sceKernelGetSystemTimeWide() - intro_start) / 1000);
    int x, y, i, p, left;
    if (ms > 5000) ms = 5000;
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    fill(0, 0, 480, 272, bg);
    /* logo turun pelan lalu berhenti */
    p = ms < 1800 ? ms * 256 / 1800 : 256;
    left = 256 - p;
    y = 40 - (int)(((long long)left * left * left * 130) >> 24);
    if (y >= 0) logo(168, y, 6);
    /* garis melebar, nama muncul perlahan */
    p = (ms - 1400) * 256 / 1200;
    p = p < 0 ? 0 : p > 256 ? 256 : p;
    i = 48 + LOGO_BIG.h;                  /* di bawah logo */
    if (i > 168) i = 168;
    fill(240 - p * 90 / 256, i, p * 180 / 256, 2, ACC);
    text(209, i + 12, mix_color(bg, WHITE, p), "YouPocket");
    /* batang irama */
    for (i = 0; i < 9; i++) {
        int ph = (ms / 4 + i * 53) % 200, h = 4 + (ph < 100 ? ph : 200 - ph) * 18 / 100;
        x = 188 + i * 12;
        fill(x, (LOGO_BIG.h > 120 ? 224 : LOGO_BIG.h + 104) - h, 6, h, mix_color(bg, ACC, (ms - 800) / 4));
    }
    fill(120, 232, 240, 3, CARD);
    fill(120, 232, ms * 240 / 5000, 3, ACC);
    text(240 - width(status) / 2, 244, GREY, status);
    flip();
}

static int net_start(void) {
    int state = 0, i;
    sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON);
    sceUtilityLoadNetModule(PSP_NET_MODULE_INET);
    if (pspSdkInetInit() != 0) return 0;
    if (sceNetApctlConnect(1) != 0) return 0;
    for (i = 0; i < 600 && running; i++) {
        sceNetApctlGetState(&state);
        if (state == PSP_NET_APCTL_STATE_GOT_IP) return 1;
        splash(_(NET_WAIT));
        sceKernelDelayThread(16 * 1000);
    }
    return 0;
}

int main(void) {
    int th;
    FILE *f;

    th = sceKernelCreateThread("cb", cb_thread, 0x11, 0x1000, PSP_THREAD_ATTR_USER, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);

    pspDebugScreenInit();
    f = baca("data/server.txt");
    if (f) { fscanf(f, "%63s %d", ip, &port); fclose(f); }

    f = baca("data/setting.txt");
    if (f) { if (fscanf(f, "%d %d %d %d %d %d %d %d %d %11s %d %d", &hemat_awal, &otomatis, &lompat, &tema, &lang, &volume, &sub_en,
                       &subtitle, &sub_size, sub_code, &sponsor, &speed) < 2) { hemat_awal = 0; otomatis = 1; }
        if (lompat != 30 && lompat != 60) lompat = 10;
        if (tema < 0 || tema > 3) tema = 0;
        if (lang < 0 || lang >= LANG_COUNT) lang = LANG_EN;
        if (volume < 0 || volume > 10) volume = 10;
        subtitle = subtitle != 0;
        sponsor = sponsor != 0;
        if (speed < 0 || speed > 3) speed = 0;
        if (sub_size < 0 || sub_size > 2) sub_size = 0;
        ACC = tema_warna[tema]; fclose(f); }

    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, SAMPLES, PSP_AUDIO_FORMAT_STEREO);
    click_ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 4096, PSP_AUDIO_FORMAT_STEREO);
    make_sfx();
    make_swoosh();
    music_hold = 1;                       /* musik menunggu jingle selesai */
    intro_start = sceKernelGetSystemTimeWide();
    th = sceKernelCreateThread("jingle", jingle_thread, 0x12, 0x4000, PSP_THREAD_ATTR_USER, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    { FILE *m = baca("data/music.txt"); int v = 2; if (m) { if (fscanf(m, "%d", &v) != 1) v = 2; fclose(m); }
      music_sel = v >= 0 && v < 4 ? v : 2;
      v = sceKernelCreateThread("music", music_thread, 0x12, 0x4000, PSP_THREAD_ATTR_USER, NULL);
      if (v >= 0) sceKernelStartThread(v, 0, NULL); }
    splash(_(STARTING));
    if (!net_start()) message(_(NET_FAIL));
    while (running && sceKernelGetSystemTimeWide() - intro_start < INTRO_US) splash(_(READY));
    music_hold = 0;
    send_lang();
    app();
    sceAudioChRelease(channel);
    sceKernelExitGame();
    return 0;
}

/* daftar subtitle video ini. 1 = pilihan diganti */
static int pick_sub(int index) {
    static char list[256];
    const char *item[8];
    char *code[8], *p, *t, cmd[16];
    int s, len = 0, n = 1, sel = 0;
    sprintf(cmd, "L %d\n", index);
    s = request(cmd);
    if (s < 0) return 0;
    got = 0;
    while (len < (int)sizeof(list) - 1 && recv_wait(s, list + len, 1)) len++;
    sceNetInetClose(s);
    list[len] = 0;
    item[0] = _(OFF);
    for (p = strtok(list, "\n"); p && n < 8; p = strtok(NULL, "\n")) {
        t = strchr(p, '\t');
        if (!t) continue;
        *t++ = 0;
        code[n] = p;
        item[n] = t;
        if (subtitle && !strcmp(p, sub_code)) sel = n;
        n++;
    }
    if (n == 1) { subtitle = 0; message(_(NO_SUB)); return 0; }
    while (running) {
        unsigned int k;
        menu("Subtitle", item, n, sel);
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + n - 1) % n;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % n;
        if (k & PSP_CTRL_CIRCLE) return 0;
        if (k & PSP_CTRL_CROSS) {
            if (sel ? (subtitle && !strcmp(code[sel], sub_code)) : !subtitle) return 0;
            subtitle = sel > 0;
            if (sel) snprintf(sub_code, sizeof(sub_code), "%s", code[sel]);
            save_settings();
            return 1;
        }
    }
    return 0;
}
