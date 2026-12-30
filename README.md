# PSPotify

**PSPotify** is a native Spotify client for the PlayStation Portable. It runs directly on the console without a companion server, connecting over Wi-Fi to browse your library, search tracks, and play audio natively on the PSP hardware.

[![Get it on PSPStore](https://pspstore.baboonlabs.io/badge.svg)](https://pspstore.baboonlabs.io/app/pspotify)

## Screenshots

| Home | Search |
| --- | --- |
| ![Home](screenshots/home.png) | ![Search](screenshots/search.png) |

| Network | Settings |
| --- | --- |
| ![Network](screenshots/network.png) | ![Settings](screenshots/settings.png) |

## Requirements

- A PSP (tested on PSP-3000) with custom firmware that supports WPA2 Wi-Fi, such as ARK-4/5.
- A Spotify Premium account (required by Spotify Connect and `cspot` audio streaming).
- A Spotify Developer app Client ID for OAuth2 login.
- Python 3 on a PC or phone to run the one-time login helper.

## Setup and Login

Spotify no longer allows plain `http://` OAuth callbacks on local network IPs like `192.168.x.x`, so initial login is done on your computer using a loopback callback and copied to the Memory Stick once. After that, the PSP refreshes the token on its own.

1. Create an app in the [Spotify Developer Dashboard](https://developer.spotify.com/dashboard).
2. Under **Redirect URIs**, add:
   ```
   http://127.0.0.1:8888/callback
   ```
3. Copy your app's **Client ID**.
4. Run the login helper from the project root:
   ```bash
   python3 tools/spotify_login.py
   ```
5. Paste your Client ID when prompted. Your browser will open Spotify's authorization page. Once you approve it, the script writes `config.json` and `auth.json` in the current folder.
6. Create `ms0:/PSP/GAME/PSPotify/` on your PSP Memory Stick and copy these three files into it:
   - `EBOOT.PBP`
   - `config.json`
   - `auth.json`


## Features and Controls

Use **L / R** to switch between the five tabs (`Home`, `Search`, `Playing`, `Network`, `Settings`).

- **Home (Library):** Browse Liked Songs, playlists, albums, and singles. Press **Square** to cycle filters (`All`, `Playlists`, `Albums`, `Singles`), **Up / Down** to scroll (playlists load in pages of 50 tracks as you scroll), **X** to open or play, and **Circle** to go back.
- **Search:** Press **Square** to open the PSP keyboard, type a query, and press **X** on a track to play it.
- **Playing:** Shows album art, scrolling track title, artist, album, progress bar, and volume. Press **X** to play or pause, **Left / Right** for previous/next track, and **Up / Down** to adjust volume.
- **Network:** Displays Spotify account status, `config.json` status, Wi-Fi IP, NTP sync state, and `cspot` status. Press **X** to test HTTPS connectivity.
- **Settings:** Switch language (`English` / `Português`), toggle debug info on the player screen, reload your library, clear cached cover textures, or log out (deletes `auth.json` and `cspot_auth.json` from the Memory Stick).

## Building from Source

Requires the `pspdev` toolchain (`pspsdk`, `libcurl`, `mbedtls`, `cjson`, `libvorbisfile`, `libvorbis`, `libogg`, `libintrafont`, `libfmt`).

```bash
export PSPDEV=/path/to/pspdev
export PATH="$PSPDEV/bin:$PATH"
make
```

This outputs `EBOOT.PBP` in the repository root.

## Credits

- [feelfreelinux/cspot](https://github.com/feelfreelinux/cspot) and `bell` for the embedded Spotify Connect and streaming implementation.
- [PSPSDK](https://pspdev.github.io/pspsdk/) and `intraFont`.
