# Fooyin Remote Control Plugin

Headless fooyin plugin exposing playback control over HTTP REST + WebSocket and OSC (in/out).

## Web UI

`GET /` serves a self-contained control page (transport buttons, seek bar, volume,
live updates over WebSocket). Open `http://<host>:8901/` in a browser.

## HTTP API (default port `8901`)

All endpoints send `Access-Control-Allow-Origin: *` and answer `OPTIONS` preflights.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/status` | `{state, position_ms, seekable, volume, playmode, playlist, track{...}}` |
| GET | `/api/current` | Current track metadata |
| GET | `/api/playlists` | All playlists `{name, index, tracks, active}` |
| GET | `/api/library/search?q=&limit=` | Library search (title/artist/album/path, max 500) |
| GET/POST | `/api/player/<cmd>` | Commands below, args via query string or JSON body |
| POST | `/api/command` | `{"cmd":"seek","args":{"ms":1000}}` or flat `{"cmd":"seek","ms":1000}` |

### Commands

| Command | Args | Notes |
|---------|------|-------|
| `play` `pause` `playpause` `stop` | — | |
| `next` `prev` `random` `nextalbum` `prevalbum` | — | |
| `volumeup` `volumedown` `mute` | — | ±5% / 0.0 |
| `seek` | `ms` ≥ 0 | Absolute position |
| `seekforward` `seekbackward` | `ms` (default 10000) | Relative seek |
| `volume` | `value` 0.0–1.0 | |
| `playmode` | `mode` | `default`, `repeatplaylist`/`repeat`, `repeatalbum`, `repeattrack`, `shufflealbums`, `shuffletracks`/`shuffle`, `random` |
| `playplaylist` | `name` | Switch active playlist and start playback |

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

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/home/dewi/newhome/fooyin-dev
cmake --build build
cp build/fyplugin_remotecontrolplugin.so ~/.local/lib/fooyin/plugins/
patchelf --set-rpath '/home/dewi/newhome/fooyin-dev/lib/fooyin:/app/lib/fooyin' \
    ~/.local/lib/fooyin/plugins/fyplugin_remotecontrolplugin.so
```

oscpack (MIT) is vendored under `third_party/oscpack`.
