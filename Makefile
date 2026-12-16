CC ?= cc
LDLIBS ?= -lm
TLS ?= $(shell pkg-config --exists mbedtls && echo 1 || echo 0)
ifeq ($(TLS),1)
TLS_SRC = platform/tls_mbedtls.c
override LDLIBS += $(shell pkg-config --libs mbedtls mbedx509 tfpsacrypto 2>/dev/null || pkg-config --libs mbedtls mbedx509 mbedcrypto)
else
TLS_SRC = platform/tls_none.c
endif
MEDIA ?= 1
FFMPEG ?= $(shell pkg-config --exists libavformat libavcodec libswscale libswresample && echo 1 || echo 0)
ifeq ($(DISABLE_FFMPEG),1)
override FFMPEG = 0
endif
MINIAV = third_party/miniav/src/m264.c third_party/miniav/src/maac.c third_party/miniav/src/mmp4.c third_party/miniav/src/cabac.c third_party/miniav/src/cabac_tables.c
ifeq ($(MEDIA),1)
MEDIA_SRC = media/media.c media/media_native.c media/mse.c $(MINIAV) third_party/pdmp3/pdmp3_core.c
ifeq ($(FFMPEG),1)
MEDIA_SRC += media/media_ffmpeg.c
override LDLIBS += $(shell pkg-config --libs libavformat libavcodec libswscale libswresample libavutil)
else
MEDIA_SRC += media/media_noffmpeg.c
endif
else
MEDIA_SRC = media/media_none.c
endif
WRAPMEM = -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=strdup
override LDLIBS += $(WRAPMEM)
OPT ?= -O2
CFLAGS ?= -std=c11 $(OPT) -Wall -Wextra -Wpedantic -Wno-misleading-indentation -ffunction-sections -fdata-sections
ifeq ($(DISABLE_JIT),1)
override CFLAGS += -DDISABLE_JIT
endif
ifeq ($(DISABLE_BYTECODE),1)
override CFLAGS += -DDISABLE_BYTECODE
endif
ifeq ($(DISABLE_GPU),1)
override CFLAGS += -DDISABLE_GPU
endif
SRC = platform/posix.c $(TLS_SRC) $(MEDIA_SRC) core/mem.c core/oom.c core/ds.c core/unicode.c net/url.c net/http.c net/cookie.c parse/encoding.c parse/charset.c parse/html.c dom/dom.c dom/xml.c dom/events.c style/props.c style/cssparse.c style/cascade.c style/media.c style/nest.c style/cssvalues.c paint/font.c layout/gen.c layout/flow.c layout/inline.c layout/table.c layout/flex.c layout/imgsrc.c layout/ldump.c paint/render.c paint/canvas2d.c codec/image.c codec/svg.c parse/tree.c js/es3_core.c js/es3_parse.c js/es3_eval.c js/es3_jit.c js/es3_bc.c js/es6_coro.c js/es6_bigint.c js/es6_lib.c js/es3_lib.c js/es3_string.c js/es3_regex.c js/es3_date.c js/es5_lib.c web/storage.c embed/engine.c embed/page.c embed/webview.c web/jsdom.c web/jscanvas.c web/jsdom5.c web/jswin.c web/jsxhr.c
OBJ = $(SRC:%.c=build/%.o)
all: build/engine.a build/tests
build/third_party/%.o: third_party/%.c | dirs
	mkdir -p $(dir $@)
	$(CC) $(filter-out -W% -std=c11,$(CFLAGS)) -std=gnu11 -w -fwrapv -Ithird_party/miniav/include -Ithird_party/miniav/src -MMD -MP -c $< -o $@
