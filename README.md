<div align="center">

# PIXDROP

**Phone ⇄ PC file transfer without cables, apps or cloud. Scan a QR code, send.**

One `PixDrop.exe`, **~200 KB**: no installer, nothing to install on the phone.

[Русский](README.ru.md) · English

<img src="docs/demo.gif" alt="PixDrop demo" width="860">

</div>

## How it works

1. Run `PixDrop.exe`. The window shows a QR code.
2. Scan it with the phone camera. A page in the PixDrop style opens in the phone's browser.
3. On the phone, press **SEND TO PC** and pick photos, videos or any files. They land in `Downloads\PixDrop`.
4. To send files to the phone, drop them into the PixDrop window. They appear on the phone page with a **DOWNLOAD** button.

**No shared Wi-Fi?** Press **START WI-FI**. PixDrop turns on the Windows mobile hotspot and shows a second QR code: the phone joins the PC's Wi-Fi by scanning it, and then opens the page with the next code.

## Features

- **Works with any phone**: iPhone, Android, tablets. Only the built-in camera and browser are needed.
- **Hotspot in one click** through the Windows Mobile Hotspot API. The Wi-Fi QR code uses the standard `WIFI:` format that phone cameras understand. On exit PixDrop turns the hotspot off again if it turned it on.
- **Private by default**: every launch makes a new random key. The QR code carries it; without it the server answers *403*. The key is kept in an HttpOnly cookie.
- **Safe receiving**: only the file name is used; paths, `..`, `CON`/`NUL`, forbidden characters and trailing dots are neutralised. Existing files are never overwritten (`photo (2).jpg`). Files are written as `.pxpart` and renamed only when complete, so an interrupted upload leaves nothing behind. Free space is checked first.
- **Downloads to the phone** with resume support (HTTP Range), several at once.
- **Fast**: about 110 MB/s on gigabit Ethernet; over Wi-Fi the radio is the limit.
- **Phone page** with the same pixel style and the envelope mascot, progress per file, screen wake lock during uploads, languages RU/EN/中文 by phone settings.
- **Comfort**: drag & drop, history, speed and ETA, taskbar progress, log, chiptune sounds, per-monitor DPI.

## Requirements

- Windows 10/11 x64.
- For **START WI-FI**: a Wi-Fi adapter that supports *Mobile hotspot* (most laptops and USB Wi-Fi adapters) and any network connection. If Windows refuses to start it without admin rights, PixDrop asks for them once (UAC).
- For receiving from the phone, Windows must allow incoming connections. On first run Windows usually asks; otherwise use **Settings → Firewall → ALLOW INCOMING**. It adds one rule, *PixDrop*: this exe only, local subnet only.

## Keys

| Key | Action |
|---|---|
| `Ctrl+O` | Files to the phone |
| `Ctrl+H` | Start / stop Wi-Fi hotspot |
| `Del` | Clear the list of shared files |
| `Tab` | Switch tabs |
| `Ctrl+L` | Show / hide the log |
| `Enter` / `Esc` | Close the result screen |

Click the QR code to copy the page address.

### Command line

```
PixDrop.exe --serve [--port P] [--dir DIR] [--count N] [--timeout S] [--share PATH]... [--verbose]
PixDrop.exe --hotspot on|off|status
PixDrop.exe --firewall
```

`--serve` runs the server without a window and prints the addresses with the key; it is used by the tests.

## Network

HTTP on TCP 47830 (the next free port up to 47849 if busy). The page talks to these endpoints, all protected by the key:

| | |
|---|---|
| `GET /s/<key>` | the QR link: sets the cookie |
| `GET /` | the phone page |
| `GET /api/state` | PC name and the shared files |
| `POST /api/up?n=&s=` | upload one file (raw body) |
| `GET /f/<n>` | download a shared file (Range supported) |

There is no encryption (plain HTTP): use PixDrop on your own network or on its own hotspot.

## Building

```sh
./build.sh                  # needs mingw-w64 → out/PixDrop.exe
python3 tools/gen_page.py   # after editing res/page.html
```

## Tests

| | |
|---|---|
| `tests/preview.c` | Headless renderer of every screen; `tests/render_docs.py` builds `docs/demo.gif`. |
| `tests/windows/drop_test.ps1` + `drop_client.py` | 41 checks against a real server: keys and cookies, uploads with hostile names, byte-exact files, aborted uploads, size mismatch, downloads, ranges, stale lists, parallel downloads, 512 MB upload. The client also runs from another machine on the LAN. |

The QR encoder was checked with `zbarimg` on 75 strings of 1–213 bytes (QR versions 1–10).

## License

GPL-3.0-or-later. CJK glyphs: [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) (SIL OFL 1.1).
