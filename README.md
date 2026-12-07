# Teka

![Teka icon](data/local.teka.Launcher.svg)

Teka is a keyboard-driven launcher for Arch Linux, built with C and GTK 4.
Search for apps, Desktop shortcuts, and standalone AppImages, or use commands
for media playback, system volume, and web search. You can customize the
launcher's appearance and keep it running in the background for faster reopening.

## Install on Arch Linux

Clone the repository and build and install the Arch package.

```sh
git clone https://github.com/usr-kmasx/teka.git
cd teka
makepkg --syncdeps --install
```

Run `teka` to open the launcher or `teka --key` to choose a global shortcut.
If the dependencies are already installed, you can build and run Teka locally.

```sh
make
./build/teka
```

## Faster startup

Enable the systemd user service to keep a hidden launcher ready during your
graphical session. Your existing shortcut and the `teka` command still open
and close the window.

```sh
systemctl --user daemon-reload
systemctl --user enable --now teka.service
```

To return to on-demand startup, run
`systemctl --user disable --now teka.service`.

## Appearance

When you first open the launcher, Teka creates
`~/.config/teka/config.ini` (or `$XDG_CONFIG_HOME/teka/config.ini`).
Edit the values under `[Appearance]` and reopen the launcher to apply them.

```ini
[Appearance]
accent-color=#345baa
panel-top=#184482
panel-middle=#091831
panel-bottom=#000000
panel-opacity=0.80
logo-color=#a0ccfa
```

`accent-color` sets the selected row's background. The three panel colors
control the gradient, and `panel-opacity` ranges from 0 (transparent) to
1 (opaque). `logo-color` sets the main face of the logo beside the search
field. Use six-digit hex colors. Missing or invalid values use the defaults.

## Find and open apps

| Key | Action |
| --- | --- |
| Up / Down | Select a result |
| Tab | Complete the first result |
| Enter | Open the selected app or run a command |
| Esc | Close the launcher |

Typing filters results by name, keyword, or desktop ID, regardless of case or
accents. The catalog includes visible XDG application entries, exported Flatpak
entries, and `.desktop` shortcuts on the Desktop. Shortcuts with missing
executables or failed `TryExec` checks are skipped.

Run `teka --list` to print the catalog or `teka --list "file manager"` to
filter it from the terminal. Running `teka` again while the window is open
closes it. The window also closes when it loses focus.

On X11 and XWayland, Teka requests the center of the monitor under the pointer.
On native Wayland, the compositor controls window placement.

## AppImages

Teka scans `~/Applications`, `~/AppImages`, Downloads, Desktop, and their
subfolders in the background. Search for the file name or type `AppImage` to
list standalone results. An AppImage needs execute permission to open.

To scan different folders, set `TEKA_APPIMAGE_DIRS` to a colon-separated list of absolute paths.

```sh
TEKA_APPIMAGE_DIRS="$HOME/PortableApps:$HOME/Downloads" teka
```

## Commands

Type `!` to list commands. Press Tab to complete a command and Enter to run it.

| Command | Action |
| --- | --- |
| `!web` | Open the default web browser |
| `!web Arch Linux audio` | Search Google in the default browser |
| `!play/pause` | Start, pause, or resume playback |
| `!stop` | Stop playback |
| `!next` / `!previous` | Change tracks |
| `!forward` / `!rewind` | Skip forward or back by 10 seconds |
| `!volume 20` | Set the default audio output to 20% |

Playback commands use MPRIS and prefer a playing application that supports the
action. System volume accepts whole numbers from 0 to 100 and uses a
PulseAudio-compatible audio server.

## Global shortcut

Run `teka --key`, press a key or combination, and click **Confirm**. You can
also propose a combination from the terminal.

```sh
teka --shortcut "Ctrl + L"
```

GNOME uses native shortcut registration. Other sessions can use the XDG Global
Shortcuts portal when their desktop provides it. The portal may ask for
confirmation and uses a background shortcut listener that starts at login.
On sessions without supported registration, bind `teka` in the desktop's
keyboard settings. Each desktop can reserve particular shortcuts.

## Tests

```sh
make test
make test-media
```

The catalog and shortcut tests use temporary fixtures. The media tests use a
separate D-Bus session and a simulated audio control.

## License

Teka is available under the [MIT License](LICENSE).
