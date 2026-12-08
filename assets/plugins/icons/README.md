# Personalización

One store for icons, themes and cursors. Pick an icon theme by looking at its
real icons, apply it to GNOME, GTK, Qt and KDE apps and to Aurora's own dock
and launcher at once, install new ones from gnome-look.org, and recolor
Papirus folders. No `nwg-look` or `qt6ct` editing needed.

The panel has three tabs - **Icons**, **Themes** and **Cursors** - each with
the same Installed / Get more layout: list what is installed, apply it, reset
it, remove what you installed, and install more from gnome-look.org or a
folder.

## Plugin

| Field | Value |
| --- | --- |
| ID | `vn1k/icons` |
| Entries | Bar widget: `widget`; panel: `manager`; shortcut: `shortcut`; service: `lifecycle` |

## Requirements

`python3` runs the engine (`bin/iconmgr.py`, standard library only). `zenity`
is only needed for the **Install from a folder** picker; everything else works
without it.

## Usage

Open the panel from the control centre tile (the `shortcut` entry, added under
the control centre in Settings), from the bar button (add the **Icons** widget
from the bar's widget picker; the panel opens right under it), or with:

```sh
aurora-shell msg panel-toggle vn1k/icons:manager
```

**Installed** lists every icon theme on the system, with variants folded
under their theme (Papirus > Dark, Light; Breeze > Dark); the arrow opens a
family. Pick one and the right
side shows its own icons for folders, files, apps and system status, so you see
what you get before using it. **Use this theme** applies it everywhere; the
theme in use carries a check mark. If some places still use another theme, the
panel says which ones, and Use brings them back in line.

For Papirus themes in your home folder, **Folder color** shows every folder
color the theme ships, each as its own folder icon. Click one to recolor the
folders; there is no script to run and no root needed.

**Install from a folder** (**Choose folder…**) takes a theme folder, or a
folder holding several themes (Papirus ships four), and installs all of them.
It does not unpack archives: extract a downloaded `.tar.xz` or `.zip` yourself
first, then choose the folder.

**Get more** searches gnome-look.org per tab - icon themes, GTK3/4 themes and
cursors - sorted by Popular, Newest or Top rated, each tab with its own query,
page and results. Click a result to see its files, and **Install** one; the
download runs in the background and the new theme opens in Installed when it is
done. If the name is already installed, the panel asks: **Overwrite**, **Keep
both** (installs as `name_1`) or **Cancel** - the download is not repeated.

The **Themes** tab lists GTK/Qt themes from `~/.local/share/themes`,
`~/.themes` and the system theme dirs; **Cursors** lists cursor themes from the
icon dirs. **Apply** sets the theme for the session, **Reset** removes the keys
this plugin set, and **Remove** only touches themes you installed in your home
folder (never the system ones), and refuses the one in use.

Many variants are mostly links into their base theme (WhiteSur-light into
WhiteSur, Papirus-Dark into Papirus), so **Remove** on a theme also removes the
variants built on it, and says so before it does; nothing in that family may be
the theme in use. A variant whose base theme is gone is flagged in the list and
cannot be used: get the base theme again from Get more, or remove it.

**Reset**, at the bottom of each tab, removes the theme the plugin set for
that kind and goes back to the system default. The first click explains what
will happen and offers Cancel. Removing the plugin in Aurora's settings does
the same reset on its own; installed themes always stay.

## Settings

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| `icon_dirs` | `string_list` | empty | Extra folders to search for icon themes, on top of `~/.local/share/icons`, `~/.icons` and `$XDG_DATA_DIRS/icons`. |

## Notes

**What Apply/Use writes.** Only the theme keys, never anything else in a file:

| Kind | Place | Key | Reaches |
| --- | --- | --- | --- |
| Icons | `gsettings` `org.gnome.desktop.interface` | `icon-theme` | GTK 4, libadwaita, portals (Flatpak apps), Aurora |
| Icons | `~/.config/gtk-3.0/settings.ini`, `gtk-4.0/settings.ini` | `gtk-icon-theme-name` | GTK apps, Aurora |
| Icons | `~/.config/qt5ct/qt5ct.conf`, `qt6ct/qt6ct.conf` | `[Appearance] icon_theme` | Qt apps, only if the file already exists |
| Icons | `~/.config/kdeglobals` | `[Icons] Theme` | KDE apps, only if the file already exists |
| Themes | `gsettings` `org.gnome.desktop.interface` | `gtk-theme` | GTK apps, Aurora |
| Themes | `~/.config/gtk-3.0/settings.ini`, `gtk-4.0/settings.ini` | `gtk-theme-name` | GTK apps |
| Cursors | `gsettings` `org.gnome.desktop.interface` | `cursor-theme` | GTK apps, Aurora |
| Cursors | `~/.config/gtk-3.0/settings.ini`, `gtk-4.0/settings.ini` | `gtk-cursor-theme-name`, `gtk-cursor-theme-size` | GTK apps |
| Cursors | `~/.config/kdeglobals` | `[General] cursorTheme` | KDE apps, only if the file already exists |
| Cursors | `~/.icons/default/index.theme` (or the XDG copy) | `[Icon Theme] Inherits` | Xcursor apps and the compositor fallback |
| Cursors | `~/.config/environment.d/99-aurora-cursor.conf` | `XCURSOR_THEME`, `XCURSOR_SIZE` | The compositor and non-GTK apps, at next login |

A cursor change reaches GTK apps at once; the compositor and the rest read
`XCURSOR_THEME` when the session starts, so the panel says to log out and back
in. Other files that also set `XCURSOR_THEME` (for example another cursor
plugin's `90-xcursor.conf`) are overridden by `99-aurora-cursor.conf`; Reset
removes only the plugin's own lines.

Aurora watches gsettings and the GTK files, so its dock, launcher and taskbar
change at once. Other apps pick the theme up when they restart. Flatpak apps
need nothing extra: they read the theme name through the portal and see
`~/.local/share/icons` inside the sandbox.

**Files and folders.** Icons and cursors install to
`~/.local/share/icons/<name>`; GTK/Qt themes to `~/.local/share/themes/<name>`
(the legacy `~/.icons` and `~/.themes` are read too, never written). Everything
is copied with its symlinks intact. **Remove** and folder recoloring only ever
touch themes in those user dirs, never a system theme. Only a Get more
download is ever unpacked, with Python's `tarfile` data filter (or a path check
for `.zip`): absolute paths, `..` escapes and device files refuse the archive; a
symlink pointing out of it (some themes ship one into the author's own disk) is
skipped. Each archive is searched for its theme root by kind (icon:
`index.theme` with `Directories`; cursor: `cursors/` or `cursor.theme`; GTK/Qt:
`gtk-3.0/`, `gtk-4.0/`, `gnome-shell/`...). Downloads and extraction use
`~/.cache/iconmgr`, cleaned up after each install. gnome-look previews are kept
in the plugin's data folder.

**Previews.** Every list row shows a thumbnail of the theme itself: the
theme's own `thumbnail.png` for GTK themes, its folder icon for icon themes,
and a cursor rendered out of the Xcursor file for cursor themes (converted to
PNG in `~/.cache/iconmgr/previews`). Get more uses gnome-look's screenshots.

**Network.** Only **Get more** goes online: `api.gnome-look.org` for search
results, `images.pling.com` for previews, and pling's file servers for the
archive you choose to install. Nothing is sent but the search words.

**Processes.** The panel runs `python3 bin/iconmgr.py`, `zenity` for the pickers
and `aurora-shell msg panel-open` to come back after one. The engine runs
`gsettings`. The `lifecycle` service copies the engine into the plugin's data
folder on start, because Aurora deletes the plugin folder before the
uninstall hook runs.

The engine is a plain CLI, so the same operations work from a keybind or a
script: `bin/iconmgr.py apply Papirus-Dark`, `folders Papirus-Dark red`,
`browse --query tela --type cursor`. Every subcommand takes
`--type icon|theme|cursor` where it makes sense, and prints one JSON object.
