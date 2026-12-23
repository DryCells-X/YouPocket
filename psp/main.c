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

PSP_MODULE_INFO("YouPocket", 0, 1, 4);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

#define VERSI     "1.5.0"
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
static int start_at, hemat, hemat_awal, otomatis = 1;
static int lompat = 10, tidur;       /* detik, menit */
static u64 tidur_habis;
static unsigned int held = 0xFFFFFFFF;

static int exit_cb(int a, int b, void *c) { running = 0; return 0; }
static int cb_thread(SceSize args, void *argp) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", exit_cb, NULL));
    sceKernelSleepThreadCB();
    return 0;
}

struct err_mgr { struct jpeg_error_mgr pub; jmp_buf jump; };
static void on_jpeg_error(j_common_ptr c) { longjmp(((struct err_mgr *)c->err)->jump, 1); }

static void overlay(int index, int frames, int paused);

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
        if (hit) return hit;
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
#define MAX_ITEMS 300
#define TW 64
#define TH 36
static char name[MAX_ITEMS][55], dur[MAX_ITEMS][9];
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
    int i;
    for (i = 0; i < (int)(sizeof(GLYPH) / sizeof(GLYPH[0])); i++)
        if (GLYPH[i].cp == cp) return i;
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
static void icon(int x, int y, int type, const char *label) {
    static const unsigned int col[4] = { 0xFFEEAA77u, 0xFF6666FFu, 0xFFCC88EEu, 0xFF99DD55u };
    int i, j;
    for (j = -8; j <= 8; j++)
        for (i = -8; i <= 8; i++) {
            int d = i * i + j * j, ai = i < 0 ? -i : i, aj = j < 0 ? -j : j, on;
            if (d > 68) continue;
            if (type == 0) on = ai <= 4 && (ai - aj) * (ai - aj) <= 1;
            else if (type == 1) on = d >= 14 && d <= 27;
            else if (type == 2) on = (ai == 4 && aj <= 4) || (aj == 4 && ai <= 4);
            else on = (j == 3 && ai <= 5) || (j >= -5 && j <= 3 && ai == (j + 5) * 5 / 8);
            vram[back][(y + j) * 512 + x + i] = on ? col[type] : CARD;
        }
    text(x + 12, y - 3, WHITE, label);
}

