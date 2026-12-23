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
#include <string.h>
#include <setjmp.h>
#include <jpeglib.h>
#include "lang.h"
#include "font.h"
#include "images.h"
#include "kontrol.h"

PSP_MODULE_INFO("YouPocket", 0, 1, 4);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

#define VERSI     "1.7.8"
#define SAMPLES   2944
#define AUDIO_LEN (SAMPLES * 4)
#define MAX_JPEG  (256 * 1024)
#define print     pspDebugScreenPrintf

static volatile int running = 1;
static unsigned char jpg[MAX_JPEG];
static unsigned char audio[2][AUDIO_LEN] __attribute__((aligned(64)));
static unsigned int *vram[2] = { (unsigned int *)0x44000000, (unsigned int *)0x44088000 };
static int back = 1, port = 8000, channel;
static char ip[64] = "127.0.0.1";
static char query[64], last[64];
static int count, at_end;
static int subtitle, sub_en, seek_sub, pill_y = 252;
static int volume = 10, vol_show;    /* 0..10, sisa frame indikator */
static int start_at, hemat, hemat_awal, otomatis = 1;
static int lompat = 10, tidur;       /* detik, menit */
static u64 tidur_habis;
static unsigned int held = 0xFFFFFFFF;
static int tab, ax, ay, moving, click_ch;
static short klik[512 * 2] __attribute__((aligned(64)));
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
        while (d.output_scanline < d.output_height) {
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
static int request(const char *cmd) {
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
        if (hit) { sceAudioOutputPanned(click_ch, 0x3000, 0x3000, klik); return hit; }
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

/* tombol gelap diberi alas terang supaya terlihat */
static int button(const Image_ *m, int x, int y) {
    if (m->w > 18) rect(x - 1, y - 1, m->w + 2, m->h + 2, 0xFFAA9999u);
    draw(m, x, y);
    return x + m->w + 3;
}

static void icon(int x, int y, int type, const char *label) {
    const Image_ *m[4] = { &BTN_X, &BTN_O, &BTN_SQUARE, &BTN_TRIANGLE };
    draw(m[type], x - 9, y - 9);
    text(x + 13, y - 3, WHITE, label);
}

static void logo(int x, int y, int s) {
    draw_tint(s > 2 ? &LOGO_BIG : &LOGO_SMALL, x, y, ACC);
}

/* sub == 0 berarti tampilkan tab */
static void begin(const char *sub) {
    static const int names[4] = { T_HOME, T_FIND, T_LIBRARY, T_SETTINGS };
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
        const Image_ *img[4] = { &TAB_HOME, &TAB_SEARCH, &TAB_LIBRARY, &TAB_SETTINGS };
        int total = 0;
        for (i = 0; i < 4; i++) total += width(TR[names[i]][lang]) + 34;
        for (i = 0, x = 46; i < 4; i++) {
            const char *s = TR[names[i]][lang];
            int label = total <= 430 || i == tab, w = 16 + (label ? width(s) + 4 : 0);
            if (i == tab) rect(x - 6, 5, w + 12, 20, ACC);
            draw_tint(img[i], x, 7, i == tab ? WHITE : ACC);
            if (label) text(x + 20, 11, i == tab ? WHITE : GREY, s);
            x += w + 18;
        }
    }
}

/* tombol berbentuk pil, mengembalikan posisi berikutnya */
static int pill(int x, const char *key_name, const char *label) {
    if (!strcmp(key_name, "L/R")) x = button(&BTN_R, button(&BTN_L, x, pill_y), pill_y);
    else x = button(!strcmp(key_name, "X") ? &BTN_X : !strcmp(key_name, "O") ? &BTN_O :
                    !strcmp(key_name, "[]") ? &BTN_SQUARE : !strcmp(key_name, "START") ? &BTN_START :
                    !strcmp(key_name, "SELECT") ? &BTN_SELECT :
                    &BTN_TRIANGLE, x, pill_y);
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
    return hit;
}

static int switch_tab(unsigned int k) {
    if (!(k & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) return 0;
    tab = (tab + ((k & PSP_CTRL_RTRIGGER) ? 1 : 3)) % 4;
    return 1;
}

static void flip(void) {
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
    notice("Info", m);
    back ^= 1;
    icon(210, 200, 1, _(BACK));
    back ^= 1;
    while (running && !(key() & PSP_CTRL_CIRCLE)) {}
}

static int got;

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
        } else if (idle % 4 == 0) {
            begin("");
            rect(90, 96, 300, 76, CARD);
            sprintf(info, _(LOADING_N), idle / 20);
            text(106, 110, WHITE, info);
            fill(106, 130, 268, 4, GREY);
            fill(106 + (idle * 3) % 220, 130, 48, 4, ACC);
            icon(200, 154, 1, _(CANCEL));
            flip();
        }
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
    else if (seek_sub) sprintf(t, "Sub %s", subtitle ? (sub_en ? "EN" : "ID") : "OFF");
    else sprintf(t, "%s", hemat ? _(SAVER) : _(NORMAL));
    text(240 - width(t) / 2, 137, WHITE, t);
    icon(220, 160, 1, _(CANCEL));
}

