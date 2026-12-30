# Netflix and Prime Video

What Netflix and Prime Video carry in your country, browsed in OSD/OS's own menus and played in the service's own player, full screen in Chromium. The two modules work the same way, so one page covers both.

<table>
<tr><th width="50%">Netflix</th><th width="50%">Movies › Popular</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/netflix.png" width="100%" alt="Netflix: Recently Watched, Favorites, Search, Movies, Series and Netflix Home" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/netflix-movies.png" width="100%" alt="Movies › Popular: a page of titles at a time" /></td></tr>
</table>

<table>
<tr><th width="50%">Info screen</th><th width="50%">Playing on Netflix</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/info-screen.png" width="100%" alt="A title's info screen: story, genre, director, cast and rating from TMDB" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/netflix-player.png" width="100%" alt="Netflix has the screen: hold back for two seconds to come back" /></td></tr>
</table>

<table>
<tr><th width="50%">Prime Video</th><th width="50%">Search (shown here in Local Files)</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/prime-video.png" width="100%" alt="Prime Video: the same tree" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/keyboard.png" width="100%" alt="The on-screen keyboard" /></td></tr>
</table>

## How it works

- **The catalogue** comes from [TMDB](https://www.themoviedb.org) (The Movie Database), which lists per country what each service carries, from [JustWatch](https://www.justwatch.com)'s data.
- **Playback** is the service's own website, opened full screen in Chromium with Widevine. It opens at the title's own page when [Wikidata](https://www.wikidata.org) knows it, else at the service's search for the title. Prime Video's search then goes on to the title by itself.

## What they need

| Piece | Why | Where it comes from |
|---|---|---|
| A TMDB API key | The catalogue. | Free from themoviedb.org: [below](https://github.com/mehmetraif/OSD-OS/wiki/Netflix-and-Prime-Video#the-tmdb-api-key). |
| Chromium | Plays the service's website. OSD/OS looks for `chromium`, `chromium-browser`, `google-chrome-stable`, `google-chrome` and `chrome`, in that order, then for Flathub's Google Chrome and Chromium. | The image has it. On SteamOS, Flathub's, from Discover. |
| Widevine (`libwidevinecdm0`) | The DRM module both services require. | The Raspberry Pi's image has it. On an x86_64 PC, OSD/OS downloads it from Google the first time one of the two opens. |
| `cage` | Gives the browser the screen when there is no desktop. | The image has it. |
| `wtype` | Lets holding back close the browser cleanly, so a fresh sign-in is kept. | The image has it. |
| A remote, a gamepad, a keyboard or a mouse | Works the service's own player, and signs in on the browser's [on-screen keyboard](https://github.com/mehmetraif/OSD-OS/wiki/Netflix-and-Prime-Video#in-the-browser). | |

On **Raspberry Pi OS** (an app install):

```sh
sudo apt install chromium libwidevinecdm0 cage wtype
```

- The **OSD/OS image** has all of it (about 400 MB), unless it was built with `OSDOS_STREAMING=0` ([The OSD/OS image](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image)).
- A **desktop** (Raspberry Pi OS with a desktop, SteamOS, another Linux) needs only the browser with Widevine.
- On an **x86_64 PC** with a Linux distribution's Chromium (the OSD/OS image for PCs, Debian), OSD/OS downloads Widevine itself, once, about 20 MB, and checks it: **Getting Widevine** on the opening screen. It goes into the data folder's `widevine`, for OSD/OS's own browser profiles alone. When an update of OSD/OS names a newer version, that one takes its place as the service next opens. The packages there are `sudo apt install chromium cage wtype`.
- On an **arm64 PC** there is no Widevine for Linux: the two services open and don't play.
- On **SteamOS**, whose system takes no packages, install **Google Chrome** (`com.google.Chrome`), which has Widevine, from Discover in Desktop Mode, or **Chromium** (`org.chromium.Chromium`). OSD/OS finds Flathub's browsers when there is none on the `PATH`, Google Chrome first.
- A **Mac** uses Google Chrome, else Chromium, in `/Applications` or `~/Applications`, and Safari where there is neither.

Both modules are off by default: Settings → TV / Movie → **Netflix** (or **Prime Video**) → **Enabled**: On.

## The TMDB API key

Type it in Settings → TV / Movie → **NETFLIX** (or **PRIME VIDEO**) → **TMDB Key**: one key serves both. Or put it in `tmdb_api_key.txt` in the data folder, which is read when the row is empty:

| System | File |
|---|---|
| OSD/OS image, Raspberry Pi OS, SteamOS | `~/.local/share/OSD-OS/tmdb_api_key.txt` |
| macOS | `~/Library/Application Support/OSD-OS/tmdb_api_key.txt` |

To get a key, make a free account on [themoviedb.org](https://www.themoviedb.org), then ask for one in your account's **Settings → API**. Either of the two it shows works:

- the **API Key** (v3): 32 hexadecimal characters;
- the **API Read Access Token** (v4): a long token beginning `eyJ`.

The first line that is neither empty nor a `#` comment is the key. Written over SSH (not a real key):

```sh
printf '%s\n' '0123456789abcdef0123456789abcdef' > ~/.local/share/OSD-OS/tmdb_api_key.txt
```

A new key works at once, without a restart. Without one, Search, Movies and Series say **No TMDB API key: type one in Settings, in the module's TMDB Key (free from themoviedb.org, Settings, API)**.

## Country and language

Each module has its own:

- **Catalog Region**: the country whose catalog to list: Australia, Canada, France, Germany, Italy, Netherlands, Spain, Turkey, UK or USA. Until one is chosen, the country of Settings → System → Time Zone when it is one of these, else the USA.
- **Catalog Language**: English or Turkish, for titles, genres and stories. A story without a translation shows in English.

Only titles on the subscription are listed, not ones the service rents or sells.

## Browsing the catalogue

The catalogue uses the same tree, with the same keys, as Local Files ([Using OSD/OS](https://github.com/mehmetraif/OSD-OS/wiki/Using-OSD-OS)). On a title, select plays it and ► opens its info screen.

| Entry | What it holds |
|---|---|
| **Recently Watched** | The last 30 titles you opened, newest first. |
| **Favorites** | Titles you added from their options, newest first, at most 100: take one off to add another then. |
| **Search** | TMDB's first page of matches, films and series together, kept to those the service carries in your country. |
| **Movies** | **Popular**, then a folder per genre. |
| **Series** | The same, for series. |
| **Netflix Home** / **Prime Video Home** | The service's own home page (`https://www.netflix.com/browse`, `https://www.primevideo.com`). |

A list shows 20 titles, the most popular first, with **More…** for the next page (it reads **Loading…** until the page comes), up to 500 pages. Titles carry their year: `Spirited Away (2001)`.

### Info screens

The info screen opens with ► on a title, or by itself once the cursor rests on one. **Settings → TV / Movie → Info Screen** sets when: after 1, 2, 3 or 5 seconds, **With ►** for ► only, or **Off**.

- It shows the title, year and length (or seasons), the story, then GENRE, DIRECTOR or CREATOR, CAST and RATING (TMDB's average out of 10).
- Select plays. ▲ ▼ close it and move through the list. ◄ or back closes it. ► offers the options.

### Options

► on the info screen (or on a title, with Info Screen off):

- **Add to Favorites** / **Remove from Favorites**
- **Play at Startup** / **Don't Play at Startup**: OSD/OS opens this title straight after the boot screen. It goes on Favorites too.

Netflix and Prime Video titles can't go on a [playlist](https://github.com/mehmetraif/OSD-OS/wiki/Playlists).

## Opening a title

1. Select on a title. A screen says **Opening** and its name; back cancels.
2. Chromium opens the title full screen, or the service's search for its name when its page isn't known. Prime Video's search shows for a moment, and the title opens from it.
3. The service plays the title in its own player, from where you left it; a series goes on with its next episode. The arrow keys move between links and titles; a mouse works too.

- If you aren't signed in, the service asks you to. It is easier to [sign in](https://github.com/mehmetraif/OSD-OS/wiki/Netflix-and-Prime-Video#signing-in-and-out) first, from Settings.
- Prime Video's page stays open, with its prices, for a title your account can't play. Its search stays where no result has the title's name, or once you press a key there.
- A video left playing behind the menus (Transparent Background) ends when the browser opens.

## In the browser

| Do this | Remote, keyboard | Gamepad |
|---|---|---|
| Move between links, buttons and fields | Arrows | D-pad or stick |
| Choose | OK, Enter | A |
| A page back | Back | B, pressed |
| Play or pause | Space | Start |

**A text field opens an on-screen keyboard**, OSD/OS's own, over the foot of the page (the top when the field is low). It comes as the field is reached, or with select on it.

- The arrows move the box and select types. **SHIFT** changes the letters and the signs, **DEL** deletes, and **SHOW** on a password shows it. A field for a phone number or a code gets the digits alone.
- **OK** goes to the form's next empty field, and from the last one sends the form.
- Back closes the keyboard and leaves the field as it is.
- Typing on a real keyboard closes it, and it stays away until an arrow is pressed.
- An [air mouse](https://github.com/mehmetraif/OSD-OS/wiki/Controls#the-mouse)'s OK types the key in the box after the arrows, wherever its pointer is. Move the pointer over a key, and OK types that one.

The on-screen keyboard is in Chromium, on Linux, FreeBSD and OpenBSD. Google Chrome takes no such addition, so there, and on a Mac, type with a keyboard, and choose the title from Prime Video's search yourself. A gamepad's buttons reach the browser where there is no desktop, as on the OSD/OS image.

## Coming back

| Do this | Remote, keyboard | Gamepad | What happens |
|---|---|---|---|
| Hold back for two seconds | Back, Esc | B (or Back) | OSD/OS closes the browser and returns to the tree where you were. |
| Press Home | A remote's Home | | The same, at once: the quickest way with a remote. |
| Close the browser | `Ctrl+W` (or `Alt+F4`) | | The same. |

Holding **OK** does nothing here: it is Back that is held. An [air mouse](https://github.com/mehmetraif/OSD-OS/wiki/Controls#the-mouse)'s Back closes the browser the same way, also where it is the mouse's right button. Some remotes send Home when their Back key is held: that closes the browser too. A key given to Back in Settings → Controls counts as back in the browser, unless it types a character. Backspace and Right Shift don't count as back while the browser is open. On a Mac, quit the browser (`⌘Q`), or hold back on a gamepad, which closes Chrome or Chromium as `⌘Q` does; Safari stays open until it is quit.

## Signing in and out

1. Settings → TV / Movie → **Netflix** (or **Prime Video**) → **Sign in**.
2. Read how to come back, and press select. The service's sign-in page opens full screen.
3. Sign in, on the [on-screen keyboard](https://github.com/mehmetraif/OSD-OS/wiki/Netflix-and-Prime-Video#in-the-browser) or a real one.
4. Come back by holding back, or with `Ctrl+W`.

- Each service keeps its sign-in in its own Chromium profile in the data folder: `netflix/browser` and `prime_video/browser`.
- **Sign Out** deletes that profile. It does nothing while the browser is open.
- On a Raspberry Pi the profiles are on the SD card, and whoever has the card has the sign-ins in them: sign out of both services before the card leaves the house.
- Without `wtype` (or on a Linux desktop), close the browser with `Ctrl+W` after signing in, or wait half a minute before holding back. Otherwise the sign-in may not be saved.

## Chromium, Widevine and cage

The browser is started by [scripts/web-player.sh](https://github.com/mehmetraif/OSD-OS/blob/main/scripts/web-player.sh):

```text
web-player.sh <service> <url> [letterbox|14:9|panscan|anamorphic]
web-player.sh --close <service>
```

- With a desktop (`WAYLAND_DISPLAY` or `DISPLAY` set), the browser opens over OSD/OS. Without one, it runs inside `cage`, which needs the user in the `video` and `input` groups.
- With no browser on the `PATH`, Linux's Flathub browsers are used: the launcher Flatpak exports for Google Chrome (`com.google.Chrome`), then for Chromium (`org.chromium.Chromium`), the user's installation (`~/.local/share/flatpak`) before the system's (`/var/lib/flatpak`). A Flatpak's sandbox sees nothing of the data folder, so the browser runs as `flatpak run --filesystem=<data folder>/<service> <app>`: its profile and the extension are there.
- On a Mac, Chrome's (or Chromium's) own program runs, rather than through `open`, so that holding back can close it: its process id is kept in `<service>/pid`.
- On an Arm board the browser tells the sites it is ChromeOS, which these players require, with its own version: asked of it once and kept in the data folder's `web-player-browser` until the browser changes. `OSDOS_WEB_PLAYER_UA` sets another user agent.
- **Scaling** enlarges the player's picture: 8/7 for 14:9, 4/3 for Pan & Scan, 4/3 taller for Anamorphic. Letterbox adds nothing. It doesn't apply on a Mac.
- The on-screen keyboard ([scripts/web-keyboard.js](https://github.com/mehmetraif/OSD-OS/blob/main/scripts/web-keyboard.js)), what opens a title from Prime Video's search ([scripts/web-title.js](https://github.com/mehmetraif/OSD-OS/blob/main/scripts/web-title.js)), what keeps the browser from asking **Leave site?** as a page is left or closed ([scripts/web-leave.js](https://github.com/mehmetraif/OSD-OS/blob/main/scripts/web-leave.js)) and Scaling are a small extension the script makes for each run. The browser opens a page of the extension's first, which goes on to the service. It also turns off what Chromium offers over a field (what was typed there before, keeping a password, a translation), as that takes the arrows from the keyboard.

## Settings

Settings → TV / Movie → **Netflix**, with keys under `modules.com.osdos.netflix`. **Prime Video** has the same settings, under `modules.com.osdos.prime_video`.

| Setting | Values | Default | What it does | Config key |
|---|---|---|---|---|
| Enabled | On, Off | Off | Shows the module on the main menu. | `enabled` |
| Sign In | SIGNED IN or SIGNED OUT | | Opens the service's sign-in page full screen. SIGNED IN while the browser keeps a profile for the service. | |
| Catalog Region | Australia (`AU`), Canada (`CA`), France (`FR`), Germany (`DE`), Italy (`IT`), Netherlands (`NL`), Spain (`ES`), Turkey (`TR`), UK (`GB`), USA (`US`) | The time zone's country, else USA | The country whose catalog to list. The code is saved. | `region` |
| Catalog Language | English, Turkish | English | The language of titles, genres and stories. | `catalog_language` |
| Scaling | Default, Letterbox, 14:9, Pan & Scan, Anamorphic | Default | How a 16:9 picture fills a 4:3 screen in the service's player. Default follows Settings → TV / Movie → Scaling. | `video_scaling` |
| Sign Out | Select | | Asks first, then forgets the sign-in: deletes the profile. Dimmed while signed out. | |

The app's **Info Screen** (`app.info_screen`), **Play at Startup** (`app.startup_favorite`) and **Scaling** (`app.video_scaling`) apply too ([Settings](https://github.com/mehmetraif/OSD-OS/wiki/Settings)).

## Files and config keys

In the data folder:

| File | What it is |
|---|---|
| `tmdb_api_key.txt` | The TMDB key, shared by both modules |
| `lists.json` | Recently Watched (`recent`) and Favorites (`favorites`), under `com.osdos.netflix` and `com.osdos.prime_video` |
| `netflix/browser/`, `prime_video/browser/` | Each service's Chromium profile, with its sign-in |
| `netflix/extension/`, `prime_video/extension/` | The on-screen keyboard, the title's opening and Scaling, rewritten for each run |
| `netflix/wayland`, `prime_video/wayland` | Where cage's socket is, while the browser is open |
| `netflix/pid`, `prime_video/pid` | On a Mac, the browser's process id, for holding back to close it |

A `config.json` fragment. Edit the file only while OSD/OS is closed.

```json
{
    "modules": {
        "com.osdos.netflix": {
            "enabled": true,
            "region": "GB",
            "catalog_language": "English",
            "video_scaling": "Default"
        },
        "com.osdos.prime_video": {
            "enabled": true,
            "region": "DE",
            "catalog_language": "English",
            "video_scaling": "Pan & Scan"
        }
    }
}
```

## Attribution

- This product uses the TMDB API but is not endorsed or certified by TMDB.
- Which service carries a title where comes from [JustWatch](https://www.justwatch.com), through TMDB.
- A title's page on each service is found through [Wikidata](https://www.wikidata.org).
- Netflix and Prime Video are their owners' services: OSD/OS only opens their websites.

See [Credits](https://github.com/mehmetraif/OSD-OS/wiki/Credits).

## Troubleshooting

| Message or symptom | What to do |
|---|---|
| **No TMDB API key: type one in Settings, in the module's TMDB Key.** | The row is empty, and the file is missing, empty, or in the wrong folder. See [The TMDB API key](https://github.com/mehmetraif/OSD-OS/wiki/Netflix-and-Prime-Video#the-tmdb-api-key). |
| **TMDB turned the API key down: check the TMDB Key in Settings.** | Check that the whole key or token is on one line, with nothing else on it. |
| **Could not reach TMDB: check the network.** | No answer from `api.themoviedb.org`. |
| **TMDB is busy: waiting a few seconds.** | TMDB asked for fewer requests. OSD/OS goes on by itself. |
| **TMDB is busy: try again in a minute.** | It asked for a longer pause, or went on asking. A search shows the titles it knows of; search again for the rest. |
| A folder is empty, or titles are missing. | Check Catalog Region. Only titles on the subscription are listed. |
| **Could not open Netflix: Chromium is not installed** (or **cage is not installed**) | `sudo apt install chromium libwidevinecdm0 cage wtype`. On SteamOS, Google Chrome from Flathub, in Discover. |
| **web-player.sh is missing from the app** | Reinstall OSD/OS. |
| **The browser closed with error N**, or **The browser did not start** | The browser's last lines under it say why. Without a desktop, the user running OSD/OS must be in the `video` and `input` groups. |
| The screen stays black after selecting a title. | The browser can take several seconds to start on a Pi. If it stays black, hold back, then check `dpkg -l chromium libwidevinecdm0`. `sudo journalctl -u osdos -f` shows the app's log. |
| **Widevine could not be downloaded: …**, on a PC | The download failed at both of Google's addresses, for the reason given. Check the network and open it again. **OPEN ANYWAY** opens the service without Widevine: you can sign in and browse, and its videos may not play. |
| The service says it can't play protected content. | On a Raspberry Pi, install Widevine (`sudo apt install libwidevinecdm0`). If you set `OSDOS_WEB_PLAYER_UA`, unset it. |
| Signed out again after closing the browser. | See [Signing in and out](https://github.com/mehmetraif/OSD-OS/wiki/Netflix-and-Prime-Video#signing-in-and-out). |
| Holding back does nothing. | Hold Back or Esc (B on a gamepad), not OK or Backspace, for the full two seconds. A remote's Home closes the browser as well. If the browser asks **Leave site?**, press OK. |
| No on-screen keyboard on a field. | Press an arrow, then select on the field. Google Chrome has none: type with a keyboard, or install Chromium. |
| No sound. | The browser plays through the card set in Settings → Sound → Audio Output ([Audio Output](https://github.com/mehmetraif/OSD-OS/wiki/Audio-Output)). |

More in [Troubleshooting](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting).

## See also

[YouTube](https://github.com/mehmetraif/OSD-OS/wiki/YouTube), [The OSD/OS image](https://github.com/mehmetraif/OSD-OS/wiki/The-OSD-OS-Image), [Scripts](https://github.com/mehmetraif/OSD-OS/wiki/Scripts), [Using OSD/OS](https://github.com/mehmetraif/OSD-OS/wiki/Using-OSD-OS), [Controls](https://github.com/mehmetraif/OSD-OS/wiki/Controls), [Credits](https://github.com/mehmetraif/OSD-OS/wiki/Credits)
