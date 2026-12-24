# notibar - waybar notifications next to dunst
# Without systemd (Void, Alpine): make SDBUS=basu

PREFIX ?= /usr/local
SDBUS  ?= libsystemd
CC     ?= cc
CFLAGS ?= -O2
CFLAGS += -std=c99 -Wall -Wextra -pedantic $(shell pkg-config --cflags $(SDBUS))
LDLIBS += $(shell pkg-config --libs $(SDBUS))

ifeq ($(SDBUS),basu)
CFLAGS += -DUSE_BASU
endif

all: notibar

config.h:
	cp config.def.h $@

notibar: notibar.c config.h
	$(CC) $(CFLAGS) -o $@ notibar.c $(LDFLAGS) $(LDLIBS)

install: notibar
	install -Dm755 notibar $(DESTDIR)$(PREFIX)/bin/notibar

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/notibar

clean:
	rm -f notibar

.PHONY: all install uninstall clean
