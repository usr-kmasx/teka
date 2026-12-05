#!/usr/bin/env bash
set -euo pipefail

fixture=$(mktemp -d /tmp/teka-shortcut.XXXXXX)
trap 'rm -rf -- "$fixture"' EXIT
export XDG_CONFIG_HOME="$fixture/config"
export XDG_DATA_HOME="$fixture/share" XDG_DATA_DIRS="$fixture/system"
export GSETTINGS_SCHEMA_DIR="$fixture/schemas"
export GSETTINGS_BACKEND=keyfile
export XDG_CURRENT_DESKTOP=GNOME
mkdir -p "$GSETTINGS_SCHEMA_DIR"

base=org.gnome.settings-daemon.plugins.media-keys
prefix=/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings
cat > "$GSETTINGS_SCHEMA_DIR/shortcuts.gschema.xml" <<'SCHEMAS'
<schemalist>
  <schema id="org.gnome.settings-daemon.plugins.media-keys" path="/org/gnome/settings-daemon/plugins/media-keys/">
    <key name="custom-keybindings" type="as"><default>[]</default></key>
    <key name="example" type="as"><default>['&lt;Super&gt;F9']</default></key>
  </schema>
  <schema id="org.gnome.settings-daemon.plugins.media-keys.custom-keybinding">
    <key name="name" type="s"><default>''</default></key>
    <key name="binding" type="s"><default>''</default></key>
    <key name="command" type="s"><default>''</default></key>
  </schema>
</schemalist>
SCHEMAS
glib-compile-schemas --strict "$GSETTINGS_SCHEMA_DIR"

launcher=${1:-./build/teka}
if "$launcher" --key extra >"$fixture/log" 2>&1; then
    printf '%s\n' '--key accepted an unexpected argument.' >&2
    exit 1
fi
[[ $(<"$fixture/log") == 'Usage: teka --key' ]]
XDG_CURRENT_DESKTOP=OtherDesktop "$launcher" --key-listen

teka="$base.custom-keybinding:$prefix/local-teka-launcher/"
other="$base.custom-keybinding:$prefix/other/"
gsettings set "$base" custom-keybindings "['$prefix/other/']"
gsettings set "$other" binding '<Alt><Shift>F11'

if "$launcher" --shortcut '<Super>F9' >"$fixture/log" 2>&1; then
    printf 'A reserved shortcut was accepted.\n' >&2
    exit 1
fi
if "$launcher" --shortcut 'shift + ALT + F11' >"$fixture/log" 2>&1; then
    printf 'A shortcut assigned to another app was accepted.\n' >&2
    exit 1
fi
[[ $(<"$fixture/log") == *'another custom shortcut'* ]]
if LC_ALL=C "$launcher" --shortcut 'super' >"$fixture/log" 2>&1; then
    printf 'A modifier-only shortcut was accepted.\n' >&2
    exit 1
fi
[[ $(<"$fixture/log") == *'GNOME handles Super on its own'* ]]
test "$(gsettings get "$base" custom-keybindings)" = "['$prefix/other/']"

"$launcher" --shortcut ' ctrl + L '
test "$(gsettings get "$teka" binding)" = "'<Control>l'"
"$launcher" --shortcut 'L + Super + Ctrl'
test "$(gsettings get "$teka" binding)" = "'<Control><Super>l'"
test "$(gsettings get "$base" custom-keybindings)" = "['$prefix/other/', '$prefix/local-teka-launcher/']"
test "$(gsettings get "$other" binding)" = "'<Alt><Shift>F11'"
if "$launcher" --shortcut 'Ctrl + Super' >"$fixture/log" 2>&1; then
    printf 'A modifier-only combination was accepted.\n' >&2
    exit 1
fi
if "$launcher" --shortcut '  ' >"$fixture/log" 2>&1; then
    printf 'A blank shortcut was accepted.\n' >&2
    exit 1
fi
[[ $(<"$fixture/log") == *'Enter a key or combination'* ]]
"$launcher" --shortcut 'Super + Espaço'
test "$(gsettings get "$teka" binding)" = "'<Super>space'"
"$launcher" --shortcut 'F8'
test "$(gsettings get "$teka" binding)" = "'F8'"
"$launcher" --shortcut 'a'
test "$(gsettings get "$teka" binding)" = "'a'"
"$launcher" --shortcut 'Tab'
test "$(gsettings get "$teka" binding)" = "'Tab'"
"$launcher" --shortcut 'Escape'
test "$(gsettings get "$teka" binding)" = "'Escape'"
printf 'GNOME shortcuts, conflicts, and updates: OK\n'