static int seconds(const char *s) {
    int m = 0, d = 0;
    return sscanf(s, "%d:%d", &m, &d) == 2 ? m * 60 + d : 0;
}

/* panel kontrol di atas video */
static void overlay(int index, int frames, int paused) {
    int now = start_at + (int)((long long)frames * SAMPLES / 44100), total = seconds(dur[index]);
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
    sprintf(t, "%d/%d", index + 1, count);
    text(430, 206, GREY, t);

    draw(&IC_PREV, 182, 231);
    draw_tint(&IC_CIRCLE, 224, 226, ACC);
    draw(paused ? &IC_PLAY : &IC_PAUSE, 229, 231);
    draw(&IC_NEXT, 276, 231);

    button(&BTN_L, 146, 233);
    button(&BTN_R, 306, 233);
    sprintf(t, "< %ds", lompat);
    text(90, 239, GREY, t);
    sprintf(t, "%ds >", lompat);
    text(348, 239, GREY, t);
    button(&BTN_SELECT, 186, 200);
    text(218, 206, GREY, subtitle ? (sub_en ? "Sub EN" : "Sub ID") : "Sub OFF");
    button(&BTN_SQUARE, 312, 200);
    text(334, 206, GREY, hemat ? _(SAVER) : _(NORMAL));
    pill_y = 250;
    pill(16, "X", paused ? _(PLAY) : _(PAUSE));
    pill(372, "O", _(BACK));
    pill_y = 252;
}

/* hasil: nomor video berikutnya, atau -1 untuk kembali ke daftar */
static int play(int index) {
    SceCtrlData pad;
    char cmd[32];
    int now, s, ab = 0, frames = 0, paused = 0, show = 45, next = -1, stopped = 0;
    unsigned int len = 0, shown = 0;

    seek_idx = index;
    if (!seek_len) notice(_(LOADING), name[index]);
    sprintf(cmd, "P %d %d %d\n", index, start_at, hemat | subtitle * 2 | sub_en * 4);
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
        now = start_at + (int)((long long)frames * SAMPLES / 44100);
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
        if (hit & PSP_CTRL_SELECT) {
            subtitle = !subtitle;
            start_at = seconds(dur[index]) ? now : 0;
            seek_dir = 0; seek_sub = 1;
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
            if (frames && (otomatis || !strcmp(last, "@q"))) next = index + 1;
            break;
        }
        if (len > MAX_JPEG) break;
        if (!recv_all(s, jpg, len) || !recv_all(s, audio[ab], AUDIO_LEN)) break;
        shown = len;
        seek_len = 0;
        frames++;
        show_frame(jpg, len, index, show ? frames : -1, 0);
        if (show) show--;
        if (vol_show) vol_show--;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX / 10 * volume,
                                     PSP_AUDIO_VOLUME_MAX / 10 * volume, audio[ab]);
        ab ^= 1;
    }
    sceNetInetClose(s);
    vol_show = 0;
    save_settings();
    if (next != index) seek_len = 0;
    if (frames && seconds(dur[index])) {
        now = start_at + (int)((long long)frames * SAMPLES / 44100);
        prog[index] = now > seconds(dur[index]) - 20 ? 0 : now * 100 / seconds(dur[index]);
    }
    if (!frames && !stopped && next < 0) message(_(PLAY_FAILED));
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

