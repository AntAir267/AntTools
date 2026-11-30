# make -C tests            every test
# make -C tests pad        the controller layer (with SDL3 when pkg-config finds it)
# make -C tests util       PNG, WAV, logging, paths (and the PNG writer built with zlib, if found)
# make -C tests vk         the Vulkan core (needs a GPU and SDL3: send it to a machine with one)
CFLAGS ?= -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined
OUT = ../work/tests
SDL_CFLAGS := $(shell pkg-config --cflags sdl3 2>/dev/null)
SDL_LIBS := $(shell pkg-config --libs sdl3 2>/dev/null)
PAD = ../pad/ant_pad.c ../pad/ant_pad_script.c

all: pad util publish

pad:
	mkdir -p $(OUT)
ifneq ($(SDL_LIBS),)
	$(CC) $(CFLAGS) -DWITH_SDL $(SDL_CFLAGS) -o $(OUT)/pad_test pad_test.c $(PAD) ../pad/ant_pad_sdl.c $(SDL_LIBS) -lm -lpthread
else
	$(CC) $(CFLAGS) -o $(OUT)/pad_test pad_test.c $(PAD) -lm -lpthread
endif
	SDL_JOYSTICK_DISABLE=1 $(OUT)/pad_test

publish:
	cd .. && python3 -I -m unittest discover tests

VK = ../vk/ant_vk.c ../vk/ant_vk_cache.c

vk:
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) -o $(OUT)/vk_test vk_test.c $(VK) $(SDL_LIBS) -ldl
	# (leak checks off here: the GPU drivers' threads and libdbus leak on their own)
	cd $(OUT) && ASAN_OPTIONS=detect_leaks=0 VK_TEST_DIR=$(abspath $(OUT)) ./vk_test

UTIL = ../util/ant_path.c ../util/ant_log.c ../util/ant_png.c ../util/ant_wav.c
ZLIB := $(shell pkg-config --libs zlib 2>/dev/null)

util:
	rm -rf $(OUT)/util $(OUT)/util-z && mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $(OUT)/util_test util_test.c $(UTIL) -lm -lpthread
	UTIL_TEST_DIR=$(abspath $(OUT))/util $(OUT)/util_test
	python3 -I check_png.py $(OUT)/util/png
ifneq ($(ZLIB),)
	$(CC) $(CFLAGS) -DANT_PNG_ZLIB -o $(OUT)/util_test_z util_test.c $(UTIL) $(ZLIB) -lm -lpthread
	UTIL_TEST_DIR=$(abspath $(OUT))/util-z $(OUT)/util_test_z
	python3 -I check_png.py $(OUT)/util-z/png
endif

.PHONY: all pad publish util vk
