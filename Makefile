# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# Melodee on the sample-base runtime: the base layers come from the base/
# submodule, the engine, model and files from the core/ submodule
# (ellic-core, shared with melodee-move), Melodee's screens and main.cpp
# from src/. The build is base/base.mk.
BASE_SRC := base/src
TARGET := build/melodee
APP_SOURCES := $(wildcard src/*.cpp src/*/*.cpp src/*/*/*.cpp)
# An app built from Melodee's code in its own repository (sample-purist), with
# this repository as a submodule: its Makefile runs make here with APP_DIR (its
# checkout) and APP_NAME. Its src/*.cpp and src/*/*.cpp take the place of
# src/main.cpp, built into build/obj/app/; the binary is
# $(APP_DIR)/build/$(APP_NAME). Unset, the build is Melodee's.
ifdef APP_DIR
APP_NAME ?= app
TARGET := $(APP_DIR)/build/$(APP_NAME)
APP_SOURCES := $(filter-out src/main.cpp,$(APP_SOURCES))
APP_OWN := $(wildcard $(APP_DIR)/src/*.cpp $(APP_DIR)/src/*/*.cpp)
endif
include base/base.mk
ifdef APP_DIR
APP_OWN_OBJECTS := $(patsubst $(APP_DIR)/src/%.cpp,build/obj/app/%.o,$(APP_OWN))
OBJECTS += $(APP_OWN_OBJECTS)
$(TARGET): $(APP_OWN_OBJECTS)
build/obj/app/%.o: $(APP_DIR)/src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) -I$(APP_DIR)/src $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@
-include $(APP_OWN_OBJECTS:.o=.d)
endif

# The core's objects sit beside Melodee's own in build/obj/melodee/, as
# when they lived in src/ (layout test: no file in both).
CORE := core
include core/core.mk
CORE_OBJECTS := $(patsubst core/src/%.cpp,build/obj/%.o,$(CORE_SOURCES))
OBJECTS += $(CORE_OBJECTS)
$(TARGET): $(CORE_OBJECTS)
CPPFLAGS += $(CORE_CPPFLAGS)
build/obj/%.o: core/src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@
# An object built before the core moved to core/ names its source in src/:
# forgotten, so that it is built again from the core.
STALE := $(shell grep -lsE '(^|[ :])src/[^ ]*\.cpp' $(CORE_OBJECTS:.o=.d))
$(foreach d,$(STALE),$(shell rm -f $(d) $(d:.d=.o)))
-include $(CORE_OBJECTS:.o=.d)
# The stock app's code as ported (core.mk's CORE_STOCK_SOURCES) with its own flags.
CORE_STOCK_OBJECTS := $(patsubst core/src/%.cpp,build/obj/%.o,$(CORE_STOCK_SOURCES))
$(CORE_STOCK_OBJECTS): CXXFLAGS += $(CORE_STOCK_FLAGS)
$(CORE_STOCK_OBJECTS): core/core.mk