/* ambil satu halaman hasil, mulai dari nomor count */
static void fetch(void) {
    char cmd[96];
    unsigned char n = 0;
    unsigned int len;
    int s, i;

    if (at_end || count >= MAX_ITEMS) return;
    sprintf(cmd, "S %d %s\n", count, last);
    s = request(cmd);
    if (s < 0) {
        if (!wait_server()) return;
        count = at_end = 0;             /* server baru: ambil dari awal */
        sprintf(cmd, "S 0 %s\n", last);
        if ((s = request(cmd)) < 0) return;
    }
    got = 0;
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
        }
    }
    sceNetInetClose(s);
}

static void favorite(int index) {
    char cmd[16];
    unsigned char r = 2;
    int s;
    sprintf(cmd, "F %d\n", index);
    s = request(cmd);
    if (s >= 0) { got = 0; recv_wait(s, &r, 1); sceNetInetClose(s); }
    message(r == 1 ? _(SAVED) : r == 0 ? _(REMOVED) : _(SAVE_FAIL));
}

static void ask(const char *action, char *out);
static int choose(const char *head, const char *what, const char *yes, const char *no);

/* detik awal: posisi tersimpan jika dipilih lanjutkan, selain itu 0 */
static int resume_at(int index) {
    char cmd[24], reply[128], what[64];
    int sec = 0;
    sprintf(cmd, "posisi %d", index);
    ask(cmd, reply);
    if (sscanf(reply, "%d", &sec) != 1 || sec <= 0) return 0;
    sprintf(what, _(RESUME_Q), sec / 60, sec % 60);
    return choose(_(RESUME_HEAD), what, _(RESUME), _(RESTART)) ? sec : 0;
}

static void keyboard(void);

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

static void download(int index) {
    char cmd[16];
    unsigned char r = 2;
    int s;
    sprintf(cmd, "D %d\n", index);
    s = request(cmd);
    if (s >= 0) { got = 0; recv_wait(s, &r, 1); sceNetInetClose(s); }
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

/* 1 jika X ditahan setengah detik */
static int long_press(void) {
    SceCtrlData pad;
    int i;
    for (i = 0; i < 25; i++) {
        sceCtrlPeekBufferPositive(&pad, 1);
        if (!(pad.Buttons & PSP_CTRL_CROSS)) return 0;
        sceKernelDelayThread(20 * 1000);
    }
    return 1;
}

static void results(void) {
    int sel = 0, i, x;
    int home = !strcmp(last, "@home");
    ax = ay = 40;
    while (running && count) {
        unsigned int k;
        int base = sel / 6 * 6;
        int n = 6, top = 36, step = 70;
        int i_sel = sel - base;
        glide(6 + (i_sel % 2) * 236, top + (i_sel / 2) * step - 2);
        begin(home ? 0 : !strcmp(last, "@fav") ? _(FAVORITES) : !strcmp(last, "@his") ? _(HISTORY)
                  : !strcmp(last, "@res") ? _(CONTINUE_W) : !strcmp(last, "@off") ? _(OFFLINE)
                  : !strcmp(last, "@ch") ? _(CHANNEL) : !strcmp(last, "@q") ? _(QUEUE) : last);
        rect(ax, ay, 232, 58, ACC);
        for (i = 0; i < n && base + i < count; i++) {
            int cx = 8 + (i % 2) * 236, cy = top + (i / 2) * step;
            rect(cx, cy, 228, 54, CARD);
            picture(cx + 3, cy + 3, 85, 48, base + i);
            wrap(cx + 94, cy + 7, 130, 2, WHITE, name[base + i]);
            text(cx + 94, cy + 40, GREY, dur[base + i]);
        }
        x = pill(8, "X", _(PLAY));
        x = pill(x, "[]", _(FAVORITE));
        if (home) pill(pill(x, "L/R", "Tab"), "START", _(NEW));
        else pill(x, "O", _(BACK));
        pill_y = 232;
        pill(pill(8, "/\\", _(CHANNEL)), "SELECT", !strcmp(last, "@off") ? _(DELETE) : _(DOWNLOAD));
        text(472 - width(_(HOLD_X)), 238, GREY, _(HOLD_X));
        pill_y = 252;
        flip();
        k = input();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_SELECT) {
            download(sel);
            if (!strcmp(last, "@off")) { count = at_end = 0; fetch(); sel = 0; continue; }
        }
        if (k & PSP_CTRL_TRIANGLE) {
            sprintf(query, "@ch %d", sel);
            strcpy(last, query);
            query[0] = 0;
            count = at_end = sel = 0;
            fetch();
            strcpy(last, "@ch");
            home = 0;
            continue;
        }
        if ((k & PSP_CTRL_LEFT) && sel > 0) sel--;
        if (k & PSP_CTRL_UP) sel = sel - 2 > 0 ? sel - 2 : 0;
        if (k & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) {
            sel += (k & PSP_CTRL_RIGHT) ? 1 : 2;
            if (sel >= count - 1) fetch();
            if (sel >= count) sel = count - 1;
        }
        if (k & PSP_CTRL_SQUARE) favorite(sel);
        if ((k & PSP_CTRL_CROSS) && long_press()) {
            queue(sel);
            if (!strcmp(last, "@q")) { count = at_end = 0; fetch(); sel = 0; }
            continue;
        }
        if (k & PSP_CTRL_CROSS) {
            int v = sel;
            start_at = resume_at(sel);
            hemat = hemat_awal;
            while (v >= 0 && running) {
                sel = v;
                v = play(sel);
                if (v != sel) start_at = 0;
                if (v >= count) { fetch(); if (v >= count) v = -1; }
            }
        }
        if (home && (k & PSP_CTRL_START)) {
            char reply[128];
            notice(_(HOME), _(NEW_TIPS));
            ask("segar", reply);
            count = 0;
        }
        if (!home && (k & PSP_CTRL_CIRCLE)) return;
    }
}

