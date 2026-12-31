# Builds the 3DS version of the game: feed_wega.3dsx for the Homebrew Launcher, and feed_wega.cia.
#   make -C 3ds                   the game
#   make -C 3ds TEST=1 [EVENT=n] [ONLINE=1]     a test build that plays itself (see the DS's Makefile)
# The pictures and models come from tools/make_hd.py, make_hd_mesh.py and then make_3ds.py.
.SUFFIXES:
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment")
endif

SUFFIX	:=	$(if $(TEST),_test)$(if $(EVENT),_event$(EVENT))$(if $(ONLINE),_online)$(if $(TOUR),_tour)$(if $(ICY),_icy$(ICY))$(if $(MENUS),_menus)$(if $(CLUMSY),_clumsy$(CLUMSY))$(if $(HD),_hd)$(if $(HOST),_local)$(NAME)
APP_TITLE	:=	Feed Wega
APP_DESCRIPTION	:=	Don't cross the ring
APP_AUTHOR	:=	Feed Wega
include $(DEVKITARM)/3ds_rules

ifneq ($(BUILDDIR),$(CURDIR))
export HERE	:=	$(CURDIR)
export TOP	:=	$(abspath $(CURDIR)/..)
export OUTPUT	:=	$(TOP)/build_3ds/feed_wega$(SUFFIX)
export VPATH	:=	$(TOP)/port:$(TOP)/source:$(CURDIR)/source:$(CURDIR)
export BUILD	:=	$(TOP)/build_3ds$(if $(SUFFIX),$(SUFFIX),_release)
export DEPSDIR	:=	$(BUILD)
.PHONY: all clean
all:
	@mkdir -p $(BUILD) $(TOP)/build_3ds
	@$(MAKE) BUILDDIR=`cd $(BUILD) && pwd` --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
	@$(if $(SUFFIX),,cp $(OUTPUT).3dsx $(OUTPUT).cia $(TOP)/)		# feed_wega.elf in the main folder is the DS's
clean:
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).3dsx $(OUTPUT).cia $(OUTPUT).smdh
else

APP_ICON	:=	$(HERE)/icon.png
ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
FLAGS	:=	-DPORT -D__3DS__ $(if $(TEST),-DAUTOPLAY) $(if $(EVENT),-DFIRST_EVENT=$(EVENT)) $(if $(ONLINE),-DPLAY_ONLINE) $(if $(TOUR),-DTOUR) $(if $(MENUS),-DMENUTEST) $(if $(HOST),-DLOCAL_SERVER) $(if $(HD),-DHDTEST=$(HD)) $(if $(SHOTS),-DSHOT_EVERY=$(SHOTS)) $(if $(DEEP),-DSLIDER=$(DEEP)) $(if $(ICY),-DICY=$(ICY)) $(if $(EASE),-DEASE=$(EASE)) $(if $(SLOW),-DSLOW=$(SLOW)) -DCLUMSY=$(if $(CLUMSY),$(CLUMSY),0) \
		-DGAME_VERSION=$(if $(OLD),1,$(shell cat $(TOP)/version)) -DVERSION_NAME=\"$(shell cat $(TOP)/version_name)\"
CFLAGS	=	-g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-missing-braces -O2 -mword-relocations -ffunction-sections -fdata-sections $(ARCH) $(INCLUDE) $(FLAGS)
INCLUDE	:=	-iquote $(TOP)/include -iquote $(TOP)/port -I$(TOP)/port/include -I$(BUILD) -I$(CTRULIB)/include
ASFLAGS	:=	-g $(ARCH) -I$(TOP)/data
LDFLAGS	=	-specs=3dsx.specs -g $(ARCH) -Wl,--gc-sections -Wl,-Map,$(notdir $*.map)
LIBS	:=	-lcitro3d -lctru -lm
LIBPATHS	:=	-L$(CTRULIB)/lib
LD	:=	$(CC)
OFILES	:=	$(patsubst %.c,%.o,$(filter-out video.c link.c tape_ds.c,$(notdir $(wildcard $(TOP)/source/*.c)))) $(patsubst %.c,%.o,$(notdir $(wildcard $(TOP)/port/*.c $(HERE)/source/*.c))) \
		data.o pa_data.o scene.shbin.o
_3DSXFLAGS	:=	--smdh=$(OUTPUT).smdh --romfs=$(HERE)/romfs
MAKEROM	:=	$(TOP)/tools/3ds/makerom/makerom.exe
CARD	:=	-DAPP_ENCRYPTED=false -rsf $(HERE)/cia.rsf -icon $(OUTPUT).smdh -banner $(HERE)/banner.bnr

.PHONY: both
both:	$(OUTPUT).3dsx $(if $(SUFFIX),$(if $(CIA),$(OUTPUT).cia),$(OUTPUT).cia)	# CIA=1 makes one of a test build as well
$(OUTPUT).3dsx:	$(OUTPUT).elf $(OUTPUT).smdh $(wildcard $(HERE)/romfs/*)
$(OUTPUT).elf:	$(OFILES)
$(OUTPUT).cia:	$(OUTPUT).elf $(OUTPUT).smdh $(HERE)/cia.rsf $(HERE)/banner.bnr $(wildcard $(HERE)/romfs/*)
	@cd $(HERE) && $(MAKEROM) -f cia -o $@ -elf $(OUTPUT).elf $(CARD) -target t -exefslogo
	@echo built ... $(notdir $@)

hw_video.o:	scene.shbin.o
%.shbin.o %_shbin.h:	%.shbin
	@$(bin2o)
data.o pa_data.o:	$(wildcard $(TOP)/data/*.bin)
net.o lobby.o patch.o screens.o: $(TOP)/version $(TOP)/version_name
-include $(BUILD)/*.d
endif
