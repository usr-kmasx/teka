CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr
BUILD_DIR ?= build
CFLAGS ?= -O2
SOURCES = source/main.c source/catalog.c source/appimage.c source/commands.c source/shortcut.c source/shortcut-portal.c source/appearance.c
RESOURCES = $(BUILD_DIR)/teka-resources.c
HEADERS = source/catalog.h source/appimage.h source/commands.h source/shortcut.h source/shortcut-portal.h source/appearance.h
PACKAGES = gtk4-x11 gio-unix-2.0 x11 libportal

.PHONY: all test test-media install clean
all: $(BUILD_DIR)/teka

$(RESOURCES): data/teka.gresource.xml data/local.teka.Launcher.svg data/config.ini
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

$(BUILD_DIR)/test-media: tests/media.c source/commands.c source/commands.h
	install -d "$(BUILD_DIR)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -Wpedantic -Isource \
		$$( $(PKG_CONFIG) --cflags gio-unix-2.0 ) tests/media.c source/commands.c \
		$(LDFLAGS) $$( $(PKG_CONFIG) --libs gio-unix-2.0 ) -o "$@"

test-media: $(BUILD_DIR)/test-media
	bash tests/media.sh "$(BUILD_DIR)/test-media"

install: all
	install -Dm755 "$(BUILD_DIR)/teka" "$(DESTDIR)$(PREFIX)/bin/teka"
	install -Dm644 data/local.teka.Launcher.desktop "$(DESTDIR)$(PREFIX)/share/applications/local.teka.Launcher.desktop"
	install -Dm644 data/local.teka.Launcher.svg "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/local.teka.Launcher.svg"
	install -Dm644 LICENSE "$(DESTDIR)$(PREFIX)/share/licenses/teka/LICENSE"
	install -d "$(DESTDIR)$(PREFIX)/share/systemd/user"
	sed 's|@PREFIX@|$(PREFIX)|g' data/teka.service > "$(DESTDIR)$(PREFIX)/share/systemd/user/teka.service"

clean:
	rm -f "$(BUILD_DIR)/teka" "$(BUILD_DIR)/test-media" "$(RESOURCES)"
