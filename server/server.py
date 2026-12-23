#!/usr/bin/env python3
"""Server YouPocket. Butuh: ffmpeg, nodejs, yt-dlp[default]."""
import json
import os
import socket
import struct
import subprocess
import sys
import threading
import time
import unicodedata
from concurrent.futures import ThreadPoolExecutor

VERSI = "1.8.3"
PORT = 8000
PAGE = 6
FPS = 15
AUDIO_LEN = 2944 * 4
COOKIES = os.path.expanduser("~/YouPocket/cookies.txt")   # opsional

lock = threading.Lock()
query, entries = None, []   # pencarian terakhir
urls = {}                   # cache alamat video: url -> (waktu, hasil)
HERE = os.path.dirname(os.path.abspath(__file__))
FILES = {"@fav": os.path.join(HERE, "favorit.json"), "@his": os.path.join(HERE, "riwayat.json")}


def load(key):
    try:
        with open(FILES[key], encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return []


def store(key, items):
    with open(FILES[key], "w", encoding="utf-8") as f:
        json.dump(items[:100], f)


def brief(e):
    return {k: e.get(k) for k in ("id", "title", "duration", "url", "channel")}


def remember(e):
    with lock:
        store("@his", [brief(e)] + [x for x in load("@his") if x["id"] != e["id"]])


def favorite(e):
    with lock:
        old = load("@fav")
        rest = [x for x in old if x["id"] != e["id"]]
        added = len(rest) == len(old)
        store("@fav", [brief(e)] + rest if added else rest)
    return added


def toggle_queue(e):
    """1 masuk antrean (di urutan akhir), 0 dikeluarkan"""
    with lock:
        old = load("@q")
        rest = [x for x in old if x["id"] != e["id"]]
        added = len(rest) == len(old)
        store("@q", rest + [brief(e)] if added else rest)
    return added


def cookie_login(path):
    """True jika file berisi cookie login YouTube yang belum kedaluwarsa."""
    try:
        with open(path, encoding="utf-8", errors="ignore") as f:
            for line in f:
                p = line.strip().removeprefix("#HttpOnly_").split("\t")
                if (len(p) == 7 and "youtube.com" in p[0]
                        and p[5] in ("LOGIN_INFO", "SAPISID", "__Secure-3PSID")
                        and p[4].isdigit()
                        and (int(p[4]) == 0 or int(p[4]) > time.time())):
                    return True
    except OSError:
        pass
    return False


POSISI = os.path.join(os.path.dirname(os.path.abspath(__file__)), "posisi.json")


def positions():
    try:
        with open(POSISI, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def save_position(e, sec, finished):
    """Ingat detik terakhir; hapus jika video sudah (hampir) habis."""
    total = int(e.get("duration") or 0)
    if not total:
        return
    with lock:
        data = positions()
        if finished or sec > total - 20:
            data.pop(e["id"], None)
        elif sec > 15:
            data.pop(e["id"], None)
            data[e["id"]] = int(sec)
        else:
            return
        with open(POSISI, "w", encoding="utf-8") as f:
            json.dump(dict(list(data.items())[-200:]), f)


def update_ytdlp():
    from importlib.metadata import version
    old = version("yt-dlp")
    try:
        done = subprocess.run([sys.executable, "-m", "pip", "install", "-U", "yt-dlp[default]"],
                              capture_output=True, timeout=80)
    except subprocess.TimeoutExpired:
        return "Update terlalu lama. Coba lewat Termux."
    if done.returncode:
        return "Update gagal. Cek internet."
    new = version("yt-dlp")
    return "yt-dlp sudah terbaru." if new == old else f"yt-dlp {new}. Restart youpocket."


SARAN = os.path.join(HERE, "saran.json")
CARI = os.path.join(HERE, "cari.json")
TOPIK = ["musik indonesia", "gaming indonesia", "lofi hip hop"]


def read_list(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return []


def write_list(path, items):
    with open(path, "w", encoding="utf-8") as f:
        json.dump(items, f)


# topik beranda per bahasa: 0 EN, 1 ID, 2 RU, 3 DE, 4 JA
TOPIK_BAHASA = [["english songs", "gaming", "lofi hip hop"],
                TOPIK,
                ["русская музыка", "игры прохождение", "lofi hip hop"],
                ["deutsche Musik", "Gaming Deutsch", "lofi hip hop"],
                ["邦楽", "ゲーム実況", "lofi hip hop"]]
BAHASA = os.path.join(HERE, "bahasa.json")


def set_language(n):
    with lock:
        if read_list(BAHASA) != [n, VERSI]:
            write_list(BAHASA, [n, VERSI])
            if os.path.isfile(SARAN):
                os.remove(SARAN)


def build_home():
    """Racik saran dari pencarian dan channel tontonan terakhir."""
    history = load("@his")
    channels = [e["channel"] for e in history if e.get("channel")]
    seeds = list(dict.fromkeys(read_list(CARI)[:3] + channels[:2] + TOPIK_BAHASA[(read_list(BAHASA) or [0])[0]]))[:5]

    def find(term):
        try:
            with ydl(extract_flat=True) as y:
                return list(y.extract_info(f"ytsearch10:{term}", download=False)["entries"])
        except Exception as e:
            print("Saran gagal:", term, e)
            return []

    with ThreadPoolExecutor(5) as pool:
        found = list(pool.map(find, seeds))
    seen = {e["id"] for e in history[:30]}
    mixed = []
    for i in range(10):          # selang-seling antar topik
        for group in found:
            if i < len(group) and group[i]["id"] not in seen:
                seen.add(group[i]["id"])
                mixed.append(brief(group[i]))
    if mixed:
        write_list(SARAN, mixed)
    return mixed


def account(action):
    global query, entries
    if action.startswith("bahasa "):
        n = action[7:]
        if n.isdigit() and int(n) < len(TOPIK_BAHASA):
            set_language(int(n))
        return "OK"
    if action == "riwayat":
        with lock:
            store("@his", [])
            for path in (SARAN, CARI):
                if os.path.isfile(path):
                    os.remove(path)
            if os.path.isfile(POSISI):
                os.remove(POSISI)
            if query == "@his":
                query, entries = None, []
        return "Riwayat sudah dihapus."
    if action.startswith("posisi "):
        n = action[7:]
        if n.isdigit() and int(n) < len(entries):
            return str(positions().get(entries[int(n)]["id"], 0))
        return "0"
    if action == "segar":
        with lock:
            fresh = build_home()
            if query == "@home":
                query, entries = None, []
        return "Saran diperbarui." if fresh else "Gagal memperbarui saran."
    if action == "update":
        return update_ytdlp()
    if action == "cek":
        if not os.path.isfile(COOKIES):
            return "Belum ada cookies."
        if cookie_login(COOKIES):
            return "Cookies terpasang (belum dites ke YouTube)."
        return "Cookies kedaluwarsa atau bukan akun login."
    if action == "impor":
        for folder in ("~/storage/downloads", "/storage/emulated/0/Download"):
            src = os.path.join(os.path.expanduser(folder), "cookies.txt")
            if not os.path.isfile(src):
                continue
            if not cookie_login(src):
                return "cookies.txt tidak berisi login YouTube."
            os.makedirs(os.path.dirname(COOKIES), exist_ok=True)
            with open(src, "rb") as f:
                data = f.read()
            with open(COOKIES, "wb") as f:
                f.write(data)
            os.chmod(COOKIES, 0o600)
            urls.clear()
            return "Berhasil. Hapus cookies.txt di Download."
        return "cookies.txt tidak ada di folder Download."
    if action == "hapus":
        if os.path.isfile(COOKIES):
            os.remove(COOKIES)
        urls.clear()
        return "Cookies di YouPocket sudah dihapus."
    if action == "versi":
        try:
            from yt_dlp.version import __version__ as v
        except ImportError:
            v = "?"
        return f"Server {VERSI}, yt-dlp {v}"
    return "Perintah tidak dikenal."


def ydl(**extra):
    import yt_dlp
    opts = {"quiet": True, "js_runtimes": {"node": {}}, **extra}
    if os.path.isfile(COOKIES):
        opts["cookiefile"] = COOKIES
    return yt_dlp.YoutubeDL(opts)


def shown(c):
    """True jika huruf ini ada di font PSP."""
    n = ord(c)
    if (32 <= n < 127 or 0xA0 <= n <= 0xFF or 0x400 <= n <= 0x45F
            or 0x3000 <= n <= 0x30FF or 0x2010 <= n <= 0x2027):
        return True
    if n < 128 or n > 0xFFFF:
        return False
    try:
        c.encode("euc_jp")
        return True
    except UnicodeError:
        return False


def clean(text):
    text = unicodedata.normalize("NFKC", text or "")
    text = " ".join("".join(c for c in text if shown(c) or c.isspace()).split())
    # potong di 159 byte tanpa memenggal huruf
    return text.encode()[:159].decode("utf-8", "ignore") or "(no title)"


DL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "unduhan")
FILES["@off"] = os.path.join(DL, "daftar.json")
FILES["@q"] = os.path.join(HERE, "antrean.json")
busy, subs, chan = set(), {}, [""]


def cues(info, want="id"):
    """subtitle YouTube (json3) menjadi [(mulai, akhir, teks)]; want = id / en"""
    manual, auto = info.get("subtitles") or {}, info.get("automatic_captions") or {}
    other = "en" if want == "id" else "id"
    order = []
    for code in (want,):
        order += [(manual, k) for k in manual if k == code or k.startswith(code + "-")]
        order += [(auto, code + "-orig"), (auto, code)]
    for tracks, lang in order:
        link = next((t["url"] for t in tracks.get(lang, []) if t.get("ext") == "json3"), None)
        if not link:
            continue
        try:
            # lewat yt-dlp supaya cookies dan header ikut terkirim
            with ydl(socket_timeout=15) as y:
                events = json.load(y.urlopen(link)).get("events", [])
        except Exception as err:
            print("Subtitle gagal diambil:", lang, err)
            continue
        out = []
        for ev in events:
            text = " ".join("".join(x.get("utf8", "") for x in ev.get("segs", [])).split())
            if text:
                a = ev["tStartMs"] / 1000
                out.append([a, a + ev.get("dDurationMs", 3000) / 1000, text])
        for one, two in zip(out, out[1:]):
            one[1] = min(one[1], two[0])
        return out
    return []


def write_srt(items, start):
    def t(x):
        ms = int(x * 1000)
        return f"{ms // 3600000:02}:{ms // 60000 % 60:02}:{ms // 1000 % 60:02},{ms % 1000:03}"
    path = os.path.expanduser("~/youpocket_sub.srt")
    with open(path, "w", encoding="utf-8") as f:
        n = 0
        for a, b, text in items:
            if b > start:
                n += 1
                f.write(f"{n}\n{t(max(a - start, 0))} --> {t(b - start)}\n{text}\n\n")
    return path if n else None


def download(e, height=360):
    vid = e["id"]
    try:
        os.makedirs(DL, exist_ok=True)
        target = os.path.join(DL, vid + ".mp4")
        fmt = ("bv*[height<=240]+ba/b[height<=240]/18/b" if height == 240
               else "18/b[height<=360]/b")
        with ydl(format=fmt, merge_output_format="mp4", noplaylist=True, outtmpl=target) as y:
            info = y.extract_info(e["url"], download=True)
        with open(os.path.join(DL, vid + ".sub.json"), "w", encoding="utf-8") as f:
            json.dump({w: cues(info, w) for w in ("id", "en")}, f)
        image = thumbnail(vid)
        with open(os.path.join(DL, vid + ".jpg"), "wb") as f:
            f.write(image)
        with lock:
            item = dict(brief(e), file=target)
            store("@off", [item] + [x for x in load("@off") if x["id"] != vid])
        print("Unduhan selesai:", e.get("title"))
    except Exception as err:
        print("Unduhan gagal:", err)
    finally:
        busy.discard(vid)


def toggle_download(e, height=0):
    """1 mulai mengunduh, 0 dihapus, 3 sedang berjalan, 4 pilih resolusi dulu"""
    vid = e["id"]
    if vid in busy:
        return 3
    with lock:
        old = load("@off")
        if any(x["id"] == vid for x in old):
            for ext in (".mp4", ".sub.json", ".jpg"):
                try:
                    os.remove(os.path.join(DL, vid + ext))
                except OSError:
                    pass
            store("@off", [x for x in old if x["id"] != vid])
            return 0
    if not height:
        return 4
    busy.add(vid)
    threading.Thread(target=download, args=(e, height), daemon=True).start()
    return 1


def thumbnail(video_id):
    local = os.path.join(DL, video_id + ".jpg")
    if os.path.isfile(local):
        with open(local, "rb") as f:
            return f.read()
    cmd = ["ffmpeg", "-nostdin", "-loglevel", "error",
           "-i", f"https://i.ytimg.com/vi/{video_id}/mqdefault.jpg",
           "-vf", "scale=128:72", "-frames:v", "1", "-pix_fmt", "yuvj420p",
           "-f", "mjpeg", "pipe:1"]
    try:
        return subprocess.run(cmd, capture_output=True, timeout=10).stdout
    except subprocess.TimeoutExpired:
        return b""


def channel(text):
    """'@ch 3' = video lain dari pembuat video nomor 3"""
    if start_of := text.partition(" ")[2]:
        e = entries[int(start_of)]
        with ydl(noplaylist=True) as y:
            info = y.extract_info(e["url"], download=False)
        chan[0] = info.get("channel_url") or info.get("uploader_url") or ""
    if not chan[0]:
        return []
    with ydl(extract_flat=True, playlistend=60) as y:
        return list(y.extract_info(chan[0] + "/videos", download=False)["entries"])


def page(start, text):
    global query, entries
    with lock:
        if text.startswith("@ch"):
            if start == 0:
                query, entries = text, [dict(x) for x in channel(text)]
        elif text == "@home":
            if start == 0 or text != query:
                query, entries = text, read_list(SARAN) or build_home()
        elif text == "@res":
            if start == 0 or text != query:
                saved = positions()
                query, entries = text, [e for e in load("@his") if e["id"] in saved]
        elif text in FILES:
            if start == 0 or text != query:
                query, entries = text, load(text)
        elif text != query or start + PAGE > len(entries):
            with ydl(extract_flat=True) as y:
                info = y.extract_info(f"ytsearch{start + 30}:{text}", download=False)
            fresh = list(info["entries"])
            if start == 0:
                write_list(CARI, list(dict.fromkeys([text] + read_list(CARI)))[:5])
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
    saved = positions()
    for e, img in zip(chosen, images):
        sec = int(e.get("duration") or 0)
        dur = f"{sec // 60}:{sec % 60:02d}" if sec else "LIVE"
        done = min(99, int(saved.get(e["id"], 0)) * 100 // sec) if sec else 0
        data += struct.pack("<160s8sBI", clean(e.get("title")).encode(), dur.encode()[:7], done, len(img)) + img
    return data


def resolve(src):
    if os.path.isfile(src):
        return src, []
    old = urls.get(src)
    if old and time.time() - old[0] < 1800:
        return old[1]
    with ydl(format="18/b[height<=480]/b", noplaylist=True) as y:
        info = y.extract_info(src, download=False)
    head = "".join(f"{k}: {v}\r\n" for k, v in info.get("http_headers", {}).items())
    found = info["url"], ["-headers", head, "-reconnect", "1",
                          "-reconnect_streamed", "1", "-reconnect_delay_max", "5"]
    urls[src] = (time.time(), found)
    subs[src] = info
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


def play(conn, e, start=0, low=False, sub=False, want="id", size=0):
    local = e.get("file") or os.path.join(DL, e["id"] + ".mp4")
    src = local if os.path.isfile(local) else e["url"]
    procs = []
    sent = 0
    finished = False
    try:
        url, pre = resolve(src)
        if start:
            pre = ["-ss", str(start), *pre]
        w, h, q = (320, 180, "12") if low else (480, 272, "5")

        burn = ""
        if sub:
            if src == local:
                try:
                    with open(os.path.join(DL, e["id"] + ".sub.json"), encoding="utf-8") as f:
                        items = json.load(f)
                    if isinstance(items, dict):     # unduhan lama berupa list
                        items = items.get(want) or []
                except (OSError, ValueError):
                    items = []
            else:
                items = cues(subs.get(src, {}), want)
            path = write_srt(items, start)
            if path:
                burn = f",subtitles={path}:fontsdir=/system/fonts:force_style='FontName=Roboto,FontSize={(20, 15, 27)[size % 3]}'"
            else:
                print("Video ini tidak punya subtitle")
                conn.sendall(struct.pack("<I", 0xFFFFFFFF))   # beri tahu PSP

        def ffmpeg(*out):
            cmd = ["ffmpeg", "-nostdin", "-loglevel", "error", *pre, "-i", url, *out, "pipe:1"]
            procs.append(subprocess.Popen(cmd, stdout=subprocess.PIPE))
            return procs[-1].stdout

        video = ffmpeg("-an", "-vf", f"fps={FPS},scale={w}:{h}:force_original_aspect_ratio=decrease,"
                       f"pad={w}:{h}:(ow-iw)/2:(oh-ih)/2{burn}", "-q:v", q,
                       "-pix_fmt", "yuvj420p", "-f", "mjpeg")
        audio = ffmpeg("-vn", "-ac", "2", "-ar", "44100", "-f", "s16le")
        for frame in jpegs(video):
            pcm = audio.read(AUDIO_LEN).ljust(AUDIO_LEN, b"\0")
            conn.sendall(struct.pack("<I", len(frame)) + frame + pcm)
            sent += 1
        if not sent:
            urls.pop(src, None)
        finished = sent > 0
        conn.sendall(struct.pack("<I", 0))
    finally:
        if sent:
            # dikurangi 3 detik untuk data yang masih di penampung
            save_position(e, start + sent * AUDIO_LEN / 4 / 44100 - 3, finished)
        for p in procs:
            p.kill()
            p.wait()


NAMES = {"id": "Indonesia", "en": "English", "ja": "日本語", "ru": "Русский", "de": "Deutsch"}


def sub_list(e):
    """baris "kode<TAB>nama" untuk subtitle yang tersedia (maks 7)"""
    path = os.path.join(DL, e["id"] + ".sub.json")
    if os.path.isfile(path):
        with open(path, encoding="utf-8") as f:
            saved = json.load(f)
        codes = [k for k, v in saved.items() if v] if isinstance(saved, dict) else ["id"]
    else:
        resolve(e["url"])
        info = subs.get(e["url"], {})
        manual, auto = info.get("subtitles") or {}, info.get("automatic_captions") or {}
        codes = [k for k in manual if k != "live_chat"]
        codes.sort(key=lambda k: k.split("-")[0] not in NAMES)
        codes += [k[:-5] for k in auto if k.endswith("-orig")]
        codes += [k for k in ("id", "en") if k in auto]
    codes = list(dict.fromkeys(c for c in codes if len(c) < 12))[:7]
    return "".join(f"{c}\t{NAMES.get(c.split('-')[0], c)}\n" for c in codes)


def client(conn):
    with conn:
        try:
            line = conn.makefile("rb").readline().decode("utf-8", "ignore").strip()
            cmd, _, arg = line.partition(" ")
            if cmd == "C":
                conn.sendall(account(arg).encode()[:63].ljust(64, b"\0"))
            elif cmd == "S":
                start, _, text = arg.partition(" ")
                print("Mencari:", text, "dari", start)
                conn.sendall(page(int(start), text))
            elif cmd in ("P", "F", "D", "Q", "L"):
                parts = arg.split()
                nums = [int(x) for x in parts[:3]]
                if not nums or not 0 <= nums[0] < len(entries):
                    return
                e = entries[nums[0]]
                if cmd == "L":
                    conn.sendall(sub_list(e).encode())
                    return
                if cmd == "F":
                    conn.sendall(bytes([favorite(e)]))
                    return
                if cmd == "Q":
                    conn.sendall(bytes([toggle_queue(e)]))
                    return
                if cmd == "D":
                    conn.sendall(bytes([toggle_download(e, (nums[1:] + [0])[0])]))
                    return
                start, mode = (nums[1:] + [0, 0])[:2]
                print("Memutar:", e.get("title"), "dari detik", start)
                if not start:
                    remember(e)
                conn.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 65536)
                play(conn, e, start, mode & 1, mode & 2, parts[3] if len(parts) > 3 else "id", mode >> 2)
        except ConnectionError:
            print("PSP berhenti")
        except Exception as e:
            print("Error:", e)


def main():
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", PORT))
    s.listen(5)
    print(f"Server jalan di port {PORT}. Cari video dari YouPocket.")
    while True:
        conn, _ = s.accept()
        threading.Thread(target=client, args=(conn,), daemon=True).start()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
