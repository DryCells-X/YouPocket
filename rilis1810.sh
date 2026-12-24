#!/data/data/com.termux/files/usr/bin/bash
# Rilis YouPocket 1.8.10. Jalankan dari mana saja. Rilis lama tidak dihapus.
set -e
SRC="$(cd "$(dirname "$0")" && pwd)"
cd ~/YouPocket
git pull --rebase --autostash
if [ "$SRC" != "$PWD" ]; then
  mkdir -p tools assets/v1.8.10
  cp "$SRC/psp/main.c" "$SRC/psp/lang.h" "$SRC/psp/images_ui.h" psp/
  cp "$SRC/server/server.py" server/
  cp "$SRC/tools/png2header.py" tools/
  cp "$SRC/assets/v1.8.10/"*.png assets/v1.8.10/
  cp "$SRC/rilis1810.sh" "$SRC/README.md" .
fi
git add tools/png2header.py assets/v1.8.10 psp/main.c psp/lang.h psp/images_ui.h server/server.py rilis1810.sh README.md
git diff --cached --quiet || git commit -m "v1.8.10: pemutar, Menu START, pengaturan, dan video premiere"
git push
echo "Menunggu build..."
ID=""
for i in $(seq 30); do
  ID=$(gh run list --commit "$(git rev-parse HEAD)" --json databaseId -q '.[0].databaseId')
  [ -n "$ID" ] && break
  sleep 5
done
[ -n "$ID" ] || { echo "Build belum muncul di GitHub Actions. Jalankan skrip ini lagi."; exit 1; }
gh run watch "$ID" --exit-status
OUT=$(mktemp -d)
gh run download "$ID" -n YouPocket -D "$OUT"
gh release create v1.8.10 "$OUT/EBOOT.PBP" psp/music/*.raw --target "$(git rev-parse HEAD)" --title "YouPocket 1.8.10" --notes "Pemutar dan Menu START baru, pengaturan bergulir, dialog seragam, label SOON untuk video premiere" ||
  gh release upload v1.8.10 "$OUT/EBOOT.PBP" --clobber
GAME=$(find /storage/emulated/0 -maxdepth 4 -type d -ipath '*/psp/game' 2>/dev/null | head -n 1)
[ -n "$GAME" ] || { echo "Folder PSP/GAME tidak ditemukan. EBOOT.PBP ada di $OUT"; exit 1; }
cp "$OUT/EBOOT.PBP" server/server.py "$GAME/YouPocket/"
rm -rf "$OUT"
echo "Selesai. Jalankan lagi: youpocket"