static void begin(const char *sub) {
    int x, y;
    pspDebugScreenSetBase((u32 *)vram[back]);
    pspDebugScreenEnableBackColor(0);
    for (y = 0; y < 272; y++) {
        unsigned int c = 0xFF000000u | ((48 - y / 8) << 16) | (14 << 8) | (22 - y / 16);
        for (x = 0; x < 480; x++) vram[back][y * 512 + x] = c;
    }
    rect(8, 5, 26, 20, ACC);
    for (y = 0; y < 11; y++)
        rect(17, 9 + y, 3 + 2 * (y < 6 ? y : 10 - y), 1, WHITE);
    text(42, 11, WHITE, "YouPocket");
    text(126, 11, GREY, sub);
    rect(8, 28, 464, 1, ACC);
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
        if (idle % 4 == 0) {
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
    rect(6, 200, 468, 66, CARD);
    fill(16, 209, 448, 4, GREY);
    if (total) fill(16, 209, 448 * (now < total ? now : total) / total, 4, ACC);
    sprintf(t, "%d:%02d / %s", now / 60, now % 60, dur[index]);
    text(16, 221, WHITE, t);
    sprintf(t, "%d/%d", index + 1, count);
    text(430, 221, GREY, t);

    fill(186, 233, 3, 17, WHITE); arrow(190, 233, -1, WHITE);      /* prev */
    rect(225, 227, 30, 30, ACC);
    if (paused) arrow(236, 234, 1, WHITE);
    else { fill(233, 234, 5, 16, WHITE); fill(242, 234, 5, 16, WHITE); }
    arrow(280, 233, 1, WHITE); fill(291, 233, 3, 17, WHITE);       /* next */

    text(160, 253, GREY, "L");
    text(305, 253, GREY, "R");
    sprintf(t, "< %ds", lompat);
    text(90, 241, GREY, t);
    sprintf(t, "%ds >", lompat);
    text(330, 241, GREY, t);
    sprintf(t, "[]:%s", hemat ? _(SAVER) : _(NORMAL));
    text(320, 221, GREY, t);
    sprintf(t, "X: %s", paused ? _(PLAY) : _(PAUSE));
    text(16, 253, GREY, t);
    sprintf(t, "O: %s", _(BACK));
    text(380, 253, GREY, t);
}

/* hasil: nomor video berikutnya, atau -1 untuk kembali ke daftar */
static int play(int index) {
    SceCtrlData pad;
    char cmd[32];
    int now, s, ab = 0, frames = 0, paused = 0, show = 45, next = -1, stopped = 0;
    unsigned int len = 0, shown = 0;

    notice(_(LOADING), name[index]);
    sprintf(cmd, "P %d %d %d\n", index, start_at, hemat);
    s = request(cmd);
    if (s < 0) { message(_(NO_SERVER)); return -1; }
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
            next = index;                     /* putar ulang dari posisi baru */
            break;
        }
        if (hit & PSP_CTRL_SQUARE) {
            hemat = !hemat;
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
            if (frames && otomatis) next = index + 1;
            break;
        }
        if (len > MAX_JPEG) break;
        if (!recv_all(s, jpg, len) || !recv_all(s, audio[ab], AUDIO_LEN)) break;
        shown = len;
        frames++;
        show_frame(jpg, len, index, show ? frames : -1, 0);
        if (show) show--;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX,
                                     PSP_AUDIO_VOLUME_MAX, audio[ab]);
        ab ^= 1;
    }
    sceNetInetClose(s);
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
    if (s < 0) { message(_(NO_SERVER)); return; }
    got = 0;
    if (recv_wait(s, &n, 1)) {
        if (n == 0) at_end = 1;
        for (i = 0; i < n && count < MAX_ITEMS; i++) {
            memset(name[count], 0, sizeof(name[0]));
            memset(dur[count], 0, sizeof(dur[0]));
            memset(thumb[count], 0, sizeof(thumb[0]));
            if (!recv_wait(s, name[count], 54) || !recv_wait(s, dur[count], 8) ||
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
static void main_menu(void);

static void results(void) {
    int sel = 0, first, i, y;
    int beranda_mode = !strcmp(last, "@home");
    while (running && count) {
        unsigned int k;
        char pos[24];
        first = sel - 2;
        if (first > count - 5) first = count - 5;
        if (first < 0) first = 0;
        begin(beranda_mode ? _(HOME) : !strcmp(last, "@fav") ? _(FAVORITES) : !strcmp(last, "@his") ? _(HISTORY) : last);
        sprintf(pos, "%d/%d%s", sel + 1, count, at_end || count >= MAX_ITEMS ? "" : "+");
        text(420, 11, GREY, pos);
        for (i = first; i < count && i < first + 5; i++) {
            int top = 34 + (i - first) * 42;
            if (i == sel) rect(5, top - 2, 466, 42, ACC);
            rect(8, top, 460, 38, CARD);
            for (y = 0; y < TH; y++)
                memcpy(&vram[back][(top + 1 + y) * 512 + 12], &thumb[i][y * TW], TW * 4);
            text(84, top + 8, WHITE, name[i]);
            text(84, top + 24, i == sel ? ACC : GREY, dur[i]);
        }
        fill(474, 34, 3, 208, CARD);
        fill(474, 34 + 188 * sel / (count > 1 ? count - 1 : 1), 3, 20, ACC);
        fill(0, 248, 480, 24, CARD);
        icon(20, 260, 0, _(PLAY));
        icon(100, 260, 2, _(FAVORITE));
        if (beranda_mode) {
            icon(200, 260, 3, _(FIND));
            { char h[64]; sprintf(h, "SELECT:%s START:%s", _(MENU), _(NEW)); text(280, 257, GREY, h); }
        } else {
            icon(200, 260, 1, _(BACK));
            { char h[48]; sprintf(h, "L/R: %s", _(JUMP)); text(330, 257, GREY, h); }
        }
        flip();
        k = key();
        if ((k & PSP_CTRL_UP) && sel > 0) sel--;
        if ((k & PSP_CTRL_LTRIGGER)) sel = sel > 5 ? sel - 5 : 0;
        if (k & (PSP_CTRL_DOWN | PSP_CTRL_RTRIGGER)) {
            sel += (k & PSP_CTRL_DOWN) ? 1 : 5;
            if (sel >= count - 1) fetch();
            if (sel >= count) sel = count - 1;
        }
        if (k & PSP_CTRL_SQUARE) favorite(sel);
        if (k & PSP_CTRL_CROSS) {
            int n = sel;
            start_at = resume_at(sel);
            hemat = hemat_awal;
            while (n >= 0 && running) {
                sel = n;
                n = play(sel);
                if (n != sel) start_at = 0;
                if (n >= count) { fetch(); if (n >= count) n = -1; }
            }
        }
        if (!beranda_mode) {
            if (k & PSP_CTRL_CIRCLE) return;
            continue;
        }
        if (k & PSP_CTRL_TRIANGLE) keyboard();
        if (k & PSP_CTRL_SELECT) main_menu();
        if (k & PSP_CTRL_START) {
            char reply[128];
            notice(_(HOME), _(NEW_TIPS));
            ask("segar", reply);
            message(reply);
            count = 0;
        }
        if (strcmp(last, "@home")) return;   /* daftar sudah berganti, muat ulang */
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
    int x = 0, y = 1, i, j;
    while (running) {
        unsigned int k;
        int len = strlen(query);
        char c[2] = { 0, 0 };
        begin(_(SEARCH));
        rect(20, 38, 440, 26, CARD);
        text(32, 47, len ? WHITE : GREY, len ? query : _(TYPE_TITLE));
        if (len) rect(32 + len * 7, 46, 2, 10, ACC);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 10; i++) {
                rect(21 + i * 44, 74 + j * 36, 40, 32, i == x && j == y ? ACC : CARD);
                c[0] = row[j][i];
                text(38 + i * 44, 86 + j * 36, WHITE, c);
            }
        icon(30, 240, 0, _(TYPE));
        icon(120, 240, 2, _(DELETE));
        icon(210, 240, 3, _(SPACE));
        icon(30, 260, 1, _(HOME));
        { char h[96]; sprintf(h, "SELECT: %s", _(SEARCH_HISTORY)); text(150, 257, GREY, h); }
        rect(358, 230, 102, 22, ACC);
        { char h[32]; sprintf(h, "START %s", _(FIND)); text(364, 237, WHITE, h); }
        flip();
        k = key();
        if (k & PSP_CTRL_LEFT) x = (x + 9) % 10;
        if (k & PSP_CTRL_RIGHT) x = (x + 1) % 10;
        if (k & PSP_CTRL_UP) y = (y + 3) % 4;
        if (k & PSP_CTRL_DOWN) y = (y + 1) % 4;
        if ((k & PSP_CTRL_CROSS) && len < 50) { query[len] = row[y][x]; query[len + 1] = 0; }
        if ((k & PSP_CTRL_TRIANGLE) && len && len < 50) strcat(query, " ");
        if ((k & PSP_CTRL_SQUARE) && len) query[len - 1] = 0;
        if ((k & PSP_CTRL_START) && len) { remember_search(query); search(); }
        if ((k & PSP_CTRL_SELECT) && recent_searches()) { remember_search(query); search(); }
        if (k & PSP_CTRL_CIRCLE) return;
    }
}

static void save_settings(void) {
    FILE *f = fopen("setting.txt", "w");
    if (f) { fprintf(f, "%d %d %d %d %d\n", hemat_awal, otomatis, lompat, tema, lang); fclose(f); }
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
        int y = 38 + i * 21;
        if (i == sel) rect(17, y - 2, 446, 23, ACC);
        rect(20, y, 440, 19, CARD);
        text(34, y + 6, WHITE, item[i]);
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
    char language[96], quality[96], autoplay[96], skip[96], timer[96], theme[96], about_[96], reply[128];
    const char *item[10];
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
        sprintf(about_, "%s (%s " VERSI ")", _(ABOUT), _(VERSION));
        item[0] = language; item[1] = _(ACCOUNT); item[2] = quality; item[3] = autoplay;
        item[4] = skip; item[5] = timer; item[6] = theme; item[7] = _(CLEAR_HISTORY);
        item[8] = _(UPDATE); item[9] = about_;
        menu(_(SETTINGS), item, 10, sel);
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + 9) % 10;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % 10;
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
            else about();
        }
        if (k & PSP_CTRL_CIRCLE) return;
    }
}

