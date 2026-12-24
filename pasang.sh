#!/data/data/com.termux/files/usr/bin/bash
# Pemasang YouPocket untuk Termux. Pakai: bash pasang.sh [folder PSP/GAME]
set -e
REPO=DryCells-X/YouPocket
SRC="$(cd "$(dirname "$0")" && pwd)"

[ -d ~/storage/shared ] || { termux-setup-storage; echo "Izinkan penyimpanan, lalu jalankan lagi."; exit 1; }

pkg install -y python ffmpeg nodejs curl
pip install -U "yt-dlp[default]"

GAME="${1:-$(find /storage/emulated/0 -maxdepth 4 -type d -ipath '*/psp/game' 2>/dev/null | head -n 1)}"
[ -n "$GAME" ] || { echo "Folder PSP/GAME tidak ditemukan. Jalankan: bash pasang.sh /lokasi/PSP/GAME"; exit 1; }
DIR="$GAME/YouPocket"
mkdir -p "$DIR"

curl -fL -o "$DIR/EBOOT.PBP" "https://github.com/$REPO/releases/latest/download/EBOOT.PBP"
cp "$SRC/server/server.py" "$DIR/server.py"
mkdir -p "$DIR/data" "$DIR/musik"
echo "127.0.0.1 8000" > "$DIR/data/server.txt"
cp "$SRC"/psp/music/*.raw "$DIR/musik/"

sed -i '/alias youpocket=/d' ~/.bashrc 2>/dev/null || true
echo "alias youpocket='pkill -f server.py; sleep 1; python -u \"$DIR/server.py\"'" >> ~/.bashrc

echo "Selesai. Terpasang di $DIR"
echo "Buka sesi Termux baru, lalu ketik: youpocket"
