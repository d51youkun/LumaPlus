#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

include $(DEVKITARM)/3ds_rules

export CTRPF_REVISION		:=	$(shell printf "%s.r%s" "$$(git describe --abbrev=0)" "$$(git rev-list --count HEAD)")
export CTRPF_VERSION_MAJOR	:=	$(shell git describe --always --tags | cut -f1 -d- | cut -f1 -d.)
export CTRPF_VERSION_MINOR	:=	$(shell git describe --always --tags | cut -f1 -d- | cut -f2 -d.)
export CTRPF_VERSION_BUILD	:=	$(shell git describe --always --tags | cut -f1 -d- | cut -f3 -d.)
export COMMIT			:=	$(shell git rev-parse --short=8 HEAD)
export COMPILE_DATE 	:=  $(shell date -u +"%Y-%m-%dT%H:%M:%S%Z")

#---------------------------------------------------------------------------------
# Build configuration: the features built into the library, and some settings
# (described in include/CTRPluginFrameworkImpl/Config.hpp). The defaults below
# build everything. A fork sets its own values in config.mk next to this
# Makefile (or the file CTRPF_CONFIG names), which is included if it exists,
# so that it never needs to change this Makefile. Changing a value rebuilds
# the library.
#---------------------------------------------------------------------------------
export CTRPF_CONFIG	?=	$(CURDIR)/config.mk
-include $(CTRPF_CONFIG)

export ENABLE_LINK_TIME_OPTIMIZATIONS	?=	0

export CTRPF_FEATURE_ACTION_REPLAY		?=	1
export CTRPF_FEATURE_SEARCH			?=	1
export CTRPF_FEATURE_HEX_EDITOR		?=	1
export CTRPF_FEATURE_GAME_GUIDE		?=	1
export CTRPF_FEATURE_RAM_DUMPER		?=	1
export CTRPF_FEATURE_SCREENSHOTS		?=	1
export CTRPF_FEATURE_TOOLS_MISC		?=	1
export CTRPF_FEATURE_TOOLS_SETTINGS		?=	1
export CTRPF_FEATURE_FLOATING_BUTTON		?=	1
export CTRPF_FEATURE_BACKGROUNDS		?=	1
export CTRPF_FEATURE_FAVORITES		?=	1
export CTRPF_FEATURE_HOTKEYS_SETTINGS		?=	1
export CTRPF_FEATURE_HOME_TYPE0_LAYOUT	?=	1
export CTRPF_FEATURE_CRO_HOOK		?=	1
export CTRPF_FEATURE_ROMFS		?=	1

export CTRPF_SCHEDULER_APPCORE_ONLY		?=	0
export CTRPF_SCHEDULER_APPCORE_PRIORITY	?=	0x20
export CTRPF_SCHEDULER_STACK_SIZE		?=	0x1000
export CTRPF_INTERNAL_THREAD_AFFINITY	?=	-1
export CTRPF_CONFIG_MISMATCH_NOTIFY		?=	1
export CTRPF_SYSTEM_HEAP_SIZE		?=	0x100000

CONFIG_VARS	:=	CTRPF_FEATURE_ACTION_REPLAY CTRPF_FEATURE_SEARCH CTRPF_FEATURE_HEX_EDITOR \
				CTRPF_FEATURE_GAME_GUIDE CTRPF_FEATURE_RAM_DUMPER CTRPF_FEATURE_SCREENSHOTS \
				CTRPF_FEATURE_TOOLS_MISC CTRPF_FEATURE_TOOLS_SETTINGS CTRPF_FEATURE_FLOATING_BUTTON \
				CTRPF_FEATURE_BACKGROUNDS CTRPF_FEATURE_FAVORITES CTRPF_FEATURE_HOTKEYS_SETTINGS \
				CTRPF_FEATURE_HOME_TYPE0_LAYOUT CTRPF_FEATURE_CRO_HOOK CTRPF_FEATURE_ROMFS \
				CTRPF_SCHEDULER_APPCORE_ONLY CTRPF_SCHEDULER_APPCORE_PRIORITY CTRPF_SCHEDULER_STACK_SIZE \
				CTRPF_INTERNAL_THREAD_AFFINITY CTRPF_CONFIG_MISMATCH_NOTIFY CTRPF_SYSTEM_HEAP_SIZE

