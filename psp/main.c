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
static char query[64], list[1024], *title[5];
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

static void message(const char *text) {
    pspDebugScreenInit();
    print("\n  %s\n\n  Tekan O untuk kembali.\n", text);
    while (running && !(key() & PSP_CTRL_CIRCLE)) {}
}

static void play(int index) {
    SceCtrlData pad;
    char cmd[16];
    int s, ab = 0, frames = 0, stopped = 0;

    pspDebugScreenInit();
    print("\n  Memuat video...\n\n  %s\n", title[index]);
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

static void results(void) {
    int sel = 0, i;
    while (running) {
        unsigned int k;
        pspDebugScreenInit();
        print("\n  Hasil: %s\n\n", query);
        for (i = 0; i < count; i++)
            print("  %c %s\n\n", i == sel ? '>' : ' ', title[i]);
        print("\n  Atas/Bawah = pilih   X = putar   O = kembali\n  Saat memutar: O = stop\n");
        k = key();
        if (k & PSP_CTRL_UP) sel = (sel + count - 1) % count;
        if (k & PSP_CTRL_DOWN) sel = (sel + 1) % count;
        if (k & PSP_CTRL_CROSS) play(sel);
        if (k & PSP_CTRL_CIRCLE) return;
    }
}

static void search(void) {
    char cmd[80], *p;
    int s, got = 0;

    pspDebugScreenInit();
    print("\n  Mencari \"%s\"...\n", query);
    sprintf(cmd, "S %s\n", query);
    s = request(cmd);
    if (s < 0) { message("Server tidak bisa dihubungi."); return; }
    while (got < (int)sizeof(list) - 1) {
        int room = sizeof(list) - 1 - got;
        int n = (int)sceNetInetRecv(s, list + got, room, 0);
        if (n <= 0 || n > room) break;
        got += n;
    }
    sceNetInetClose(s);
    list[got] = 0;
    count = 0;
    for (p = strtok(list, "\n"); p && count < 5; p = strtok(NULL, "\n"))
        title[count++] = p;
    if (count) results();
    else message("Tidak ada hasil.");
}

static void keyboard(void) {
    static const char *row[4] = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.&'" };
    int x = 0, y = 1, i, j;
    while (running) {
        unsigned int k;
        int len = strlen(query);
        pspDebugScreenInit();
        print("\n  PSPTube\n\n  Cari: %s_\n\n", query);
        for (j = 0; j < 4; j++) {
            print("   ");
            for (i = 0; i < 10; i++)
                print(i == x && j == y ? "[%c]" : " %c ", row[j][i]);
            print("\n\n");
        }
        print("\n  X = ketik      Kotak = hapus   Segitiga = spasi\n  START = cari\n");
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