static void main_menu(void) {
    /* kata pencarian mengikuti bahasa */
    static const char *music[LANG_COUNT] = { "new music hits", "lagu indonesia terbaru", "russian music hits", "deutsche musik neu", "japanese music new" };
    static const char *games[LANG_COUNT] = { "gaming", "gaming indonesia", "russian gaming", "gaming deutsch", "japanese gaming" };
    const char *title[8], *find[8] = { 0, 0, "@fav", "@his", 0, 0, "lofi hip hop", 0 };
    static const unsigned int col[8] = { 0xFFC8B400u, 0xFF33AAEEu, 0xFF5555EEu, 0xFF999944u, 0xFF7755EEu, 0xFF55BB55u, 0xFFCC7799u, 0xFF666666u };
    int sel = 0, i;
    while (running) {
        unsigned int k;
        title[0] = _(SEARCH); title[1] = _(SETTINGS); title[2] = _(FAVORITES); title[3] = _(HISTORY);
        title[4] = _(MUSIC); title[5] = _(GAMING); title[6] = _(LOFI); title[7] = _(EXIT);
        find[4] = music[lang]; find[5] = games[lang];
        begin(_(MENU));
        text(16, 38, WHITE, _(WHAT));
        for (i = 0; i < 8; i++) {
            int x = 16 + (i % 2) * 228, y = 54 + (i / 2) * 48;
            if (i == sel) rect(x - 3, y - 3, 226, 48, WHITE);
            rect(x, y, 220, 42, CARD);
            rect(x + 7, y + 6, 30, 30, col[i]);
            arrow(x + 17, y + 13, 1, WHITE);
            text(x + 48, y + 18, WHITE, title[i]);
        }
        fill(0, 248, 480, 24, CARD);
        icon(20, 260, 0, _(SELECT_));
        icon(150, 260, 1, _(HOME));
        flip();
        k = key();
        if (k & PSP_CTRL_CIRCLE) return;
        if (k & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) sel ^= 1;
        if (k & PSP_CTRL_UP) sel = (sel + 6) % 8;
        if (k & PSP_CTRL_DOWN) sel = (sel + 2) % 8;
        if (k & PSP_CTRL_CROSS) {
            if (sel == 0) keyboard();
            else if (sel == 1) settings();
            else if (find[sel]) { strcpy(query, find[sel]); search(); query[0] = 0; }
            else { running = 0; return; }
        }
    }
}