# Source files of the features left out (file names, as in CPPFILES and SFILES)
CONFIG_EXCLUDED	:=
ifeq ($(CTRPF_FEATURE_ACTION_REPLAY),0)
CONFIG_EXCLUDED	+=	ARCode.cpp ARCodeEditor.cpp ARCodeLoader.cpp ARCodeWrite.cpp ARHandler.cpp \
					MenuEntryActionReplay.cpp PluginMenuActionReplay.cpp ARExecuteRoutine.s
endif
ifeq ($(CTRPF_FEATURE_SEARCH),0)
CONFIG_EXCLUDED	+=	Search32.cpp Search32_FirstSearchSpecified.cpp Search32_SecondSearchSpecified.cpp \
					Search32_SecondSearchUnknown.cpp Search32_SubsidiarySearchSpecified.cpp \
					Search32_SubsidiarySearchUnknown.cpp SearchBase.cpp PluginMenuSearch.cpp PluginMenu_SearchMenu.cpp
endif
ifeq ($(CTRPF_FEATURE_HEX_EDITOR),0)
CONFIG_EXCLUDED	+=	HexEditor.cpp arm_disasm.cpp
endif
ifeq ($(CTRPF_FEATURE_GAME_GUIDE),0)
CONFIG_EXCLUDED	+=	GuideReader.cpp
endif
ifeq ($(CTRPF_FEATURE_RAM_DUMPER),0)
CONFIG_EXCLUDED	+=	GatewayRAMDumper.cpp
endif
ifeq ($(CTRPF_FEATURE_SCREENSHOTS),0)
CONFIG_EXCLUDED	+=	Screenshot.cpp
endif
ifeq ($(CTRPF_FEATURE_FLOATING_BUTTON),0)
CONFIG_EXCLUDED	+=	FloatinButton.cpp
endif
ifeq ($(CTRPF_FEATURE_CRO_HOOK),0)
CONFIG_EXCLUDED	+=	LoadCROHooked.s
endif
ifeq ($(CTRPF_FEATURE_ROMFS),0)
CONFIG_EXCLUDED	+=	RomFS.cpp
endif

#ifeq ($(strip $(CTRPF_REVISION)),)
#	export CTRPF_REVISION			:=	v0.0.0-0
#	export CTRPF_VERSION_MAJOR	:=	0
#	export CTRPF_VERSION_MINOR	:=	0
#	export CTRPF_VERSION_BUILD	:=	0
#endif

LIBCWAV_VERSION	:=	v1.1

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# DATA is a list of directories containing data files
# INCLUDES is a list of directories containing header files
#---------------------------------------------------------------------------------
TARGET		:=	ctrpf
#BUILD		:=	build
SOURCES		:=	source \
				source/CTRPluginFramework \
				source/CTRPluginFramework/Graphics \
				source/CTRPluginFramework/Menu \
				source/CTRPluginFramework/Sound \
				source/CTRPluginFramework/System \
				source/CTRPluginFramework/Utils \
				source/CTRPluginFrameworkImpl \
				source/CTRPluginFrameworkImpl/ActionReplay \
				source/CTRPluginFrameworkImpl/Disassembler \
				source/CTRPluginFrameworkImpl/Graphics \
				source/CTRPluginFrameworkImpl/Graphics/Icons \
				source/CTRPluginFrameworkImpl/Menu \
				source/CTRPluginFrameworkImpl/Search \
				source/CTRPluginFrameworkImpl/Sound \
				source/CTRPluginFrameworkImpl/System \
				source/CTRPluginFrameworkImpl/System/Services \
				source/ctrulibExtension \
				source/ctrulibExtension/allocator \
				source/ctrulibExtension/gpu \
				source/ctrulibExtension/services \
				source/ctrulibExtension/system \
				source/ctrulibExtension/util/utf \
				source/ctrulibExtension/util/rbtree \
				source/lodepng