static void search(void) {
    strcpy(last, query);
    count = 0;
    at_end = 0;
    fetch();
    if (count) results();
    else message(_(EMPTY));
}

static void menu(const char *head, const char **item, int n, int sel);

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
    int x = 0, y = 1, i, j, px;
    ax = 20; ay = 72;
    while (running) {
        unsigned int k;
        int len = strlen(query);
        char c[2] = { 0, 0 };
        begin(0);
        glide(19 + x * 44, 72 + y * 36);
        rect(20, 38, 440, 26, CARD);
        text(32, 47, len ? WHITE : GREY, len ? query : _(TYPE_TITLE));
        if (len) rect(32 + len * 7, 46, 2, 10, ACC);
        rect(ax, ay, 44, 36, ACC);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 10; i++) {
                rect(21 + i * 44, 74 + j * 36, 40, 32, CARD);
                c[0] = row[j][i];
                text(38 + i * 44, 86 + j * 36, WHITE, c);
            }
        px = pill(pill(pill(8, "X", _(TYPE)), "[]", _(DELETE)), "/\\", _(SPACE));
        pill(px, "START", _(FIND));
        text(20, 232, GREY, "SELECT:");
        text(76, 232, GREY, _(SEARCH_HISTORY));
        flip();
        k = input();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_LEFT) x = (x + 9) % 10;
        if (k & PSP_CTRL_RIGHT) x = (x + 1) % 10;
        if (k & PSP_CTRL_UP) y = (y + 3) % 4;
        if (k & PSP_CTRL_DOWN) y = (y + 1) % 4;
        if ((k & PSP_CTRL_CROSS) && len < 50) { query[len] = row[y][x]; query[len + 1] = 0; }
        if ((k & PSP_CTRL_TRIANGLE) && len && len < 50) strcat(query, " ");
        if ((k & PSP_CTRL_SQUARE) && len) query[len - 1] = 0;
        if ((k & PSP_CTRL_START) && len) { remember_search(query); search(); }
        if (tab != 1) return;
        if ((k & PSP_CTRL_SELECT) && recent_searches()) { remember_search(query); search(); }
        if (k & PSP_CTRL_CIRCLE) { tab = 0; return; }
        if (tab != 1) return;
    }
}

static void save_settings(void) {
    FILE *f = fopen("setting.txt", "w");
    if (f) { fprintf(f, "%d %d %d %d %d %d %d\n", hemat_awal, otomatis, lompat, tema, lang, volume, sub_en); fclose(f); }
}

