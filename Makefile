TARGET	= vitastream
OBJS	= src/main.o src/audio.o src/video.o src/firmware.o src/config.o src/settings.o src/audio_relay.o src/audio_route.o src/audio_ctl_core.o \
	  src/vl_input.o src/vl_input_core.o
LIBS	= -lSceSysmemForDriver_stub -lSceThreadmgrForDriver_stub \
	-lSceCpuForDriver_stub -lSceUdcdForDriver_stub \
	-lSceDmacmgrForDriver_stub \
	-lSceDisplayForDriver_stub -lSceIftuForDriver_stub \
	-ltaihenForKernel_stub -ltaihenModuleUtils_stub \
	-lSceSysclibForDriver_stub -lSceIofilemgrForDriver_stub

ifeq ($(DEBUG), 1)
	OBJS	+= debug/log.o debug/draw.o debug/console.o debug/font_data.o
	CFLAGS	+= -DDEBUG -Idebug
endif

ifeq ($(DIAGNOSTIC), 1)
	OBJS	+= src/diagnostic.o
	CFLAGS	+= -DDIAGNOSTIC
endif

ifeq ($(PARALLEL), 0)
	CFLAGS	+= -DUVC_FRAMEBUFFER_COUNT=1
endif

# Issue #4 comparison build: leave the application's PhyCont pool untouched.
# Keep this opt-in and bounded to one buffer; ordinary kernel memory is finite.
ifeq ($(VITALINK_INPUT_BULK), 1)
	CFLAGS	+= -DVITALINK_INPUT_BULK
endif

ifeq ($(VIDEO_KERNEL_POOL), 1)
	CFLAGS	+= -DUVC_VIDEO_KERNEL_POOL -DUVC_FRAMEBUFFER_COUNT=1
endif

# Mirror mode: the Deck's screen sent to the Vita on the vendor interface's OUT endpoint.
# Opt-in and experimental: it adds an alternate setting to interface 4, so the default build
# stays byte-compatible with releases that have been tested on hardware.
ifeq ($(VITALINK_MIRROR), 1)
	OBJS	+= src/vl_mirror.o src/vl_mirror_core.o
	CFLAGS	+= -DVITALINK_MIRROR
endif

PREFIX	= arm-vita-eabi
CC	= $(PREFIX)-gcc
CFLAGS	+= -std=gnu11 -Wl,-q -Wall -O2 -nostartfiles -mcpu=cortex-a9 -mthumb-interwork -Iinclude
LDFLAGS += -Wl,-Ttext-segment=0x0
DEPS	= $(OBJS:.o=.d)

all: $(TARGET).skprx

%.skprx: %.velf
	vita-make-fself -c $< $@

%.velf: %.elf
	vita-elf-create -e $(TARGET).yml $< $@

$(TARGET).elf: $(OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS) $(LIBS)

%.o: %.c
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

.PHONY: clean send test

test:
	$(MAKE) -C tests test

clean:
	@rm -rf $(TARGET).skprx $(TARGET).velf $(TARGET).elf $(OBJS) $(DEPS)

send: $(TARGET).skprx
	curl -q -T $(TARGET).skprx ftp://$(PSVITAIP):1337/ux0:/data/tai/kplugin.skprx
	@echo "Sent."

launch: send
	echo "load_skprx ux0:/data/tai/kplugin.skprx" | nc $(PSVITAIP) 1338
	@echo "Launched!"

taisend: $(TARGET).skprx
	curl -q -T $(TARGET).skprx ftp://$(PSVITAIP):1337/ux0:/tai/$(TARGET).skprx
	@echo "Sent."

-include $(DEPS)
