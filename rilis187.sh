#!/data/data/com.termux/files/usr/bin/bash
# Rilis YouPocket 1.8.7. Jalankan dari mana saja. Rilis lama tidak dihapus.
set -e
SRC="$(cd "$(dirname "$0")" && pwd)"
cd ~/YouPocket
git pull --rebase --autostash
if [ "$SRC" != "$PWD" ]; then
  cp "$SRC/psp/main.c" "$SRC/psp/lang.h" "$SRC/psp/images_ui.h" psp/
  cp "$SRC/server/server.py" server/
  cp "$SRC/rilis187.sh" .
fi
git add psp/main.c psp/lang.h psp/images_ui.h server/server.py rilis187.sh
git diff --cached --quiet || git commit -m "v1.8.7: fix flickering Options panel, new UI, one-row button bar"
git push
echo "Menunggu build..."
ID=""
for i in $(seq 30); do
  ID=$(gh run list --commit "$(git rev-parse HEAD)" --json databaseId -q '.[0].databaseId')
  [ -n "$ID" ] && break
  sleep 5
done
gh run watch "$ID" --exit-status
OUT=$(mktemp -d)
gh run download "$ID" -n YouPocket -D "$OUT"
gh release create v1.8.7 "$OUT/EBOOT.PBP" psp/music/*.raw --target "$(git rev-parse HEAD)" --title "YouPocket 1.8.7" --notes "Fix flickering Options panel, new button and icon art, one-row button bar, Following page" ||
  gh release upload v1.8.7 "$OUT/EBOOT.PBP" --clobber
GAME=$(find /storage/emulated/0 -maxdepth 4 -type d -ipath '*/psp/game' 2>/dev/null | head -n 1)
cp "$OUT/EBOOT.PBP" server/server.py "$GAME/YouPocket/"
rm -rf "$OUT"
echo "Selesai. Jalankan lagi: youpocket"
