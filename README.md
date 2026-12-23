# YouPocket

Nonton YouTube dari aplikasi homebrew PSP, dijalankan di PPSSPP pada HP Android.
Proyek hobi, tidak resmi, dan tidak berafiliasi dengan YouTube.

## Fitur
- Cari video, hasil dengan thumbnail yang bertambah saat digulir
- Pause, maju/mundur 10 detik, video berikutnya/sebelumnya
- Favorit, riwayat, mode Hemat

## Kebutuhan
- HP Android
- [PPSSPP](https://www.ppsspp.org) (dites di versi 2.0.1)
- [Termux](https://f-droid.org/packages/com.termux/) dari F-Droid
- Internet

## Pemasangan
1. Buka PPSSPP sekali, pilih folder Memory Stick di penyimpanan biasa (bukan `Android/data`).
2. Di Termux:

        pkg update
        pkg install -y git
        termux-setup-storage
        git clone https://github.com/DryCells-X/YouPocket
        cd YouPocket
        bash pasang.sh

3. Di PPSSPP: Settings > Networking > centang **Enable networking/WLAN**.

## Cara pakai
1. Buka Termux, ketik `psptube`, biarkan berjalan.
2. Buka YouPocket dari daftar game PPSSPP.
3. Matikan server dengan CTRL + C.

## Kontrol
| Tombol | Daftar | Saat memutar |
|---|---|---|
| X | Putar | Pause / play |
| O | Kembali | Kembali |
| Kotak | Favorit | Normal / Hemat |
| Segitiga | - | Tampilkan panel |
| L / R | Lompat 5 | Video sebelumnya / berikutnya |
| D-pad kiri/kanan | - | Mundur / maju 10 detik |

Di keyboard: X ketik, Kotak hapus, Segitiga spasi, START cari, O beranda.

## Cara kerja
`psp/main.c` mengirim perintah ke `server/server.py`. Server memakai yt-dlp untuk
mencari video, lalu ffmpeg mengubahnya menjadi JPEG dan audio PCM.

## Masalah umum
- **Gagal cari atau putar:** `pip install -U "yt-dlp[default]"`
- **"Sign in to confirm you're not a bot":** ganti jaringan dan tunggu.
- **Server tidak bisa dihubungi:** pastikan `psptube` berjalan dan WLAN PPSSPP aktif.
- **PSP asli:** belum dites. Server di PC, isi `server.txt` dengan IP PC.

## Build sendiri
Lewat GitHub Actions (tab Actions), atau `make -C psp` dengan PSPSDK.

Jangan pernah mengunggah `cookies.txt` ke repo.

## Cookies YouTube (jika diminta "confirm you're not a bot")

PERINGATAN:
- Pakai akun Google tumbal, JANGAN akun utama (bisa diblokir).
- Pakai cookies milik sendiri.
- cookies.txt = akses login. Jangan dibagikan atau di-upload.

Cara pasang:
1. Ekspor cookies akun tumbal ke folder Download, beri nama cookies.txt
2. Jalankan:

    pkg install nodejs
    pip install -U "yt-dlp[default]"
    cp ~/storage/downloads/cookies.txt ~/cookies.txt
    chmod 600 ~/cookies.txt
    mkdir -p ~/.config/yt-dlp
    echo "--js-runtimes node" >> ~/.config/yt-dlp/config
    echo "--cookies $HOME/cookies.txt" >> ~/.config/yt-dlp/config
