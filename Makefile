# Host / Windows / PocketBook (stub) builds.
CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -O2 -DPT_HOST=1
INCLUDES := -Iinclude
CORE_SRCS := \
	src/authors/pt_author.c \
	src/reader/pt_gestures.c \
	src/reader/pt_pager.c \
	src/sync/pt_progress.c \
	src/sync/pt_docid.c \
	src/sync/pt_http.c \
	src/sync/pt_sync_client.c \
	src/fs/pt_fs.c \
	src/formats/pt_fb2_meta.c \
	src/formats/pt_fb2_text.c \
	src/formats/pt_cover.c \
	src/formats/pt_codec.c \
	src/formats/pt_zip.c \
	src/formats/pt_book.c \
	src/reader/pt_layout.c \
	src/library/pt_library.c \
	src/config/pt_settings.c \
	src/update/pt_update.c

HOST_SRCS := src/main.c $(CORE_SRCS)
WIN_SRCS := apps/windows/ptreader_win.c $(CORE_SRCS)
PB_SRCS := apps/pocketbook/ptreader_pb.c $(CORE_SRCS)

ifeq ($(OS),Windows_NT)
HOST_OUT := build/ptreader-host.exe
WIN_OUT := build/ptreader-win.exe
PB_OUT := build/ptreader-pb-host.exe
LDLIBS_NET := -lws2_32 -lwinhttp -lshell32
LDLIBS_WIN := -luser32 -lgdi32 -lcomctl32 -lws2_32 -lwinhttp -lshell32
else
HOST_OUT := build/ptreader-host
WIN_OUT := build/ptreader-win
PB_OUT := build/ptreader-pb-host
LDLIBS_NET :=
LDLIBS_WIN :=
endif

.PHONY: all host win pb test clean

all: host pb

host: $(HOST_OUT)

win: $(WIN_OUT)

pb: $(PB_OUT)

build:
	mkdir -p build

$(HOST_OUT): $(HOST_SRCS) | build
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ $(HOST_SRCS) $(LDLIBS_NET)

ifeq ($(OS),Windows_NT)
WIN_RES := build/ptreader_res.o
$(WIN_RES): apps/windows/ptreader.rc apps/windows/ptreader.ico | build
	windres -I apps/windows --include-dir apps/windows -O coff apps/windows/ptreader.rc -o $@

$(WIN_OUT): $(WIN_SRCS) $(WIN_RES) | build
	$(CC) $(CFLAGS) -DUNICODE -D_UNICODE $(INCLUDES) -o $@ $(WIN_SRCS) $(WIN_RES) $(LDLIBS_WIN) -mwindows
else
$(WIN_OUT): $(WIN_SRCS) | build
	$(CC) $(CFLAGS) -DUNICODE -D_UNICODE $(INCLUDES) -o $@ $(WIN_SRCS) $(LDLIBS_WIN) -mwindows
endif

$(PB_OUT): $(PB_SRCS) | build
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ $(PB_SRCS) $(LDLIBS_NET)

test: host
	./$(HOST_OUT)
	python tests/test_author.py
	python tests/test_gestures_progress.py

clean:
	rm -rf build
