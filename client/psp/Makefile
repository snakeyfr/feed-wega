# Builds the PSP version of the game: build_psp/PSP/GAME/feed_wega, for the Memory Stick.
#   make -C psp                   the game
#   make -C psp TEST=1 [EVENT=n] [ONLINE=1] [OLD=1] [HOST=port] [OLDEST=1]     a test build that plays itself (see the DS's Makefile)
# Needs the PSPDEV toolkit. The pictures and models come from tools/make_psp.mjs.
SUFFIX	:=	$(if $(TEST),_test)$(if $(EVENT),_event$(EVENT))$(if $(ONLINE),_online)$(if $(HOST),_local)$(if $(OLDEST),_oldest)$(if $(PROFILE),_profile)$(if $(PIECETEST),_pieces)$(if $(TOUR),_tour)

ifeq ($(BUILDDIR),)
export HERE	:=	$(CURDIR)
export TOP	:=	$(abspath $(CURDIR)/..)
BUILD	:=	$(TOP)/build_psp/make$(if $(SUFFIX),$(SUFFIX),_release)
GAME	:=	$(TOP)/build_psp/$(if $(SUFFIX),test$(SUFFIX),PSP/GAME)/feed_wega
.PHONY: all clean
all:
	@mkdir -p $(BUILD) $(GAME)
	@$(MAKE) BUILDDIR=$(BUILD) --no-print-directory -C $(BUILD) -f $(HERE)/Makefile
	@cp $(BUILD)/EBOOT.PBP $(GAME)/ && cp -ru $(HERE)/files/* $(GAME)/
clean:
	@rm -fr $(BUILD)
else

VPATH	:=	$(TOP)/port:$(TOP)/source:$(HERE)/source:$(HERE)
FLAGS	:=	-DPORT $(if $(TEST),-DAUTOPLAY) $(if $(EVENT),-DFIRST_EVENT=$(EVENT)) $(if $(ONLINE),-DPLAY_ONLINE) $(if $(TOUR),-DTOUR) $(if $(HOST),-DLOCAL_SERVER=$(HOST)) $(if $(ICY),-DICY=$(ICY)) $(if $(EASE),-DEASE=$(EASE)) $(if $(OLDEST),-DOLDEST) $(if $(PROFILE),-DPROFILE) $(if $(PIECETEST),-DPIECETEST) -DCLUMSY=$(if $(CLUMSY),$(CLUMSY),0) \
		-DGAME_VERSION=$(if $(OLD),1,$(shell cat $(TOP)/version)) -DVERSION_NAME=\"$(shell cat $(TOP)/version_name)\"
TARGET	:=	feed_wega
comma	:=	,
OBJS	:=	$(patsubst %.c,%.o,$(filter-out video.c link.c tape_ds.c,$(notdir $(wildcard $(TOP)/source/*.c)))) $(patsubst %.c,%.o,$(notdir $(wildcard $(TOP)/port/*.c $(HERE)/source/*.c))) data.o
CFLAGS	:=	-g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-missing-braces -Wno-address-of-packed-member -Wno-parentheses -O2 -G0 -fno-math-errno -ffinite-math-only -fno-signed-zeros -fno-trapping-math -ffunction-sections -fdata-sections -MMD $(FLAGS) \
		-Dnet_send=wire_send -Dnet_read=wire_read -iquote $(TOP)/include -iquote $(TOP)/port -I$(TOP)/port/include
ASFLAGS	:=	-Wa,-I$(HERE),-I$(TOP)/data
# Those that the C library brings in later have to come at once: the PSP wants each library's functions in one row.
TOGETHER	:=	sceUtilityGetSystemParamInt $(addprefix sceNetInet,Close Connect Recv Send Setsockopt Socket GetErrno InetAton) $(addprefix sceNetResolver,Create Delete StartNtoA)
LIBS	:=	$(addprefix -Wl$(comma)-u$(comma),$(TOGETHER)) -lpspgu -lpspge -lpspdisplay -lpspaudio -lpspctrl -lpsppower -lpsputility -lpspnet_apctl -lpspnet_resolver -lpspnet_inet -lpspnet -lpspdebug -lm
BUILD_PRX	:=	1
PSP_LARGE_MEMORY	:=	1
EXTRA_TARGETS	:=	EBOOT.PBP
PSP_EBOOT_TITLE	:=	Feed Wega
PSP_EBOOT_ICON	:=	$(HERE)/icon.png
PSPSDK	:=	$(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
hw_main.o hw_video.o: CFLAGS := $(filter-out -iquote $(TOP)/include $(TOP)/port -I$(TOP)/port/include,$(CFLAGS))
data.o:	data.S $(HERE)/ui_pal.bin $(wildcard $(TOP)/data/*.bin)
net.o lobby.o patch.o screens.o: $(TOP)/version $(TOP)/version_name
-include *.d
endif
