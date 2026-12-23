<div align="center">

<img src="gambar/banner.png" width="100%">

**Nonton YouTube dari "PSP" di HP Android-mu!**

![Android](https://img.shields.io/badge/platform-Android-3DDC84)
![PPSSPP](https://img.shields.io/badge/PPSSPP-2.0.1-blue)
![Termux](https://img.shields.io/badge/server-Termux-black)

Proyek hobi, tidak resmi, dan tidak berafiliasi dengan YouTube.

</div>

## 📸 Tampilan
| Beranda | Cari Video |
|:---:|:---:|
| <img src="gambar/beranda.jpg"> | <img src="gambar/cari.jpg"> |
| **Hasil Pencarian** | **Favorit** |
| <img src="gambar/hasil.jpg"> | <img src="gambar/favorit.jpg"> |

## ✨ Fitur
- 🔍 Cari video, thumbnail bertambah saat digulir
- ⏯️ Pause, maju/mundur 10/30/60 detik, video berikut/sebelumnya
- ⭐ Favorit dan riwayat
- 🔋 Mode Hemat

## 🚀 Pemasangan
Butuh HP Android, internet, [PPSSPP](https://www.ppsspp.org), dan [Termux dari F-Droid](https://f-droid.org/packages/com.termux/).

1. Buka PPSSPP sekali, pilih folder Memory Stick di penyimpanan biasa (bukan `Android/data`).
2. Di Termux:
```bash
pkg update
pkg install -y git
termux-setup-storage
git clone https://github.com/DryCells-X/YouPocket
cd YouPocket
bash pasang.sh
```
3. Di PPSSPP: **Settings > Networking > Enable networking/WLAN**.

## ▶️ Cara Pakai
1. Ketik `youpocket` di Termux, biarkan berjalan.
2. Buka **YouPocket** di PPSSPP.
3. Matikan server dengan `CTRL + C`.

## 🕹️ Kontrol
| Tombol | Daftar | Saat memutar |
|:---:|---|---|
| ✕ | Putar | Pause / play |
| ○ | Kembali | Kembali |
| □ | Favorit | Normal / Hemat |
| △ | - | Tampilkan panel |
| L / R | Lompat 5 | Video sebelum / berikut |
| ◀ ▶ | - | Mundur / maju 10/30/60 detik |

**Keyboard:** ✕ ketik, □ hapus, △ spasi, START cari, ○ beranda.

## 🍪 Cookies
Hanya jika diminta "confirm you're not a bot".

> ⚠️ **Pakai akun Google tumbal**, bukan akun utama, karena bisa diblokir.
> `cookies.txt` sama dengan akses login. Jangan dibagikan atau di-upload!

Ekspor cookies ke folder Download dengan nama `cookies.txt`, lalu:
```bash
pkg install nodejs
pip install -U "yt-dlp[default]"
cp ~/storage/downloads/cookies.txt ~/YouPocket/cookies.txt
chmod 600 ~/YouPocket/cookies.txt
mkdir -p ~/.config/yt-dlp
echo "--js-runtimes node" >> ~/.config/yt-dlp/config
echo "--cookies $HOME/YouPocket/cookies.txt" >> ~/.config/yt-dlp/config
```

## 🛠️ Masalah Umum
| Masalah | Solusi |
|---|---|
| Gagal cari/putar | `pip install -U "yt-dlp[default]"` |
| Diminta verifikasi bot | Ganti jaringan, atau pakai cookies |
| Server tidak terhubung | Cek `youpocket` jalan dan WLAN aktif |
| PSP asli | Belum dites. Server di PC, isi `server.txt` dengan IP PC |

## ⚙️ Cara Kerja
`psp/main.c` → `server/server.py` → yt-dlp mencari video → ffmpeg mengubahnya jadi JPEG + audio PCM.

## 🔨 Build Sendiri
Lewat GitHub Actions (tab **Actions**), atau `make -C psp` dengan PSPSDK.

## Beranda
Berisi saran video dari pencarian dan riwayatmu.
Segitiga: cari, Kotak: favorit, SELECT: menu, START: segarkan.