/* balasan server (bahasa Indonesia) -> bahasa terpilih */
static void translate(char *out) {
    static const struct { const char *start; int id; } map[] = {
        { "Riwayat sudah", T_R_HIST }, { "Saran diperbarui", T_R_REFRESH },
        { "Gagal memperbarui", T_R_REFRESH_FAIL }, { "Update terlalu", T_R_UPD_SLOW },
        { "Update gagal", T_R_UPD_FAIL }, { "yt-dlp sudah", T_R_UPD_SAME },
        { "Belum ada cookies", T_R_CK_NONE }, { "Cookies terpasang", T_R_CK_OK },
        { "Cookies kedaluwarsa", T_R_CK_OLD }, { "cookies.txt tidak berisi", T_R_CK_BAD },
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
        int step = n > 10 ? 19 : 21, y = 38 + i * step;
        if (i == sel) rect(17, y - 2, 446, step + 2, ACC);
        rect(20, y, 440, step - 2, CARD);
        text(34, y + (step > 19 ? 6 : 5), WHITE, item[i]);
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
    if (!strcmp(last, "@home")) count = 0;
}

static void settings(void) {
    static const int colors[4] = { T_BLUE, T_RED, T_GREEN, T_PURPLE };
    char language[96], quality[96], autoplay[96], skip[96], timer[96], theme[96], sublang[96], about_[96], reply[128];
    const char *item[11];
    int sel = 0;
    while (running) {
        unsigned int k;
        sprintf(language, "%s: %s", _(LANGUAGE), LANG_NAME[lang]);
        sprintf(quality, "%s: %s", _(QUALITY), hemat_awal ? _(SAVER) : _(NORMAL));
        sprintf(autoplay, "%s: %s", _(AUTOPLAY), otomatis ? _(ON) : _(OFF));
        sprintf(skip, "%s: %d s", _(SKIP), lompat);
        if (tidur) sprintf(timer, "%s: %d %s", _(SLEEP), tidur, _(MINUTES));
        else sprintf(timer, "%s: %s", _(SLEEP), _(OFF));
        sprintf(theme, "%s: %s", _(THEME), TR[colors[tema]][lang]);
        sprintf(sublang, "%s: %s", _(SUB_LANG), sub_en ? "English" : "Indonesia");
        sprintf(about_, "%s (%s " VERSI ")", _(ABOUT), _(VERSION));
        item[0] = language; item[1] = _(ACCOUNT); item[2] = quality; item[3] = autoplay;
        item[4] = skip; item[5] = timer; item[6] = theme; item[7] = _(CLEAR_HISTORY);
        item[8] = _(UPDATE); item[9] = sublang; item[10] = about_;
        menu(0, item, 11, sel);
        flip();
        k = key();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_UP) sel = (sel + 10) % 11;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % 11;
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
            else if (sel == 9) { sub_en = !sub_en; save_settings(); }
            else about();
        }
        if (k & PSP_CTRL_CIRCLE) { tab = 0; return; }
    }
}

