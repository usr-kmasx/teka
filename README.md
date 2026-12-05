# Teka

Teka is an app launcher for Arch Linux written in C with GTK 4. It reads
visible `.desktop` entries from the XDG application directories, including
Flatpak exports listed in `XDG_DATA_DIRS`, and shortcuts on your Desktop.
Desktop shortcuts with missing executables or failed `TryExec` checks are
skipped. Search matches names, keywords, and desktop IDs regardless of case
or accents.

## Run locally

```sh
make
./build/teka
```

Type to search. Press Tab to complete the first result. Use the arrow keys to
select an app, Enter or a click to open
it, and Esc to hide the launcher. The launcher also hides when it loses focus.
Run the same command to toggle the window
or use `./build/teka --quit` to exit. Use `./build/teka --list [query]` to
search from the terminal.

On X11 and XWayland, Teka requests the center of the monitor under the pointer.
On native Wayland, the compositor places the window. The panel is translucent
and the area around it is transparent in sessions with a compositor.

## Arch package

```sh
makepkg
sudo pacman -U ./teka-0.5.0-5-x86_64.pkg.tar.zst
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

## Commands

Type `!` in Teka to see all commands. Type a command or select it from the
list, then press Enter. Teka prefers a playing MPRIS player that supports the
requested action.

- `!play/pause` starts, pauses, or resumes playback. Use `!stop` to stop.
- `!next` and `!previous` change tracks.
- `!forward` and `!rewind` skip 10 seconds.
- `!volume 20` sets the default system audio output to 20%. Use any whole number from 0 to 100.

## Global shortcut

Run `teka --key`, press a key or combination, then click **Confirm**. To
provide a combination from the terminal, use `teka --shortcut "Ctrl + L"`.
Spaces around `+` and the order of the keys are optional.

Teka uses the desktop's XDG Global Shortcuts portal when using the portable
backend. The desktop may show a permission dialog. Once it assigns the
shortcut, Teka starts its shortcut listener at login. The launcher window
opens only when requested. GNOME uses its native shortcut registration, so
its existing shortcuts continue to work.

If a session offers neither a compatible portal nor native registration,
assign `teka` from that desktop's keyboard settings. Desktops may reserve
certain keys or combinations, including modifiers pressed alone.

Run `make test` to check search and shortcuts. Run `make test-media` to check media controls on an isolated D-Bus session.
