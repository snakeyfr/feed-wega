# Builds feed_wega.nds, which runs on the DS and switches on extras on the DSi.
#   make                          the game
#   make TEST=1 [DAY=n] [EVENT=n] [DSI=1] [ONLINE=1] [TOUR=1] [CLUMSY=1]
#                                 a test build that plays itself, optionally from a later
#                                 shift, with one kind of event over and over (1 attack, 2 power,
#                                 3 cooling, 4 misery, 5 Maltigis), as a DSi, or walking up to Wega
# The art, sounds and music come from the scripts in tools/ (Python 3, no packages, and ffmpeg).
.SUFFIXES:
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment")
endif
NITRO_FILES	:=	$(TOPDIR)/files
include $(DEVKITARM)/ds_rules

SUFFIX	:=	$(if $(TEST),_test)$(DAY)$(if $(EVENT),_event$(EVENT))$(if $(DSI),_dsi)$(if $(ONLINE),_online)$(if $(TOUR),_tour)$(if $(ICY),_icy$(ICY))$(if $(MENUS),_menus)$(if $(CLUMSY),_clumsy$(CLUMSY))
TARGET	:=	feed_wega$(SUFFIX)
BUILD	:=	build$(SUFFIX)

GAME_TITLE	:=	Feed Wega
GAME_SUBTITLE1	:=	Don't cross the ring
GAME_SUBTITLE2	:=	DS and DSi
GAME_ICON	:=	$(TOPDIR)/icon.bmp

ARCH	:=	-march=armv5te -mtune=arm946e-s -mthumb
CFLAGS	=	-g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -O2 -ffunction-sections -fdata-sections \
		$(ARCH) $(INCLUDE) -DARM9 -Wno-builtin-macro-redefined -D__FILE__=\"game\" $(if $(TEST),-DAUTOPLAY) $(if $(DAY),-DFIRST_DAY=$(DAY)) $(if $(EVENT),-DFIRST_EVENT=$(EVENT)) $(if $(DSI),-DFORCE_DSI) $(if $(ONLINE),-DPLAY_ONLINE) $(if $(TOUR),-DTOUR) $(if $(MENUS),-DMENUTEST) -DGAME_VERSION=$(shell cat $(TOPDIR)/version) -DVERSION_NAME=\"$(shell cat $(TOPDIR)/version_name)\" $(if $(ICY),-DICY=$(ICY)) -DCLUMSY=$(if $(CLUMSY),$(CLUMSY),0)
ASFLAGS	=	-g $(ARCH) -I$(TOPDIR)/data
LDFLAGS	=	-specs=ds_arm9.specs -g $(ARCH) -Wl,--gc-sections -Wl,--wrap=wlmgrSetEventHandler -Wl,--wrap=wlmgrAssociate -Wl,-Map,$(notdir $*.map)
LIBS	:=	-lfat -lmm9 -ldswifi9 -lnds9

ifneq ($(BUILDDIR),$(CURDIR))
export TOPDIR	:=	$(CURDIR)
export OUTPUT	:=	$(CURDIR)/$(TARGET)
export VPATH	:=	$(CURDIR)/source
export DEPSDIR	:=	$(CURDIR)/$(BUILD)
export OFILES	:=	$(patsubst %.c,%.o,$(notdir $(wildcard source/*.c))) art_data.o pa_data.o
export INCLUDE	:=	-iquote $(CURDIR)/include -I$(LIBNDS)/include -I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	-L$(LIBNDS)/lib
export LD	:=	$(CC)

.PHONY: $(BUILD) clean
$(BUILD):
	@mkdir -p $@
	@$(MAKE) BUILDDIR=`cd $(BUILD) && pwd` --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	@rm -fr $(BUILD) $(TARGET).elf $(TARGET).nds
else

$(OUTPUT).nds:	$(OUTPUT).elf $(GAME_ICON) $(TOPDIR)/files/music.bin
$(OUTPUT).elf:	$(OFILES)
art_data.o pa_data.o:	$(wildcard $(TOPDIR)/data/*.bin)

# Long sums and the music need ARM instructions, and a new version number has to reach everything that uses it.
crypto.o tape.o: ARCH := -march=armv5te -mtune=arm946e-s -marm
net.o lobby.o patch.o screens.o: $(TOPDIR)/version $(TOPDIR)/version_name

-include $(DEPSDIR)/*.d
endif
