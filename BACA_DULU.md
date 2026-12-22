# PSPTube

## 1. Buat EBOOT.PBP (pilih salah satu)
- Tanpa PC: buat repo di GitHub, unggah seluruh isi folder ini (termasuk .github),
  buka tab Actions, tunggu selesai, unduh artifact "PSPTube".
- Di PC dengan PSPSDK: `make -C psp`

## 2. Pasang di PPSSPP
Salin EBOOT.PBP dan server.txt ke `PSP/GAME/PSPTube/`.
Isi server.txt: `IP_SERVER 8000` (IP lokal komputer/HP yang menjalankan server).
Di PPSSPP: Settings > Networking > Enable networking/WLAN.

## 3. Jalankan server
PC: pasang Python, ffmpeg, lalu `pip install yt-dlp`
Android (Termux): `pkg install python ffmpeg` lalu `pip install yt-dlp`

    python server/server.py

Ketik link atau judul video, Enter, lalu tekan X di PSPTube. O untuk stop.
Kalau server di HP yang sama dengan PPSSPP, coba IP `127.0.0.1`,
atau IP Wi-Fi HP kalau gagal.
