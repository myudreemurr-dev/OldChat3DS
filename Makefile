# OldChat for Nintendo 3DS. Needs devkitARM, libctru, citro2d, 3ds-curl, 3ds-mbedtls.
ifeq ($(strip $(DEVKITARM)),)
$(error DEVKITARM is not set)
endif
include $(DEVKITARM)/3ds_rules

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
FLAGS    := -Wall -O2 -mword-relocations -ffunction-sections $(ARCH) -D__3DS__ \
            -I$(CTRULIB)/include -I$(DEVKITPRO)/portlibs/3ds/include -Ithird_party/libwebp/src -Ithird_party/libwebp
CFLAGS   := $(FLAGS)
CXXFLAGS := $(FLAGS) -std=gnu++17
LDFLAGS  := -specs=3dsx.specs $(ARCH)
LIBS     := -L$(DEVKITPRO)/portlibs/3ds/lib -L$(CTRULIB)/lib \
            -lcurl -ljpeg -lpng -lmbedtls -lmbedx509 -lmbedcrypto -lz -lcitro2d -lcitro3d -lctru -lm

OBJ := $(addprefix build/,main.o core.o util.o chat.o lists.o me.o editor.o img.o net.o md.o ws.o)

WEBP := $(patsubst third_party/libwebp/src/%.c,build/webp/%.o,$(wildcard third_party/libwebp/src/*/*.c))

all: build/OldChat3DS.3dsx
build/webp/%.o: third_party/libwebp/src/%.c
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -w -c $< -o $@
build/libwebp.a: $(WEBP)
	$(AR) rcs $@ $^
build:
	mkdir -p build romfs
build/%.o: source/%.cpp source/*.h source/*.hpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@
build/%.o: source/%.c source/*.h | build
	$(CC) $(CFLAGS) -c $< -o $@
build/OldChat3DS.elf: $(OBJ) build/libwebp.a
	$(CXX) $(LDFLAGS) $(OBJ) build/libwebp.a $(LIBS) -o $@
build/OldChat3DS.smdh: assets/icon.png | build
	smdhtool --create "OldChat" "Character.AI client" "myudreemurr-dev" $< $@
build/OldChat3DS.3dsx: build/OldChat3DS.elf build/OldChat3DS.smdh romfs/cacert.pem
	3dsxtool $< $@ --smdh=build/OldChat3DS.smdh --romfs=romfs
romfs/cacert.pem: | build
	curl -fsS https://curl.se/ca/cacert.pem -o $@
