# Builds Speakalive for Linux:  make -C linux
#
# It needs GTK 3, PulseAudio's client library (PipeWire answers it as well),
# libcurl and LAME.  The Windows program is built by build.bat.

PREFIX  ?= /usr/local
VERSION := $(shell sed -n 's/^set "VERSION=\([^"]*\)".*/\1/p' ../build.bat)

LIBS    := gtk+-3.0 gio-unix-2.0 libpulse libpulse-mainloop-glib libcurl
CFLAGS  ?= -O2
ALL_CFLAGS = -std=gnu11 -D_GNU_SOURCE -DSA_VERSION='"$(VERSION)"' -Wall -Wextra -Wno-unused-function -Wno-cast-function-type \
             $(shell pkg-config --cflags $(LIBS)) $(CFLAGS)
ALL_LIBS   = $(LDFLAGS) $(shell pkg-config --libs $(LIBS)) -lmp3lame -lm

PARTS   := shared text engines languages settings savefile player module speech web
OBJECTS := $(PARTS:%=build/%.o)
HEADERS := $(wildcard src/*.h ../src/shared/*.h)

all: build/speakalive

build/speakalive: $(OBJECTS) build/main.o build/dialogs.o build/dark.o
	$(CC) -o $@ $^ $(ALL_LIBS)

build/%.o: src/%.c $(HEADERS)
	@mkdir -p build
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

build/test_parts: tests/test_parts.c $(OBJECTS) $(HEADERS)
	$(CC) $(ALL_CFLAGS) -Isrc -o $@ $< $(OBJECTS) $(ALL_LIBS)

# the parts that need no window, no engine and no sound
check: build/test_parts
	build/test_parts

install: build/speakalive
	install -D build/speakalive "$(DESTDIR)$(PREFIX)/bin/speakalive"
	install -D -m 644 speakalive.svg "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/speakalive.svg"
	install -D -m 644 -t "$(DESTDIR)$(PREFIX)/share/doc/speakalive" ../README.md ../LICENSE
	install -D -m 644 README.md "$(DESTDIR)$(PREFIX)/share/doc/speakalive/linux/README.md"

clean:
	rm -rf build

.PHONY: all check install clean
