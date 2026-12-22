/* PSPTube - cari dan putar dari PSP (MJPEG + PCM) */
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

PSP_MODULE_INFO("PSPTube", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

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
static char query[64];
static int count;

static int exit_cb(int a, int b, void *c) { running = 0; return 0; }
static int cb_thread(SceSize args, void *argp) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", exit_cb, NULL));
    sceKernelSleepThreadCB();
    return 0;
}

struct err_mgr { struct jpeg_error_mgr pub; jmp_buf jump; };
static void on_jpeg_error(j_common_ptr c) { longjmp(((struct err_mgr *)c->err)->jump, 1); }

static void show_frame(unsigned char *data, int len) {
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

static int sent;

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
    sent = (int)sceNetInetSend(s, cmd, strlen(cmd), 0);
    return s;
}

/* tunggu tombol yang baru ditekan */
static unsigned int key(void) {
    static unsigned int old = 0xFFFFFFFF;
    SceCtrlData pad;
    while (running) {
        unsigned int hit;
        sceCtrlReadBufferPositive(&pad, 1);
        hit = pad.Buttons & ~old;
        old = pad.Buttons;
        if (hit) return hit;
    }
    return 0;
}

/* ---------- tampilan ---------- */
#define WHITE 0xFFFFFFFFu
#define GREY  0xFFAA9999u
#define CARD  0xFF3A2826u
#define ACC   0xFFC8B400u
#define TW 72
#define TH 40

static unsigned int thumb[5][TW * TH];
static char name[5][55], dur[5][9];

static void rect(int x, int y, int w, int h, unsigned int c) {
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) {
            int cx = i - x < w - 1 - (i - x) ? i - x : w - 1 - (i - x);
            int cy = j - y < h - 1 - (j - y) ? j - y : h - 1 - (j - y);
            if (cx + cy >= 3) vram[back][j * 512 + i] = c;  /* sudut tumpul */
        }
}

static void text(int x, int y, unsigned int c, const char *s) {
    for (; *s && x < 473; s++, x += 7) pspDebugScreenPutChar(x, y, c, *s);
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
    text(42, 11, WHITE, "PSPTube");
    text(110, 11, GREY, sub);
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
    icon(210, 200, 1, "Kembali");
    back ^= 1;
    while (running && !(key() & PSP_CTRL_CIRCLE)) {}
}

static void play(int index) {
    SceCtrlData pad;
    char cmd[16];
    int s, ab = 0, frames = 0, stopped = 0;

    notice("Memuat video...", name[index]);
    sprintf(cmd, "P %d\n", index);
    s = request(cmd);
    if (s < 0) { message("Server tidak bisa dihubungi."); return; }
    while (running) {
        unsigned int len;
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_CIRCLE) { stopped = 1; break; }
        if (!recv_all(s, &len, 4) || len == 0 || len > MAX_JPEG) break;
        if (!recv_all(s, jpg, len) || !recv_all(s, audio[ab], AUDIO_LEN)) break;
        show_frame(jpg, len); frames++;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX,
                                     PSP_AUDIO_VOLUME_MAX, audio[ab]);
        ab ^= 1;
    }
    sceNetInetClose(s);
    if (!frames && !stopped) message("Video gagal diputar. Cek log server.");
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

static void results(void) {
    int sel = 0, i, y;
    while (running) {
        unsigned int k;
        begin(query);
        for (i = 0; i < count; i++) {
            int top = 33 + i * 44;
            if (i == sel) { rect(6, top - 2, 468, 44, ACC); rect(9, top, 463, 40, CARD); }
            for (y = 0; y < TH; y++)
                memcpy(&vram[back][(top + y) * 512 + 10], &thumb[i][y * TW], TW * 4);
            text(90, top + 9, WHITE, name[i]);
            text(90, top + 25, i == sel ? ACC : GREY, dur[i]);
        }
        icon(20, 260, 0, "Putar");
        icon(100, 260, 1, "Kembali");
        text(200, 257, GREY, "Atas/Bawah: pilih");
        flip();
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + count - 1) % count;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % count;
        if (k & PSP_CTRL_CROSS) play(sel);
        if (k & PSP_CTRL_CIRCLE) return;
    }
}

static void search(void) {
    char cmd[80];
    unsigned char n = 0;
    unsigned int len;
    int s, i;

    notice("Mencari...", query);
    sprintf(cmd, "S %s\n", query);
    s = request(cmd);
    if (s < 0) { message("Server tidak bisa dihubungi."); return; }
    count = 0;
    { char t[48]; sprintf(t, "Terkirim %d, menunggu...", sent); notice("Mencari", t); }
    if (recv_all(s, &n, 1) && n <= 5)
        for (i = 0; i < n; i++) {
            memset(name[i], 0, sizeof(name[i]));
            memset(dur[i], 0, sizeof(dur[i]));
            memset(thumb[i], 0, sizeof(thumb[i]));
            if (!recv_all(s, name[i], 54) || !recv_all(s, dur[i], 8) ||
                !recv_all(s, &len, 4) || len > MAX_JPEG || !recv_all(s, jpg, len)) break;
            if (len) draw_thumb(thumb[i], jpg, len);
            count++;
            { char t[32]; sprintf(t, "Diterima %d", count); notice("Mencari", t); }
        }
    sceNetInetClose(s);
    if (count) results();
    else message("Tidak ada hasil. Cek log server.");
}

static void keyboard(void) {
    static const char *row[4] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.&'" };
    int x = 0, y = 1, i, j;
    while (running) {
        unsigned int k;
        int len = strlen(query);
        char c[2] = { 0, 0 };
        begin("Cari video");
        rect(20, 38, 440, 26, CARD);
        text(32, 47, len ? WHITE : GREY, len ? query : "Ketik judul...");
        if (len) rect(32 + len * 7, 46, 2, 10, ACC);
        for (j = 0; j < 4; j++)
            for (i = 0; i < 10; i++) {
                rect(21 + i * 44, 74 + j * 36, 40, 32, i == x && j == y ? ACC : CARD);
                c[0] = row[j][i];
                text(38 + i * 44, 86 + j * 36, WHITE, c);
            }
        icon(30, 240, 0, "Ketik");
        icon(120, 240, 2, "Hapus");
        icon(210, 240, 3, "Spasi");
        rect(358, 230, 102, 22, ACC);
        text(374, 237, WHITE, "START Cari");
        flip();
        k = key();
        if (k & PSP_CTRL_LEFT) x = (x + 9) % 10;
        if (k & PSP_CTRL_RIGHT) x = (x + 1) % 10;
        if (k & PSP_CTRL_UP) y = (y + 3) % 4;
        if (k & PSP_CTRL_DOWN) y = (y + 1) % 4;
        if ((k & PSP_CTRL_CROSS) && len < 50) { query[len] = row[y][x]; query[len + 1] = 0; }
        if ((k & PSP_CTRL_TRIANGLE) && len && len < 50) strcat(query, " ");
        if ((k & PSP_CTRL_SQUARE) && len) query[len - 1] = 0;
        if ((k & PSP_CTRL_START) && len) search();
    }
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

    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, SAMPLES, PSP_AUDIO_FORMAT_STEREO);
    if (!net_start()) message("Jaringan gagal. Aktifkan WLAN di PPSSPP.");
    keyboard();
    sceAudioChRelease(channel);
    sceKernelExitGame();
    return 0;
}
