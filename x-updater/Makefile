ifeq ($(strip $(DEVKITPRO)),)
$(error Configure DEVKITPRO e instale switch-dev)
endif

include $(DEVKITPRO)/libnx/switch_rules

APP_TITLE := X Updater
APP_AUTHOR := IndicaX
APP_VERSION := $(shell sed -n 's/^#define XU_VERSION "\(.*\)"/\1/p' source/version.h)
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS := -O2 -Wall -Wextra -ffunction-sections -fdata-sections -fno-lto \
          -ffile-prefix-map=$(CURDIR)=. $(ARCH) -D__SWITCH__ \
          -DNDEBUG -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_WRITING_APIS
CPPFLAGS := -I$(DEVKITPRO)/libnx/include -I$(PORTLIBS)/include -Ivendor/miniz -Ivendor/sha256 -Ivendor/cjson
SOURCES := source/main.c source/ui.c source/update.c source/download.c source/catalog.c source/content_install.c source/reboot_payload.c \
           $(wildcard vendor/miniz/*.c) vendor/sha256/sha256.c vendor/cjson/cJSON.c
OBJECTS := $(patsubst %.c,build/%.o,$(SOURCES))

.PHONY: all clean
all: x-updater.nro

build/%.o: %.c
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

build/x-updater.elf: $(OBJECTS)
	$(CC) -specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) $^ -L$(PORTLIBS)/lib -L$(DEVKITPRO)/libnx/lib -lcurl -lz -lnx -lm -o $@

build/x-updater.nacp: source/version.h
	mkdir -p $(@D)
	nacptool --create "$(APP_TITLE)" "$(APP_AUTHOR)" "$(APP_VERSION)" $@

x-updater.nro: build/x-updater.elf build/x-updater.nacp icon.jpg cacert.pem third_party/aiosu-rcm/output/aio_rcm.bin
	mkdir -p build/romfs
	cp third_party/aiosu-rcm/output/aio_rcm.bin build/romfs/app_rcm.bin
	cp cacert.pem build/romfs/cacert.pem
	elf2nro build/x-updater.elf $@ --icon=icon.jpg --nacp=build/x-updater.nacp --romfsdir=build/romfs

clean:
	rm -rf build x-updater.nro

-include $(OBJECTS:.o=.d)
