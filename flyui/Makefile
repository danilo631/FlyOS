CC ?= cc
PREFIX ?= /usr
PKGS := gtk+-3.0 gtk-layer-shell-0 json-c
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-deprecated-declarations
CPPFLAGS += $(shell pkg-config --cflags $(PKGS))
LDLIBS += $(shell pkg-config --libs $(PKGS))

.PHONY: all clean install

all: build/flyui-shell

build/flyui-shell: shell/src/main.c
	@mkdir -p build
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $< $(LDLIBS)

install: build/flyui-shell
	install -Dm755 build/flyui-shell $(DESTDIR)$(PREFIX)/bin/flyui-shell
	install -Dm644 theme/flyui-shell.css $(DESTDIR)$(PREFIX)/share/flyui/flyui-shell.css

clean:
	rm -rf build
