# Parallax as a web view

Another program can show HTML with Parallax and talk to the JavaScript of the page. The interface is
`include/parallax.h`. The program owns the window: it asks Parallax for a picture and passes input to it.

## Build

| Target | Result |
|---|---|
| `make lib` | `build/libparallax.a` and `build/libparallax.so` |
| `make webview` | `build/webview`, the Linux example (needs SDL2) |
| `make -f Makefile.wii lib` | `build/wii/libparallax.a` |
| `make -f Makefile.wii module` | `build/wii-module/parallax.plm`, the engine as a loadable module |
| `make -f Makefile.wii webview` | `build/wii/webview.dol` and `build/wii/webview-module.dol` |

A program that links the static library also needs the libraries of the engine:
on Linux `-lm` and, if they were enabled, mbedTLS and FFmpeg; on the Wii `-lwiiuse -lbte -lfat -lasnd -logc -lm`.

## Use

    #include "parallax.h"

    plx_config config = { .width = 640, .height = 480, .on_message = got_message };
    plx_view *view = plx_create(&config);
    plx_bind(view, "greet", greet, NULL);
    plx_load_html(view, html, strlen(html), "about:app");

    while (running) {
        plx_pointer(view, PLX_POINTER_MOVE, x, y);
        if (plx_update(view, elapsed_ms))
            show(plx_pixels(view), plx_width(view), plx_height(view));
    }
    plx_destroy(view);

`plx_update` runs timers, scripts and loading. It returns 1 when the picture changed. Pixels are 32 bit,
`0xAARRGGBB`. On the Wii `plx_to_yuyv` converts them for the frame buffer.

## Talking to the page

All values cross as JSON text.

| Direction | Page | Program |
|---|---|---|
| Page to program | `parallax.postMessage(value)` | `on_message(user, view, json)`, called from `plx_update` or an input call |
| Program to page | `parallax.onmessage = e => e.data` or the `parallaxmessage` event (`e.detail`) | `plx_post_message(view, json)` |
| Call with a result | `var result = greet("a", 1)` | `plx_bind(view, "greet", fn, user)`; `fn` gets `["a",1]` and returns JSON or `NULL` |
| Run script | | `plx_eval(view, script, out, size)` |

A bound function runs while the script is running. It must not load, destroy or evaluate in the same view;
those calls return 0 there. Use a message if something like that has to happen.

## Which pages get the bridge

`parallax` and the bound functions exist only in pages the program loaded with `plx_load_html` and in `file:`
pages. Web pages, frames and `data:` addresses do not get them. `plx_config.bridge_for_any_page` removes this
limit: every page the view shows can then call into the program, so set it only for content you trust.
`allow_navigation` decides where links and scripts may go.

## Loading addresses

`plx_load_url` takes `http:`, `https:`, `file:` and `data:` addresses and file paths. A name without a scheme
that contains a dot and is not an existing file, such as `example.com`, is loaded with `https://`.

## On-screen keyboard

The view has its own keyboard. It opens when a text field is tapped and covers the lower part of the view.
It is on by default on the Wii and off elsewhere; `plx_config.keyboard` (`PLX_KEYBOARD_ON`, `PLX_KEYBOARD_OFF`)
changes that. `plx_keyboard_visible` tells whether it is open.

## Changing what a page may do

| Setting | Effect |
|---|---|
| `plx_config.disable_cors` | scripts may read answers from any origin, and canvases are not tainted |
| `plx_config.allow_mixed_content` | `https:` pages may load scripts and styles over `http:` |
| `plx_block(view, pattern)` | addresses that match the pattern (`*` stands for anything) are not loaded |
| `plx_config.allow_request` | the program decides for each address a page wants to load |

`disable_cors` removes the protection between web sites: a script of one site can then read data of another.
Cookies are sent across origins only when the script asks for credentials. Use it only for content you trust.

Blocking covers what a page loads: scripts, styles, images, frames, requests of scripts and media. The page
the view itself is sent to is decided by `allow_navigation`. The target of a redirect is not checked.

## User scripts

    plx_add_user_script(view, source, "https://*.example.com/*", PLX_DOCUMENT_START);

The script runs in every page of the main frame that matches the pattern; add it before loading the page.
`PLX_DOCUMENT_START` runs it before the scripts of the page, `PLX_DOCUMENT_END` at `DOMContentLoaded`.
With `NULL` as pattern the `@match` and `@include` lines of the source are used (several patterns are separated
by newlines); without such lines the script runs everywhere. `@run-at document-start` in the source also works.

Inside the script `GM_addStyle(css)` adds a style sheet, `unsafeWindow` is `window`, and `parallax` talks to the
program even on web pages, where the page itself does not get it. The script runs in the same JavaScript world
as the page, so a page can change globals the script uses, and whatever the script hands to the page, the page
can use.

## Sound

The program plays the sound: `plx_audio(view, samples, frames)` fills 48 kHz stereo samples and returns 0 when
nothing is playing. See `examples/webview_sdl.c`.

## Example with a site, a script and a block list

    build/webview --config examples/youtube/youtube.txt

The config file has one setting per line: `url`, `script`, `block`, `blocklist`, `nocors`, `keyboard`. Paths are
relative to the config file. On the desktop the same settings are options (`--script`, `--block`,
`--blocklist`, `--no-cors`, `--keyboard`, and the address). The Wii example reads `parallax/webview.txt` on the SD card or USB drive;
copy the three files of `examples/youtube` there and rename `youtube.txt` to `webview.txt`.

`youtube.com/tv`, the interface for television sets, works best:

    build/webview --config examples/youtube/tv.txt

Parallax identifies itself as a television there. It tells the player that it can show at most 720p with 30 pictures a
second, so sites do not send more than the software decoder manages. It is operated with the arrow keys, Enter and Escape. On Linux
search and playback with sound worked as a guest; with the script no advertisement appeared in two tries, without
it one appeared in both.

The other addresses work only in part. The start page of the desktop site stays empty. A watch page on
`m.youtube.com` played a video with sound when the view used the user agent of a mobile browser
(`plx_config.user_agent`). YouTube changes these things often. The Wii web view shows no video.

## Loadable module

The module keeps the engine out of the program's DOL (about 0.6 MB instead of 3.7 MB). Put `parallax.plm` on
the SD card, load it with `loader/plx_loader.c` and use the function table it returns. See
`examples/webview_wii.c` (`PLX_MODULE`).

libogc has no loader for REL or RSO files, so the module is a relocatable ELF file and Parallax brings its own
loader. The program has to provide the C library and libogc functions the module uses: the table is generated
by `tools/gen_imports.py` from the module. Module and program must therefore be built together. A module
cannot be unloaded, because the engine starts threads.

