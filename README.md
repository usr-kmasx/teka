# Teka

Teka is an app launcher for Arch Linux written in C with GTK 4. It reads
visible `.desktop` entries from the XDG application directories, including
Flatpak exports listed in `XDG_DATA_DIRS`. Search matches names, keywords, and
desktop IDs regardless of case or accents.

## Run locally

```sh
make
./build/teka
```

Type to search. Use the arrow keys to select an app, Enter or a click to open
it, and Esc to hide the launcher. Run the same command to toggle the window
or use `./build/teka --quit` to exit. Use `./build/teka --list [query]` to
search from the terminal.

On X11 and XWayland, Teka requests the center of the monitor under the pointer.
On native Wayland, the compositor places the window. The panel is translucent
and the area around it is transparent in sessions with a compositor.

## Arch package

```sh
makepkg
sudo pacman -U ./teka-0.3.0-1-x86_64.pkg.tar.zst
```

After installing, run `teka` from the terminal.

## AppImages

Teka discovers AppImages in the `Applications` and `AppImages` folders in
your home directory, and in your Downloads and Desktop folders. It checks
subfolders in the background when the launcher opens. Search by the file name
or search for `AppImage` to see standalone results. An AppImage needs execute
permission to open.

To use different folders, start Teka with a colon-separated list of absolute
paths:

```sh
TEKA_APPIMAGE_DIRS="/path/to/apps:/path/to/other-apps" teka
```

If Teka is already running, quit it first with `teka --quit` so the new
instance picks up the list.

## Global shortcut

On GNOME, run `teka --shortcut ""`, click **Record**, press a key or a
combination, then click **Save**. You can also enter the binding directly, for
example `teka --shortcut "F8"` or `teka --shortcut "Ctrl + L"`. Spaces around
`+` and the order of the keys are optional.

Single keys can be assigned globally. Choose a free key so the shortcut does
not take over a key you need for typing. GNOME Shell handles bare modifiers
such as Super separately. On other desktops, bind the `teka` command using
the desktop's keyboard settings.

Run `make test` to check search and shortcut registration.
