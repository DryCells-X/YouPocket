<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/logo-dark.png">
  <img src="docs/logo-light.png" width="360" alt="YouPocket on PSP logo">
</picture>

**Watch YouTube from a PSP homebrew app, running in PPSSPP on an Android phone.**

[![Latest release](https://img.shields.io/github/v/release/DryCells-X/YouPocket)](https://github.com/DryCells-X/YouPocket/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/DryCells-X/YouPocket/total)](https://github.com/DryCells-X/YouPocket/releases)
[![Build](https://github.com/DryCells-X/YouPocket/actions/workflows/build.yml/badge.svg)](https://github.com/DryCells-X/YouPocket/actions)

[Install](#installation) · [Cookies](#cookies-important) · [Controls](#controls) · [Troubleshooting](#troubleshooting)

<img src="docs/beranda.jpg" width="640" alt="YouPocket home screen">

</div>

> A hobby project. Unofficial, and not affiliated with YouTube or Sony.

## Features

- Home screen with suggested videos, search with thumbnails, and search history
- Pause, skip forward/back, previous/next video, autoplay
- Following (newest videos from followed channels), history, and continue watching
- Separate Home and Music tabs
- Saved tile: downloaded videos, saved playlists, and queue
- Watch queue, in-player volume, and Indonesian or English subtitles
- Reconnects automatically once the server is running
- Channel pages, offline downloads, and subtitles
- 5 languages: English, Indonesia, Русский, Deutsch, 日本語
- Theme colors, data saver, and sleep timer
- Intro jingle, tab transitions, and adjustable subtitle size
- Follow channels, search and save playlists, and open related videos
- Chapters, playback speed, audio-only music mode, and SponsorBlock (on by default, uses sponsor.ajay.app)
- Watch statistics and download progress

## Screenshots

| | |
|---|---|
| **Search** | **Search results** |
| <img src="docs/cari.jpg" alt="Search"> | <img src="docs/hasil.jpg" alt="Search results"> |
| **Player** | **Channel** |
| <img src="docs/pemutar.jpg" alt="Player"> | <img src="docs/channel.jpg" alt="Channel"> |
| **Library** | **Favorites** |
| <img src="docs/koleksi.jpg" alt="Library"> | <img src="docs/favorit.jpg" alt="Favorites"> |
| **History** | **Continue watching** |
| <img src="docs/riwayat.jpg" alt="History"> | <img src="docs/lanjutkan.jpg" alt="Continue watching"> |
| **Offline** | **Settings** |
| <img src="docs/offline.jpg" alt="Offline"> | <img src="docs/pengaturan.jpg" alt="Settings"> |
| **Subtitles** | |
| <img src="docs/subtitle.jpg" alt="Subtitles"> | |

### Theme colors

<img src="docs/tema.jpg" alt="Red, blue, green, and purple themes">

### Languages

<img src="docs/bahasa.jpg" alt="Indonesian, Russian, German, and Japanese">

## Requirements

- An Android phone with internet access
- [PPSSPP](https://www.ppsspp.org) (tested on version 2.0.1)
- [Termux](https://f-droid.org/packages/com.termux/) from F-Droid

## Installation

1. Open PPSSPP once and choose a Memory Stick folder in normal storage (not `Android/data`).
2. In Termux, run:

```bash
pkg update
pkg install -y git
termux-setup-storage
git clone https://github.com/DryCells-X/YouPocket
cd YouPocket
bash pasang.sh
```

3. In PPSSPP, go to **Settings > Networking** and turn on **Enable networking/WLAN**.

## How to use

1. Open a new Termux session, type `youpocket`, and leave it running. This is the server.
2. Open **YouPocket** from the PPSSPP game list.
3. To stop the server, press CTRL + C in Termux.

## Cookies (important)

YouTube sometimes blocks videos or asks you to "Sign in to confirm you're not a bot". This is a common reason for search or playback to fail. Cookies let YouPocket use a logged-in YouTube account.

> **Warning:** use a spare account, never your main one. YouTube may temporarily or permanently ban an account used this way. A `cookies.txt` file gives access to that account, so never share or upload it.

### How to add cookies

1. Install **Firefox** on your phone, then add the [cookies.txt](https://addons.mozilla.org/firefox/addon/cookies-txt/) add-on. Allow it to run in private browsing.
2. Open a **private tab** and sign in to YouTube with your spare account.
3. In the same tab, open `https://www.youtube.com/robots.txt`.
4. Use the add-on to export the cookies for this site.
5. Close the private tab right away. This helps the cookies last longer.
6. Make sure the file is in your **Download** folder and is named exactly `cookies.txt`.
7. Start the server (`youpocket`), open YouPocket, and go to **Settings > Account > Import cookies**.
8. When the import succeeds, delete `cookies.txt` from the Download folder.

<img src="docs/cookies.jpg" width="480" alt="Account screen with cookie options">

### Check or remove cookies

In **Settings > Account**:

- **Check cookies** shows whether cookies are installed or expired. It does not test them against YouTube.
- **Delete cookies** removes them from YouPocket.

If cookies expire or stop working, export a new file and import it again.

### Start the server automatically (optional)

Install **Termux:Boot** from F-Droid, open it once, set the Termux battery setting to "Unrestricted", then create
`~/.termux/boot/youpocket`:

```sh
#!/data/data/com.termux/files/usr/bin/sh
termux-wake-lock
sleep 20
python -u /storage/emulated/0/Psp/GAME/YouPocket/server.py > ~/youpocket.log 2>&1
```

Change the path to match your folder, run `chmod +x ~/.termux/boot/youpocket`, then restart your phone.

## Controls

| Button | In video lists | During playback |
|---|---|---|
| ✕ | Play (hold: add to / remove from queue) | Pause / play |
| ○ | Back | Back |
| □ | Follow channel | Normal / Data saver |
| △ | View channel | Show panel |
| SELECT | Download (delete in Offline) | — |
| L / R | Switch tabs (on tabs) | Previous / next video |
| D-pad left/right | Select | Rewind / forward |
| D-pad up/down | Select | Volume |
| START | New suggestions (on Home and Music) | Menu: subtitle, speed, SponsorBlock, music mode, chapters, related, follow |
| □ (in Library) | More: followed channels, playlist search, stats | |

In **Search**, press SELECT to switch between **Video** and **Playlist**. Recent searches sit above the keyboard. On a playlist card, ✕ opens it and □ saves it.

Your queue is in **Library > SELECT** and plays in order.

Offline videos are in **Library > △**. The server still needs to be running, but no internet is needed.

## Troubleshooting

| Problem | Solution |
|---|---|
| Search or playback fails | Run **Settings > Update yt-dlp**, then [check your cookies](#cookies-important) |
| "Sign in to confirm you're not a bot" | Switch networks and wait, or [add cookies](#cookies-important) |
| Cannot reach server | Make sure `youpocket` is running and PPSSPP WLAN is turned on |
| No subtitles | Not every video has subtitles |
| New features don't work | Update `server.py` in the game folder, then restart the server |

## How it works

`psp/main.c` sends commands to `server/server.py`. The server fetches videos with yt-dlp,
then ffmpeg converts them to JPEG frames and PCM audio for the PSP. Not yet tested on a real PSP.

## Build it yourself

Use the **Actions** tab on GitHub, or run `make -C psp` with PSPSDK.

## Credits

Thanks to the people and projects that make YouPocket possible.

**Inspiration and help**

- [PSPTube](https://www.gamebrew.org/wiki/PSPTube) by SofiyaCat, classic YouTube homebrew for the PSP
- [Claude](https://claude.ai) by Anthropic, AI coding assistant

**Server**

- [yt-dlp](https://github.com/yt-dlp/yt-dlp): video search and streams
- [FFmpeg](https://ffmpeg.org): video, audio, and thumbnail conversion
- [Python](https://www.python.org) and [Node.js](https://nodejs.org)

**PSP app**

- [PSPDEV / PSPSDK](https://github.com/pspdev): toolchain and SDK
- libjpeg: this software is based in part on the work of the Independent JPEG Group
- [DejaVu Fonts](https://dejavu-fonts.github.io) and [Noto CJK](https://github.com/notofonts/noto-cjk): in-app text

**Platform and tools**

- [PPSSPP](https://www.ppsspp.org): PSP emulator
- [Termux](https://termux.dev) and Termux:Boot
- [cookies.txt](https://addons.mozilla.org/firefox/addon/cookies-txt/) by Lennon Hill
- [Firefox](https://www.mozilla.org/firefox/) and [GitHub Actions](https://github.com/features/actions)

All names and trademarks belong to their respective owners.