build/%.o: %.c | dirs
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@
dirs: ; @mkdir -p build/media build/platform build/core build/net build/parse build/dom build/style build/layout build/paint build/codec build/js build/web build/embed
web/webapi.inc: web/webapi.js tools/gen_webapi.py ; python3 tools/gen_webapi.py
build/web/jswin.o: web/webapi.inc web/nodebridge.inc web/nodehost.inc
web/nodebridge.inc: web/nodebridge.js tools/gen_webapi.py ; python3 tools/gen_webapi.py web/nodebridge.js $@ nodebridge_js
web/nodehost.inc: web/nodehost.js tools/gen_webapi.py ; python3 tools/gen_webapi.py web/nodehost.js $@ nodehost_js
build/web/jsdom.o: web/onevents.inc
build/engine.a: $(OBJ) ; ar rcs $@ $(OBJ)
-include $(OBJ:.o=.d)
build/tests: tests/test_main.c tests/test_layout.c tests/test_domjs.c tests/test_webview.c include/parallax.h tests/tree_vectors.inc tests/es3_cases_run.h tests/es3_cases.inc build/engine.a ; $(CC) $(CFLAGS) tests/test_main.c tests/test_layout.c tests/test_domjs.c tests/test_webview.c build/engine.a $(LDLIBS) -o $@
test: all ; ./build/tests
core-fuzz: ; $(MAKE) clean; $(MAKE) all; $(CC) $(CFLAGS) tools/core_fuzz.c build/engine.a $(LDLIBS) -o build/core-fuzz && ./build/core-fuzz 1000000
asan: ; $(MAKE) clean; $(MAKE) CFLAGS="-std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra" test
asan-core-fuzz: ; $(MAKE) clean; $(MAKE) CFLAGS="-std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra" all; $(CC) -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra tools/core_fuzz.c build/engine.a $(LDLIBS) -o build/core-fuzz && ./build/core-fuzz 100000
unicode-fuzz: all ; $(CC) $(CFLAGS) tools/unicode_fuzz.c build/engine.a $(LDLIBS) -o build/unicode-fuzz && ./build/unicode-fuzz 1000000
html-fuzz: all ; $(CC) $(CFLAGS) tools/html_fuzz.c build/engine.a $(LDLIBS) -o build/html-fuzz && ./build/html-fuzz 1000000
layout-fuzz: all ; $(CC) $(CFLAGS) tools/layout_fuzz.c build/engine.a $(LDLIBS) -o build/layout-fuzz && ./build/layout-fuzz 3000 1 tests/layout/*.html
dom-fuzz: all ; $(CC) $(CFLAGS) tools/dom_fuzz.c build/engine.a $(LDLIBS) -o build/dom-fuzz && ./build/dom-fuzz 300 1
es3-fuzz: all ; $(CC) $(CFLAGS) -Itests tools/es3_fuzz.c build/engine.a $(LDLIBS) -o build/es3-fuzz && ./build/es3-fuzz 200000
es3-cases: all ; $(CC) $(CFLAGS) tools/es3_cases.c build/engine.a $(LDLIBS) -o build/es3-cases && ./build/es3-cases && ./build/es3-cases stress
tree-dump: all ; $(CC) $(CFLAGS) tools/tree_dump.c build/engine.a $(LDLIBS) -o build/tree-dump
render: all ; $(CC) $(CFLAGS) tools/render.c build/engine.a $(LDLIBS) -o build/render
browser: all ; $(CC) $(CFLAGS) $(shell pkg-config --cflags sdl2) tools/browser.c build/engine.a $(LDLIBS) $(shell pkg-config --libs sdl2) -o build/browser
style-dump: all ; $(CC) $(CFLAGS) tools/style_dump.c build/engine.a $(LDLIBS) -o build/style-dump
h5tree: all ; $(CC) $(CFLAGS) tools/h5tree.c build/engine.a $(LDLIBS) -o build/h5tree
jsrun: all ; $(CC) $(CFLAGS) tools/jsrun.c build/engine.a $(LDLIBS) -o build/jsrun
jit-fuzz: jsrun ; python3 tools/jit_fuzz.py 3000
jit-fuzz-ppc: jsrun-ppc ; JSRUN="qemu-ppc build/jsrun-ppc" python3 tools/jit_fuzz.py 3000
PPCCC ?= /opt/devkitpro/devkitPPC/bin/powerpc-eabi-gcc
jsrun-ppc: ; @mkdir -p build && $(PPCCC) -mcpu=750 -meabi -mhard-float -std=gnu11 -O2 -fwrapv -D_GNU_SOURCE -DCO_STACK="(128u<<10)" -DJS_STACK_ROOM="(768u<<10)" -Itools/ppc/include -Iplatform/wii/compat -static -nostartfiles tools/ppc/start.S tools/ppc/sys.c platform/wii/context.S tools/jsrun.c core/*.c js/*.c -lm -o build/jsrun-ppc
es3-cases-ppc: ; @mkdir -p build && $(PPCCC) -mcpu=750 -meabi -mhard-float -std=gnu11 -O2 -fwrapv -D_GNU_SOURCE -DCO_STACK="(128u<<10)" -DJS_STACK_ROOM="(768u<<10)" -Itools/ppc/include -Iplatform/wii/compat -static -nostartfiles tools/ppc/start.S tools/ppc/sys.c platform/wii/context.S tools/es3_cases.c core/*.c js/*.c -lm -o build/es3-cases-ppc && qemu-ppc build/es3-cases-ppc
PPCMOD = -mcpu=750 -meabi -mhard-float -std=gnu11 -O2 -fwrapv -msdata=none -G0 -fno-common -D_GNU_SOURCE -DCO_STACK="(128u<<10)" -DJS_STACK_ROOM="(768u<<10)" -Itools/ppc/include -Iplatform/wii/compat
PPCBIN = /opt/devkitpro/devkitPPC/bin/powerpc-eabi-
module-test-ppc: ; @mkdir -p build/modtest && cd build/modtest && $(PPCCC) $(patsubst -I%,-I../../%,$(PPCMOD)) -c $(addprefix ../../,$(wildcard core/*.c js/*.c) platform/wii/context.S tests/module_probe.c) && $(PPCBIN)ld -r -T ../../tools/module.ld --gc-sections -e plx_get_api -u plx_get_api *.o $$($(PPCCC) -mcpu=750 -meabi -mhard-float -print-libgcc-file-name) -o probe.plm && python3 -I ../../tools/gen_imports.py $(PPCBIN)nm probe.plm > imports.c && $(PPCCC) $(patsubst -I%,-I../../%,$(filter-out -msdata=none -G0,$(PPCMOD))) -fno-builtin -static -nostartfiles ../../tools/ppc/start.S ../../tools/ppc/sys.c ../../platform/wii/context.S ../../tools/module_test.c ../../loader/plx_loader.c imports.c -lm -o module-test && qemu-ppc ./module-test probe.plm
lib: build/libparallax.a build/libparallax.so
build/libparallax.a: build/engine.a ; cp $< $@
build/libparallax.so: $(SRC) web/webapi.inc web/nodebridge.inc web/nodehost.inc web/onevents.inc include/parallax.h
	$(CC) $(filter-out -std=c11 -W% -ffunction-sections -fdata-sections,$(CFLAGS)) -std=gnu11 -w -fPIC -shared -fwrapv -Ithird_party/miniav/include -Ithird_party/miniav/src $(SRC) $(LDLIBS) -Wl,--version-script=tools/exports.map -o $@
webview: all build/libparallax.a ; $(CC) $(CFLAGS) $(shell pkg-config --cflags sdl2) examples/webview_sdl.c build/libparallax.a $(LDLIBS) $(shell pkg-config --libs sdl2) -o build/webview
t262: all ; $(CC) $(CFLAGS) tools/t262.c build/engine.a $(LDLIBS) -o build/t262
wpt: all ; $(CC) $(CFLAGS) tools/wpt.c build/engine.a $(LDLIBS) -o build/wpt
pgo:
	$(MAKE) clean; $(MAKE) OPT="-O2 -fprofile-generate" all render browser; ./build/tests > /dev/null 2>&1; for f in tests/layout/*.html; do ./build/render $$f build/pgo.png > /dev/null 2>&1; done
	find build -name '*.o' -delete; rm -f build/engine.a build/tests build/render build/browser; $(MAKE) OPT="-O2 -fprofile-use -fprofile-partial-training -Wno-missing-profile" all render browser
budget: all ; tools/budget_check.sh
clean: ; rm -rf build
.PHONY: lib webview module-test-ppc wpt pgo jsrun jsrun-ppc es3-cases-ppc jit-fuzz jit-fuzz-ppc h5tree t262 browser dom-fuzz img-dump layout-fuzz render style-dump tree-dump all dirs test es3-fuzz es3-cases html-fuzz unicode-fuzz core-fuzz asan asan-core-fuzz budget clean
img-dump: all ; $(CC) $(CFLAGS) tools/img_dump.c build/engine.a $(LDLIBS) -o build/img-dump
wii-ui-shot: all ; $(CC) $(CFLAGS) tools/wii_ui_shot.c tools/wii_ui.c build/engine.a $(LDLIBS) -o build/wii-ui-shot
