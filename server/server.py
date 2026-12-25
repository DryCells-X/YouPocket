#!/usr/bin/env python3
"""Server YouPocket. Butuh: ffmpeg, nodejs, yt-dlp[default]."""
import hashlib
import json
import os
import random
import re
import socket
import struct
import subprocess
import urllib.error
import urllib.parse
import urllib.request
import sys
import threading
import time
import unicodedata
from concurrent.futures import ThreadPoolExecutor

VERSI = "1.9"
PORT = 8000
PAGE = 6
FPS = 15
AUDIO_LEN = 2944 * 4
COOKIES = os.path.expanduser("~/YouPocket/cookies.txt")   # opsional

lock = threading.Lock()          # ubah file data; hanya dipegang sebentar
page_lock = threading.Lock()     # susun daftar; boleh lama. Urutan: page_lock lalu lock
query, entries = None, []   # pencarian terakhir
urls = {}                   # cache alamat video: url -> (waktu, hasil)
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "data")           # semua .json dan .txt
os.makedirs(DATA, exist_ok=True)
FILES = {"@his": os.path.join(DATA, "riwayat.json")}


def tulis_json(path, data):
    """Tulis ke file sementara lalu ganti, supaya file lama tidak terpotong."""
    tmp = f"{path}.{threading.get_ident()}.tmp"
    try:
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)


