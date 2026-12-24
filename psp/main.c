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

#define VERSI     "1.8.8"
#define SAMPLES   2944
#define AUDIO_LEN (SAMPLES * 4)
#define MAX_JPEG  (256 * 1024)
#define print     pspDebugScreenPrintf
/* urutan tab */
enum { P_HOME, P_FIND, P_LIB, P_SET, P_COUNT };
#define P_MUSIC (-1)

static volatile int running = 1;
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
static int pick_sub(int index);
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
static int seek_dir, seek_tick, seek_idx;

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

static void text(int x, int y, unsigned int c, const char *s) {
    while (*s && x < 468) {
        unsigned int cp = next_cp(&s);
        int g, i, j;
        if (cp < 128) { pspDebugScreenPutChar(x, y, c, cp); x += 7; continue; }
        g = glyph(cp);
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

/* sub == 0 berarti tampilkan tab */
static void begin(const char *sub) {
    static const int names[P_COUNT] = { T_HOME, T_FIND, T_LIBRARY, T_SETTINGS };
    int x, y, i;
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    for (y = 0; y < 272; y++) {
        unsigned int c = 0xFF000000u | ((34 - y / 12) << 16) | (14 << 8) | (16 + y / 24);
        for (x = 0; x < 480; x++) vram[back][y * 512 + x] = c;
    }
    logo(8, 5, 2);
    if (sub) {
        text(42, 11, WHITE, "YouPocket");
        text(126, 11, GREY, sub);
        return;
    }
    {
        const Image_ *img[P_COUNT] = { &UI_TAB_HOME, &UI_TAB_SEARCH, &UI_TAB_LIBRARY, &UI_TAB_SETTINGS };
        int total = 0;
        for (i = 0; i < P_COUNT; i++) total += width(TR[names[i]][lang]) + 38;
        for (i = 0, x = 46; i < P_COUNT; i++) {
            const char *s = TR[names[i]][lang];
            int label = total <= 434 || i == tab, w = 16 + (label ? width(s) + 4 : 0);
            if (i == tab) rect(x - 6, 5, w + 12, 20, ACC);
            draw_tint(img[i], x, 7, i == tab ? WHITE : ACC);
            if (label) text(x + 20, 11, i == tab ? WHITE : GREY, s);
            x += w + 18;
        }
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

static void notice(const char *head, const char *body) {
    begin("");
    rect(30, 100, 420, 60, CARD);
    text(44, 112, ACC, head);
    text(44, 136, WHITE, body);
    flip();
}

static void message(const char *m) {
    sfx(m == _(NO_SERVER) || m == _(PLAY_FAILED) || m == _(FAILED) || m == _(SAVE_FAIL) || m == _(NO_SUB) ? 8 : 7);
    notice("Info", m);
    back ^= 1;
    icon(210, 200, 1, _(BACK));
    back ^= 1;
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
            char file[16];
            if (f) fclose(f);
            open = music_sel; f = NULL;
            if (open) { sprintf(file, "music%d.raw", open); f = fopen(file, "rb"); }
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
static void big_art(int x, int y, int w, int h);
static int skel, quiet;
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
    if (!skel && art_n >= 0) big_art(144, 50, 192, 108);
    else logo(168, 66, 3);
    fill(100, 196, 280, 8, CARD);
    fill(100, 196, 280 * p / 100, 8, ACC);
    sprintf(n, "%d%%", p);
    text(240 - width(n) / 2, 212, WHITE, n);
    if (ms > 5000) text(240 - width(_(PLEASE_WAIT)) / 2, 230, GREY, _(PLEASE_WAIT));
    flip();
}

static int recv_wait(int s, void *buf, int len) {
    char *p = buf, info[64];
    int idle = 0;
    SceCtrlData pad;
    while (len > 0) {
        int n = (int)sceNetInetRecv(s, p, len, 0x80);  /* MSG_DONTWAIT */
        if (n > 0 && n <= len) { p += n; len -= n; got += n; idle = 0; continue; }
        if (n == 0) return 0;
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_CIRCLE) return 0;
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
    if (seek_dir) sprintf(t, "%c%ds", seek_dir > 0 ? '+' : '-', lompat);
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

/* panel kontrol di atas video */
static void overlay(int index, int frames, int paused) {
    int now = start_at + elapsed(frames), total = seconds(dur[index]);
    char t[32];
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    rect(6, 6, 468, 22, CARD);
    text(14, 13, WHITE, name[index]);
    rect(6, 186, 468, 84, CARD);
    fill(16, 192, 448, 4, GREY);
    if (total) fill(16, 192, 448 * (now < total ? now : total) / total, 4, ACC);
    sprintf(t, "%d:%02d / %s", now / 60, now % 60, dur[index]);
    text(16, 206, WHITE, t);
    {
        int tx = 16 + width(t) + 10;
        sprintf(t, "%d/%d", index + 1, count);
        text(tx, 206, GREY, t);
    }

    draw_tint(&UI_IC_PREV, 184, 232, ACC);
    draw_tint(paused ? &UI_IC_PLAY : &UI_IC_PAUSE, 225, 227, ACC);
    draw_tint(&UI_IC_NEXT, 276, 232, ACC);

    button(&UI_BTN_L, 146, 233);
    button(&UI_BTN_R, 306, 233);
    button(&UI_BTN_START, 370, 200);
    text(410, 206, WHITE, _(MENU));
    sprintf(t, "%ds", lompat);
    button(&UI_BTN_LEFT, 84, 233);
    text(106, 239, GREY, t);
    text(350, 239, GREY, t);
    button(&UI_BTN_RIGHT, 374, 233);
    button(&UI_BTN_SELECT, 176, 200);
    text(215, 206, GREY, subtitle ? sub_code : "Sub OFF");
    button(&UI_BTN_SQUARE, 290, 200);
    text(312, 206, GREY, hemat ? "180p" : "272p");
    pill_y = 250;
    pill(16, "X", paused ? _(PLAY) : _(PAUSE));
    pill(372, "O", _(BACK));
    pill_y = 252;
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

static void wrap(int x, int y, int w, int lines, unsigned int col, const char *s);

static void follow(int index) {
    char cmd[24], reply[128];
    sprintf(cmd, "ikuti %d", index);
    notice(_(FOLLOW), _(PLEASE_WAIT));
    ask(cmd, reply);
    message(!strcmp(reply, "IKUT") ? _(FOLLOWED) : !strcmp(reply, "SUDAH") ? _(ALREADY) : reason(_(FAILED)));
}

/* opsi saat video diputar. 0 = lanjut, 1 = putar ulang dari *now, 2 = video terkait */
static int options(int index, int *now) {
    static const char *rate[4] = { "1x", "1.25x", "1.5x", "2x" };
    char a[96], b[96], c[96], cmd[24];
    const char *item[6];
    int sel = 0, changed = 0, sec;
    release();
    while (running) {
        unsigned int k;
        sprintf(a, "%s: %s", _(SPEED), rate[speed]);
        sprintf(b, "%s: %s", _(MUSIC_MODE), music_mode ? _(ON) : _(OFF));
        sprintf(c, "SponsorBlock: %s", sponsor ? _(ON) : _(OFF));
        item[0] = _(CHAPTERS); item[1] = a; item[2] = b; item[3] = c;
        item[4] = _(RELATED); item[5] = _(FOLLOW);
        menu(_(OPTIONS), item, 6, sel);
        {
            static const int info[6] = { T_D_CHAPTERS, T_D_SPEED, T_D_MUSIC, T_D_SPONSOR, T_D_RELATED, T_D_FOLLOW };
            wrap(20, 178, 440, 3, GREY, TR[info[sel]][lang]);
        }
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + 5) % 6;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % 6;
        if (k & PSP_CTRL_CIRCLE) break;
        if (!(k & PSP_CTRL_CROSS)) continue;
        if (sel == 0) {
            sprintf(cmd, "M bab %d\n", index);
            sec = server_menu(cmd, _(CHAPTERS));
            if (sec >= 0) { *now = sec; changed = 1; break; }
        }
        else if (sel == 1) { speed = (speed + 1) % 4; changed = 1; }
        else if (sel == 2) { music_mode = !music_mode; changed = 1; }
        else if (sel == 3) { sponsor = !sponsor; changed = 1; }
        else if (sel == 4) { release(); return 2; }
        else follow(index);
    }
    release();
    save_settings();
    return changed;
}

/* hasil: nomor video berikutnya, atau -1 untuk kembali ke daftar */
static int play(int index) {
    SceCtrlData pad;
    char cmd[48];
    int now, s, ab = 0, frames = 0, paused = 0, show = 45, next = -1, stopped = 0;
    unsigned int len = 0, shown = 0;

    seek_idx = index;
    music_hold = 1;
    if (!seek_len) { art_n = index; load_screen(0); }
    sprintf(cmd, "P %d %d %d %s\n", index, start_at, hemat | subtitle * 2 | sub_size * 4 | sponsor * 16 | speed * 32 | music_mode * 128, sub_code);
    s = request(cmd);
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
        if (hit & PSP_CTRL_CIRCLE) { stopped = 1; break; }
        if (tidur_habis && sceKernelGetSystemTimeWide() >= tidur_habis) {
            tidur = 0; tidur_habis = 0; stopped = 1; next = -1;
            break;
        }
        now = start_at + elapsed(frames);
        if ((hit & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) && seconds(dur[index])) {
            now += (hit & PSP_CTRL_RIGHT) ? lompat : -lompat;
            if (now > seconds(dur[index]) - 5) now = seconds(dur[index]) - 5;
            start_at = now > 0 ? now : 0;
            seek_dir = (hit & PSP_CTRL_RIGHT) ? 1 : -1;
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
            r = options(index, &now);
            if (r == 2) { jump = index; stopped = 1; break; }
            if (!r) {
                show = 45;
                if (shown) show_frame(jpg, shown, index, frames, paused);
                continue;
            }
            start_at = seconds(dur[index]) ? now : 0;
            seek_dir = 0; seek_sub = 0;
            if (shown) seek_len = shown;
            next = index;
            break;
        }
        if (hit & PSP_CTRL_SELECT) {
            int changed;
            now = start_at + elapsed(frames);
            seek_len = 0;
            changed = pick_sub(index);
            /* tunggu tombol dilepas, supaya O tidak terbaca sebagai "keluar" */
            do {
                sceDisplayWaitVblankStart();
                sceCtrlPeekBufferPositive(&pad, 1);
            } while (running && (pad.Buttons & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS)));
            held = pad.Buttons;
            if (!changed) {                   /* batal: lanjutkan video yang sama */
                show = 45;
                if (shown) show_frame(jpg, shown, index, frames, paused);
                continue;
            }
            start_at = seconds(dur[index]) ? now : 0;
            seek_dir = 0; seek_sub = changed;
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
        if (hit & PSP_CTRL_TRIANGLE) show = show ? 0 : 45;
        if ((hit & PSP_CTRL_CROSS) && frames) {
            paused = !paused;
            show = 45;
            if (paused) show_frame(jpg, shown, index, frames, 1);
        }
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
        show_frame(jpg, len, index, show ? frames : -1, 0);
        if (show) show--;
        if (vol_show) vol_show--;
        if (nosub_show) nosub_show--;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX / 10 * volume,
                                     PSP_AUDIO_VOLUME_MAX / 10 * volume, audio[ab]);
        ab ^= 1;
    }
    sceNetInetClose(s);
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
    char name[KEEP][161], dur[KEEP][9];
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
    sprintf(cmd, "S %d %s\n", count, last);
    s = request(cmd);
    if (s < 0) {
        if (!wait_server()) return;
        count = at_end = 0;             /* server baru: ambil dari awal */
        sprintf(cmd, "S 0 %s\n", last);
        if ((s = request(cmd)) < 0) return;
    }
    got = 0;
    if (!count) skel = sub_n ? 3 : !strcmp(last, "@home") ? 1 : 2;
    if (recv_wait(s, &n, 1)) {
        if (n == 0) at_end = 1;
        for (i = 0; i < n && count < MAX_ITEMS; i++) {
            memset(name[count], 0, sizeof(name[0]));
            memset(dur[count], 0, sizeof(dur[0]));
            memset(thumb[count], 0, sizeof(thumb[0]));
            if (!recv_wait(s, name[count], 160) || !recv_wait(s, dur[count], 8) || !recv_wait(s, &prog[count], 1) ||
                !recv_wait(s, &len, 4) || len > MAX_JPEG || !recv_wait(s, jpg, len)) break;
            if (len) draw_thumb(thumb[count], jpg, len);
            count++;
            load_done = (i + 1) * 100 / n;
        }
    }
    skel = 0;
    sceNetInetClose(s);
    kept_save();
}

static int choose(const char *head, const char *what, const char *yes, const char *no);

/* detik awal: posisi tersimpan jika dipilih lanjutkan, selain itu 0 */
static int resume_at(int index) {
    char cmd[24], reply[128], what[64];
    int sec = 0;
    sprintf(cmd, "posisi %d", index);
    ask(cmd, reply);
    if (sscanf(reply, "%d", &sec) != 1 || sec <= 0) return 0;
    sprintf(what, _(RESUME_Q), sec / 60, sec % 60);
    notice(_(RESUME_HEAD), what);
    back ^= 1;
    icon(80, 200, 0, _(RESUME));
    icon(200, 200, 2, _(RESTART));
    icon(350, 200, 1, _(CANCEL));
    back ^= 1;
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

/* teks beberapa baris dalam lebar tertentu */
static void wrap(int x, int y, int w, int lines, unsigned int col, const char *s) {
    char line[200];
    while (*s && lines--) {
        int len = 0;
        while (*s == ' ') s++;
        while (*s) {
            const char *p = s;
            next_cp(&p);
            memcpy(line + len, s, p - s);
            line[len + (p - s)] = 0;
            if (width(line) > w || len > 180) break;
            len += p - s;
            s = p;
        }
        line[len] = 0;
        text(x, y, col, line);
        y += 15;
    }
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
        notice(_(DOWNLOAD), name[index]);
        back ^= 1;
        icon(90, 200, 0, "360p");
        icon(210, 200, 2, "240p");
        icon(330, 200, 1, _(CANCEL));
        back ^= 1;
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
static int sheet(const char *title, const char **item, int n) {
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
                text(22, top + 31 + i * 19, WHITE, item[i]);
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
    sprintf(cmd, "S %d %s\n", count, last);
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
    for (i = 0; i < pend_buf[0] && count < MAX_ITEMS && p + 173 <= end; i++) {
        memcpy(name[count], p, 160);
        memcpy(dur[count], p + 160, 8);
        prog[count] = p[168];
        memcpy(&len, p + 169, 4);
        p += 173;
        if (len > MAX_JPEG || len > (unsigned int)(end - p)) break;
        memset(thumb[count], 0, sizeof(thumb[0]));
        if (len) draw_thumb(thumb[count], p, len);
        p += len;
        count++;
    }
}

/* 0 = kembali/pindah tab, 1 = sub-tab kanan, -1 = sub-tab kiri */
static int results(void) {
    int sel = 0, i, x;
    int root = !strcmp(last, "@home");   /* isi tab */
    ax = ay = 40;
    while (running && count) {
        unsigned int k;
        int base, tick = sceKernelGetSystemTimeWide() / 80000;
        sfx_kb = 0;
        pend_poll();
        if (sel >= count && pend < 0) sel = count - 1;
        base = sel / 6 * 6;
        int n = 6, top = sub_n ? 50 : 36, step = sub_n ? 62 : 70;
        int i_sel = sel - base;
        glide(6 + (i_sel % 2) * 236, top + (i_sel / 2) * step - 2);
        if (pend >= 0 || toast_on()) moving = 1;
        begin(root ? 0 : sub_n ? "" : !strcmp(last, "@his") ? _(HISTORY)
                  : !strcmp(last, "@res") ? _(CONTINUE_W) : !strcmp(last, "@off") ? _(OFFLINE)
                  : !strcmp(last, "@ch") ? chan_title : !strcmp(last, "@q") ? _(QUEUE)
                  : !strcmp(last, "@subs") ? _(FOLLOWING) : !strcmp(last, "@rel") ? _(RELATED)
                  : !strcmp(last, "@pl") ? "Playlist" : !strcmp(last, "@live") ? _(LIVE_TAB) : last);
        draw_subtabs();
        rect(ax, ay, 232, 58, ACC);
        for (i = 0; i < n && base + i < count; i++) {
            int cx = 8 + (i % 2) * 236, cy = top + (i / 2) * step;
            rect(cx, cy, 228, 54, CARD);
            picture(cx + 3, cy + 3, 85, 48, base + i);
            wrap(cx + 94, cy + 7, 130, 2, WHITE, name[base + i]);
            {
                int w = width(dur[base + i]) + 6;
                fill(cx + 88 - w, cy + 36, w, 13, !strcmp(dur[base + i], "LIVE") ? 0xFF2828C6u : 0xFF000000u);
                text(cx + 91 - w, cy + 39, WHITE, dur[base + i]);
            }
        }
        for (i = count > base ? count - base : 0; pend >= 0 && i < n; i++) {
            int cx = 8 + (i % 2) * 236, cy = top + (i / 2) * step, h = (tick * 4) % 48;
            rect(cx, cy, 228, 54, CARD);
            fill(cx + 3, cy + 3, 85, 48, 0xFF2A1C1Cu);
            fill(cx + 3, cy + 51 - h, 85, h, GREY);
            fill(cx + 94, cy + 12, 120, 6, GREY);
            fill(cx + 94, cy + 28, 80, 6, GREY);
        }
        {                                   /* semua tombol berjajar satu baris */
            int need = width(_(PLAY)) + width(_(OPTIONS_BTN)) + width(_(SAVE_BTN)) + width(_(NEW)) + 225;
            if (!root) need += width(_(BACK)) + 31;
            int tight = need > 472;
            pill_y = 248;
            x = pill(8, "X", _(PLAY));
            x = pill(x, "/\\", _(OPTIONS_BTN));
            x = pill(x, "[]", _(SAVE_BTN));
            if (!root) x = pill(x, "O", tight ? "" : _(BACK));
            if (root || sub_n) x = pill(x, "L/R", tight ? "" : "Tab");
            pill(x, "START", _(NEW));
            pill_y = 252;
        }
        flip();
        k = auto_start ? PSP_CTRL_CROSS : input();
        if (root && switch_tab(k)) break;
        if (sub_n && (k & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) {
            pend_cancel();
            return (k & PSP_CTRL_RTRIGGER) ? 1 : -1;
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
            c = sheet(name[sel], item, 5);
            release();
            if (c == 0) {
                sprintf(cmd, "nama %d", sel);
                quiet = 1; ask(cmd, chan_title); quiet = 0;
                sprintf(query, "@ch %d", sel);
                strcpy(last, query);
                query[0] = 0;
                count = at_end = sel = 0;
                sub_n = 0; replaced = 1; root = 0;
                fetch();
                strcpy(last, "@ch");
            } else if (c == 1) {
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
        if (k & PSP_CTRL_UP) sel = sel - 2 > 0 ? sel - 2 : 0;
        if (k & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) {
            sel += (k & PSP_CTRL_RIGHT) ? 1 : 2;
            if (sel >= count - 1) pend_start();
            if (sel >= count + (pend >= 0 ? 6 : 0)) sel = count + (pend >= 0 ? 6 : 0) - 1;
        }
        if (k & PSP_CTRL_CROSS) {
            int v = sel;
            start_at = auto_start ? 0 : resume_at(sel);
            auto_start = 0;
            if (start_at < 0) continue;
            {
                int f, x0 = 11 + (i_sel % 2) * 236, y0 = top + (i_sel / 2) * step + 3;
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
                if (v >= count) { fetch(); if (v >= count) v = -1; }
            }
            music_hold = 0;
            play_all = 0;
            if (jump >= 0) {                  /* pindah ke video terkait */
                sprintf(query, "@rel %d", jump);
                jump = -1;
                strcpy(last, query);
                query[0] = 0;
                count = at_end = sel = 0;
                fetch();
                strcpy(last, "@rel");
                root = 0;
                sub_n = 0; replaced = 1;
                continue;
            }
        }
        if (k & PSP_CTRL_START) {
            char reply[128];
            if (root) { notice(_(HOME), _(NEW_TIPS)); ask("segar", reply); }
            else if (!strcmp(last, "@music")) { notice(_(MUSIC), _(NEW_TIPS)); ask("segar_musik", reply); }
            kept_drop(last);
            count = at_end = sel = 0;
            if (root) break;
            fetch();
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
    rect(216, 86, 48, 48, ACC);
    rect(219, 89, 42, 42, CARD);
    text(240 - width(_(EMPTY_TAB)) / 2, 150, WHITE, _(EMPTY_TAB));
    wrap(40, 172, 400, 2, GREY, hint);
    pill(pill(pill(8, "O", _(BACK)), "L/R", "Tab"), "START", _(NEW));
    flip();
    while (running) {
        unsigned int k = key();
        if (k & PSP_CTRL_LTRIGGER) return -1;
        if (k & PSP_CTRL_RTRIGGER) return 1;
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
        i = pill(pill(pill(pill(8, "X", _(OPEN)), "/\\", _(OPTIONS_BTN)), "[]", _(SAVE_BTN)), "O", _(BACK));
        if (music) pill(i, "SELECT", _(FIND));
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
                c = sheet(name[sel], item, 4);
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
    const char *item[4];
    int sel = 0, n;
    release();
    while (running && tab == P_LIB) {
        unsigned int k;
        item[0] = _(SUBS_MANAGE); item[1] = _(PLAYLIST_FIND);
        item[2] = _(STATS); item[3] = _(DOWNLOADS);
        menu(_(MORE), item, 4, sel);
        flip();
        k = key();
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
    }
    release();
}

#define MAX_CARI 8
static int load_searches(char list[MAX_CARI][64]) {
    int n = 0;
    FILE *f = fopen("cari.txt", "r");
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
    FILE *f = fopen("cari.txt", "w");
    if (!f) return;
    fprintf(f, "%s\n", q);
    for (i = 0; i < n && kept < MAX_CARI; i++)
        if (strcmp(list[i], q)) { fprintf(f, "%s\n", list[i]); kept++; }
    fclose(f);
}

/* 1 jika sebuah kata dipilih dan disalin ke query */
static int recent_searches(void) {
    char list[MAX_CARI][64];
    const char *item[MAX_CARI];
    int i, sel = 0, n = load_searches(list);
    if (!n) { message(_(NO_RECENT)); return 0; }
    for (i = 0; i < n; i++) item[i] = list[i];
    while (running) {
        unsigned int k;
        menu(_(RECENT), item, n, sel);
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + n - 1) % n;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % n;
        if (k & PSP_CTRL_CROSS) { strcpy(query, list[sel]); return 1; }
        if (k & PSP_CTRL_CIRCLE) return 0;
    }
    return 0;
}

static void keyboard(void) {
    static const char *row[4] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.&'" };
    int x = 0, y = 1, i, j, px;                 /* y = -1: tombol mode Video/Playlist */
    ax = 63; ay = 108;
    while (running) {
        unsigned int k;
        int len = strlen(query);
        const char *tail = query + (len > 36 ? len - 36 : 0);
        char c[2] = { 0, 0 };
        begin(0);
        glide(19 + x * 44, 72 + (y < 0 ? 0 : y) * 36);
        rect(20, 38, 280, 26, CARD);
        text(32, 47, len ? WHITE : GREY, len ? tail : pl_mode ? _(PLAYLIST_FIND) : _(TYPE_TITLE));
        if (len) rect(32 + strlen(tail) * 7, 46, 2, 10, ACC);
        if (y < 0) rect(304, 36, 158, 30, WHITE);
        rect(306, 38, 154, 26, CARD);
        rect(pl_mode ? 383 : 308, 40, 75, 22, ACC);
        text(345 - width("Video") / 2, 47, WHITE, "Video");
        text(421 - width("Playlist") / 2, 47, WHITE, "Playlist");
        if (y >= 0) rect(ax, ay, 44, 36, ACC);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 10; i++) {
                rect(21 + i * 44, 74 + j * 36, 40, 32, CARD);
                c[0] = row[j][i];
                text(38 + i * 44, 86 + j * 36, WHITE, c);
            }
        if (y < 0) px = pill(8, "X", "Video / Playlist");
        else px = pill(pill(pill(8, "X", _(TYPE)), "[]", _(DELETE)), "/\\", _(SPACE));
        pill(px, "START", _(FIND));
        text(20, 232, GREY, "SELECT:");
        text(76, 232, GREY, _(SEARCH_HISTORY));
        flip();
        sfx_kb = y >= 0;
        k = input();
        if (switch_tab(k)) return;
        if (y >= 0 && (k & PSP_CTRL_LEFT)) x = (x + 9) % 10;
        if (y >= 0 && (k & PSP_CTRL_RIGHT)) x = (x + 1) % 10;
        if (k & PSP_CTRL_UP) y = y < 0 ? 3 : y - 1;
        if (k & PSP_CTRL_DOWN) y = y == 3 ? -1 : y + 1;
        if (k & PSP_CTRL_CROSS) {
            if (y < 0) pl_mode = !pl_mode;
            else if (len < 50) { query[len] = row[y][x]; query[len + 1] = 0; }
        }
        if ((k & PSP_CTRL_TRIANGLE) && len && len < 50) strcat(query, " ");
        if ((k & PSP_CTRL_SQUARE) && len) query[len - 1] = 0;
        if ((k & PSP_CTRL_START) && len) do_search();
        if (tab != P_FIND) return;
        if ((k & PSP_CTRL_SELECT) && recent_searches()) do_search();
        if (k & PSP_CTRL_CIRCLE) { tab = P_HOME; return; }
        if (tab != P_FIND) return;
    }
}

static void save_settings(void) {
    FILE *f = fopen("setting.txt", "w");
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
    notice(head, what);
    back ^= 1;
    icon(130, 200, 0, yes);
    icon(270, 200, 1, no);
    back ^= 1;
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
    char reply[128];
    ask("versi", reply);
    char ver[64];
    begin(_(ABOUT));
    sprintf(ver, "YouPocket %s " VERSI, _(VERSION));
    text(30, 60, WHITE, ver);
    text(30, 82, GREY, reply);
    text(30, 114, GREY, "github.com/DryCells-X/YouPocket");
    icon(30, 260, 1, _(BACK));
    flip();
    while (running && !(key() & PSP_CTRL_CIRCLE)) {}
}

static void send_lang(void) {
    char cmd[16], reply[128];
    sprintf(cmd, "bahasa %d", lang);
    ask(cmd, reply);
    if (!strcmp(last, "@home") || !strcmp(last, "@music")) count = 0;
}

static void settings(void) {
    static const int colors[4] = { T_BLUE, T_RED, T_GREEN, T_PURPLE };
    char language[96], quality[96], autoplay[96], skip[96], timer[96], theme[96], sublang[96], about_[96], subsize[96], reply[128];
    static const int sizes[3] = { T_SIZE_MEDIUM, T_SIZE_SMALL, T_SIZE_LARGE };
    const char *item[13];
    int sel = 0;
    while (running) {
        unsigned int k;
        sprintf(language, "%s: %s", _(LANGUAGE), LANG_NAME[lang]);
        sprintf(quality, "%s: %s", _(QUALITY), hemat_awal ? "180p" : "272p");
        sprintf(autoplay, "%s: %s", _(AUTOPLAY), otomatis ? _(ON) : _(OFF));
        sprintf(skip, "%s: %d s", _(SKIP), lompat);
        if (tidur) sprintf(timer, "%s: %d %s", _(SLEEP), tidur, _(MINUTES));
        else sprintf(timer, "%s: %s", _(SLEEP), _(OFF));
        sprintf(theme, "%s: %s", _(THEME), TR[colors[tema]][lang]);
        sprintf(sublang, "%s: %s", _(BG_MUSIC), music_name[music_sel]);
        sprintf(about_, "%s (%s " VERSI ")", _(ABOUT), _(VERSION));
        sprintf(subsize, "%s: %s", _(SUB_SIZE), TR[sizes[sub_size]][lang]);
        item[0] = language; item[1] = _(ACCOUNT); item[2] = quality; item[3] = autoplay;
        item[4] = skip; item[5] = timer; item[6] = theme; item[7] = _(CLEAR_HISTORY);
        item[8] = _(UPDATE); item[9] = sublang; item[10] = subsize; item[11] = about_;
        item[12] = _(EXIT);
        menu(0, item, 13, sel);
        flip();
        k = key();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_UP) sel = (sel + 12) % 13;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % 13;
        if (k & PSP_CTRL_CROSS) {
            if (sel == 0) { lang = (lang + 1) % LANG_COUNT; save_settings(); send_lang(); }
            else if (sel == 1) akun();
            else if (sel == 2) { hemat_awal = !hemat_awal; save_settings(); }
            else if (sel == 3) { otomatis = !otomatis; save_settings(); }
            else if (sel == 4) { lompat = lompat == 10 ? 30 : lompat == 30 ? 60 : 10; save_settings(); }
            else if (sel == 5) {
                tidur = tidur == 0 ? 15 : tidur == 15 ? 30 : tidur == 30 ? 60 : 0;
                tidur_habis = tidur ? sceKernelGetSystemTimeWide() + (u64)tidur * 60 * 1000000 : 0;
            }
            else if (sel == 6) { tema = (tema + 1) % 4; ACC = tema_warna[tema]; save_settings(); }
            else if (sel == 7) {
                if (confirm(_(Q_HISTORY))) {
                    ask("riwayat", reply);
                    remove("cari.txt");
                    if (!strcmp(last, "@his")) count = 0;
                    message(reply);
                }
            }
            else if (sel == 8) {
                if (confirm(_(Q_UPDATE))) { ask("update", reply); message(reply); }
            }
            else if (sel == 9) {
                FILE *m = fopen("music.txt", "w");
                music_sel = (music_sel + 1) % 4;
                if (m) { fprintf(m, "%d", music_sel); fclose(m); }
            }
            else if (sel == 10) { sub_size = sub_size == 1 ? 0 : sub_size == 0 ? 2 : 1; save_settings(); }
            else if (sel == 12) running = 0;
            else about();
        }
        if (k & PSP_CTRL_CIRCLE) { tab = P_HOME; return; }
    }
}

static int confirm(const char *what);
static void open_list(const char *what);

/* halaman Diikuti: tombol "Video terbaru" / "Channel" dan daftar channel */
static void following(void) {
    static char buf[4096], act[24], reply[128];
    const char *item[40];
    int value[40], n = 0, sel = -1, seg = 0, len, s, i, reload = 1;
    char *p, *t;
    release();
    while (running) {
        unsigned int k;
        if (reload) {
            reload = n = len = 0;
            s = request("M subs\n");
            if (s < 0) { message(_(NO_SERVER)); return; }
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
            if (sel >= n) sel = n - 1;
        }
        begin(_(FOLLOWING));
        for (i = 0; i < 2; i++) {
            const char *label = i ? _(CHANNEL) : _(NEWEST);
            int x = 8 + i * 236;
            if (sel < 0 && seg == i) rect(x - 2, 32, 232, 28, WHITE);
            rect(x, 34, 228, 24, i == seg ? ACC : CARD);
            text(x + 114 - width(label) / 2, 42, WHITE, label);
        }
        for (i = (sel < 0 ? 0 : sel / 8 * 8); i < n && i < (sel < 0 ? 0 : sel / 8 * 8) + 8; i++) {
            int y = 66 + (i % 8) * 22;
            if (i == sel) rect(6, y - 2, 468, 23, ACC);
            rect(8, y, 464, 19, CARD);
            text(18, y + 6, WHITE, item[i]);
        }
        if (!n) text(18, 74, GREY, _(NO_FOLLOW));
        pill(pill(pill(8, "X", _(SELECT_)), "[]", _(UNFOLLOW)), "O", _(BACK));
        flip();
        k = key();
        if (k & PSP_CTRL_CIRCLE) break;
        if (sel < 0 && (k & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))) seg ^= 1;
        if ((k & PSP_CTRL_DOWN) && sel < n - 1) { sel++; seg = 1; }
        if ((k & PSP_CTRL_UP) && sel >= 0) sel--;
        if ((k & PSP_CTRL_SQUARE) && sel >= 0 && confirm(_(Q_UNFOLLOW))) {
            sprintf(act, "berhenti %d", value[sel]);
            ask(act, reply);
            kept_drop("@subs");
            reload = 1;
        }
        if (!(k & PSP_CTRL_CROSS)) continue;
        if (sel < 0 && seg) { if (n) sel = 0; continue; }
        if (sel < 0) {                          /* 4 video terbaru tiap channel */
            strcpy(last, "@subs");
            count = at_end = 0;
            fetch();
            if (count) results();
            else message(reason(_(NO_FOLLOW)));
        } else {
            sprintf(act, "buka %d", value[sel]);
            snprintf(chan_title, sizeof(chan_title), "%s", item[sel]);
            ask(act, reply);
            if (!strcmp(reply, "OK")) open_list("@ch");
            else message(reason(_(FAILED)));
        }
        release();
    }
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
            if (i == 5) {                      /* ikon siaran langsung */
                rect(x + 49, y + 16, 48, 48, ACC);
                rect(x + 53, y + 20, 40, 40, CARD);
                rect(x + 63, y + 30, 20, 20, 0xFF2828C6u);
            } else {
                const Image_ *m[5] = { &UI_LIB_FAVORITE, &UI_LIB_HISTORY, &UI_LIB_CONTINUE, &UI_LIB_LOFI, &UI_LIB_VAULT };
                draw_tint(m[i], x + 49, y + 16, ACC);
            }
            text(x + 73 - width(title[i]) / 2, y + 76, WHITE, title[i]);
        }
        pill(pill(pill(8, "X", _(OPEN)), "[]", _(MORE)), "L/R", "Tab");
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
            if (count) { results(); continue; }
            {
                const char *why = reason(_(CHECK_NET));
                begin(0);
                text(44, 110, ACC, tab == P_MUSIC ? _(EMPTY) : _(HOME_EMPTY));
                text(44, 132, WHITE, why);
            }
            pill(pill(8, "X", _(RETRY)), "L/R", "Tab");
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
    f = fopen("server.txt", "r");
    if (f) { fscanf(f, "%63s %d", ip, &port); fclose(f); }

    f = fopen("setting.txt", "r");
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
    { FILE *m = fopen("music.txt", "r"); int v = 2; if (m) { if (fscanf(m, "%d", &v) != 1) v = 2; fclose(m); }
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
