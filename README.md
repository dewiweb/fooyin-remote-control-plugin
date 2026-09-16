# Fooyin Remote Control Plugin

Headless fooyin plugin exposing playback control over HTTP REST + WebSocket and OSC (in/out).

## HTTP API (default port `8901`)

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/status` | `{state, position_ms, seekable, volume, track{...}}` |
| GET | `/api/current` | Current track metadata |
| POST | `/api/player/<cmd>` | `play pause playpause stop next prev random nextalbum prevalbum mute volumeup volumedown` |
| POST | `/api/player/seek?ms=N` | Seek to position (ms) |
| POST | `/api/player/volume?value=0..1` | Set volume |
| POST | `/api/command` | JSON body `{"cmd":"seek","args":{"ms":1000}}` |

## WebSocket (`/ws`)

Server pushes `{"event":...,"data":{...}}` frames on `state`, `track`, `position`, `volume` changes.
Clients may send `{"cmd":"...","args":{...}}` or a bare command string.

## OSC (UDP in `7710`, out `7720` to `127.0.0.1`)

Inbound addresses mirror the commands: `/fooyin/play`, `/pause`, `/next`, `/seek <ms:int>`, `/volume <f>`, …
Outbound events: `/fooyin/state`, `/fooyin/track`, `/fooyin/position`, `/fooyin/volume`.

## Settings (`RemoteControl/*`)

`HttpEnabled`, `HttpPort`, `OscInEnabled`, `OscInPort`, `OscOutEnabled`, `OscOutHost`, `OscOutPort`.

## Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/home/dewi/newhome/fooyin-dev
cmake --build build
cp build/fyplugin_remotecontrolplugin.so ~/.local/lib/fooyin/plugins/
patchelf --set-rpath '/home/dewi/newhome/fooyin-dev/lib/fooyin:/app/lib/fooyin' \
    ~/.local/lib/fooyin/plugins/fyplugin_remotecontrolplugin.so
```

oscpack (MIT) is vendored under `third_party/oscpack`.