#DATA		:=	data
INCLUDES	:=	include

#---------------------------------------------------------------------------------
# ICONS: the built-in icons, PNG files converted at build time to C arrays in the
# packed format (see CustomIcon.hpp) by tools/icon2c.py (Python 3, standard library)
#---------------------------------------------------------------------------------
ICONS		:=	source/CTRPluginFrameworkImpl/Graphics/Icons
export PYTHON		?=	python3
export ICON2C		?=	$(CURDIR)/tools/icon2c.py
export ICON_ALPHA_BITS	?=	2

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

DEFINES	:=	-DCTRPF_VERSION_MAJOR="\"$(CTRPF_VERSION_MAJOR)\"" -DCTRPF_VERSION_MINOR="\"$(CTRPF_VERSION_MINOR)\"" \
			-DCTRPF_VERSION_BUILD="\"$(CTRPF_VERSION_BUILD)\"" -DCOMMIT_HASH="\"$(COMMIT)\"" -DCOMPILE_DATE="\"$(COMPILE_DATE)\""

DEFINES	+=	$(foreach var,$(CONFIG_VARS),-D$(var)=$($(var)))

GCC11_FALSEPOSITIVES := -Wno-array-bounds -Wno-stringop-overflow -Wno-stringop-overread
CFLAGS	:=	-Wall -Werror -Wno-psabi -mword-relocations \
			-ffunction-sections \
			-fdata-sections \
			$(GCC11_FALSEPOSITIVES) \
			$(ARCH) \
			$(BUILD_CFLAGS) $(G)

CFLAGS	+=	$(INCLUDE) -D__3DS__ $(DEFINES)

ASFLAGS	:=	$(G) $(ARCH) $(INCLUDE) -Os -Wl,$(WL)--gc-sections

ifneq ($(ENABLE_LINK_TIME_OPTIMIZATIONS), 0)
	CFLAGS += -flto=auto -ffat-lto-objects
	ASFLAGS += -flto=auto -ffat-lto-objects
endif

