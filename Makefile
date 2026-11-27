# FRAGMENTS -- builds natively on the PocketCHIP (GCC 4.9.2, C++11).
# Use scripts/build.sh from the development server; it syncs and runs this.

VERSION  := 0.1.0
BUILD_ID := $(shell cat .build-id 2>/dev/null || echo local)

CXX ?= g++
CC  ?= gcc

ifeq ($(shell uname -m),armv7l)
ARCH_FLAGS ?= -mcpu=cortex-a8 -mfpu=neon -mfloat-abi=hard
endif

COMMON    := -O2 -g -Wall -Wextra $(ARCH_FLAGS) -Isrc -MMD -MP \
             -DFRAGMENTS_VERSION='"$(VERSION)+$(BUILD_ID)"'
CXXFLAGS  += -std=c++11 -fno-exceptions -fno-rtti $(COMMON)
CFLAGS    += -std=gnu99 $(COMMON)
LDLIBS    := $(shell pkg-config --libs alsa) -lpthread -lm -lrt
APP_LIBS  := $(shell pkg-config --libs sndfile)

BUILD := build

PLATFORM_SRCS := src/platform/fb.cpp src/platform/input.cpp src/platform/audio.cpp \
                 src/platform/console.cpp src/platform/touchcal.cpp \
                 src/gfx/draw.cpp src/gfx/font_data.cpp

PROTO_SRCS := src/proto/main.cpp src/proto/calibrate.cpp src/proto/testvoice.cpp $(PLATFORM_SRCS)
PROTO_OBJS := $(PROTO_SRCS:%.cpp=$(BUILD)/%.o)

# the engines and effects of the module (see src/audio/module.h)
MODULE_SRCS := src/audio/eng_accord.cpp src/audio/eng_throat.cpp src/audio/eng_morpho.cpp src/audio/eng_room.cpp src/audio/eng_nand.cpp \
               src/audio/eng_wires.cpp src/audio/eng_hive.cpp src/audio/eng_spiral.cpp src/audio/eng_ghost.cpp \
               src/audio/eng_bounce.cpp src/audio/eng_frost.cpp src/audio/eng_bitrot.cpp \
               src/audio/fx_ruin.cpp src/audio/fx_swarm.cpp src/audio/fx_catmap.cpp src/audio/fx_zeno.cpp src/audio/fx_xrun.cpp

APP_SRCS := src/app/main.cpp src/app/touch_mode.cpp src/app/capture_mode.cpp src/app/header.cpp \
            src/app/generate_mode.cpp src/audio/sequencer.cpp \
            src/core/phrase.cpp src/core/midi_file.cpp src/core/phrase_store.cpp \
            src/capture/recorder.cpp src/capture/library.cpp \
            src/audio/synth.cpp src/audio/engines.cpp src/audio/tables.cpp \
            src/core/scale.cpp src/core/settings.cpp src/core/util.cpp \
            src/ui/widgets.cpp src/ui/scope_view.cpp src/platform/diag.cpp src/platform/battery.cpp \
            src/platform/flash_daemon.cpp $(MODULE_SRCS) $(PLATFORM_SRCS)
APP_OBJS := $(APP_SRCS:%.cpp=$(BUILD)/%.o)

all: $(BUILD)/fragments $(BUILD)/fragments-proto $(BUILD)/fragments-vtrun

$(BUILD)/fragments: $(APP_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS) $(APP_LIBS)

$(BUILD)/fragments-proto: $(PROTO_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/fragments-vtrun: src/tools/vtrun.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# The version string is baked into these objects: rebuild them when the build id changes.
$(BUILD)/src/proto/main.o $(BUILD)/src/app/main.o $(BUILD)/src/platform/diag.o \
    $(BUILD)/src/capture/recorder.o: $(wildcard .build-id)

clean:
	rm -rf $(BUILD)

.PHONY: all clean
-include $(PROTO_OBJS:.o=.d) $(APP_OBJS:.o=.d)