/* ikon koleksi: hati, jam, putar, not, gamepad, gelombang */
static void library(void) {
    int sel = 0, i;
    ax = 8; ay = 34;
    while (running && tab == 2) {
        const char *title[6], *find[6] = { "@fav", "@his", "@res", 0, 0, "lofi hip hop" };
        unsigned int k;
        title[0] = _(FAVORITES); title[1] = _(HISTORY); title[2] = _(CONTINUE_W);
        title[3] = _(MUSIC); title[4] = _(GAMING); title[5] = _(LOFI);
        find[3] = _(MUSIC_Q); find[4] = _(GAMING_Q);
        glide(8 + (sel % 3) * 156, 34 + (sel / 3) * 108);
        begin(0);
        rect(ax, ay, 152, 104, WHITE);
        for (i = 0; i < 6; i++) {
            int x = 11 + (i % 3) * 156, y = 37 + (i / 3) * 108;
            rect(x, y, 146, 98, CARD);
            {
                const Image_ *m[6] = { &LIB_FAVORITE, &LIB_HISTORY, &LIB_CONTINUE, &LIB_MUSIC, &LIB_GAMING, &LIB_LOFI };
                draw_tint(m[i], x + 49, y + 16, ACC);
            }
            text(x + 73 - width(title[i]) / 2, y + 76, WHITE, title[i]);
        }
        pill(pill(pill(pill(pill(8, "X", _(SELECT_)), "L/R", "Tab"), "START", _(EXIT)), "/\\", _(OFFLINE)), "SELECT", _(QUEUE));
        flip();
        k = input();
        if (switch_tab(k)) return;
        if (k & PSP_CTRL_LEFT) sel = (sel + 5) % 6;
        if (k & PSP_CTRL_RIGHT) sel = (sel + 1) % 6;
        if (k & (PSP_CTRL_UP | PSP_CTRL_DOWN)) sel = (sel + 3) % 6;
        if (k & PSP_CTRL_CROSS) { strcpy(query, find[sel]); search(); query[0] = 0; }
        if (k & PSP_CTRL_CIRCLE) tab = 0;
        if (k & PSP_CTRL_TRIANGLE) { strcpy(query, "@off"); search(); query[0] = 0; }
        if (k & PSP_CTRL_SELECT) { strcpy(query, "@q"); search(); query[0] = 0; }
        if (k & PSP_CTRL_START) running = 0;
    }
}

static void app(void) {
    while (running) {
        moving = 0;
        if (tab == 1) keyboard();
        else if (tab == 2) library();
        else if (tab == 3) settings();
        else {
            if (strcmp(last, "@home") || !count) {
                strcpy(last, "@home");
                count = 0;
                at_end = 0;
                fetch();
            }
            if (count) { results(); continue; }
            begin(0);
            text(44, 110, ACC, _(HOME_EMPTY));
            text(44, 132, WHITE, _(CHECK_NET));
            pill(pill(8, "X", _(RETRY)), "L/R", "Tab");
            flip();
            switch_tab(key());
        }
    }
}

static void splash(int step, const char *status) {
    int y;
    begin("");
    y = step < 40 ? 40 + step : 80;
    logo(168, y - 40, 6);
    fill(120, 176, 240, 5, CARD);
    fill(120, 176, step > 100 ? 240 : step * 240 / 100, 5, ACC);
    text(240 - width(status) / 2, 194, GREY, status);
    flip();
}

static int net_start(void) {
    int state = 0, i;
    sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON);
    sceUtilityLoadNetModule(PSP_NET_MODULE_INET);
    if (pspSdkInetInit() != 0) return 0;
    if (sceNetApctlConnect(1) != 0) return 0;
    for (i = 0; i < 200 && running; i++) {
        sceNetApctlGetState(&state);
        if (state == PSP_NET_APCTL_STATE_GOT_IP) return 1;
        splash(20 + i % 60, _(NET_WAIT));
        sceKernelDelayThread(50 * 1000);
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
    if (f) { if (fscanf(f, "%d %d %d %d %d %d %d", &hemat_awal, &otomatis, &lompat, &tema, &lang, &volume, &sub_en) < 2) { hemat_awal = 0; otomatis = 1; }
        if (lompat != 30 && lompat != 60) lompat = 10;
        if (tema < 0 || tema > 3) tema = 0;
        if (lang < 0 || lang >= LANG_COUNT) lang = LANG_EN;
        if (volume < 0 || volume > 10) volume = 10;
        ACC = tema_warna[tema]; fclose(f); }

    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, SAMPLES, PSP_AUDIO_FORMAT_STEREO);
    click_ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 512, PSP_AUDIO_FORMAT_STEREO);
    { int i; for (i = 0; i < 160; i++) klik[2 * i] = klik[2 * i + 1] = ((i / 12) & 1 ? 1 : -1) * (6000 - i * 37); }
    { int i; for (i = 0; i <= 20; i += 2) { splash(i, _(STARTING)); sceKernelDelayThread(40 * 1000); } }
    if (!net_start()) message(_(NET_FAIL));
    { int i; for (i = 80; i <= 100; i += 2) { splash(i, _(READY)); sceKernelDelayThread(30 * 1000); } }
    send_lang();
    app();
    sceAudioChRelease(channel);
    sceKernelExitGame();
    return 0;
}
