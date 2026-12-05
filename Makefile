CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr
BUILD_DIR ?= build
CFLAGS ?= -O2
SOURCES = source/main.c source/catalog.c source/appimage.c source/shortcut.c
RESOURCES = $(BUILD_DIR)/teka-resources.c
HEADERS = source/catalog.h source/appimage.h source/shortcut.h
PACKAGES = gtk4-x11 gio-unix-2.0 x11

.PHONY: all test install clean
all: $(BUILD_DIR)/teka

$(RESOURCES): data/teka.gresource.xml data/local.teka.Launcher.svg
	install -d "$(BUILD_DIR)"
	glib-compile-resources --generate-source --sourcedir=data --target="$@" "$<"

$(BUILD_DIR)/teka: $(SOURCES) $(HEADERS) $(RESOURCES) Makefile
	install -d "$(BUILD_DIR)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -Wpedantic \
		$$( $(PKG_CONFIG) --cflags $(PACKAGES) ) $(SOURCES) "$(RESOURCES)" \
		$(LDFLAGS) $$( $(PKG_CONFIG) --libs $(PACKAGES) ) -o "$@"

test: all
	bash tests/catalog.sh "$(BUILD_DIR)/teka"
	bash tests/shortcut.sh "$(BUILD_DIR)/teka"

install: all
	install -Dm755 "$(BUILD_DIR)/teka" "$(DESTDIR)$(PREFIX)/bin/teka"
	install -Dm644 data/local.teka.Launcher.desktop "$(DESTDIR)$(PREFIX)/share/applications/local.teka.Launcher.desktop"
	install -Dm644 data/local.teka.Launcher.svg "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/local.teka.Launcher.svg"

clean:
	rm -f "$(BUILD_DIR)/teka" "$(RESOURCES)"
