# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0
#
# Host tests of the node's plain C parts: the IEEE 1722 codec, the lanes,
# the grid layout and the music's packets, with the address and
# undefined behaviour sanitizers. Run from the top directory:
#
#   make -C tests

CC ?= cc
CFLAGS ?= -std=c11 -O1 -g -Wall -Wextra -Werror \
	-fsanitize=address,undefined -fno-sanitize-recover=all
CPPFLAGS += -I../src
OUT = build

TESTS = $(OUT)/test_acf $(OUT)/test_lanes $(OUT)/test_grid $(OUT)/test_music

.PHONY: check clean
check: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

$(OUT)/test_acf: test_acf.c ../src/acf.c ../src/acf.h ../src/frames.h t.h
	@mkdir -p $(OUT)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_acf.c ../src/acf.c

$(OUT)/test_lanes: test_lanes.c ../src/lanes.c ../src/lanes.h ../src/frames.h \
		../src/rgb.h t.h
	@mkdir -p $(OUT)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_lanes.c ../src/lanes.c -lm

$(OUT)/test_grid: test_grid.c ../src/grid.c ../src/grid.h t.h
	@mkdir -p $(OUT)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_grid.c ../src/grid.c

$(OUT)/test_music: test_music.c ../src/music.c ../src/music.h t.h
	@mkdir -p $(OUT)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_music.c ../src/music.c

clean:
	rm -rf $(OUT)