def load(key):
    try:
        with open(FILES[key], encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return []


def store(key, items):
    tulis_json(FILES[key], items[:100])


galat = ""                  # kode kesalahan terakhir, ditanyakan PSP lewat "C galat"


def catat_galat(err):
    global galat
    t = str(err).lower()
    if "sign in to confirm" in t:
        galat = "bot"
    elif any(x in t for x in ("video unavailable", "private video", "has been removed",
                              "not available")) and "format" not in t:
        galat = "gone"
    elif "no suitable extractor" in t or "unable to extract" in t:
        galat = "ytdlp"
    elif any(x in t for x in ("resolve", "timed out", "network", "getaddrinfo",
                              "name or service", "no address")):
        galat = "net"


def cookies_rusak():
    """True jika ada cookies.txt tetapi yt-dlp tidak bisa membacanya."""
    if not os.path.isfile(COOKIES):
        return False
    try:
        from yt_dlp.cookies import YoutubeDLCookieJar
        YoutubeDLCookieJar(COOKIES).load()
    except Exception:
        return True
    return False


def brief(e):
    out = {k: e.get(k) for k in ("id", "title", "duration", "url", "channel", "timestamp",
                               "live_status", "release_timestamp")}
    out["channel"] = out["channel"] or e.get("uploader")
    return out


def remember(e):
    with lock:
        store("@his", [brief(e)] + [x for x in load("@his") if x["id"] != e["id"]])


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


POSISI = os.path.join(DATA, "posisi.json")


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
        tulis_json(POSISI, dict(list(data.items())[-200:]))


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


SARAN = os.path.join(DATA, "saran.json")
MUSIK = os.path.join(DATA, "musik.json")
CARI = os.path.join(DATA, "cari.json")
TOPIK = ["gaming indonesia", "teknologi indonesia", "komedi indonesia"]


def read_list(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return []


def write_list(path, items):
    tulis_json(path, items)


# topik beranda (tanpa musik) per bahasa: 0 EN, 1 ID, 2 RU, 3 DE, 4 JA
TOPIK_BAHASA = [["gaming", "technology", "comedy"],
                TOPIK,
                ["игры прохождение", "технологии", "юмор"],
                ["Gaming Deutsch", "Technik", "Comedy Deutsch"],
                ["ゲーム実況", "テクノロジー", "お笑い"]]
# topik tab Musik, urutan bahasa sama
TOPIK_MUSIK = [["new songs official music video", "top hits", "acoustic cover songs", "lofi hip hop"],
               ["lagu indonesia terbaru", "lagu pop indonesia hits", "akustik cover indonesia", "lofi hip hop"],
               ["новые песни клип", "русская музыка", "хиты", "lofi hip hop"],
               ["neue Songs offizielles Video", "deutsche Musik", "Charts Hits", "lofi hip hop"],
               ["邦楽 MV", "J-POP ヒット", "歌ってみた", "lofi hip hop"]]

# Tebakan dari judul/nama channel; YouTube tidak memberi kategori di hasil cepat
JUDUL_MUSIK = re.compile(
    r"\b(official (music )?(video|audio|mv)|music video|lyrics?|lirik|lagu|songs?|m/?v|remix|lo-?fi|"
    r"karaoke|full album|acoustic cover|akustik|dj)\b|\b(musik|музыка|песня|песни|клип)\b|歌|音楽|邦楽", re.I)
CHANNEL_MUSIK = re.compile(r"vevo|- topic$|\b(music|musik|records)\b|official artist|音楽", re.I)


JENIS = os.path.join(DATA, "jenis.json")       # pilihan "Pindahkan ke Musik/Video"
FILES["@favv"] = os.path.join(DATA, "favorit.json")
FILES["@favm"] = os.path.join(DATA, "favorit_musik.json")
LIVE_Q = ["live now", "siaran langsung", "прямой эфир", "live deutsch", "ライブ配信"]
lists = {}                                        # daftar yang masih disimpan PSP


def simpan_favorit(e, musik):
    """True = disimpan, False = dilepas."""
    with lock:
        for key in ("@favv", "@favm"):
            old = load(key)
            if any(x["id"] == e["id"] for x in old):
                store(key, [x for x in old if x["id"] != e["id"]])
                return False
        key = "@favm" if musik else "@favv"
        store(key, [brief(e)] + load(key))
        return True


def pindah(e):
    with lock:
        jenis = dict(read_list(JENIS) or {})
        musik = not is_music(e)
        jenis[e["id"]] = musik
        write_list(JENIS, jenis)
        src, dst = ("@favv", "@favm") if musik else ("@favm", "@favv")
        old = load(src)
        moved = [x for x in old if x["id"] == e["id"]]
        if moved:
            store(src, [x for x in old if x["id"] != e["id"]])
            store(dst, moved + load(dst))
    return "MUSIK" if musik else "VIDEO"


def is_music(e):
    jenis = read_list(JENIS) or {}
    if e.get("id") in jenis:
        return jenis[e["id"]]
    return bool(JUDUL_MUSIK.search(e.get("title") or "") or CHANNEL_MUSIK.search(e.get("channel") or ""))


BAHASA = os.path.join(DATA, "bahasa.json")


def set_language(n):
    with page_lock, lock:
        if read_list(BAHASA) != [n, VERSI]:
            write_list(BAHASA, [n, VERSI])
            if os.path.isfile(MUSIK):
                os.remove(MUSIK)
            if os.path.isfile(SARAN):     # disimpan sebagai cadangan
                os.replace(SARAN, SARAN + ".lama")


def cari_banyak(seeds):
    def find(term):
        try:
            with ydl(extract_flat=True) as y:
                return list(y.extract_info(f"ytsearch10:{term}", download=False)["entries"])
        except Exception as e:
            print("Saran gagal:", term, e)
            catat_galat(e)
            return []

    with ThreadPoolExecutor(5) as pool:
        return list(pool.map(find, seeds))


def selang_seling(groups, awal, seen, cocok):
    mixed = list(awal)
    for i in range(10):          # selang-seling antar topik
        for group in groups:
            if i < len(group) and group[i]["id"] not in seen and cocok(group[i]):
                seen.add(group[i]["id"])
                mixed.append(brief(group[i]))
    return mixed


def bahasa_aktif():
    return (read_list(BAHASA) or [0])[0]


def build_home():
    """Racik saran dari pencarian dan channel tontonan terakhir, tanpa musik."""
    history = load("@his")
    channels = [e["channel"] for e in history if e.get("channel") and not is_music(e)]
    pribadi = [t for t in read_list(CARI)[:3] + channel_top()[:2] + channels[:1]
               if not (JUDUL_MUSIK.search(t) or CHANNEL_MUSIK.search(t))]
    seeds = list(dict.fromkeys(pribadi + TOPIK_BAHASA[bahasa_aktif()]))[:5]
    found = cari_banyak(seeds)
    awal = [e for e in video_baru(2, 3) if not is_music(e)]     # langganan tampil paling atas
    seen = {e["id"] for e in history[:30]} | {e["id"] for e in awal}
    mixed = selang_seling(found, awal, seen, lambda e: not is_music(e))
    if mixed:
        write_list(SARAN, mixed)
    return mixed


def build_music():
    """Saran khusus tab Musik: lagu yang pernah ditonton + topik musik."""
    history = load("@his")
    artis = list(dict.fromkeys(e["channel"] for e in history if e.get("channel") and is_music(e)))[:2]
    found = cari_banyak((artis + TOPIK_MUSIK[bahasa_aktif()])[:5])
    mixed = selang_seling(found, [], {e["id"] for e in history[:10]}, lambda e: True)
    if mixed:
        write_list(MUSIK, mixed)
    return mixed


def account(action):
    global query, entries
    if action.startswith("bahasa "):
        n = action[7:]
        if n.isdigit() and int(n) < len(TOPIK_BAHASA):
            set_language(int(n))
            lists.clear()
        return "OK"
    if action.startswith("simpan "):
        p = entries[int(action[7:])]
        return simpan_playlist(dict(p, musik=True) if query == "@plm" else p)
    if action.startswith("fav "):
        e = entries[int(action[4:])]
        musik = query in ("@music", "@favm") or is_music(e)
        return "SIMPAN" if simpan_favorit(e, musik) else "LEPAS"
    if action.startswith("pindah "):
        return pindah(entries[int(action[7:])])
    if action.startswith("pindahpl "):
        p = entries[int(action[9:])]
        with lock:
            old = read_list(SIMPANAN)
            now = next((x for x in old if x["id"] == p["id"]), p)
            musik = not (now.get("musik") or query == "@plm")
            write_list(SIMPANAN, ([dict(p, musik=musik)] + [x for x in old if x["id"] != p["id"]])[:60])
        return "MUSIK" if musik else "VIDEO"
    if action.startswith("pakai "):
        key = action[6:]
        with page_lock:
            if key in lists:
                query, entries = key, lists[key]
                return "OK"
        return "-"
    if action.startswith("nama "):
        return (entries[int(action[5:])].get("channel") or "Channel")[:30]
    if action.startswith("ikuti "):
        lists.pop("@subs", None)
        return ikuti(entries[int(action[6:])])
    if action.startswith("buka "):             # video dari channel yang diikuti
        old = read_list(LANGGANAN)
        n = int(action[5:])
        if not 0 <= n < len(old):
            return "GAGAL"
        chan[0] = old[n]["url"]
        return "OK"
    if action.startswith("berhenti "):
        with lock:
            lists.pop("@subs", None)
            old = read_list(LANGGANAN)
            n = int(action[9:])
            if 0 <= n < len(old):
                del old[n]
                write_list(LANGGANAN, old)
        return "OK"
    if action.startswith("tayang "):
        return tayang(int(action[7:]))
    if action == "unduh":
        jobs = list(unduh.values())
        return str(sum(p for _, p in jobs) // len(jobs)) if jobs else "-"
    if action == "galat":
        return galat or "-"
    if action == "riwayat":
        with page_lock, lock:
            store("@his", [])
            lists.clear()
            for path in (SARAN, SARAN + ".lama", MUSIK, CARI, STATISTIK):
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
        with page_lock:
            fresh = build_home()
            if query == "@home":
                query, entries = None, []
        return "Saran diperbarui." if fresh else "Gagal memperbarui saran."
    if action == "segar_musik":
        with page_lock:
            fresh = build_music()
            if query == "@music":
                query, entries = None, []
        return "Saran diperbarui." if fresh else "Gagal memperbarui saran."
    if action == "update":
        return update_ytdlp()
    if action == "cek":
        if not os.path.isfile(COOKIES):
            return "Belum ada cookies."
        if cookies_rusak():
            return "Cookies rusak, impor ulang."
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
    if extra.get("extract_flat"):   # perkiraan tanggal upload di daftar video
        opts["extractor_args"] = {"youtubetab": {"approximate_date": [""]}}
    if cookies_rusak():
        print("cookies.txt rusak, diabaikan. Impor ulang lewat Pengaturan > Akun.")
    elif os.path.isfile(COOKIES):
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


def cut(text, size):
    """Teks untuk kolom PSP: huruf yang tidak ada di font dibuang, maksimal size-1 byte."""
    text = unicodedata.normalize("NFKC", text or "")
    text = " ".join("".join(c for c in text if shown(c) or c.isspace()).split())
    return text.encode()[:size - 1].decode("utf-8", "ignore")


# (detik, satuan) dari yang terbesar; urutan bahasa: en, id, ru, de, ja
UMUR = [(31536000, ("y ago", "tahun lalu", "г. назад", "J.", "年前")),
        (2592000, ("mo ago", "bulan lalu", "мес. назад", "Mon.", "か月前")),
        (604800, ("w ago", "minggu lalu", "нед. назад", "Wo.", "週間前")),
        (86400, ("d ago", "hari lalu", "дн. назад", "T.", "日前")),
        (3600, ("h ago", "jam lalu", "ч. назад", "Std.", "時間前")),
        (60, ("m ago", "menit lalu", "мин. назад", "Min.", "分前"))]


BARU = ("NEW", "BARU", "НОВОЕ", "NEU", "NEW")


def label_baru(e):
    """Diunggah kurang dari 7 hari lalu dan belum pernah diputar."""
    ts = e.get("timestamp")
    return bool(ts) and time.time() - ts < 7 * 86400 and all(x["id"] != e.get("id") for x in load("@his"))


def umur(ts):
    """timestamp -> "2 hari lalu" sesuai bahasa; kosong jika tidak diketahui"""
    if not ts:
        return ""
    lang = bahasa_aktif()
    lang = lang if lang in range(5) else 0
    age = max(60, time.time() - ts)
    size, names = next(u for u in UMUR if age >= u[0])
    n = int(age // size)
    if lang == 0:
        return f"{n}{names[0]}"
    if lang == 3:
        return f"vor {n} {names[3]}"
    return f"{n}{names[4]}" if lang == 4 else f"{n} {names[lang]}"


def clean(text):
    text = unicodedata.normalize("NFKC", text or "")
    text = " ".join("".join(c for c in text if shown(c) or c.isspace()).split())
    # potong di 159 byte tanpa memenggal huruf
    return text.encode()[:159].decode("utf-8", "ignore") or "(no title)"


DL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "unduhan")
FILES["@off"] = os.path.join(DL, "daftar.json")
FILES["@q"] = os.path.join(DATA, "antrean.json")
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


def bab(e):
    """[(detik, judul)]: dari <id>.chap.json untuk unduhan, dari yt-dlp untuk streaming."""
    local = e.get("file") or os.path.join(DL, e["id"] + ".mp4")
    if os.path.isfile(local):
        try:
            with open(os.path.join(DL, e["id"] + ".chap.json"), encoding="utf-8") as f:
                return [(int(d), str(j)) for d, j in json.load(f)]
        except (OSError, ValueError, TypeError):
            return []
    resolve(e["url"])
    return [(int(c.get("start_time") or 0), c.get("title") or "")
            for c in subs.get(e["url"], {}).get("chapters") or []]


def download(e, height=360):
    vid = e["id"]
    try:
        os.makedirs(DL, exist_ok=True)
        target = os.path.join(DL, vid + ".mp4")
        fmt = ("bv*[height<=240]+ba/b[height<=240]/18/b" if height == 240
               else "18/b[height<=360]/b")
        def maju(d):
            total = d.get("total_bytes") or d.get("total_bytes_estimate")
            if total:
                unduh[vid] = (e.get("title"), min(99, int(d.get("downloaded_bytes", 0) * 100 / total)))

        unduh[vid] = (e.get("title"), 0)
        with ydl(format=fmt, merge_output_format="mp4", noplaylist=True, outtmpl=target,
                 progress_hooks=[maju]) as y:
            info = y.extract_info(e["url"], download=True)
        with open(os.path.join(DL, vid + ".sub.json"), "w", encoding="utf-8") as f:
            json.dump({w: cues(info, w) for w in ("id", "en")}, f)
        with open(os.path.join(DL, vid + ".chap.json"), "w", encoding="utf-8") as f:
            json.dump([(int(c.get("start_time") or 0), c.get("title") or "")
                       for c in info.get("chapters") or []], f)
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
        unduh.pop(vid, None)


def toggle_download(e, height=0):
    """1 mulai mengunduh, 0 dihapus, 3 sedang berjalan, 4 pilih resolusi dulu"""
    vid = e["id"]
    if vid in busy:
        return 3
    with lock:
        old = load("@off")
        if any(x["id"] == vid for x in old):
            for ext in (".mp4", ".sub.json", ".jpg", ".chap.json"):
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
        info = y.extract_info(chan[0] + "/videos", download=False)
    name = info.get("channel") or info.get("uploader")
    return [dict(x, channel=x.get("channel") or name) for x in info["entries"]]


cek_cache = {}                          # id -> waktu cek terakhir


def perlu_cek(e):
    """Jadwal premiere belum jelas: jam kosong / sudah lewat, atau durasi dan status kosong."""
    if "pl" in e or e.get("file"):
        return False
    if e.get("live_status") == "is_upcoming":
        return (e.get("release_timestamp") or 0) <= time.time()
    return e.get("live_status") is None and not e.get("duration")


def segarkan(e, umur_cache=300):
    """Cek satu video saja, lalu simpan hasilnya di entri."""
    if not perlu_cek(e):
        return
    old = cek_cache.get(e["id"])
    if old and time.time() - old[0] < umur_cache:
        e.update(old[1])
        return
    try:
        with ydl(noplaylist=True, ignore_no_formats_error=True, socket_timeout=10) as y:
            info = y.extract_info(e["url"], download=False)
    except Exception as err:
        print("Cek premiere gagal:", e.get("title"), err)
        catat_galat(err)
        return
    new = {k: info.get(k) for k in ("live_status", "release_timestamp", "duration") if info.get(k)}
    cek_cache[e["id"]] = (time.time(), new)
    e.update(new)


def sisa(ts):
    """(angka, satuan m/h/d) sampai jam tayang; None jika tidak diketahui atau sudah lewat."""
    left = (ts or 0) - time.time()
    if left <= 0:
        return None
    if left < 7200:
        return max(2, int(left / 60 + 0.5)), "m"
    if left < 172800:
        return int(left / 3600 + 0.5), "h"
    return int(left / 86400 + 0.5), "d"


# urutan bahasa: en, id, ru, de, ja
NANTI = {"m": ("in {}m", "{} menit lagi", "через {} мин.", "in {} Min.", "{}分後"),
         "h": ("in {}h", "{} jam lagi", "через {} ч.", "in {} Std.", "{}時間後"),
         "d": ("in {}d", "{} hari lagi", "через {} дн.", "in {} Tagen", "{}日後")}
SEGERA = ("Coming soon", "Segera tayang", "Скоро", "Demnächst", "まもなく公開")


def teks_tayang(e):
    ts = e.get("release_timestamp")
    lang = bahasa_aktif()
    lang = lang if lang in range(5) else 0
    if not ts:
        return SEGERA[lang]
    left = sisa(ts)
    return NANTI[left[1]][lang].format(left[0]) if left else ""


def durasi(e):
    sec = int(e.get("duration") or 0)
    return f"{sec // 60}:{sec % 60:02d}" if sec else "LIVE"


def tayang(n):
    """"0 durasi" = sudah bisa diputar, "N m|h|d" = belum, "?" = jam tidak diketahui."""
    e = entries[n]
    segarkan(e, 30)
    if e.get("live_status") != "is_upcoming":
        return "0 " + ("LIVE" if e.get("live_status") == "is_live" else durasi(e))
    left = sisa(e.get("release_timestamp"))
    return f"{left[0]} {left[1]}" if left else "?"


def page(start, text):
    global query, entries
    with page_lock:
        if text == "@subs":
            if start == 0 or text != query:
                found = video_baru(4, 30)             # 4 terbaru per channel,
                found.sort(key=lambda e: e.get("timestamp") or 0, reverse=True)
                query, entries = text, found              # diurutkan lintas channel
        elif text.startswith("@plq "):                        # hasil cari playlist
            if start == 0 or text != query:
                query, entries = text, cari_playlist(text[5:])
        elif text == "@plsaved":
            if start == 0 or text != query:
                query, entries = text, [p for p in read_list(SIMPANAN) if not p.get("musik")]
        elif text == "@plm":
            if start == 0 or text != query:
                saved = [p for p in read_list(SIMPANAN) if p.get("musik")]
                have = {p["id"] for p in saved}
                found = cari_playlist(TOPIK_MUSIK[bahasa_aktif()][0] + " playlist")
                query, entries = text, saved + [p for p in found if p["id"] not in have]
        elif text == "@live":
            if start == 0 or text != query:
                found = flat("https://www.youtube.com/results?search_query="
                             + urllib.parse.quote_plus(LIVE_Q[bahasa_aktif()]) + "&sp=EgJAAQ%253D%253D", 30)
                query, entries = text, [dict(brief(x), duration=None, live_status="is_live")
                                       for x in found if x.get("id")]
        elif text == "@music":
            if start == 0 or text != query:
                query, entries = text, read_list(MUSIK) or build_music()
        elif text.startswith(("@rel", "@pl")):
            kind, _, n = text.partition(" ")
            if start == 0 and n:
                found = (terkait(entries[int(n)]) if kind == "@rel"
                         else [brief(x) for x in flat(entries[int(n)]["pl"], 100)])
                if kind == "@plx":            # acak
                    random.shuffle(found)
                    kind = "@pl"
                query, entries = kind, found
        elif text.startswith("@ch"):
            if start == 0:
                query, entries = text, [dict(x) for x in channel(text)]
        elif text == "@home":
            if start == 0 or text != query:
                found = read_list(SARAN) or build_home() or read_list(SARAN + ".lama")
                top = [e for e in lanjutan() if not is_music(e)][:2]
                ids = {e["id"] for e in top}
                query, entries = text, top + [e for e in found if e["id"] not in ids]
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
        lists[query] = entries
    with ThreadPoolExecutor(PAGE) as pool:
        list(pool.map(segarkan, chosen))
        images = list(pool.map(lambda e: kolase(e["ids"]) if "pl" in e else thumbnail(e["id"]), chosen))
    data = bytes([len(chosen)])
    saved = positions()
    for e, img in zip(chosen, images):
        sec = int(e.get("duration") or 0)
        dur = "LIVE" if e.get("live_status") == "is_live" else durasi(e)
        age = umur(e.get("timestamp"))
        if age and label_baru(e):
            lang = bahasa_aktif()
            age = f"{BARU[lang if lang in range(5) else 0]} - {age}"
        if e.get("live_status") == "is_upcoming":
            dur, age = "SOON", teks_tayang(e)
        if "pl" in e:                       # playlist: kolom durasi berisi jumlah video
            dur = str(e.get("n") or "?")
        done = min(99, int(saved.get(e["id"], 0)) * 100 // sec) if sec else 0
        data += struct.pack("<160s8sB48s40sI", clean(e.get("title")).encode(), dur.encode()[:7], done,
                            cut(e.get("channel") or e.get("uploader"), 48).encode(),
                            cut(age, 40).encode(), len(img)) + img
    return data


kunci = {}


def resolve(src):
    with kunci.setdefault(src, threading.Lock()):
        return _resolve(src)


def _resolve(src):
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


def play(conn, e, start=0, mode=0, want="id"):
    low, sub, size = mode & 1, mode & 2, mode >> 2 & 3
    speed, musik = KECEPATAN[mode >> 5 & 3], mode & 128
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
        if sub and not musik:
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

        fit = (f"scale={w}:{h}:force_original_aspect_ratio=decrease,"
               f"pad={w}:{h}:(ow-iw)/2:(oh-ih)/2")
        tempo = [] if speed == 1 else ["-af", f"atempo={speed}"]
        audio = ffmpeg("-vn", *tempo, "-ac", "2", "-ar", "44100", "-f", "s16le")
        if musik:             # hanya audio: satu gambar diam dipakai berulang
            cover = os.path.join(DL, e["id"] + ".jpg")
            if not os.path.isfile(cover):
                cover = f"https://i.ytimg.com/vi/{e['id']}/hqdefault.jpg"
            still = subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-i", cover,
                                    "-vf", fit, "-frames:v", "1", "-pix_fmt", "yuvj420p",
                                    "-f", "mjpeg", "pipe:1"], capture_output=True, timeout=15).stdout

            def frames():
                while still:
                    pcm = audio.read(AUDIO_LEN)
                    if not pcm:
                        return
                    yield still, pcm.ljust(AUDIO_LEN, b"\0")
        else:
            rate = "" if speed == 1 else f",setpts=PTS/{speed}"
            video = ffmpeg("-an", "-vf", f"{fit}{burn}{rate},fps={FPS}", "-q:v", q,
                           "-pix_fmt", "yuvj420p", "-f", "mjpeg")

            def frames():
                for frame in jpegs(video):
                    yield frame, audio.read(AUDIO_LEN).ljust(AUDIO_LEN, b"\0")

        total = int(e.get("duration") or 0)
        skip = sponsor(e["id"]) if mode & 16 and total else []
        for frame, pcm in frames():
            now = start + sent * AUDIO_LEN / 4 / 44100 * speed
            end = next((b for a, b in skip if a <= now < b - 1), 0)
            if end:
                if total and end > total - 5:       # bagian penutup: anggap selesai
                    break
                conn.sendall(struct.pack("<II", 0xFFFFFFFE, int(end) + 1))
                return
            conn.sendall(struct.pack("<I", len(frame)) + frame + pcm)
            sent += 1
        if not sent:
            urls.pop(src, None)
        finished = sent > 0
        conn.sendall(struct.pack("<I", 0))
    finally:
        if sent:
            # dikurangi 3 detik untuk data yang masih di penampung
            save_position(e, start + sent * AUDIO_LEN / 4 / 44100 * speed - 3, finished)
            catat_tonton(e, sent * AUDIO_LEN / 4 / 44100)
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


def info_putar(e):
    """Jawaban "I": ada_avatar, [RGB 32x32], lalu baris "B detik judul" (bab) dan "S awal akhir" (sponsor)."""
    raw, rows = b"", []
    local = e.get("file") or os.path.join(DL, e["id"] + ".mp4")
    try:
        if not os.path.isfile(local):
            resolve(e["url"])
        for detik, judul in bab(e)[:60]:
            rows.append(f"B\t{detik}\t{cut(judul, 60)}")
        rows += [f"S\t{int(a)}\t{int(b)}" for a, b in sponsor(e["id"])[:20]]
        url = subs.get(e.get("url"), {})
        url = url.get("channel_url") or url.get("uploader_url")
        if url:
            if not os.path.isfile(avatar_path(url)):
                meta_channel(url, {})
            if os.path.isfile(avatar_path(url)):
                with open(avatar_path(url), "rb") as f:
                    raw = f.read()
    except Exception as err:
        print("Info video gagal:", err)
    has = len(raw) == 32 * 32 * 3
    return bytes([has]) + (raw if has else b"") + "".join(r + "\n" for r in rows).encode()


LANGGANAN = os.path.join(DATA, "langganan.json")
STATISTIK = os.path.join(DATA, "statistik.json")
unduh, segmen = {}, {}                  # kemajuan unduhan; cache SponsorBlock
SIMPANAN = os.path.join(DATA, "playlist.json")
cache_pl = {}                           # kata cari -> (waktu, daftar playlist)
KECEPATAN = (1.0, 1.25, 1.5, 2.0)


def statistik():
    data = read_list(STATISTIK)
    return data if isinstance(data, dict) else {"detik": 0, "channel": {}}


def catat_tonton(e, detik=0, putar=0):
    with lock:
        data = statistik()
        data["detik"] += int(detik)
        name = e.get("channel")
        if putar and name:
            data["channel"][name] = data["channel"].get(name, 0) + 1
        write_list(STATISTIK, data)


def info_playlist(x):
    """Ambil 4 video pertama (untuk thumbnail gabungan) dan jumlah video."""
    try:
        with ydl(extract_flat=True, playlistend=4) as y:
            info = y.extract_info(x["url"], download=False)
        ids = [v["id"] for v in info["entries"] if v and v.get("id")][:4]
    except Exception as err:
        print("Playlist gagal:", x.get("title"), err)
        catat_galat(err)
        return None
    if not ids:
        return None
    return {"id": x.get("id") or x["url"], "pl": x["url"], "title": x.get("title") or "?",
            "ids": ids, "n": info.get("playlist_count")}


def cari_playlist(term):
    old = cache_pl.get(term)
    if old and time.time() - old[0] < 600:
        return old[1]
    found = flat("https://www.youtube.com/results?search_query="
                 + urllib.parse.quote_plus(term) + "&sp=EgIQAw%253D%253D", 12)
    with ThreadPoolExecutor(4) as pool:
        out = [p for p in pool.map(info_playlist, found) if p]
    if out:
        cache_pl[term] = (time.time(), out)
    return out


def kolase(ids):
    """Thumbnail 128x72 berisi 4 gambar 64x36."""
    cmd = ["ffmpeg", "-nostdin", "-loglevel", "error"]
    for i in range(4):
        cmd += ["-i", f"https://i.ytimg.com/vi/{ids[i % len(ids)]}/mqdefault.jpg"]
    graph = "".join(f"[{i}:v]scale=64:36,setsar=1[v{i}];" for i in range(4))
    graph += "[v0][v1][v2][v3]xstack=inputs=4:layout=0_0|64_0|0_36|64_36"
    cmd += ["-filter_complex", graph, "-frames:v", "1", "-pix_fmt", "yuvj420p", "-f", "mjpeg", "pipe:1"]
    try:
        return subprocess.run(cmd, capture_output=True, timeout=20).stdout
    except subprocess.TimeoutExpired:
        return b""


def simpan_playlist(p):
    with lock:
        old = read_list(SIMPANAN)
        rest = [x for x in old if x["id"] != p["id"]]
        added = len(rest) == len(old)
        write_list(SIMPANAN, ([p] + rest)[:60] if added else rest)
    return "SIMPAN" if added else "LEPAS"


def channel_top():
    seen = statistik()["channel"]
    return sorted(seen, key=seen.get, reverse=True)


def flat(url, limit=30):
    with ydl(extract_flat=True, playlistend=limit) as y:
        return [x for x in y.extract_info(url, download=False)["entries"] if x]


def video_baru(per=3, maks=8):
    """Video terbaru dari channel yang diikuti."""
    subs_list = read_list(LANGGANAN)[:maks]

    def ambil(c):
        try:
            return [dict(brief(x), channel=c["nama"]) for x in flat(c["url"] + "/videos", per)]
        except Exception as err:
            print("Langganan gagal:", c["nama"], err)
            catat_galat(err)
            return []

    with ThreadPoolExecutor(4) as pool:
        found = list(pool.map(ambil, subs_list))
    return [g[i] for i in range(per) for g in found if i < len(g)]


def ikuti(e):
    with ydl(noplaylist=True) as y:
        info = y.extract_info(e["url"], download=False)
    url = info.get("channel_url") or info.get("uploader_url")
    if not url:
        return "GAGAL"
    name = info.get("channel") or info.get("uploader") or url
    with lock:
        old = read_list(LANGGANAN)
        if any(c["url"] == url for c in old):
            return "SUDAH"
        write_list(LANGGANAN, [{"nama": name, "url": url}] + old)
    return "IKUT"


def lanjutan():
    saved = positions()
    return [e for e in load("@his") if e["id"] in saved]


def terkait(e):
    found = flat(f"https://www.youtube.com/watch?v={e['id']}&list=RD{e['id']}")
    return [brief(x) for x in found if x.get("id") != e["id"]]


META = os.path.join(DATA, "channel.json")     # cache avatar dan upload terakhir
AVATAR = os.path.join(HERE, "avatar")
META_TTL = 3600


def avatar_path(url):
    return os.path.join(AVATAR, hashlib.md5(url.encode()).hexdigest() + ".rgb")


def simpan_avatar(url, image):
    """Unduh sekali, simpan sebagai RGB mentah 32x32 supaya PSP tidak perlu HTTPS."""
    cmd = ["ffmpeg", "-nostdin", "-loglevel", "error", "-i", image,
           "-vf", "scale=32:32", "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"]
    try:
        raw = subprocess.run(cmd, capture_output=True, timeout=10).stdout
    except subprocess.TimeoutExpired:
        return
    if len(raw) == 32 * 32 * 3:
        os.makedirs(AVATAR, exist_ok=True)
        with open(avatar_path(url), "wb") as f:
            f.write(raw)


def meta_channel(url, old):
    """Data satu channel. Jika gagal, data lama tetap dipakai dan dicoba lagi 5 menit lagi."""
    if time.time() - old.get("cek", 0) < META_TTL:
        return old
    try:
        with ydl(extract_flat=True, playlistend=1) as y:
            info = y.extract_info(url + "/videos", download=False)
        first = next((x for x in info.get("entries") or [] if x), {})
        square = [t["url"] for t in info.get("thumbnails") or []
                  if t.get("id") == "avatar_uncropped"
                  or (t.get("width") and t.get("width") == t.get("height"))]
        if square and not os.path.isfile(avatar_path(url)) and square[-1].startswith("https://"):
            simpan_avatar(url, square[-1])
        return {"ts": first.get("timestamp") or old.get("ts"), "cek": time.time()}
    except Exception as err:
        print("Data channel gagal:", url, err)
        catat_galat(err)
        return dict(old, cek=time.time() - META_TTL + 300)


def daftar_channel():
    """Jawaban "F": jumlah, lalu per channel: nomor, nama, umur, ada_avatar, [RGB 32x32].
    Urut dari yang paling baru upload; nomor tetap nomor asli untuk buka/berhenti."""
    subs_list = read_list(LANGGANAN)[:40]
    try:
        with open(META, encoding="utf-8") as f:
            meta = json.load(f)
    except (OSError, ValueError):
        meta = {}
    with ThreadPoolExecutor(4) as pool:
        fresh = list(pool.map(lambda c: meta_channel(c["url"], meta.get(c["url"], {})), subs_list))
    with lock:
        tulis_json(META, {c["url"]: m for c, m in zip(subs_list, fresh)})
    rows = sorted(enumerate(zip(subs_list, fresh)), key=lambda r: r[1][1].get("ts") or 0, reverse=True)
    data = bytes([len(rows)])
    for i, (c, m) in rows:
        try:
            with open(avatar_path(c["url"]), "rb") as f:
                raw = f.read()
        except OSError:
            raw = b""
        has = len(raw) == 32 * 32 * 3
        data += struct.pack("<B64s40sB", i, cut(c["nama"], 64).encode(),
                            cut(umur(m.get("ts")), 40).encode(), has) + (raw if has else b"")
    return data


def daftar(kind, arg):
    """Isi menu di PSP: baris "nilai<TAB>teks", maksimal 40 baris."""
    rows = []
    if kind == "bab":
        e = entries[int(arg)]
        rows = [(d, f"{d // 60}:{d % 60:02d}  {j}") for d, j in bab(e)]
    elif kind == "subs":
        rows = [(i, c["nama"]) for i, c in enumerate(read_list(LANGGANAN))]
    elif kind == "stat":
        data = statistik()
        rows = [(0, f"Total  {data['detik'] // 3600}h {data['detik'] // 60 % 60}m")]
        rows += [(0, f"{data['channel'][n]}x  {n}") for n in channel_top()[:8]]
    elif kind == "dl":
        rows = [(0, f"{p}%  {t}") for t, p in list(unduh.values())]
        size = 0
        if os.path.isdir(DL):
            size = sum(os.path.getsize(os.path.join(DL, n)) for n in os.listdir(DL))
        rows.append((0, f"Total  {size / 1048576:.0f} MB ({len(load('@off'))} video)"))
    return "".join(f"{v}\t{clean(t)}\n" for v, t in rows[:40])


def sponsor(vid):
    """Bagian sponsor/intro/outro menurut data komunitas SponsorBlock."""
    if vid not in segmen:
        url = ("https://sponsor.ajay.app/api/skipSegments?videoID=" + urllib.parse.quote(vid)
               + "&categories=" + urllib.parse.quote('["sponsor","intro","outro"]'))
        try:
            with urllib.request.urlopen(url, timeout=4) as f:
                segmen[vid] = [s["segment"] for s in json.load(f) if s.get("actionType", "skip") == "skip"]
        except urllib.error.HTTPError as err:
            if err.code == 404:
                segmen[vid] = []
        except (OSError, ValueError, KeyError):
            pass
    return segmen.get(vid, [])


segmen = {}


def client(conn):
    with conn:
        try:
            line = conn.makefile("rb").readline().decode("utf-8", "ignore").strip()
            cmd, _, arg = line.partition(" ")
            global galat
            if cmd in ("T", "F", "P", "M"):
                galat = ""
            if cmd == "C":
                conn.sendall(account(arg).encode()[:63].ljust(64, b"\0"))
            elif cmd == "M":
                kind, _, rest = arg.partition(" ")
                conn.sendall(daftar(kind, rest).encode())
            elif cmd == "F":
                conn.sendall(daftar_channel())
            elif cmd == "T":
                start, _, text = arg.partition(" ")
                print("Mencari:", text, "dari", start)
                conn.sendall(page(int(start), text))
            elif cmd in ("P", "D", "Q", "L", "I"):
                parts = arg.split()
                nums = [int(x) for x in parts[:3]]
                if not nums or not 0 <= nums[0] < len(entries):
                    return
                e = entries[nums[0]]
                if cmd == "L":
                    conn.sendall(sub_list(e).encode())
                    return
                if cmd == "I":
                    conn.sendall(info_putar(e))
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
                    catat_tonton(e, putar=1)
                conn.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 65536)
                play(conn, e, start, mode, parts[3] if len(parts) > 3 else "id")
        except ConnectionError:
            print("PSP berhenti")
        except Exception as e:
            print("Error:", e)
            catat_galat(e)


def rapikan():
    """Pindahkan file lama dari folder game ke data/ dan musik/. Tidak pernah menimpa."""
    data = ["antrean", "bahasa", "cari", "channel", "favorit", "favorit_musik", "jenis", "langganan",
            "musik", "playlist", "posisi", "riwayat", "saran", "statistik"]
    pindah = {DATA: [n + ".json" for n in data] + ["saran.json.lama", "cari.txt", "music.txt",
                                                  "server.txt", "setting.txt"],
              os.path.join(HERE, "musik"): ["music1.raw", "music2.raw", "music3.raw"]}
    for folder, names in pindah.items():
        os.makedirs(folder, exist_ok=True)
        for name in names:
            old, new = os.path.join(HERE, name), os.path.join(folder, name)
            if os.path.isfile(old) and not os.path.exists(new):
                try:
                    os.replace(old, new)
                    print("Dirapikan:", name)
                except OSError as err:
                    print("Gagal memindahkan", name, err)


def main():
    rapikan()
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
