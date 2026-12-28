# Fooyin Remote Control Plugin

Headless fooyin plugin exposing playback control over HTTP REST + WebSocket and OSC (in/out).

![Library browser](docs/screenshot-library.png)

## Web UI

`GET /` serves a self-contained control page. Open `http://<host>:8901/` in a browser.

- **Transport bar**: cover art, live position/seek, volume, shuffle — all updated
  in real time over WebSocket
- **Playlist tab**: per-playlist track list (infinite scroll, paginated by 200),
  click a track to play it, the playing track is highlighted

![Playlist tab](docs/screenshot-playlist.png)
- **Bibliothèque tab**: miller-columns library browser (artists → albums → tracks)
  with an artist filter; clicking a track plays its album (see `playalbum` above),
  `+file` enqueues the album to the selected playlist instead
- **Recherche tab**: debounced library search, click a result to play its album,
  `+file` enqueues just that track

## HTTP API (default port `8901`)

All endpoints send `Access-Control-Allow-Origin: *` and answer `OPTIONS` preflights.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/status` | `{state, position_ms, seekable, volume, playmode, playlist, track{...}}` |
| GET | `/api/current` | Current track metadata |
| GET | `/api/playlists` | All playlists `{name, index, tracks, active}` |
| GET | `/api/playlist/tracks?playlist=&offset=&limit=` | Paginated playlist tracks (empty playlist = active, limit max 1000). Each entry carries `index` and a `playing` flag |
| GET | `/api/library/search?q=&limit=` | Library search (title/artist/album/path, max 500) |
| GET | `/api/library/artists` | Distinct library artists with album counts |
| GET | `/api/library/albums?artist=` | Albums of an artist with year/track counts |
| GET | `/api/library/tracks?artist=&album=` | Tracks of one album, ordered by disc/track number |
| GET | `/api/artwork?path=` | Cover image bytes for a track path (embedded first, then cover/front/folder image files next to the track) |
| GET | `/api/artwork/current` | Cover image of the current track (404 when none) |
| GET/POST | `/api/player/<cmd>` | Commands below, args via query string or JSON body |
| POST | `/api/command` | `{"cmd":"seek","args":{"ms":1000}}` or flat `{"cmd":"seek","ms":1000}` |

### Commands

| Command | Args | Notes |
|---------|------|-------|
| `play` `pause` `playpause` `stop` | — | |
| `next` `prev` `random` `nextalbum` `prevalbum` | — | |
| `volumeup` `volumedown` `mute` | — | ±5% / toggle (mute remembers the previous level; use `volume 0` for a hard zero) |
| `seek` | `ms` ≥ 0 | Absolute position |
| `seekforward` `seekbackward` | `ms` (default 10000) | Relative seek |
| `volume` | `value` 0.0–1.0 | |
| `playmode` | `mode` | `default`, `repeatplaylist`/`repeat`, `repeatalbum`, `repeattrack`, `shufflealbums`, `shuffletracks`/`shuffle`, `random` |
| `playplaylist` | `name` | Switch active playlist and start playback |
| `playindex` | `playlist`, `index` | Play the track at `index` in a playlist (empty playlist = active) |
| `playalbum` | `artist`, `album`, `path` | Album-context playback, see below |
| `playlistcreate` | `name` | Create a playlist |
| `playlistdelete` | `name` | Delete a playlist |
| `playlistrename` | `from`, `to` | Rename a playlist |
| `playlistadd` | `playlist`, `path` or `paths` | Append library tracks (matched by filepath) to a playlist |
| `playlistremove` | `playlist`, `index` or `indexes` | Remove tracks from a playlist |
| `playlistclear` | `playlist` | Remove all tracks from a playlist |

### Album-context playback (`playalbum` and the web UI)

fooyin playback is playlist-centric — library content can only play inside a
playlist. `playalbum` therefore maintains a dedicated **`Remote`** playlist:
created on first use, its content is replaced by the album's tracks on every
call, it becomes the active playlist, and playback starts at the track given by
`path` (or the first track). This is what the web UI uses when you click a
track in the library browser or the search results. Use `playlistadd` instead
when you want to enqueue without disturbing the active playlist.

## WebSocket (`/ws`)

Server pushes `{"event":...,"data":{...}}` frames: `hello` (full status snapshot on
connect), `state`, `track`, `position`, `volume`. Clients may send
`{"cmd":"...","args":{...}}` or a bare command string.

## OSC (UDP in `7710`, out `7720` to `127.0.0.1`)

Inbound — plain messages and bundles (nested bundles supported):

```
/fooyin/play /pause /playpause /stop /next /prev /random
/fooyin/nextalbum /prevalbum /mute /volumeup /volumedown
/fooyin/seek         <ms:int|float>
/fooyin/seekforward  <ms>      /fooyin/seekbackward <ms>
/fooyin/volume       <0.0-1.0>
/fooyin/playmode     <name:string>     e.g. "shuffletracks"
/fooyin/playplaylist <name:string>
/fooyin/status   → replies a bundle (state+track+position+volume) to the sender
```

Outbound events: `/fooyin/state`, `/fooyin/track`, `/fooyin/position`, `/fooyin/volume`.

## Settings (`RemoteControl/*`)

| Key | Default | Notes |
|-----|---------|-------|
| `HttpEnabled` | true | |
| `HttpPort` | 8901 | |
| `HttpBind` | `0.0.0.0` | Set `127.0.0.1` to restrict to localhost |
| `OscInEnabled` / `OscInPort` | true / 7710 | |
| `OscOutEnabled` / `OscOutHost` / `OscOutPort` | false / 127.0.0.1 / 7720 | |

Settings are read at plugin load — restart fooyin after changing them.

## Build

**ABI note**: fooyin 0.16.x requires plugin IID `org.fooyin.fooyin.plugin/2`.
The plugin picks the IID up from the SDK headers (`FOOYIN_PLUGIN_IID`), so it
must be compiled against headers matching the target fooyin — a binary built
against 0.12.x headers is rejected by 0.16.x at load time.

```bash
./scripts/build.sh --install
```

The script builds against the exact-commit SDK in `$FOOYIN_SDK` (default
`/home/dewi/newhome/fooyin-0.16.2-dev`, built from fooyin commit `400c61be7`)
and installs to `~/.local/lib/fooyin/plugins/` with the RUNPATH retargeted to
the package runtime (`/usr/lib/fooyin`).

Manual equivalent:

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/home/dewi/newhome/fooyin-0.16.2-dev
cmake --build build
cp build/fyplugin_remotecontrolplugin.so ~/.local/lib/fooyin/plugins/
patchelf --set-rpath '/usr/lib/fooyin' \
    ~/.local/lib/fooyin/plugins/fyplugin_remotecontrolplugin.so
```

## Debugging

Plugin logs use the Qt logging category `fy.remotecontrol` (info level by
default). For verbose output:

```bash
QT_LOGGING_RULES='fy.remotecontrol.debug=true' fooyin
```

## Notes & limitations

- HTTP request bodies must use `Content-Length` — chunked transfer encoding is
  not supported (fine for curl/fetch with small JSON bodies).
- HTTP connections idle for more than 30 s are closed; WebSocket peers are not
  affected.
- WebSocket messages are capped (1 MiB per frame, 4 MiB per reassembled
  message); oversized peers are dropped.
- There is no authentication. Anyone who can reach the HTTP port can control
  playback and read library metadata (including file paths). Bind to
  `127.0.0.1` (`RemoteControl/HttpBind`) or firewall the port if the machine is
  not on a trusted network.

oscpack (MIT) is vendored under `third_party/oscpack`.
