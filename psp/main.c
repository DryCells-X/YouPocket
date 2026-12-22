/* PSPTube - pemutar stream (MJPEG + PCM) untuk PSP / PPSSPP */
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspaudio.h>
#include <psputility.h>
#include <pspsdk.h>
#include <pspnet_apctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <errno.h>
#include <pspnet_inet.h>
#include <jpeglib.h>

PSP_MODULE_INFO("PSPTube", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

#define SAMPLES   2944                 /* kelipatan 64, sekitar 1/15 detik */
#define AUDIO_LEN (SAMPLES * 4)        /* stereo 16-bit */
#define MAX_JPEG  (256 * 1024)

static volatile int running = 1;
static unsigned char jpg[MAX_JPEG];
static unsigned char audio[2][AUDIO_LEN] __attribute__((aligned(64)));
static unsigned int *vram[2] = { (unsigned int *)0x44000000, (unsigned int *)0x44088000 };
static int back = 1;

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

static int total, last_n, last_err;

static int recv_all(int s, void *buf, int len) {
    char *p = buf;
    while (len > 0) {
        int n = (int)sceNetInetRecv(s, p, len, 0);
        if (n <= 0 || n > len) { last_n = n; last_err = sceNetInetGetErrno(); return 0; }
        total += n;
        p += n;
        len -= n;
    }
    return 1;
}

static void play(const char *ip, int port, int channel) {
    struct sockaddr_in a;
    SceCtrlData pad;
    int ab = 0, frames = 0;
    int s = sceNetInetSocket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr(ip);
    pspDebugScreenPrintf("Menghubungi %s:%d ...\n", ip, port);
    if (sceNetInetConnect(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
        pspDebugScreenPrintf("Gagal. Cek server dan server.txt\n");
        sceNetInetClose(s);
        return;
    }
    pspDebugScreenPrintf("Tersambung, memuat video...\n");

    total = 0; last_n = 1; last_err = 0;
    /* tiap paket: [4 byte ukuran JPEG][JPEG][AUDIO_LEN byte PCM] */
    while (running) {
        unsigned int len;
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_CIRCLE) break;
        if (!recv_all(s, &len, 4) || len == 0 || len > MAX_JPEG) break;
        if (!recv_all(s, jpg, len) || !recv_all(s, audio[ab], AUDIO_LEN)) break;
        show_frame(jpg, len); frames++;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX,
                                     PSP_AUDIO_VOLUME_MAX, audio[ab]);
        ab ^= 1;
    }
    sceNetInetClose(s);
    pspDebugScreenInit();
    pspDebugScreenPrintf("Berhenti. Frame: %d\nByte: %d n: %d err: %d\n", frames, total, last_n, last_err);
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
    char ip[64] = "192.168.1.2";
    int port = 8000, channel, th;
    FILE *f;

    th = sceKernelCreateThread("cb", cb_thread, 0x11, 0x1000, PSP_THREAD_ATTR_USER, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);

    pspDebugScreenInit();
    f = fopen("server.txt", "r");
    if (f) { fscanf(f, "%63s %d", ip, &port); fclose(f); }

    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, SAMPLES, PSP_AUDIO_FORMAT_STEREO);
    if (!net_start())
        pspDebugScreenPrintf("Jaringan gagal. Aktifkan WLAN di PPSSPP.\n");

    while (running) {
        SceCtrlData pad;
        pspDebugScreenPrintf("\nX = putar   O = stop   (server %s:%d)\n", ip, port);
        do {
            sceCtrlReadBufferPositive(&pad, 1);
        } while (running && !(pad.Buttons & PSP_CTRL_CROSS));
        if (!running) break;
        play(ip, port, channel);
        sceKernelDelayThread(10 * 1000 * 1000);
        pspDebugScreenInit();
    }
    sceAudioChRelease(channel);
    sceKernelExitGame();
    return 0;
}
