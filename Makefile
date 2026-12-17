.DEFAULT_GOAL := all
CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=gnu11 -pthread
PKG_CONFIG ?= pkg-config
FLUID_PREFIX ?= $(CURDIR)/deps/fluidsynth
FLUID_ABS := $(abspath $(FLUID_PREFIX))
FLUID_PKG := $(FLUID_ABS)/lib/pkgconfig:$(FLUID_ABS)/lib64/pkgconfig:$(PKG_CONFIG_PATH)
FLUID_CFLAGS = $(shell PKG_CONFIG_PATH="$(FLUID_PKG)" $(PKG_CONFIG) --cflags fluidsynth)
FLUID_LIBS = $(shell PKG_CONFIG_PATH="$(FLUID_PKG)" $(PKG_CONFIG) --libs fluidsynth)
ifeq ($(shell uname -s),Linux)
FLUID_RPATH = -Wl,-rpath,'$$ORIGIN/deps/fluidsynth/lib:/opt/avbanger/deps/fluidsynth/lib' -Wl,-rpath,"$(FLUID_ABS)/lib"
else
FLUID_RPATH = -Wl,-rpath,"$(FLUID_ABS)/lib"
endif
# ---- AV_Banger 1.0: chip music + live chips -------------------------------
CXX ?= g++
CXXFLAGS ?= -O2 -Wall -std=gnu++17 -pthread
have = $(shell $(PKG_CONFIG) --exists $(1) && echo 1)
CHIP_DEFS :=
CHIP_LIBS :=
# BlueZ KeyboardDisplay agent (PAIR passkeys). Already on the Pi; tests also use the fake backend.
SYSTEMD_CFLAGS :=
SYSTEMD_LIBS :=
ifeq ($(call have,libsystemd),1)
SYSTEMD_CFLAGS := -DAVB_HAVE_SYSTEMD $(shell $(PKG_CONFIG) --cflags libsystemd)
SYSTEMD_LIBS := $(shell $(PKG_CONFIG) --libs libsystemd)
endif
ifeq ($(call have,libsidplayfp),1)
CHIP_DEFS += -DAVB_HAVE_SID $(shell $(PKG_CONFIG) --cflags libsidplayfp)
CHIP_LIBS += $(shell $(PKG_CONFIG) --libs libsidplayfp)
endif
ifeq ($(call have,libopenmpt),1)
CHIP_DEFS += -DAVB_HAVE_OPENMPT $(shell $(PKG_CONFIG) --cflags libopenmpt)
CHIP_LIBS += $(shell $(PKG_CONFIG) --libs libopenmpt)
endif
ifeq ($(call have,libgme),1)
CHIP_DEFS += -DAVB_HAVE_GME $(shell $(PKG_CONFIG) --cflags libgme)
CHIP_LIBS += $(shell $(PKG_CONFIG) --libs libgme)
endif
ifeq ($(call have,adplug),1)
CHIP_DEFS += -DAVB_HAVE_ADPLUG $(shell $(PKG_CONFIG) --cflags adplug)
CHIP_LIBS += $(shell $(PKG_CONFIG) --libs adplug)
endif
# Rebuild the optional MDX archive with tools/build_mdx.sh.
MDX_PREFIX ?= $(CURDIR)/deps/mdxmini
MDX_ABS := $(abspath $(MDX_PREFIX))
ifneq ($(wildcard $(MDX_ABS)/lib/libmdxmini.a),)
CHIP_DEFS += -DAVB_HAVE_MDX -I$(MDX_ABS)/include
CHIP_LIBS += $(MDX_ABS)/lib/libmdxmini.a
endif
# 98fmplayer (built by tools/build_pmd.sh) is optional: PC-98 PMD/FMP
FMP_PREFIX ?= $(CURDIR)/deps/fmplayer
FMP_ABS := $(abspath $(FMP_PREFIX))
ifneq ($(wildcard $(FMP_ABS)/lib/libfmplayer.a),)
CHIP_DEFS += -DAVB_HAVE_PMD
CHIP_LIBS += $(FMP_ABS)/lib/libfmplayer.a
PC98_OBJ = build/src/pc98glue.o
endif
CHIP_DEFS += -DAVB_HAVE_VGM -DAVB_HAVE_YM
CHIP_LIBS += -lz
YMFM_SRC = $(wildcard src/vendor/ymfm/*.cpp)
YMFM_OBJ = $(YMFM_SRC:%.cpp=build/%.o) build/src/soundchip.o build/src/mdx/ym2151.o
$(YMFM_OBJ): build/%.o: %.cpp src/soundchip.h src/mdx/ym2151.h $(wildcard src/vendor/ymfm/*.h src/vendor/ymfm/*.ipp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -O3 -c -o $@ $<
RESIDFP_SRC = $(wildcard src/vendor/residfp/*.cpp) $(wildcard src/vendor/residfp/resample/*.cpp)
RESID_SRC = $(wildcard src/vendor/resid/*.cc)
RESID_OBJ = $(RESID_SRC:%.cc=build/%.o)
STSOUND_SRC = $(wildcard src/vendor/stsound/*.cpp) src/vendor/stsound/LZH/LzhLib.cpp
RESIDFP_OBJ = $(RESIDFP_SRC:%.cpp=build/%.o)
STSOUND_OBJ = $(STSOUND_SRC:%.cpp=build/%.o)
CHIP_OBJ = $(YMFM_OBJ) build/src/chipmus.o build/src/cocomus.o build/src/livechip.o $(PC98_OBJ) $(RESIDFP_OBJ) $(RESID_OBJ) $(STSOUND_OBJ)
build/src/vendor/residfp/%.o: src/vendor/residfp/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -O3 -DHAVE_CXX17 -DreSIDfp=avbReSIDfp -Isrc/vendor/residfp -c -o $@ $<
build/src/vendor/resid/%.o: src/vendor/resid/%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -O3 -w -DreSID=avbReSID -DVERSION=\"1.0-avb\" -Isrc/vendor/resid -c -o $@ $<
build/src/vendor/stsound/%.o: src/vendor/stsound/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -w -Isrc/vendor/stsound -c -o $@ $<
build/src/pc98glue.o: src/pc98glue.c src/pc98glue.h Makefile
	@mkdir -p $(dir $@)
	$(CC) -std=gnu11 -O2 -fPIC -I$(FMP_ABS)/include -c -o $@ $<
build/src/chipmus.o: src/chipmus.cpp src/register_file.inc src/soundchip.h src/chipmus.h src/cocomus.h src/events.h src/pc98glue.h Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CHIP_DEFS) -Isrc -c -o $@ $<
# CoCo Musica / Orchestra-90 players: plain C++17, no libraries
build/src/cocomus.o: src/cocomus.cpp src/cocomus.h Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -Isrc -c -o $@ $<
build/src/livechip.o: src/livechip.cpp src/soundchip.h src/livechip.h Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -DHAVE_CXX17 -DreSIDfp=avbReSIDfp -DreSID=avbReSID -Isrc -Isrc/vendor/residfp -c -o $@ $<
V1 = src/video_link.c src/vproto.c src/proto1.c src/events.c src/avbmode.c src/dy.c src/store.c src/say.c src/joy_linux.c src/modem.c src/pair.c src/sfxlib.c src/hidin.c src/lpvii.c src/printer.c src/pic.c src/medialist.c

SYNTH = src/play.c src/midi.c src/song.c src/vlc_song_engine.c src/midi_schedule.c src/sfbank.c
CORE = src/mixer.c src/music.c src/protocol.c src/protocol_build.c src/wav.c src/resample.c src/chmap.c src/mp3_impl.c src/ogg_impl.c src/flac_impl.c src/aac.c $(SYNTH) $(V1)
PLAT = src/main_linux.c src/plat_linux.c src/alsa_out.c src/uart_linux.c src/outputs_linux.c

# Names (docs/RENAME.md): the daemon is avbangerd and the control tool avbctl. cocomixerd and sbctl
# are compatibility symlinks so a Pi whose unit still says ExecStart=.../cocomixerd keeps working
# until a deploy installs avbanger.service.
all: avbangerd mixctl chiprender avbctl compat-links

check-fluid:
	@test -f "$(FLUID_ABS)/lib/pkgconfig/fluidsynth.pc" || { echo "Missing private FluidSynth: run tools/build_fluidsynth.sh or set FLUID_PREFIX" >&2; exit 1; }
	@PKG_CONFIG_PATH="$(FLUID_PKG)" $(PKG_CONFIG) --atleast-version=2.6.2 fluidsynth || { echo "FluidSynth 2.6.2 or newer is required" >&2; exit 1; }

COBJ = $(patsubst %.c,build/c/%.o,$(CORE) $(PLAT))
# AAC (.m4a/.mp4/.aac): the vendored FAAD2 2.11.4 (src/vendor/faad2, GPL-2.0-or-later), built from source
# here so the Pi needs no extra package. make AAC=0 leaves it out: AAC files are then skipped with a log line.
AAC ?= 1
# switching AAC=0/1 recompiles src/aac.c (the stamp names the setting)
AAC_STAMP = build/aac-$(AAC).stamp
$(AAC_STAMP):
	@mkdir -p build && rm -f build/aac-*.stamp && touch $@
build/c/src/aac.o: $(AAC_STAMP)
ifeq ($(AAC),1)
FAAD_SRC = $(wildcard src/vendor/faad2/libfaad/*.c)
FAAD_OBJ = $(patsubst %.c,build/%.o,$(FAAD_SRC))
FAAD_DEFS = -DHAVE_INTTYPES_H=1 -DHAVE_MEMCPY=1 -DHAVE_STRING_H=1 -DHAVE_STRINGS_H=1 -DHAVE_SYS_STAT_H=1 \
            -DHAVE_SYS_TYPES_H=1 -DHAVE_LRINTF=1 -DAPPLY_DRC -DPACKAGE_VERSION=\"2.11.4\"
build/c/src/aac.o: CPPFLAGS += -DAVB_HAVE_AAC -Isrc/vendor/faad2/include
build/src/vendor/faad2/libfaad/%.o: src/vendor/faad2/libfaad/%.c
	@mkdir -p $(dir $@)
	$(CC) -O3 -w -std=gnu11 $(FAAD_DEFS) -Isrc/vendor/faad2/include -Isrc/vendor/faad2/libfaad -c -o $@ $<
endif
build/c/%.o: %.c src/*.h Makefile | check-fluid
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SYSTEMD_CFLAGS) $(FLUID_CFLAGS) -c -o $@ $<

build/c/src/avbmode.o: src/basic_video.inc

avbangerd: $(COBJ) $(FAAD_OBJ) $(CHIP_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $(COBJ) $(FAAD_OBJ) $(CHIP_OBJ) $(LDFLAGS) $(FLUID_RPATH) $(FLUID_LIBS) $(CHIP_LIBS) $(SYSTEMD_LIBS) -lasound -lpthread -lm

chiprender: tools/chiprender.c $(CHIP_OBJ) src/events.c src/plat_linux.c src/chipmus.h src/livechip.h Makefile
	$(CC) $(CFLAGS) -Isrc -c -o build/chiprender.o tools/chiprender.c
	$(CC) $(CFLAGS) -c -o build/ev_cr.o src/events.c
	$(CC) $(CFLAGS) -c -o build/plat_cr.o src/plat_linux.c
	$(CXX) $(CXXFLAGS) -o $@ build/chiprender.o build/ev_cr.o build/plat_cr.o $(CHIP_OBJ) $(LDFLAGS) $(CHIP_LIBS) -lpthread -lm

avbctl: tools/avbctl.c src/proto1.h Makefile
	$(CC) $(CFLAGS) -Isrc -o $@ tools/avbctl.c

# old names -> new binaries (relative symlinks in this folder; replaces an old cocomixerd/sbctl file)
compat-links: avbangerd avbctl
	ln -sfn avbangerd cocomixerd
	ln -sfn avbctl sbctl

mixctl: tools/mixctl.c src/protocol_build.c src/protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -DMIXCTL -o $@ tools/mixctl.c src/protocol_build.c $(LDFLAGS)

bankrender: tools/bankrender.c src/plat_linux.c $(SYNTH) src/*.h Makefile | check-fluid
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLUID_CFLAGS) -o $@ tools/bankrender.c src/plat_linux.c $(SYNTH) $(LDFLAGS) $(FLUID_RPATH) $(FLUID_LIBS) -lpthread -lm

render_stress: tools/render_stress.c src/mixer.c src/wav.c src/resample.c src/chmap.c src/events.c $(SYNTH) src/*.h Makefile | check-fluid
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLUID_CFLAGS) -o $@ tools/render_stress.c src/mixer.c src/wav.c src/resample.c src/chmap.c src/events.c $(SYNTH) $(LDFLAGS) $(FLUID_RPATH) $(FLUID_LIBS) -lpthread -lm

test_integration: tools/test_integration.c $(COBJ) $(FAAD_OBJ) $(CHIP_OBJ) src/*.h Makefile | check-fluid
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLUID_CFLAGS) -c -o build/test_integration.o tools/test_integration.c
	$(CXX) $(CXXFLAGS) -o $@ build/test_integration.o $(filter-out build/c/src/main_linux.o build/c/src/plat_linux.o build/c/src/alsa_out.o build/c/src/uart_linux.o build/c/src/outputs_linux.o,$(COBJ)) $(FAAD_OBJ) $(CHIP_OBJ) $(LDFLAGS) $(FLUID_RPATH) $(FLUID_LIBS) $(CHIP_LIBS) $(SYSTEMD_LIBS) -lpthread -lm

install: avbangerd avbvideo avbctl
	install -d "$(DESTDIR)/opt/avbanger"
	install -m755 avbangerd build/avbvideo avbctl "$(DESTDIR)/opt/avbanger/"

clean:
	rm -f avbangerd mixctl render_stress bankrender test_integration chiprender avbctl cocomixerd sbctl
	rm -rf build

.PHONY: all check-fluid compat-links install clean

MOVIE_CFLAGS :=
MOVIE_LIBS :=
ifeq ($(call have,libavformat libavcodec libavutil libswscale libswresample),1)
MOVIE_CFLAGS := -DAVB_HAVE_MOVIE $(shell $(PKG_CONFIG) --cflags libavformat libavcodec libavutil libswscale libswresample)
MOVIE_LIBS := $(shell $(PKG_CONFIG) --libs libavformat libavcodec libavutil libswscale libswresample)
endif

.PHONY: avbvideo
avbvideo: build/avbvideo
build/avbvideo: avbvideo/*.c avbvideo/*.h src/vproto.c src/vproto.h src/video_link.h src/pic.c src/pic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(shell $(PKG_CONFIG) --cflags sdl2 libpng) $(MOVIE_CFLAGS) avbvideo/*.c src/vproto.c src/pic.c -o $@ $(shell $(PKG_CONFIG) --libs sdl2 libpng) $(MOVIE_LIBS) -lm

.PHONY: test-minimap
test-minimap:
	@mkdir -p build
	$(CC) $(CFLAGS) -I. $(shell $(PKG_CONFIG) --cflags sdl2 libpng) $(filter-out avbvideo/main.c,$(wildcard avbvideo/*.c)) src/vproto.c src/pic.c tools/test_overview_markers.c -o build/test-minimap $(shell $(PKG_CONFIG) --libs sdl2 libpng) -lm
	./build/test-minimap

.PHONY: test-play test-play-audio
test-play:
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc -o build/test-play tools/test_play.c src/avbmode.c src/play.c -lm
	build/test-play

test-play-audio: check-fluid
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc -DPLAY_AUDIO $(FLUID_CFLAGS) -o build/test-play-audio tools/test_play.c src/avbmode.c src/plat_linux.c src/mixer.c src/wav.c src/resample.c src/chmap.c src/events.c $(SYNTH) $(LDFLAGS) $(FLUID_RPATH) $(FLUID_LIBS) -lm
	build/test-play-audio "$(BANK)" build/play.pcm
