CC ?= cc
PREFIX ?= /usr
PKGS := glib-2.0 gio-2.0 json-c libpulse libpulse-mainloop-glib
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations
CPPFLAGS += -Isrc -D_GNU_SOURCE $(shell pkg-config --cflags $(PKGS))
LDLIBS += $(shell pkg-config --libs $(PKGS)) -lm

CORE_SRC := \
	src/bus.c \
	src/protocol.c \
	src/server.c \
	src/util.c \
	src/mind.c \
	src/module_monitor.c \
	src/module_power.c \
	src/module_net.c \
	src/module_audio.c \
	src/module_sway.c \
	src/module_mind.c

HEADERS := src/flycore.h src/protocol.h src/server.h src/util.h src/mind.h

.PHONY: all clean test install

all: build/flycore build/flyctl

build:
	@mkdir -p build

build/flycore: $(CORE_SRC) src/main.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $(CORE_SRC) src/main.c $(LDLIBS)

build/flyctl: src/flyctl.c src/protocol.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ src/flyctl.c src/protocol.c \
		$(shell pkg-config --libs glib-2.0 json-c)

build/test_protocol: tests/test_protocol.c src/protocol.c src/protocol.h | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_protocol.c src/protocol.c \
		$(shell pkg-config --libs glib-2.0 json-c)

build/test_bus: tests/test_bus.c src/bus.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_bus.c src/bus.c \
		$(shell pkg-config --libs glib-2.0 json-c)

build/test_mind: tests/test_mind.c src/mind.c src/mind.h | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_mind.c src/mind.c \
		$(shell pkg-config --libs glib-2.0) -lm

test: build/test_protocol build/test_bus build/test_mind
	./build/test_protocol
	./build/test_bus
	./build/test_mind

install: all
	install -Dm755 build/flycore $(DESTDIR)$(PREFIX)/bin/flycore
	install -Dm755 build/flyctl $(DESTDIR)$(PREFIX)/bin/flyctl
	install -Dm644 flycore.service $(DESTDIR)$(PREFIX)/lib/systemd/user/flycore.service

clean:
	rm -rf build
