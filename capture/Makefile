# Luma+ default plugin (default.3gx) - written for Luma+.
#
# Build:
#   source ../../toolchain/env.sh
#   make            # needs ../libctrpf/Library/lib/libctrpf.a built first
#   make clean
#
# CTRPFLIB points at the Luma+ libctrpf fork by default; override it to
# build against another libctrpf install (include/ + lib/ layout).

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR  := $(CURDIR)
include $(DEVKITARM)/3ds_rules

CTRPFLIB ?= $(TOPDIR)/../plugin/libctrpf/Library

TARGET  := Capture
PLGINFO := capture.plgInfo
BUILD   := Build

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := $(ARCH) -Os -mword-relocations -fomit-frame-pointer \
            -ffunction-sections -fdata-sections -fno-strict-aliasing \
            -Wall -D__3DS__ \
            -I$(CTRPFLIB)/include -I$(CTRULIB)/include -I$(PORTLIBS)/include
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11
LDFLAGS  := -T $(TOPDIR)/3gx.ld $(ARCH) -Os \
            -Wl,--gc-sections,--strip-discarded,--strip-debug
LIBPATHS := -L$(CTRPFLIB)/lib -L$(CTRULIB)/lib -L$(PORTLIBS)/lib
LIBS     := -lctrpf -lctru -lm

.PHONY: all clean
all: $(TARGET).3gx

$(BUILD)/main.o: Sources/main.cpp
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(TARGET).elf: $(BUILD)/main.o 3gx.ld
	$(CXX) $(LDFLAGS) -o $@ $< $(LIBPATHS) $(LIBS)

$(TARGET).3gx: $(TARGET).elf $(PLGINFO)
	3gxtool -s $< $(PLGINFO) $@
	@echo "built $@"

clean:
	rm -rf $(BUILD) $(TARGET).elf $(TARGET).3gx
