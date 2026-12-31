# Builds the Wii U version of the game: build_wiiu/feed_wega.wuhb, for Aroma.
#   make -C wiiu                   the game, and the folder for the SD card in build_wiiu/wiiu/apps
#   make -C wiiu SOUNDS=1          a test build that writes down every sound, for tools/check_sounds.py
#   make -C wiiu TEST=1 [EVENT=n] [ONLINE=1] [PADS=1]     a test build that plays itself (see the DS's Makefile)
# The pictures and models come from tools/make_wiiu.py, and source/shaders.h from tools/latte.py.
.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment")
endif

SUFFIX	:=	$(if $(TEST),_test)$(if $(EVENT),_event$(EVENT))$(if $(ONLINE),_online)$(if $(TOUR),_tour)$(if $(ICY),_icy$(ICY))$(if $(CLUMSY),_clumsy$(CLUMSY))$(if $(HOST),_local)$(if $(SOUNDS),_sounds)$(if $(PADS),_pads)$(NAME)
APP_NAME	:=	Feed Wega
APP_SHORTNAME	:=	Feed Wega
APP_AUTHOR	:=	Feed Wega
APP_ICON	:=	$(HERE)/icon.png
APP_TV_SPLASH	:=	$(HERE)/splash_tv.png
APP_DRC_SPLASH	:=	$(HERE)/splash_drc.png
include $(DEVKITPRO)/wut/share/wut_rules

ifneq ($(BUILDDIR),$(CURDIR))
export HERE	:=	$(CURDIR)
export TOP	:=	$(abspath $(CURDIR)/..)
export OUTPUT	:=	$(TOP)/build_wiiu/feed_wega$(SUFFIX)
export VPATH	:=	$(TOP)/port:$(TOP)/source:$(CURDIR)/source:$(CURDIR)
export BUILD	:=	$(TOP)/build_wiiu$(if $(SUFFIX),$(SUFFIX),_release)
export DEPSDIR	:=	$(BUILD)
APP	:=	$(TOP)/build_wiiu/wiiu/apps/feed_wega
.PHONY: all clean
all:
	@mkdir -p $(BUILD) $(TOP)/build_wiiu
	@$(MAKE) BUILDDIR=`cd $(BUILD) && pwd` --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
	@$(if $(SUFFIX),,rm -fr $(APP) && mkdir -p $(APP) && cp $(OUTPUT).wuhb $(HERE)/files/* $(APP)/ && cp $(HERE)/README.txt $(TOP)/build_wiiu/)
clean:
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).rpx $(OUTPUT).wuhb
else

FLAGS	:=	-D__WIIU__ -D__WUT__ -DPORT $(if $(TEST),-DAUTOPLAY) $(if $(EVENT),-DFIRST_EVENT=$(EVENT)) $(if $(ONLINE),-DPLAY_ONLINE) $(if $(TOUR),-DTOUR) $(if $(HOST),-DLOCAL_SERVER=$(HOST)) $(if $(SHOTS),-DSHOT_EVERY=$(SHOTS)) $(if $(ICY),-DICY=$(ICY)) $(if $(EASE),-DEASE=$(EASE)) $(if $(STOP),-DSTOP_AFTER=$(STOP)) $(if $(PADS),-DPADTEST) $(if $(SOUNDS),-DSOUNDTEST) -DCLUMSY=$(if $(CLUMSY),$(CLUMSY),0) \
		-DGAME_VERSION=$(if $(OLD),1,$(shell cat $(TOP)/version)) -DVERSION_NAME=\"$(shell cat $(TOP)/version_name)\"
CFLAGS	=	-g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-missing-braces -Wno-address-of-packed-member -O2 -ffunction-sections -fdata-sections $(MACHDEP) $(INCLUDE) $(FLAGS)
WUT	:=	-I$(DEVKITPRO)/wut/include
INCLUDE	:=	-Dnet_send=wire_send -Dnet_read=wire_read -iquote $(TOP)/include -iquote $(TOP)/port -I$(TOP)/port/include -I$(BUILD) $(WUT)
ASFLAGS	:=	-g $(MACHDEP) -Wa,-I$(TOP)/wii -Wa,-I$(TOP)/data
LDFLAGS	=	-g $(MACHDEP) $(RPXSPECS) -Wl,--gc-sections -Wl,-Map,$(notdir $@).map
LIBS	:=	-lwut -lm
LIBPATHS	:=	-L$(DEVKITPRO)/wut/lib
LD	:=	$(CC)
OFILES	:=	$(patsubst %.c,%.o,$(filter-out video.c link.c tape_ds.c,$(notdir $(wildcard $(TOP)/source/*.c)))) $(patsubst %.c,%.o,$(notdir $(wildcard $(TOP)/port/*.c $(HERE)/source/*.c))) data.o

$(OUTPUT).wuhb:	$(OUTPUT).rpx
$(OUTPUT).rpx:	$(OUTPUT).elf
$(OUTPUT).elf:	$(OFILES)
hw_main.o hw_video.o hw_card.o: INCLUDE := $(WUT)
data.o:	$(TOP)/wii/data.S $(TOP)/wii/ui_pal.bin $(wildcard $(TOP)/data/*.bin)
	@$(CC) -x assembler-with-cpp $(ASFLAGS) -c $< -o $@
net.o lobby.o patch.o screens.o: $(TOP)/version $(TOP)/version_name
-include $(BUILD)/*.d
endif
