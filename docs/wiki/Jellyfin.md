# Jellyfin

The Jellyfin module plays films, series and home videos from a [Jellyfin](https://jellyfin.org) server. You sign in with **Quick Connect**: OSD/OS shows a code and you approve it on a device already signed in to Jellyfin. The [Emby](https://github.com/mehmetraif/OSD-OS/wiki/Emby) module is its twin.

<table>
<tr><th width="50%">Jellyfin</th><th width="50%">Add to Playlist</th></tr>
<tr><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/jellyfin.png" width="100%" alt="Jellyfin: Connect to Server, with the Server Address field and the Quick Connect button" /></td><td><img src="https://raw.githubusercontent.com/mehmetraif/OSD-OS/main/docs/screenshots/add-to-playlist.png" width="100%" alt="Add to playlist? The playlists first, then a line and New Online Playlist, New Offline Playlist below it" /></td></tr>
</table>

## What you need

- A Jellyfin server the device can reach, and its address with the port, such as `http://192.168.1.20:8096`. Jellyfin's usual ports are 8096 (HTTP) and 8920 (HTTPS).
- **Quick Connect** turned on in the server's dashboard.
- A phone, tablet or computer signed in to Jellyfin as the user OSD/OS should play as.
- No keyboard: select on the address field opens the on-screen keyboard. A USB or Bluetooth keyboard works too.

## Turning it on

**Settings → TV / Movie → Jellyfin → Enabled**. Jellyfin then appears on the main menu. Its other settings show once you have signed in.

## Signing in with Quick Connect

1. Open **Jellyfin** from the main menu. **Connect to Server** has a **Server Address** field and a **Quick Connect** button.
2. ▲ ▼ go between the field and the button, round the ends. Select on the field opens the on-screen keyboard. Enter the server's address with its port, as `http://192.168.1.20:8096`. OK goes on to **Quick Connect**.
3. Select on **Quick Connect**. The code fills the screen, with **Enter the above code at:** and an address ending `/web/#quickconnect`.
4. On your other device, open that address, enter the code and authorize it.
5. The screen reads **Approved** and the libraries open.

Back on the code screen cancels. OSD/OS appears in the server's list of devices as **OSD/OS**; removing it there signs OSD/OS out.

| Message | What it means |
|---|---|
| **Please enter the server's address** | The Server Address field is empty |
| **CONNECTION FAILED: …** | Nothing answered at that address: a typing slip, a missing `http://` or port, or the server is off or on another network |
| **QUICK CONNECT NOT ENABLED ON SERVER** | Quick Connect is off: turn it on in the Jellyfin dashboard |
| **SERVER ERROR (HTTP …)** | Something at that address answered with an error of that status: often another web server (404), or a proxy whose Jellyfin isn't running (502, 503) |
| **INVALID RESPONSE FROM SERVER** | Something answered, but not a Jellyfin server |
| **CODE EXPIRED** | Two minutes passed without approval; a connection lost meanwhile is tried again until then. Select (`[ENTER]:TRY AGAIN`) asks the server for a new code there; back returns to the first screen |
| **CODE EXPIRED — RETRY** | The server no longer knows the code. Back for a new one |
| **AUTH FAILED (HTTP …)**, **AUTH FAILED: …** or **INVALID AUTH RESPONSE**, after **Approved** | The sign-in failed after approval: the server refused it with that status, didn't answer, or answered something else. Go back and start again |

### Sign in without a keyboard

Type the server's address in Settings → TV / Movie → **JELLYFIN** → **Server Address**. It can also go in `config.json` in the data folder (`~/.local/share/OSD-OS/` on Linux and the image, `~/Library/Application Support/OSD-OS/` on a Mac), with OSD/OS stopped:

```json
{
    "modules": {
        "com.osdos.jellyfin": {
            "enabled": true,
            "server_url": "http://192.168.1.20:8096"
        }
    }
}
```

- Merge it into the `modules` part of the file you have.
- **Connect to Server** then opens with the address filled in, and select starts Quick Connect. An address typed there is kept too, until OSD/OS quits, whether or not it signed in.
- On the image: `sudo systemctl stop osdos` before editing, `sudo systemctl start osdos` after.
- Check the file with `python3 -m json.tool ~/.local/share/OSD-OS/config.json`. A file that isn't valid JSON is read as empty.

## The home screen

| Row | Shown when | What it opens |
|---|---|---|
| **Continue Watching** | You have something part-watched | Up to 20 part-watched films and episodes |
| **Next Up** | A series has a next episode for you | Up to 20 next episodes, one per series |
| Each library | It is a Movies, Shows, Home Videos or Collections library, and ON in **Settings → TV / Movie → Jellyfin → Libraries** | The library ([below](#browsing)) |

Music, book, photo and mixed-content libraries are left out. Back leaves Jellyfin.

## Browsing

An episode reads `SHOW S1E2: TITLE`, anything else `TITLE (YEAR)`. An empty list reads **NO ITEMS FOUND**.

| Library | How it is listed |
|---|---|
| Movies | Every film, A to Z by the server's sort name, with the letter panel |
| Shows | Every series, A to Z, with the letter panel |
| Home Videos | Its folders and videos one level at a time, A to Z with the letter panel. Photos and audio are left out |
| Collections | Every collection, A to Z, with the letter panel |

A collection opens on the kinds it holds (**MOVIES**, **SERIES**, **EPISODES**, **COLLECTIONS**), each listed oldest first. A collection of one kind opens its list straight away.

### Browsing by letter

The A-to-Z lists have a column of letters to the right:

- ► moves to the letters (the hint bar shows `[►]:BROWSE`);
- ▲ ▼ jump from letter to letter, the list following;
- select, ◄ or back return to the list.

Titles that don't start with a letter are under `#`.

## Series and seasons

A series' page has **PLAY ►** (**RSUM ►** with a resume point) and its **Seasons**. A season's page has the same button and its **Episodes**.

| PLAY on | Opens the page of |
|---|---|
| A series | The episode Jellyfin's Next Up gives; for a series never started, the first episode of season 1 |
| A season | Its part-watched episode; failing that, its first unwatched one; failing that, its first |

## An item's page

The page shows **PLAY ►** (**RSUM ►** with a resume point), the name, year, running time and overview, then under **Playback Settings:**

| Row | What it does |
|---|---|
| **Audio** | ◄ ► choose the audio track, when the file has more than one |
| **Subtitles** | ◄ ► choose a subtitle track, or **Off** (shown when the file has subtitles) |

- Select on PLAY plays. Back cancels the loading screen.
- ► on PLAY puts the video on a playlist ([below](#putting-a-video-on-a-playlist)); the hint bar shows `[►]:PLAYLIST`.
- The tracks start as your Jellyfin user's language preferences and subtitle mode say. An audio track or subtitles you change lead over the preference on the pages opened after it, until you sign out or restart. A title without the preferred language changes nothing: the next one that has it opens on it again.

## Playing

### Direct Play and transcoding

**Settings → TV / Movie → Jellyfin → Video Quality**:

| Video Quality | What happens |
|---|---|
| **Direct Play** (the default) | The file is streamed as it is. A file the server can't send directly, or mpv can't play, comes as a transcode |
| **1080p** | A transcode, at most 1080 lines and 10 Mbps |
| **720p** | A transcode, at most 720 lines and 6 Mbps |
| **576p** | A transcode, at most 576 lines (a PAL CRT's) and 4.5 Mbps |
| **480p** | A transcode, at most 480 lines (an NTSC CRT's) and 4 Mbps |

A transcode carries the audio track you chose, with the subtitle you chose burned in.

### Resume, Continue Watching and Next Up

Resume points are the server's, shared with every Jellyfin app.

- **Resume Playback: Ask** (the default): a video with a resume point asks **Resume playback?** `Resume from 0:30` / `Start from the beginning`.
- **Resume Playback: Always**: it carries on without asking.
- **Resume Playback: Never**: it starts from the beginning without asking.

### Autoplay Next Episode

With **Autoplay Next Episode** on, an episode that plays to its end is followed by the next one of the series, across seasons, with the same audio and subtitle languages. An episode without one of them plays its first audio track, or no subtitles, and the one after it has them again. It starts from its beginning, even with a resume point of its own, which stays if you leave before its picture comes. With no next episode, the player returns to the page.

### Tracks during playback

▲ or ▼ during a video opens the deck's menu: the position bar, **AUDIO**, **SUBTITLE**, **CROP** and **STOP** ([Playback and mpv](https://github.com/mehmetraif/OSD-OS/wiki/Playback-and-mpv)).

- **Direct Play:** **AUDIO** and **SUBTITLE** step through the file's tracks.
- **A transcode:** each press restarts the stream where it was, with the next track. Subtitles step through to Off; audio has no Off.

### Intro Skip and Credit Skip

The settings use the intro and credits segments the server marks in an episode. They need the Jellyfin Intro Skipper plugin, and show only when the server offers media segments.

| Setting | What happens when an intro or credits segment starts |
|---|---|
| **Off** (the default) | Nothing |
| **Auto** | It is skipped, once per episode |
| **Button** | The deck's menu opens with **SKIP** under the cursor: select skips, or let it play. ▲ or ▼ brings the menu back while the segment lasts |

### With Transparent Background

With **Settings → TV / Movie → Transparent Background** on, back during a video returns to Jellyfin's menus while the picture plays on behind them. A transcode may end soon after. Choose the video again to play it full screen, from its resume point.

## Putting a video on a playlist

With the [Playlists](https://github.com/mehmetraif/OSD-OS/wiki/Playlists) module on, ► on **PLAY** asks **Add to playlist?**: your playlists (an offline one marked `(Offline)`), then **New Online Playlist** and **New Offline Playlist**.

- The window answers **Added to …** (and **It downloads in the background, once** for an offline list) or **Already on …**.
- A series or season can't go on as a whole: add its episodes, or use the Playlists module's **Add Videos**.
- A playlist always uses the original file: streamed on an **online** list, downloaded once on an **offline** one.
- A user without the right to download shows **Not Allowed**.
- A playlist reports nothing to the server: resume points and watched marks stay as they were.

## Settings

Settings → TV / Movie → Jellyfin. Until you have signed in, every row but Enabled, Sign In, Server Address and Scaling is dimmed, its help line saying **Sign in first (SIGN IN above)**.

| Setting | Values | Default | What it does | Config key |
|---|---|---|---|---|
| Enabled | ON, OFF | OFF | Shows Jellyfin on the main menu | `enabled` |
| Sign In | the user signed in as, or SIGNED OUT | | Opens Jellyfin: its sign-in while signed out, else its libraries | |
| Server Address | the server's address, typed on the on-screen keyboard | | Where the sign-in looks for the server | `server_url` |
| Server Certificate | Remembered, Any | Remembered | For a server at an `https` address: only the certificate it showed first, or whatever is shown ([below](#how-the-sign-in-is-stored)) | `server_certificate` |
| Libraries | each library, ON or OFF | all ON | Which libraries the home screen lists | `libraries` |
| Video Quality | Direct Play, 1080p, 720p, 576p, 480p | Direct Play | Direct Play, or a transcode capped at that size (576p a PAL CRT's, 480p an NTSC CRT's) | `video_quality` |
| Resume Playback | Ask, Always, Never | Ask | Whether a video with a resume point asks, carries on, or starts from the beginning | `resume_playback` |
| Autoplay Next Episode | ON, OFF | OFF | Plays the series' next episode when one ends | `autoplay_next_episode` |
| Intro Skip | Off, Auto, Button | Off | What happens at an intro segment | `intro_skip` |
| Credit Skip | Off, Auto, Button | Off | What happens at a credits segment | `outro_skip` |
| Scaling | Default, Letterbox, 14:9, Pan & Scan, Anamorphic | Default | How 16:9 fills the 4:3 screen in Jellyfin; Default follows Settings → TV / Movie → Scaling | `video_scaling` |
| Sign Out | (an action) | | Asks first, then revokes the token on the server and forgets it here. Dimmed while signed out | |

### How the values are saved

The keys sit under `modules.com.osdos.jellyfin`, nested as in the fragment [above](#sign-in-without-a-keyboard). See [Configuration Files](https://github.com/mehmetraif/OSD-OS/wiki/Configuration-Files).

| Key | Saved as |
|---|---|
| `enabled`, `autoplay_next_episode` | `true` or `false` |
| `libraries` | an object of `"<library id>": true` or `false`; a library left out counts as ON |
| `video_quality` | `"auto"` (Direct Play), `"480p"`, `"576p"`, `"720p"` or `"1080p"` |
| `resume_playback` | `"ask"`, `"always"` or `"never"` |
| `intro_skip`, `outro_skip` | `"Off"`, `"Auto"` or `"Button"` |
| `video_scaling` | the option's name, such as `"Pan & Scan"` |
| `server_url` | the server address: Settings → TV / Movie → JELLYFIN → Server Address, and the sign-in screen |
| `server_certificate` | `"Remembered"` or `"Any"` |

## How the sign-in is stored

`jellyfin_auth.json` in the data folder, readable by your user only (mode 600), holds the server's address, the access token and the user.

- Your password is never asked for.
- **Sign Out** deletes the file.
- **A server's certificate.** One at an `https` address is known by the certificate it showed first: a self-signed one, or one the system can't check, is taken at the sign-in and kept in `server_certificates.json` in the data folder, and no other is taken after it, so no other machine on the network can pose as your server. An expired one isn't taken.
- **When it changes** (made anew, the server moved), OSD/OS says **The server's certificate has changed**: if that is right, sign out and in again. The sign-in asks for a second try before it takes another certificate than the one it knows.
- **Server Certificate** → **Any** takes whatever is shown, for a server behind a proxy that changes its certificate often. Then another machine on the network can pose as it.
- **While a video plays**, mpv checks the certificate too, on the image, Linux and the BSDs: one the system vouches for, or a self-signed one made out to the address you typed. Any other, and mpv on Windows and on a Mac, plays unchecked; so does a playlist's online list.

## Troubleshooting

Sign-in messages are listed [above](#signing-in-with-quick-connect).

| Problem | What to do |
|---|---|
| **CONNECTION FAILED: …** | Check the address has `http://` or `https://` and the port. From the device, `curl http://192.168.1.20:8096/System/Info/Public` (with your address) should answer with the server's name |
| Back on the sign-in screen by itself | The device was removed in the dashboard. Sign in again |
| The home screen stays on **LOADING...** | The server didn't answer (the log has `LOAD LIBRARIES FAILED`), or no library is ON in Settings → TV / Movie → Jellyfin → Libraries |
| **Can't load it**, **Can't load the show** or **Can't load the season** | The server didn't send the page, for the reason under it (a server restarting, the network gone). Select asks again, back leaves |
| No Continue Watching or Next Up | They show only when they have something |
| No Intro Skip or Credit Skip rows | The server has no media segments (install the Intro Skipper plugin), or you aren't signed in |
| A video stutters | Choose 576p or 480p in Video Quality |
| Changing subtitles restarts the video | It is a transcode; Direct Play switches without a restart |
| Offline playlist says **Not Allowed** | An administrator must allow your Jellyfin user to download media. Then **Retry Downloads** on the playlist's page |

Logs: `journalctl -u osdos -b | grep -i jellyfin`. mpv's log is `/tmp/runtime-pi/osdos-mpv.log` on the image ([elsewhere](https://github.com/mehmetraif/OSD-OS/wiki/Configuration-Files#logs-and-temporary-files)). See [Troubleshooting](https://github.com/mehmetraif/OSD-OS/wiki/Troubleshooting).

## See also

[Emby](https://github.com/mehmetraif/OSD-OS/wiki/Emby), [Plex](https://github.com/mehmetraif/OSD-OS/wiki/Plex), [Playlists](https://github.com/mehmetraif/OSD-OS/wiki/Playlists), [Playback and mpv](https://github.com/mehmetraif/OSD-OS/wiki/Playback-and-mpv), [Settings](https://github.com/mehmetraif/OSD-OS/wiki/Settings), [Modules](https://github.com/mehmetraif/OSD-OS/wiki/Modules)