CXXFLAGS 	:= $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++20

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBS	:= -lctru -lm -lcwav -lncsnd
LIBDIRS	:= $(CTRULIB) $(CURDIR)/libcwav $(CURDIR)/libcwav/libncsnd

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
					$(foreach dir,$(DATA),$(CURDIR)/$(dir))

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(filter-out $(CONFIG_EXCLUDED),$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp))))
SFILES		:=	$(filter-out $(CONFIG_EXCLUDED),$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s))))
PNGFILES	:=	$(notdir $(wildcard $(ICONS)/*.png))
#BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
#---------------------------------------------------------------------------------
	export LD	:=	$(CC)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
	export LD	:=	$(CXX)
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

export OFILES_BIN	:=	#$(addsuffix .o,$(BINFILES))
export OFILES_SRC	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)

export HFILES_BIN	:=	$(addsuffix .h,$(subst .,_,$(BINFILES)))

export OFILES_ICON	:=	$(PNGFILES:.png=.icon.o)

export OFILES	:=	$(OFILES_BIN) $(OFILES_SRC) $(OFILES_ICON)

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
					$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
					-I.

.PHONY: clean all

#---------------------------------------------------------------------------------
all: lib/libctrpf.a lib/libctrpfd.a

dist-bin: all
	@tar --exclude=*~ -cjf libctrpf-$(CTRPF_REVISION).tar.bz2 include/CTRPluginFramework include/CTRPluginFramework.hpp lib

dist-src:
	@tar --exclude=*~ -cjf libctru-src-$(CTRPF_REVISION).tar.bz2 include source data Makefile Doxyfile

dist: dist-bin #dist-src

install: dist
	@rm -rf $(DESTDIR)$(DEVKITPRO)/libctrpf
	@mkdir -p $(DESTDIR)$(DEVKITPRO)/libctrpf
	@bzip2 -cd libctrpf-$(CTRPF_REVISION).tar.bz2 | tar -xf - -C $(DESTDIR)$(DEVKITPRO)/libctrpf
	@echo "CTRPF was successfully installed in $(DESTDIR)$(DEVKITPRO)/libctrpf"

libcwav-update:
	@git submodule update --init --recursive

libcwav-build: libcwav-update
	@cd libcwav/libncsnd && $(MAKE)
	@cd libcwav && CFLAGS='-DCWAV_DISABLE_DSP' $(MAKE)

lib:
	@[ -d $@ ] || mkdir -p $@

release:
	@[ -d $@ ] || mkdir -p $@

debug:
	@[ -d $@ ] || mkdir -p $@

lib/libctrpf.a : SHELL := /bin/bash
lib/libctrpf.a : libcwav-build lib release
	@$(MAKE) BUILD=release OUTPUT=$(CURDIR)/$@ WL=--strip-discarded,--strip-debug, \
	BUILD_CFLAGS="-DNDEBUG=1 -Os -fomit-frame-pointer" DEPSDIR=$(CURDIR)/release \
	--no-print-directory -C release	-f $(CURDIR)/Makefile
	@rm release/PluginMenuTools.o # Force update of revision, date etc
	@cp $(CURDIR)/libcwav/lib/libcwav.a lib/libcwav.a
	@cp $(CURDIR)/libcwav/libncsnd/lib/libncsnd.a lib/libncsnd.a
	@mv $@ $@tmp
	@$(AR) -M <<< $$'create $@ \naddlib $@tmp \naddlib lib/libcwav.a\naddlib lib/libncsnd.a\nsave\nend'
	@rm $@tmp
	@rm lib/libcwav.a
	@rm lib/libncsnd.a

lib/libctrpfd.a : SHELL := /bin/bash
lib/libctrpfd.a : libcwav-build lib debug
	@$(MAKE) BUILD=debug OUTPUT=$(CURDIR)/$@ BUILD_CFLAGS="-DDEBUG=1" G=-g \
	DEPSDIR=$(CURDIR)/debug --no-print-directory -C debug -f $(CURDIR)/Makefile
	@rm debug/PluginMenuTools.o # Force update of revision, date etc.
	@cp $(CURDIR)/libcwav/lib/libcwav.a lib/libcwav.a
	@cp $(CURDIR)/libcwav/libncsnd/lib/libncsnd.a lib/libncsnd.a
	@mv $@ $@tmp
	@$(AR) -M <<< $$'create $@ \naddlib $@tmp \naddlib lib/libcwav.a\naddlib lib/libncsnd.a\nsave\nend'
	@rm $@tmp
	@rm lib/libcwav.a
	@rm lib/libncsnd.a

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr release debug lib docs libcwav

#---------------------------------------------------------------------------------
else

DEPENDS	:=	$(OFILES:.o=.d)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(OUTPUT)	:	$(OFILES)

$(OFILES_SRC) : $(HFILES_BIN) $(wildcard $(CTRPF_CONFIG))

#---------------------------------------------------------------------------------
%.bin.o	%_bin.h :	%.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)

#---------------------------------------------------------------------------------
# icons: <name>.png -> <name>.icon.c (defines <name>_array and unsigned char *<name>)
#---------------------------------------------------------------------------------
.SECONDARY: $(OFILES_ICON:.o=.c)
%.icon.c :	%.png $(ICON2C)
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(PYTHON) $(ICON2C) $< $@ --name $* --alpha-bits $(ICON_ALPHA_BITS)


-include $(DEPENDS)

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------