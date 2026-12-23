#!/data/data/com.termux/files/usr/bin/bash
# Rilis YouPocket 1.8.5. Jalankan dari ~/YouPocket
set -e
git add psp/music psp/main.c psp/lang.h psp/images_ui.h server/server.py README.md .gitignore rilis183.sh rilis184.sh rilis185.sh
git diff --cached --quiet || git commit -m "v1.8.5: playlist screen, Following, Music tab, Saved tile, clearer START menu"
git pull --rebase --autostash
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
gh release create v1.8.5 "$OUT/EBOOT.PBP" --target "$(git rev-parse HEAD)" --title "YouPocket 1.8.5" --notes "Video/Playlist search switch, playlist screen with 4-video thumbnails, saved playlists, Following replaces Favorites, Music tab, Home without music, labelled START menu, new themed buttons, followed channel list"
GAME=$(find /storage/emulated/0 -maxdepth 4 -type d -ipath '*/psp/game' 2>/dev/null | head -n 1)
gh release upload v1.8.5 psp/music/*.raw --clobber
cp psp/music/*.raw "$GAME/YouPocket/"
cp "$OUT/EBOOT.PBP" server/server.py "$GAME/YouPocket/"
rm -rf "$OUT"
echo "Selesai. Jalankan lagi: youpocket"
