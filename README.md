<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/logo-dark.png">
    <img src="docs/logo-light.png" alt="Parallax" width="520">
  </picture>
</p>

<p align="center"><b>Small browser and browser engine for the Wii and other low-powered devices, aiming to be a lightweight alternative for older hardware</b></p>

> **Experimental.** Parallax is an early version. A lot will still change, including performance and website
> compatibility. Do not use it for anything that matters, such as banking or passwords.

## What it is

Parallax has its own HTML parser, CSS engine, layout, renderer and JavaScript engine. It is built for machines with
little memory and a slow processor, down to the Nintendo Wii and Wii U. The desktop browser is a single binary of about 3 MB.

| Area | Included |
|---|---|
| HTML and CSS | WHATWG parser, cascade, block, inline, float, table, flexbox and grid layout, custom properties, media queries |
| JavaScript | ES5 and much of ES2015 and later, bytecode compiler, loop compiler for x86_64 and PowerPC |
| Web APIs | DOM, events, `fetch`, XMLHttpRequest, URL, storage, Canvas 2D, MediaSource (desktop) |
| Network | HTTP and HTTPS (mbedTLS), cookies, gzip |
| Media | PNG, JPEG, GIF, SVG; MP4 (H.264, AAC) and MP3 built in, more formats through FFmpeg |

How far it gets in the public test suites (December 2026): 63 % of the selected
[web platform tests](https://github.com/web-platform-tests/wpt) (without the legacy encoding tables). It passes
Acid3 with 100/100. Large web applications often do not work yet. What comes next is in [TODO.md](TODO.md).

## Build and run

You need a C compiler, make, Python 3 and SDL2. mbedTLS is needed for HTTPS, FFmpeg is optional.

    make all render browser
    ./build/browser https://example.org

`build/render page.html out.png 800 600` draws a page into a picture without opening a window.

## Nintendo Wii

You need [devkitPPC](https://devkitpro.org/) with libogc.

    make -f Makefile.wii

Copy `build/wii/parallax.dol` to `apps/parallax/boot.dol` on the SD card and start it from the Homebrew Channel.

| Wii Remote | Action |
|---|---|
| Pointer, A | Point and click |
| B | Back or close |
| D-pad | Scroll (left and right: one page) |
| + | Menu |
| - | Address bar |
| 2 | Keyboard |
| HOME | Quit |

Settings are kept in `parallax/settings.txt` on the SD card, or on a USB drive when no SD card is there.

## Nintendo Wii U

You need devkitPPC and [wut](https://github.com/devkitPro/wut) (the build looks for it in `~/wiiu-sdk`; see `Makefile.wiiu`).

    export DEVKITPRO=/opt/devkitpro
    make -f Makefile.wiiu build/wiiu/parallax.rpx

Copy the `.rpx` to the SD card and start it from the Homebrew Launcher (in Cemu: load it as a game).

- The page is shown on the GamePad and is operated by touch: tap to click, drag to scroll. Settings has a "Mirror to TV" switch.
- Video and sound: H.264 is decoded by the console's hardware decoder, with a software fallback (miniav). This works for the
  full-screen film view and for videos inside pages, including MSE players. Audio goes through AX.
- The JavaScript loop JIT is used when the app is allowed to use the codegen area; otherwise it stays off.
- HTTPS uses the bundled mbedTLS, like on the Wii, with the CA certificates built into the binary.
- Settings are kept in `parallax/settings.txt` on the SD card.

| GamePad | Action |
|---|---|
| Touch | Point, click and scroll |
| B | Back or close (also closes the film view) |
| X | Menu |
| Y | Address bar |
| + | Keyboard |
| - | Statistics |
| D-pad up/down | Scroll |
| D-pad left/right, L, R | One page up or down |
| A (film view) | Pause or play; left/right skip 10 seconds |
| HOME | Quit |

## Android (arm64)

`android/build.sh` builds `build/android/parallax.apk` with the Android SDK and NDK only (no Gradle).

## Use it in your own program

Parallax can be embedded as a web view, on the Wii and on the desktop, as a static library, a shared library or
a module the program loads from the SD card. The page and the program can talk to each other. The program can
also block addresses, run its own user scripts in pages and switch CORS off.
See [docs/webview.md](docs/webview.md); `examples/` has a program for Linux and one for the Wii.

## Testing

    make test       # build and unit tests
    make asan       # the same with AddressSanitizer and UBSan
    make budget     # binary size limit

## Build switches

| Switch | Effect |
|---|---|
| `TLS=0` | No HTTPS (no mbedTLS). |
| `MEDIA=0` | No `<video>`/`<audio>` playback at all. |
| `DISABLE_FFMPEG=1` | No FFmpeg (also the automatic choice where it is not installed). MP4/H.264/AAC and MP3 still play; WebM, Ogg, fragmented MP4 and interlaced H.264 do not. |
| `DISABLE_JIT=1` | No JIT compiler (make switch and environment variable). |
| `DISABLE_BYTECODE=1` | No bytecode compiler, only the tree interpreter (make switch and environment variable). |
| `DISABLE_GPU=1` | No GPU presentation in the browser (make switch and environment variable). |

## Environment variables

| Variable | Effect |
|---|---|
| `SSL_BYPASS=1` | Certificate chain and host name are **not** verified. Testing only: anyone on the path can read and change the connection. |
| `USERAGENT_OVERRIDE=...` | Replaces the user agent in all requests and in `navigator.userAgent`. |
| `PARALLAX_CA_FILE=...` | Own file of trust anchors instead of the system file. |
| `PARALLAX_NETLOG=1` | Timing of every request on stderr. |
| `PARALLAX_TIMING=1` | Duration of style sheets, cascade, layout and image decoding on stderr. |
| `PARALLAX_CONSOLE=1` | Print `console.log` output of pages to stderr. |

## Layout of the source

`include/` (public headers) `platform/` `core/` `parse/` `dom/` `style/` `layout/` `paint/` `codec/` `media/` `net/` `js/` `web/` `embed/`
(engine), `tools/` (programs and generators), `tests/`, `third_party/`, `docs/`.

## Third-party code

| Part | License |
|---|---|
| [mbedTLS](https://github.com/Mbed-TLS/mbedtls) (Wii and Wii U builds; the desktop build uses the system library) | Apache-2.0 or GPL-2.0-or-later |
| [miniav](https://github.com/athenedevelop/miniav) (MP4, H.264, AAC) | CC0 |
| [PDMP3](https://github.com/technosaurus/PDMP3) (MP3) | Public domain |
| Glyph outlines derived from the Liberation fonts | [SIL OFL 1.1](docs/licenses/OFL-liberation.txt) |


