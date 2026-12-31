# Builds the Wii version of the game: build_wii/feed_wega.dol, for the Homebrew Channel.
#   make -C wii                   the game, and the folder for the SD card in build_wii/apps
#   make -C wii SOUNDS=1          a test build that writes down every sound, for tools/check_sounds.py
#   make -C wii TEST=1 [EVENT=n] [ONLINE=1] [OLD=1]     a test build that plays itself (see the DS's Makefile)
# The pictures and models come from tools/make_wii.py.
.SUFFIXES:
ifeq ($(strip $(DEVKITPPC)),)
$(error "Please set DEVKITPPC in your environment")
endif

SUFFIX	:=	$(if $(TEST),_test)$(if $(EVENT),_event$(EVENT))$(if $(ONLINE),_online)$(if $(TOUR),_tour)$(if $(ICY),_icy$(ICY))$(if $(CLUMSY),_clumsy$(CLUMSY))$(if $(HOST),_local)$(if $(SOUNDS),_sounds)$(NAME)
include $(DEVKITPPC)/wii_rules

ifneq ($(BUILDDIR),$(CURDIR))
export HERE	:=	$(CURDIR)
export TOP	:=	$(abspath $(CURDIR)/..)
export OUTPUT	:=	$(TOP)/build_wii/feed_wega$(SUFFIX)
export VPATH	:=	$(TOP)/port:$(TOP)/source:$(CURDIR)/source:$(CURDIR)
export BUILD	:=	$(TOP)/build_wii$(if $(SUFFIX),$(SUFFIX),_release)
export DEPSDIR	:=	$(BUILD)
APP	:=	$(TOP)/build_wii/apps/feed_wega
.PHONY: all clean
all:
	@mkdir -p $(BUILD) $(TOP)/build_wii
	@$(MAKE) BUILDDIR=`cd $(BUILD) && pwd` --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
	@$(if $(SUFFIX),,rm -fr $(APP) && mkdir -p $(APP) && cp $(OUTPUT).dol $(APP)/boot.dol && cp $(HERE)/files/* $(HERE)/icon.png $(APP)/ && sed "s/VERSION/`cat $(TOP)/version_name`/" $(HERE)/meta.xml > $(APP)/meta.xml)
clean:
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).dol
else

FLAGS	:=	-DPORT $(if $(TEST),-DAUTOPLAY) $(if $(EVENT),-DFIRST_EVENT=$(EVENT)) $(if $(ONLINE),-DPLAY_ONLINE) $(if $(TOUR),-DTOUR) $(if $(HOST),-DLOCAL_SERVER=$(HOST)) $(if $(SHOTS),-DSHOT_EVERY=$(SHOTS)) $(if $(ICY),-DICY=$(ICY)) $(if $(EASE),-DEASE=$(EASE)) $(if $(STOP),-DSTOP_AFTER=$(STOP)) $(if $(PADS),-DPADTEST) $(if $(SOUNDS),-DSOUNDTEST) -DCLUMSY=$(if $(CLUMSY),$(CLUMSY),0) \
		-DGAME_VERSION=$(if $(OLD),1,$(shell cat $(TOP)/version)) -DVERSION_NAME=\"$(shell cat $(TOP)/version_name)\"
CFLAGS	=	-g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-missing-braces -Wno-address-of-packed-member -O2 -ffunction-sections -fdata-sections $(MACHDEP) $(INCLUDE) $(FLAGS)
INCLUDE	:=	-Dnet_send=wire_send -Dnet_read=wire_read -iquote $(TOP)/include -iquote $(TOP)/port -I$(TOP)/port/include -I$(BUILD) -I$(LIBOGC_INC)
ASFLAGS	:=	-g $(MACHDEP) -Wa,-I../wii,-I../data
LDFLAGS	=	-g $(MACHDEP) -Wl,--gc-sections -Wl,-Map,$(notdir $@).map
LIBS	:=	-lfat -lwiiuse -lbte -logc -lm
LIBPATHS	:=	-L$(LIBOGC_LIB)
LD	:=	$(CC)
OFILES	:=	$(patsubst %.c,%.o,$(filter-out video.c link.c tape_ds.c,$(notdir $(wildcard $(TOP)/source/*.c)))) $(patsubst %.c,%.o,$(filter-out link.c,$(notdir $(wildcard $(TOP)/port/*.c $(HERE)/source/*.c)))) data.o

$(OUTPUT).dol:	$(OUTPUT).elf
$(OUTPUT).elf:	$(OFILES)
hw_main.o hw_video.o hw_link.o: INCLUDE := -I$(LIBOGC_INC)
data.o:	data.S $(HERE)/ui_pal.bin $(wildcard $(TOP)/data/*.bin)
net.o lobby.o patch.o screens.o: $(TOP)/version $(TOP)/version_name
-include $(BUILD)/*.d
endif