static void beranda(void) {
    while (running) {
        unsigned int k;
        if (strcmp(last, "@home") || !count) {
            strcpy(last, "@home");
            count = 0;
            at_end = 0;
            fetch();
        }
        if (count) { results(); continue; }
        notice(_(HOME_EMPTY), _(CHECK_NET));
        back ^= 1;
        icon(60, 200, 0, _(RETRY));
        icon(200, 200, 3, _(FIND));
        { char h[48]; sprintf(h, "SELECT: %s", _(MENU)); text(300, 197, GREY, h); }
        back ^= 1;
        k = key();
        if (k & PSP_CTRL_TRIANGLE) keyboard();
        if (k & PSP_CTRL_SELECT) main_menu();
    }
}

static void splash(int step, const char *status) {
    int y;
    begin("");
    rect(204, 74, 72, 52, ACC);
    for (y = 0; y < 25; y++) fill(230, 88 + y, 3 + 2 * (y < 13 ? y : 24 - y), 1, WHITE);
    text(208, 140, WHITE, "YouPocket");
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
    if (f) { if (fscanf(f, "%d %d %d %d %d", &hemat_awal, &otomatis, &lompat, &tema, &lang) < 2) { hemat_awal = 0; otomatis = 1; }
        if (lompat != 30 && lompat != 60) lompat = 10;
        if (tema < 0 || tema > 3) tema = 0;
        if (lang < 0 || lang >= LANG_COUNT) lang = LANG_EN;
        ACC = tema_warna[tema]; fclose(f); }

    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, SAMPLES, PSP_AUDIO_FORMAT_STEREO);
    { int i; for (i = 0; i <= 20; i += 2) { splash(i, _(STARTING)); sceKernelDelayThread(40 * 1000); } }
    if (!net_start()) message(_(NET_FAIL));
    { int i; for (i = 80; i <= 100; i += 2) { splash(i, _(READY)); sceKernelDelayThread(30 * 1000); } }
    send_lang();
    beranda();
    sceAudioChRelease(channel);
    sceKernelExitGame();
    return 0;
}
