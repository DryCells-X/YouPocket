#!/usr/bin/env python3
"""Server PSPTube: butuh ffmpeg dan yt-dlp (pip install yt-dlp)."""
import os, socket, struct, subprocess, sys, threading

PORT = 8000
SIZE_W, SIZE_H = 480, 272   # turunkan ke 320, 180 kalau patah-patah
SAMPLES = 2944
AUDIO_LEN = SAMPLES * 4
FPS = f"44100/{SAMPLES}"
current = sys.argv[1] if len(sys.argv) > 1 else ""


def resolve(src):
    if os.path.isfile(src):
        return src, []
    import yt_dlp
    opts = {"format": "18/b[height<=480]/b", "quiet": True, "noplaylist": True}
    if not src.startswith("http"):
        src = "ytsearch1:" + src          # teks biasa = cari di YouTube
    with yt_dlp.YoutubeDL(opts) as y:
        info = y.extract_info(src, download=False)
    if "entries" in info:
        info = info["entries"][0]
    print("Memutar:", info.get("title"))
    head = "".join(f"{k}: {v}\r\n" for k, v in info.get("http_headers", {}).items())
    return info["url"], ["-headers", head, "-reconnect", "1",
                         "-reconnect_streamed", "1", "-reconnect_delay_max", "5"]


def ffmpeg(url, pre, out):
    cmd = ["ffmpeg", "-nostdin", "-loglevel", "error", *pre, "-i", url, *out, "pipe:1"]
    return subprocess.Popen(cmd, stdout=subprocess.PIPE)


def jpegs(pipe):
    buf = b""
    while True:
        end = buf.find(b"\xff\xd9")
        if end >= 0:
            yield buf[:end + 2]
            buf = buf[end + 2:]
            continue
        chunk = pipe.read1(65536)
        if not chunk:
            return
        buf += chunk


def serve(conn, src):
    procs = []
    try:
        url, pre = resolve(src)
        vf = (f"fps={FPS},scale={SIZE_W}:{SIZE_H}:force_original_aspect_ratio=decrease,"
              f"pad={SIZE_W}:{SIZE_H}:(ow-iw)/2:(oh-ih)/2")
        video = ffmpeg(url, pre, ["-an", "-vf", vf, "-q:v", "7",
                                  "-pix_fmt", "yuvj420p", "-f", "mjpeg"])
        procs.append(video)
        audio = ffmpeg(url, pre, ["-vn", "-ac", "2", "-ar", "44100", "-f", "s16le"])
        procs.append(audio)
        for frame in jpegs(video.stdout):
            pcm = audio.stdout.read(AUDIO_LEN).ljust(AUDIO_LEN, b"\0")
            conn.sendall(struct.pack("<I", len(frame)) + frame + pcm)
        conn.sendall(struct.pack("<I", 0))
    except (BrokenPipeError, ConnectionError):
        print("PSP berhenti")
    except Exception as e:
        print("Error:", e)
    finally:
        for p in procs:
            p.kill()
            p.wait()
        conn.close()


def read_input():
    global current
    for line in sys.stdin:
        if line.strip():
            current = line.strip()
            print("Siap. Tekan X di PSP (tekan O dulu kalau sedang memutar).")


def main():
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", PORT))
    s.listen(1)
    threading.Thread(target=read_input, daemon=True).start()
    print(f"Server jalan di port {PORT}. Ketik link / judul YouTube lalu Enter.")
    while True:
        conn, addr = s.accept()
        print("PSP tersambung:", addr[0])
        if current:
            serve(conn, current)
        else:
            print("Belum ada video, ketik link dulu.")
            conn.close()


if __name__ == "__main__":
    main()
