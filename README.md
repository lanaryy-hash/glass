# Glass

A light, very customizable music player for **Windows 10/11** and **macOS 12+**.
Your Spotify, Apple Music, SoundCloud and YouTube libraries plus your own files, in one place — with 0 % CPU when idle.

**Need help, or have a feature idea?** Join the Discord: [discord.gg/urb](https://discord.gg/urb)

## Download

Get `Glass-windows.zip` or `Glass-mac.zip` from the [releases page](https://github.com/lanaryy-hash/glass/releases).
Installed copies update themselves: an **Update available** button appears in the title bar.

- **Windows:** unzip and run `Glass.exe`. No Visual C++ install needed; on Windows "N" editions, add Microsoft's *Media Feature Pack* first.
- **Mac:** unzip, drag Glass to Applications, then once in Terminal: `xattr -cr /Applications/Glass.app` (the app is not signed by Apple).
  Data lives in `~/Library/Application Support/Glass`.

## Where the sound comes from

| Source | Sound |
| --- | --- |
| Spotify tracks | The official Spotify Web Player, hidden inside Glass (real versions, Premium). With **Spotify Free**, tick *Spotify Free: use Spotify's web player* in Settings > Accounts and sign in once (no Client ID needed): Glass plays through Spotify's own web player, hidden (Spotify's ads play as usual); until then the sound comes from YouTube. Connect once in Settings > Accounts: create an app on developer.spotify.com and tick *Web API* and *Web Playback SDK*. |
| Apple Music | The official music.apple.com player, hidden inside Glass (subscription needed for full songs). Without an account, paste a playlist or album link: the sound then comes from YouTube. |
| SoundCloud | Directly from SoundCloud (no account; Go+ tracks only give the 30 s preview). |
| YouTube / YouTube Music | Playlists, videos, albums and channels, through [yt-dlp](https://github.com/yt-dlp/yt-dlp) (installed automatically). |
| Your files | mp3, flac, m4a, wav, ogg… played directly. |

In **Auto** mode Glass uses the official player when it can and falls back to YouTube otherwise. **YouTube only** mode is lighter (no hidden web player) but can pick another version of a song.

## Features

- **Home** — shortcuts to your playlists, recently played songs, *On this day* (what you played a year, a month or a week ago), your artists (with photos) and mixes.
- **Library** — pin, rename, change covers, duplicate; drag songs onto playlists; sort by any column.
- **Add a link** (+ button) — Spotify, Apple Music, SoundCloud or YouTube playlists, albums, songs and profiles.
- **Search** (Ctrl+F) — your lists plus the Spotify catalog (or Apple Music when Spotify is not connected), with artist pages. Artist and song suggestions (with photos) while you type, and your recent searches.
- **Quick search** (Ctrl+K) — a bar in the middle of the screen: type a few letters to play a song, open a playlist or an artist, change theme or jump to a setting, all from the keyboard.
- **New releases** — on Home, the latest albums and singles of your artists, with a notification when one of them releases something.
- **Back / forward** — arrows at the top, mouse side buttons or Alt+arrows; each page keeps its scroll position.
- **Smart shuffle** — click the shuffle button twice: every 3 songs, Glass slips in one in the same style that isn't in your playlist (the playlist itself doesn't change). Shuffle stays on after you close Glass.
- **Custom radios** — the RADIO section (+): from a song, an artist and/or a style. Or right-click a song or a playlist > *Start radio*. Radios never end: new songs are added before the last one. Songs are picked with Deezer's public catalog and played on Spotify (or Apple Music) when found.
- **Copy to Spotify** — right-click any playlist (YouTube, SoundCloud, Glass…) to recreate it on your Spotify account.
- **Stats and Wrapped** — top artists, songs, genre, listening streak, biggest day, new artists, listening hours. *Your Wrapped*: a full-screen animated story of your year, with your songs playing along.
- **Listening calendar** — in Stats, one square per day over the last year, brighter when you listened a lot; click a day to see (and play) its songs.
- **Right-click a song** — in a list, the queue or the player bar: favorites, playlists, queue, radio, share card, or copy its title, artist or Spotify link.
- **Share cards** — right-click a song > *Share card*, or *Share* at the end of the Wrapped: an image in your theme colors, copied to the clipboard and saved in Pictures/Glass.
- **Lyrics** (Ctrl+L) — synced lyrics from Spotify, then LRCLIB, then the shared [glass-lyrics](https://github.com/lanaryy-hash/glass-lyrics) database. A local AI (whisper.cpp) aligns lyrics to the actual audio and writes missing ones.
- **Lyrics animations** — the sung line can be a karaoke fill, a typewriter, a wave, a glitch, neon or letters rising into place (Settings > Lyrics, with a live preview). The same effect is used in the window, the mini player, the desktop lyrics and OBS. **Translation**: each line translated underneath, in the language you pick.
- **For you** — on Home, a new playlist every day: songs like your top artists of the month that you've never played.
- **Visualizer backgrounds** — Settings > Background > *Visualizer*: circles, waves or particles dancing to the music (to the real sound on Windows).
- **Desktop stats** (Windows) — a card on your desktop with your minutes listened today, top artist of the day and listening streak.
- **Desktop lyrics** (Windows) — the line being sung, big on your own wallpaper (Glass leaves it alone, even if it's animated) or on a Glass background, with the next one below: position, size, colors (theme or album) and animation of your choice. Or the full-screen look: the big cover on the left, all the lyrics on the right.
- **Games** (Windows) — Settings > Desktop & games: the animated wallpaper and the desktop lyrics stop while a game is in full screen (Discord and browsers don't count), and an optional overlay shows the song and the line being sung over a borderless game (the mouse goes through it).
- **OBS overlay** — Settings > Discord & friends: the song, its cover and the animated lyrics on your stream or your videos, on a transparent background. In OBS, add a *Browser* source, tick *Local file* and choose `glass-obs.html`.
- **Listen together** — start a session (Settings > Discord & friends) and give your code: a friend's Glass plays the same song at the same moment (through the free ntfy.sh relay).
- **Duplicates** — a button on each playlist shows the songs that are in it twice; one click keeps one of each in your own playlists.
- **Global shortcuts** (Windows) — your own key combos for play/pause, next, previous, like and the mini player, even when Glass is in the background.
- **Mini player** (Ctrl+M) — blurred cover background, karaoke lyrics, mouse wheel for volume.
- **Themes** — 18 built-in themes (including Evangelion and Code Geass with real wallpapers), animated backgrounds and particles, neon glow, accent color from the cover. Save your own themes and share them as `.glasstheme` files, or publish them in the **community gallery** (Settings > Themes > Community themes / Share my theme).
- **ASCII art backgrounds** — Settings > Background > *ASCII art*: 21 animated styles by theme — Music (Cover: your song's cover drawn in characters, Equalizer), Space (Saturn, Galaxy, Black hole, Starfield), Japanese (Fuji, Neo Tokyo, Lanterns), Futuristic (Synthwave, Hyperspace, Globe, Tunnel, Rain), Nature (Storm, Fire, Ocean, Aurora), Special (DNA, the spinning Donut, Plasma). On Windows they react to the music your PC plays (pulse on the bass, faster when it's loud; the Equalizer shows the real spectrum). Pick the characters (ASCII, Katakana, Binary, Blocks), the color (including *Album colors*: the two main colors of the cover), size, speed and intensity. Shown behind the lyrics in full screen. On Windows, any Glass background (these ones, Neon, Aurora, Halloween, the anime wallpapers...) can also be your **desktop wallpaper**, animated, behind your icons.
- **Covers** — right-click a song or playlist > *Change cover*, with a search on [COV](https://covers.musichoarders.xyz).
- **Logo** — Settings > Appearance: pick one of the Glass logos or your own image.
- **Discord** — "Listening to" status on your profile, with a *Get Glass* button and, if you turn it on, the lyrics line being sung. When the sound comes from Spotify, Discord shows Spotify; Settings > Discord & friends > *Glass instead of Spotify* shows Glass (also turn off the Spotify status in Discord > Settings > Connected apps). Works with several Discord apps open at once.
- **Notifications** — on song change (when Glass isn't in front), with the cover; on Windows also Previous / Pause / Next buttons. Song and cover in the Windows media overlay.
- **Vinyl mode** — in full screen, the cover becomes a spinning record with a tonearm that follows the song; the record is swapped on each new song.
- **Day and night themes** — Settings > Themes: one theme for the day, another for the night, switched at the hours you choose.
- **Undo** (Ctrl+Z) — brings back a removed song, a deleted playlist, a cleared queue or a deleted theme.
- **Full backup** — Settings > System: one file with your settings, playlists, themes, lyrics and listening history, to get everything back on another computer (accounts and music files not included).
- **More** — crossfade, radio when a list ends, sleep timer, playback speed, queue, offline downloads, media keys, previous / pause / next buttons under the taskbar preview (Windows), tray icon, start with Windows.

Shortcuts: Space, Ctrl+arrows, Ctrl+K (quick search), Ctrl+Z (undo), Ctrl+F, Ctrl+L, Ctrl+Q (queue), Ctrl+M (mini player), Alt+arrows (back / forward). On Mac use Cmd.

## Performance

Glass only redraws when something changes: 0 % CPU when idle. Glass itself uses about 60–80 MB of RAM; with the hidden Spotify web player (kept in low-memory mode) the total was about 240 MB in our measurements on Windows. Animated backgrounds and particles cost about 3 % of one core while Glass is visible.

## Building from source

Windows: Visual Studio 2022+, CMake and Rust, then run `build.bat` (it builds the Rust engine and the app; the result is `build\Release\Glass.exe`).
Every push to `main` builds Windows and Mac versions with GitHub Actions and publishes a release.

Code layout: `main.cpp` (shared UI, playback, lyrics) · `win.cpp` (Windows) · `mac.mm` (Mac) · `platform.h` (glue) · `engine/` (Rust engine: Spotify library, lyrics, Web API).
The app icon is generated by `node assets/make_logo.js`.

## If it crashes

Send the `crash.txt` file from the Glass folder.
