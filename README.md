<div align="center">

# YouPocket

**Nonton YouTube dari aplikasi homebrew PSP, di PPSSPP pada HP Android.**

<img src="docs/beranda.jpg" width="640" alt="Beranda YouPocket">

</div>

> Proyek hobi. Tidak resmi dan tidak berafiliasi dengan YouTube maupun Sony.

## Fitur

- Beranda berisi saran video, pencarian dengan thumbnail, dan riwayat pencarian
- Pause, lompat detik, video sebelumnya/berikutnya, putar otomatis
- Favorit, riwayat, dan lanjutkan tontonan
- Lihat channel, unduh untuk offline, dan subtitle
- 5 bahasa: English, Indonesia, Русский, Deutsch, 日本語
- Warna tema, mode hemat, dan timer tidur

## Tampilan

| Pencarian | Koleksi |
|---|---|
| <img src="docs/cari.jpg" alt="Pencarian"> | <img src="docs/koleksi.jpg" alt="Koleksi"> |
| **Pemutar** | **Subtitle** |
| <img src="docs/pemutar.jpg" alt="Pemutar"> | <img src="docs/subtitle.jpg" alt="Subtitle"> |
| **Offline** | **Pengaturan** |
| <img src="docs/offline.jpg" alt="Offline"> | <img src="docs/pengaturan.jpg" alt="Pengaturan"> |

### Warna tema

<img src="docs/tema.jpg" width="640" alt="Empat warna tema">

## Kebutuhan

- HP Android dan koneksi internet
- [PPSSPP](https://www.ppsspp.org) (dites di versi 2.0.1)
- [Termux](https://f-droid.org/packages/com.termux/) dari F-Droid

## Pemasangan

1. Buka PPSSPP sekali, lalu pilih folder Memory Stick di penyimpanan biasa (bukan `Android/data`).
2. Di Termux:

```bash
pkg update
pkg install -y git
termux-setup-storage
git clone https://github.com/DryCells-X/YouPocket
cd YouPocket
bash pasang.sh
```

3. Di PPSSPP: **Settings > Networking**, centang **Enable networking/WLAN**.

## Cara pakai

1. Di sesi Termux baru, ketik `youpocket` dan biarkan berjalan.
2. Buka **YouPocket** dari daftar game PPSSPP.
3. Matikan server dengan CTRL + C.

### Server menyala otomatis (opsional)

Pasang **Termux:Boot** dari F-Droid, buka sekali, setel baterai Termux ke "Tidak dibatasi", lalu buat
`~/.termux/boot/youpocket`:

```sh
#!/data/data/com.termux/files/usr/bin/sh
termux-wake-lock
sleep 20
python -u /storage/emulated/0/Psp/GAME/YouPocket/server.py > ~/youpocket.log 2>&1
```

Sesuaikan lokasinya, jalankan `chmod +x ~/.termux/boot/youpocket`, lalu restart HP.

## Kontrol

| Tombol | Di daftar video | Saat memutar |
|---|---|---|
| ✕ | Putar | Pause / play |
| ○ | Kembali | Kembali |
| □ | Favorit | Normal / Hemat |
| △ | Lihat channel | Tampilkan panel |
| SELECT | Unduh (hapus di Offline) | Subtitle ON / OFF |
| L / R | Ganti tab (di Beranda) | Video sebelumnya / berikutnya |
| D-pad kiri/kanan | Pilih | Mundur / maju |
| START | Saran baru (di Beranda) | |

Video offline ada di **Koleksi > △**. Server tetap perlu berjalan, tetapi tidak perlu internet.

## Masalah umum

| Masalah | Solusi |
|---|---|
| Gagal cari atau putar | **Pengaturan > Update yt-dlp** |
| "Sign in to confirm you're not a bot" | Ganti jaringan dan tunggu |
| Server tidak bisa dihubungi | Pastikan `youpocket` berjalan dan WLAN PPSSPP aktif |
| Subtitle tidak muncul | Tidak semua video punya subtitle |
| Fitur baru tidak jalan | Perbarui `server.py` di folder game, lalu jalankan ulang | Sering kali gagal terhubung karena cookies | untuk cek cookies ada di pengaturan>akun>cek cookies, memasang cookies letakan cookies di folder download lalu pasang cookies di akun juga |

## Cara kerja

`psp/main.c` mengirim perintah ke `server/server.py`. Server mengambil video dengan yt-dlp,
lalu ffmpeg mengubahnya menjadi JPEG dan audio PCM untuk PSP. PSP asli belum dites.

## Build sendiri

Lewat tab **Actions** di GitHub, atau `make -C psp` dengan PSPSDK.

**Jangan pernah mengunggah `cookies.txt`.** Kalau memakai cookies, gunakan akun cadangan.
