#!/usr/bin/env bash
set -euo pipefail

fixture=$(mktemp -d /tmp/teka-catalog.XXXXXX)
trap 'rm -rf -- "$fixture"' EXIT
export XDG_DATA_HOME="$fixture/user"
export XDG_DATA_DIRS="$fixture/system:$fixture/flatpak"
export XDG_CONFIG_HOME="$fixture/config"
export XDG_CURRENT_DESKTOP=GNOME
export TEKA_APPIMAGE_DIRS="$fixture/AppImages"
mkdir -p "$XDG_DATA_HOME/applications" "$fixture/system/applications" "$fixture/flatpak/applications"
mkdir -p "$XDG_CONFIG_HOME" "$fixture/Desktop"
printf 'XDG_DESKTOP_DIR="%s/Desktop"\n' "$fixture" >"$XDG_CONFIG_HOME/user-dirs.dirs"

desktop() {
    local directory=$1 id=$2 name=$3
    shift 3
    printf '%s\n' '[Desktop Entry]' 'Type=Application' "Name=$name" 'Exec=/usr/bin/true' "$@" \
        > "$directory/applications/$id.desktop"
}

desktop "$fixture/system" editor 'System Editor'
desktop "$XDG_DATA_HOME" editor 'Éditor Local' 'Keywords=texto;escrita;'
desktop "$fixture/flatpak" org.test.Player 'Video Player'
desktop "$fixture/system" hidden 'Hidden Helper' 'NoDisplay=true'
desktop "$fixture/system" other 'Other Desktop' 'OnlyShowIn=KDE;'
desktop "$fixture/system" deleted 'Deleted App'
desktop "$XDG_DATA_HOME" deleted 'Deleted App' 'Hidden=true'

launcher=${1:-./build/teka}
test -x "$launcher" || { printf 'Launcher executable not found: %s\n' "$launcher" >&2; exit 1; }

test "$("$launcher" --list)" = "$(printf 'Éditor Local\teditor.desktop\nVideo Player\torg.test.Player.desktop')"
test "$("$launcher" --list 'eDiTor escrita')" = "$(printf 'Éditor Local\teditor.desktop')"
test "$("$launcher" --list org.test.player)" = "$(printf 'Video Player\torg.test.Player.desktop')"
test -z "$("$launcher" --list nonexistent)"
printf 'XDG catalog and search: OK\n'

mkdir -p "$TEKA_APPIMAGE_DIRS/nested" "$TEKA_APPIMAGE_DIRS/.hidden"
printf '\177ELF\002\001\001\000AI\002' >"$TEKA_APPIMAGE_DIRS/nested/Éditor Portable.AppImage"
printf '\177ELF\002\001\001\000AI\001' >"$TEKA_APPIMAGE_DIRS/Viewer.APPIMAGE"
printf '\177ELF\002\001\001\000AI\002' >"$TEKA_APPIMAGE_DIRS/.hidden/Hidden.AppImage"
printf 'not an AppImage\n' >"$TEKA_APPIMAGE_DIRS/Fake.AppImage"
ln -s nested/Éditor\ Portable.AppImage "$TEKA_APPIMAGE_DIRS/Editor Alias.AppImage"
chmod +x "$TEKA_APPIMAGE_DIRS/Viewer.APPIMAGE"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Integrated Viewer' \
    "Exec=\"$TEKA_APPIMAGE_DIRS/Viewer.APPIMAGE\"" >"$fixture/system/applications/integrated.desktop"

expected=$(printf 'Éditor Portable\t%s/nested/Éditor Portable.AppImage' "$TEKA_APPIMAGE_DIRS")
test "$("$launcher" --list 'editor portable')" = "$expected"
test "$("$launcher" --list appimage)" = "$expected"
test "$("$launcher" --list viewer)" = "$(printf 'Integrated Viewer\tintegrated.desktop')"
test -z "$("$launcher" --list fake)"
test -z "$("$launcher" --list hidden)"
printf 'AppImage discovery and duplicate handling: OK\n'

printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Desktop Shortcut' \
    'Exec=/usr/bin/true --desktop' 'Keywords=fixture;' >"$fixture/Desktop/shortcut.desktop"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Missing Target' \
    "Exec=$fixture/removed" >"$fixture/Desktop/missing.desktop"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Missing TryExec Target' \
    'Exec=/usr/bin/true' "TryExec=$fixture/removed" >"$fixture/Desktop/try-exec.desktop"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Missing Wrapped Target' \
    "Exec=/usr/bin/env TEKA_FIXTURE=1 $fixture/removed" >"$fixture/Desktop/wrapped.desktop"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Blank Shortcut' \
    >"$fixture/Desktop/blank.desktop"
cp "$XDG_DATA_HOME/applications/editor.desktop" "$fixture/Desktop/editor.desktop"

test "$("$launcher" --list 'desktop fixture')" = "$(printf 'Desktop Shortcut\tshortcut.desktop')"
test "$("$launcher" --list 'editor local')" = "$(printf 'Éditor Local\teditor.desktop')"
test -z "$("$launcher" --list 'missing target')"
test -z "$("$launcher" --list 'blank shortcut')"
printf 'Desktop shortcuts and missing targets: OK\n'