# The plug-in SDK's host library (sdk/sample-plugin-sdk/host/src: the companion screens' process and sessions), built
# as Melodee's own sources.
SDK_SOURCES := $(wildcard sdk/sample-plugin-sdk/host/src/*.cpp)
SDK_OBJECTS := $(patsubst sdk/sample-plugin-sdk/host/src/%.cpp,build/obj/sample_host/%.o,$(SDK_SOURCES))
OBJECTS += $(SDK_OBJECTS)
$(TARGET): $(SDK_OBJECTS)
build/obj/sample_host/%.o: sdk/sample-plugin-sdk/host/src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@
-include $(SDK_OBJECTS:.o=.d)

# The version shown on the Credits page and used to compare updates
# (shell/update.cpp): ./release.sh passes its VERSION, build.sh passes git
# describe, plain make uses "dev". The stamp file changes only when the
# version changes, so update.cpp is recompiled only then.
MELODEE_VERSION ?= dev
build/gen/melodee_version: FORCE
	@mkdir -p build/gen
	@printf '%s\n' '$(MELODEE_VERSION)' > $@.new
	@if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi
build/obj/melodee/shell/update.o: build/gen/melodee_version
build/obj/melodee/shell/update.o: CPPFLAGS += -DMELODEE_VERSION='"$(MELODEE_VERSION)"'
.PHONY: FORCE
FORCE:

# The web page's files (src/melodee/web/web_bundle.h): its own pages, the
# quickstart and the user guide as HTML, and the images they show, in one
# file the binary carries.
WEB_INPUTS := tools/web_bundle.py $(wildcard src/melodee/web/static/*) docs/QUICKSTART.md docs/GUIDE.md \
	$(wildcard docs/guide/*.md) $(wildcard docs/images/*/*.png docs/images/*.png)
build/gen/web_bundle.bin: $(WEB_INPUTS)
	@mkdir -p build/gen
	python3 tools/web_bundle.py $@
build/obj/melodee/web/web_bundle.o: build/gen/web_bundle.bin

# Schwung's modules (src/melodee/schwung/): QuickJS runs Schwung's own screen code for a module's pages, built as its
# own Makefile builds it, with its std and os modules (build/deps/quickjs, src/melodee/dependencies.py). NDEBUG: a page
# script's object left over when its runtime is freed is a leak, never an abort of the whole program. A module looks
# for schwung_move_info in the process, so it is exported; base.mk's link takes no LDFLAGS, so the flag goes with the
# libraries. The pages' seam (host.js) is carried in the binary (.incbin from the repository's root).
QUICKJS := build/deps/quickjs
QUICKJS_C := $(addprefix $(QUICKJS)/,quickjs.c dtoa.c libregexp.c libunicode.c cutils.c quickjs-libc.c)
QUICKJS_CFLAGS := -O2 -funsigned-char -fwrapv -D_GNU_SOURCE -DCONFIG_VERSION=\"2025-04-26\" -DNDEBUG -w
QUICKJS_OBJECTS := $(patsubst $(QUICKJS)/%.c,build/obj/quickjs/%.o,$(QUICKJS_C))
OBJECTS += $(QUICKJS_OBJECTS)
$(TARGET): $(QUICKJS_OBJECTS)
build/obj/quickjs/%.o: $(QUICKJS)/%.c
	@mkdir -p $(@D)
	$(CC) $(QUICKJS_CFLAGS) -MMD -MP -c $< -o $@
-include $(QUICKJS_OBJECTS:.o=.d)
build/obj/melodee/schwung/%.o: CPPFLAGS += -isystem $(QUICKJS)
build/obj/melodee/schwung/schwung_pages.o: src/melodee/schwung/host.js
LDLIBS += -Wl,--export-dynamic-symbol=schwung_move_info
# A module's fork() (src/melodee/schwung/module_fork.h): Melodee's, which a module's library finds before the C
# library's (shared until the child execs, for a library whose code was read; else the C library's); QuickJS's
# os.exec() its own, its child's setuid() and setgid() the kernel's.
LDLIBS += -Wl,--defsym=fork=melodee_module_fork -Wl,--export-dynamic-symbol=fork
# The C library's calls that open, make, remove, rename or link by a path: Melodee's own (src/melodee/schwung/
# data_guard.h), exported so a module's library finds them first; on the MPC they refuse /data/UserData.
GUARDED_CALLS := open open64 __open_2 __open64_2 openat openat64 __openat_2 __openat64_2 creat creat64 fopen fopen64 \
	freopen freopen64 opendir mkdir mkdirat rmdir unlink unlinkat rename renameat renameat2 symlink symlinkat link linkat \
	truncate chdir
LDLIBS += $(foreach guarded,$(GUARDED_CALLS),-Wl,--export-dynamic-symbol=$(guarded))
build/obj/quickjs/quickjs-libc.o: QUICKJS_CFLAGS += -Dfork=melodee_page_fork -Dsetuid=melodee_child_setuid -Dsetgid=melodee_child_setgid
build/obj/quickjs/quickjs-libc.o: Makefile
# On the MPC that screen code (shared/, shadow/, host/) and its licence come in the binary, packed as the plug-in support
# pack is (tools/schwung_pack.py) and unpacked into RAM when a module first wants it (src/melodee/schwung/mpc_device.cpp).
# Melodee's own main() alone uses it: an app built here with APP_DIR, and melodee-move, leave it out (its symbols null).
ifndef APP_DIR
SCHWUNG_PACK_OBJECT := build/obj/schwung_pack.o
OBJECTS += $(SCHWUNG_PACK_OBJECT)
$(TARGET): $(SCHWUNG_PACK_OBJECT)
endif
build/schwung.pack: tools/schwung_pack.py build/deps/schwung/MELODEE_REVISION
	python3 tools/schwung_pack.py build/deps/schwung $@
build/obj/schwung_pack.o: src/melodee/schwung/schwung_pack.S build/schwung.pack
	@mkdir -p build/obj
	$(CC) -c $< -o $@

# The MPC 3 export's template (the core's tools/mpc3_template.py), carried in the binary.
build/obj/melodee/shell/mpc3_export.o: $(CORE_TEMPLATE)
build/obj/melodee/shell/mpc3_export.o: CXXFLAGS += $(CORE_ASFLAGS)

# JUCE's decoders, for an SFZ's FLAC, Ogg and AIFF samples and an MPC
# expansion's MP3 previews. Melodee's alone, so the base stays as it is.
FORMATS := $(JUCE)/juce_audio_formats
FORMAT_FLAGS := -DJUCE_USE_MP3AUDIOFORMAT=1 -DJUCE_USE_WINDOWS_MEDIA_FORMAT=0 -DJUCE_USE_OPUS=0
FORMAT_OBJECTS := build/obj/juce_audio_formats.o build/obj/juce_audio_formats_flac_1.o build/obj/juce_audio_formats_flac_2.o build/obj/juce_audio_formats_ogg.o
OBJECTS += $(FORMAT_OBJECTS)
$(TARGET): $(FORMAT_OBJECTS)
build/obj/juce_audio_formats.o: $(FORMATS)/juce_audio_formats.cpp
	@mkdir -p build/obj
	$(CXX) $(CPPFLAGS) $(FORMAT_FLAGS) $(CXXFLAGS) -w -c $< -o $@
build/obj/juce_audio_formats_%.o: $(FORMATS)/juce_audio_formats_%.c
	@mkdir -p build/obj
	$(CC) $(CPPFLAGS) $(FORMAT_FLAGS) $(CFLAGS) -w -c $< -o $@
build/obj/melodee/shell/sample_decode.o: CPPFLAGS += $(FORMAT_FLAGS)

# Plug-ins (docs/MELODEE.md, Plug-ins): JUCE's headless plug-in hosting with
# VST3 and LV2 (lilv and its libraries, bundled in JUCE; VST2, CLAP and the
# armv7 bridge are Melodee's own, src/melodee/plugin/; CLAP's headers from
# build/deps/clap, src/melodee/dependencies.py; plug-in screens and companion
# screens from the plug-in SDK, sdk/sample-plugin-sdk, MIT), and
# the support pack (GUI stubs, the bridge and its armhf runtime) linked into
# the binary. The pack needs Melodee's build image (tools/plugin_support/Dockerfile).
HOSTING := $(JUCE)/juce_audio_processors_headless
CPPFLAGS += -DJUCE_PLUGINHOST_VST3=1 -DJUCE_PLUGINHOST_LV2=1 -I$(HOSTING)/format_types/VST3_SDK -Ibuild/deps/clap/include \
	-Isdk/sample-plugin-sdk/include -Isdk/sample-plugin-sdk/host/include
LV2_SDK := $(HOSTING)/format_types/LV2_SDK
LV2_INCLUDES := $(addprefix -I$(LV2_SDK),/ /lv2 /serd /sord /sord/src /sratom /lilv /lilv/src)
PLUGIN_OBJECTS := build/obj/juce_audio_processors_headless.o build/obj/juce_audio_processors_headless_lv2_libs.o build/obj/plugin_support_pack.o
OBJECTS += $(PLUGIN_OBJECTS)
$(TARGET): $(PLUGIN_OBJECTS)
# Makefile too: a hosting flag changed here builds them again.
build/obj/juce_audio_processors_headless.o build/obj/juce_audio_processors_headless_lv2_libs.o: build/obj/%.o: $(HOSTING)/%.cpp Makefile
	@mkdir -p build/obj
	$(CXX) $(CPPFLAGS) $(LV2_INCLUDES) $(CXXFLAGS) -w -c $< -o $@
build/plugin-support.pack: tools/plugin_support/build.py tools/plugin_support/make_stubs.py tools/plugin_support/Dockerfile \
        src/melodee/plugin/bridge32/vst2_bridge32.cpp src/melodee/plugin/vst2_abi.h src/melodee/plugin/vst2_bridge_protocol.h \
        src/melodee/plugin/screen_ids.h sdk/sample-plugin-sdk/include/sample_screen.h sdk/sample-plugin-sdk/host/include/sample_host/screen.h
	python3 tools/plugin_support/build.py build/plugin-support $@
build/obj/plugin_support_pack.o: src/melodee/plugin/bridge32/support_pack.S build/plugin-support.pack
	@mkdir -p build/obj
	$(CC) -c $< -o $@

# Stems (src/melodee/shell/stems.h): the separating program and its model, files of their own in the release, not
# linked into Melodee (tools/stems/build.py: stems_engine.c on SpleeterRT's network code and OpenBLAS, and Deezer's
# 4-stem model, from build/deps). `make stems` builds them; the first time takes a few minutes.
STEMS := build/stems/melodee-stems
.PHONY: stems
stems: $(STEMS)
$(STEMS): tools/stems/build.py tools/stems/stems_engine.c tools/stems/convert_model.py
	python3 tools/stems/build.py build/stems

# Record to notes on GUITAR and PIANO (src/melodee/shell/note_program.h): the program that runs the note networks, its runtime
# and the networks, files of their own in the release too (tools/notes/build.py).
NOTES := build/notes/melodee-notes
.PHONY: notes
notes: $(NOTES)
$(NOTES): tools/notes/build.py tools/notes/notes_engine.cpp $(CORE)/src/melodee/engine/note_sections.cpp $(CORE)/src/melodee/engine/note_sections.h \
        $(CORE)/src/melodee/engine/audio_notes.h $(CORE)/src/melodee/engine/sound_rate.h $(CORE)/src/melodee/engine/fft.h build/deps/notes-model/guitar.onnx build/deps/notes-model/piano.onnx
	python3 tools/notes/build.py build/notes

# An iPhone's internet (src/melodee/net/iphone_tether.h): usbmuxd and the link program, files of their own in the release
# too (tools/iphone/build.py), from build/deps/iphone.
IPHONE := build/iphone/iphone-link
.PHONY: iphone
iphone: $(IPHONE)
$(IPHONE): tools/iphone/build.py tools/iphone/iphone_link.cpp tools/iphone/libusb/config.h src/melodee/net/phone_frames.h \
        src/melodee/net/phone_state.h src/melodee/dependencies.py
	python3 tools/iphone/build.py build/iphone

# Every object of the binary but main.cpp's, for the tests that link Melodee's own (tests/sources.py): the linker takes
# what a test needs, so no test lists what its sources depend on. Thin: the objects' paths, not a copy. Last here, with
# all of OBJECTS known.
ifndef APP_DIR
TEST_ARCHIVE := build/melodee-objects.a
all: $(TEST_ARCHIVE)
$(TEST_ARCHIVE): $(filter-out build/obj/main.o,$(OBJECTS))
	@rm -f $@
	@echo 'ar rcsT $@ ($(words $^) objects)'
	@ar rcsT $@ $^
endif
