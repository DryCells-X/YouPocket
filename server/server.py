#!/usr/bin/env python3
"""Server PSPTube. Butuh: ffmpeg, nodejs, yt-dlp[default]."""
import os
import socket
import struct
import subprocess
import threading
import time
import unicodedata
from concurrent.futures import ThreadPoolExecutor

PORT = 8000
PAGE = 5
FPS = 15
AUDIO_LEN = 2944 * 4
COOKIES = os.path.expanduser("~/PSPTube/cookies.txt")   # opsional

lock = threading.Lock()
query, entries = None, []   # pencarian terakhir
urls = {}                   # cache alamat video: url -> (waktu, hasil)


def ydl(**extra):
    import yt_dlp
    opts = {"quiet": True, "js_runtimes": {"node": {}}, **extra}
    if os.path.isfile(COOKIES):
        opts["cookiefile"] = COOKIES
    return yt_dlp.YoutubeDL(opts)


def clean(text):
    text = unicodedata.normalize("NFKD", text or "")
    text = text.encode("ascii", "ignore").decode()
    return " ".join(text.split())[:53] or "(tanpa judul)"


def thumbnail(video_id):
    cmd = ["ffmpeg", "-nostdin", "-loglevel", "error",
           "-i", f"https://i.ytimg.com/vi/{video_id}/mqdefault.jpg",
           "-vf", "scale=64:36", "-frames:v", "1", "-pix_fmt", "yuvj420p",
           "-f", "mjpeg", "pipe:1"]
    try:
        return subprocess.run(cmd, capture_output=True, timeout=10).stdout
    except subprocess.TimeoutExpired:
        return b""


def page(start, text):
    global query, entries
    with lock:
        if text != query or start + PAGE > len(entries):
            with ydl(extract_flat=True) as y:
                info = y.extract_info(f"ytsearch{start + 30}:{text}", download=False)
            fresh = list(info["entries"])
            if text != query:
                query, entries = text, []
            seen = {e["id"] for e in entries}
            # hasil lama tetap di tempatnya supaya nomor di PSP tidak bergeser
            for e in fresh:
                if e["id"] not in seen:
                    seen.add(e["id"])
                    entries.append(e)
        chosen = entries[start:start + PAGE]
    with ThreadPoolExecutor(PAGE) as pool:
        images = list(pool.map(thumbnail, [e["id"] for e in chosen]))
    data = bytes([len(chosen)])
    for e, img in zip(chosen, images):
        sec = int(e.get("duration") or 0)
        dur = f"{sec // 60}:{sec % 60:02d}" if sec else "LIVE"
        data += struct.pack("<54s8sI", clean(e.get("title")).encode(), dur.encode()[:7], len(img)) + img
    return data


def resolve(src):
    old = urls.get(src)
    if old and time.time() - old[0] < 1800:
        return old[1]
    with ydl(format="18/b[height<=480]/b", noplaylist=True) as y:
        info = y.extract_info(src, download=False)
    head = "".join(f"{k}: {v}\r\n" for k, v in info.get("http_headers", {}).items())
    found = info["url"], ["-headers", head, "-reconnect", "1",
                          "-reconnect_streamed", "1", "-reconnect_delay_max", "5"]
    urls[src] = (time.time(), found)
    return found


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


def play(conn, src):
    procs = []
    sent = 0
    try:
        url, pre = resolve(src)

        def ffmpeg(*out):
            cmd = ["ffmpeg", "-nostdin", "-loglevel", "error", *pre, "-i", url, *out, "pipe:1"]
            procs.append(subprocess.Popen(cmd, stdout=subprocess.PIPE))
            return procs[-1].stdout

        video = ffmpeg("-an", "-vf", f"fps={FPS},scale=480:272:force_original_aspect_ratio=decrease,"
                       "pad=480:272:(ow-iw)/2:(oh-ih)/2", "-q:v", "7",
                       "-pix_fmt", "yuvj420p", "-f", "mjpeg")
        audio = ffmpeg("-vn", "-ac", "2", "-ar", "44100", "-f", "s16le")
        for frame in jpegs(video):
            pcm = audio.read(AUDIO_LEN).ljust(AUDIO_LEN, b"\0")
            conn.sendall(struct.pack("<I", len(frame)) + frame + pcm)
            sent += 1
        if not sent:
            urls.pop(src, None)
        conn.sendall(struct.pack("<I", 0))
    finally:
        for p in procs:
            p.kill()
            p.wait()


def client(conn):
    with conn:
        try:
            line = conn.makefile("rb").readline().decode("ascii", "ignore").strip()
            cmd, _, arg = line.partition(" ")
            if cmd == "S":
                start, _, text = arg.partition(" ")
                print("Mencari:", text, "dari", start)
                conn.sendall(page(int(start), text))
            elif cmd == "P" and arg.isdigit() and int(arg) < len(entries):
                e = entries[int(arg)]
                print("Memutar:", e.get("title"))
                play(conn, e["url"])
        except ConnectionError:
            print("PSP berhenti")
        except Exception as e:
            print("Error:", e)


def main():
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", PORT))
    s.listen(5)
    print(f"Server jalan di port {PORT}. Cari video dari PSPTube.")
    while True:
        conn, _ = s.accept()
        threading.Thread(target=client, args=(conn,), daemon=True).start()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
