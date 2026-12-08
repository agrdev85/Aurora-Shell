#!/usr/bin/env python3
"""iconmgr - icon theme engine for the Aurora icons plugin.

Every subcommand prints exactly one JSON object on stdout, so the Luau side
never has to parse text. Standard library only: the panel shows icon files
itself (the host renders SVG), so nothing here rasterises anything.
"""
from __future__ import annotations

import argparse
import configparser
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.parse
import urllib.request
import zipfile
import zlib
from functools import lru_cache
from pathlib import Path

HOME = Path.home()
CONFIG = Path(os.environ.get("XDG_CONFIG_HOME") or HOME / ".config")
DATA = Path(os.environ.get("XDG_DATA_HOME") or HOME / ".local" / "share")
CACHE = Path(os.environ.get("XDG_CACHE_HOME") or HOME / ".cache")

# Installed themes go here and nowhere else: it is also the one place a
# Flatpak sandbox sees (as /run/host/user-share/icons) with no override, and
# the only place `remove` and recolouring may write. Cursors live in the same
# directories; GTK/Qt themes have their own data dir.
USER_ICONS = DATA / "icons"
USER_THEMES = DATA / "themes"
KINDS = ("icon", "theme", "cursor")


def _env_dirs(var: str, suffix: str = "") -> list[Path]:
    return [Path(d).expanduser() / suffix for d in os.environ.get(var, "").split(":") if d]


# The icon theme spec's base directories, in its order. XDG_DATA_DIRS is how
# NixOS and Guix expose their profiles' themes.
ICON_DIRS = list(dict.fromkeys([
    USER_ICONS, HOME / ".icons",
    *_env_dirs("ICONMGR_ICON_DIRS"),
    *(_env_dirs("XDG_DATA_DIRS", "icons") if os.environ.get("XDG_DATA_DIRS")
      else [Path("/usr/local/share/icons"), Path("/usr/share/icons")]),
]))
THEME_DIRS = list(dict.fromkeys([
    USER_THEMES, HOME / ".themes",
    *(_env_dirs("XDG_DATA_DIRS", "themes") if os.environ.get("XDG_DATA_DIRS")
      else [Path("/usr/local/share/themes"), Path("/usr/share/themes")]),
]))

GTK_KEY = "gtk-icon-theme-name"
GTK_THEME_KEY = "gtk-theme-name"
GTK_CURSOR_KEY = "gtk-cursor-theme-name"
QT_FILES = {"qt5ct": CONFIG / "qt5ct" / "qt5ct.conf", "qt6ct": CONFIG / "qt6ct" / "qt6ct.conf"}
KDEGLOBALS = CONFIG / "kdeglobals"
OCS_URL = os.environ.get("ICONMGR_OCS_URL", "https://api.gnome-look.org/ocs/v1")
# gnome-look sections: icons, GTK3/4 themes (Qt themes are not on gnome-look),
# and cursors.
OCS_CATEGORIES = {"icon": "132", "theme": "135", "cursor": "107"}
USER_AGENT = "aurora-shell-icons/1.0 (+https://github.com/AGRStudio/community-plugins)"
HEADERS = {"User-Agent": USER_AGENT, "Accept": "*/*"}
DOWNLOAD_TIMEOUT = float(os.environ.get("ICONMGR_DOWNLOAD_TIMEOUT", "10"))
EXTRACT_DIR = CACHE / "iconmgr" / "extract"
DOWNLOAD_DIR = CACHE / "iconmgr" / "downloads"
PREVIEW_DIR = CACHE / "iconmgr" / "previews"
# XCURSOR_THEME is what the compositor and non-GTK apps read at startup, so a
# cursor change only reaches everything after a new login.
CURSOR_ENV_FILE = CONFIG / "environment.d" / "99-aurora-cursor.conf"
ARCHIVES = (".tar.gz", ".tgz", ".tar.xz", ".txz", ".tar.bz2", ".tbz2", ".tar.zst", ".tar", ".zip")

# The specimen sheet: real categories, each icon with the names themes ship it
# under. The first name a theme resolves is the one shown.
SPECIMEN = [
    ("folders", [["folder"], ["user-home", "folder-home"], ["folder-download", "folder-downloads"],
                 ["folder-documents"], ["folder-pictures"], ["user-trash", "user-trash-full"]]),
    ("files", [["text-x-generic"], ["application-pdf"], ["image-x-generic"], ["audio-x-generic"],
               ["video-x-generic"], ["package-x-generic", "application-x-archive"]]),
    ("apps", [["web-browser", "firefox", "org.mozilla.firefox"],
              ["system-file-manager", "org.gnome.Nautilus"],
              ["utilities-terminal", "org.gnome.Terminal"],
              ["preferences-system", "org.gnome.Settings"],
              ["accessories-text-editor", "org.gnome.TextEditor"],
              ["multimedia-video-player", "totem"]]),
    ("system", [["network-wireless", "network-wireless-signal-excellent"], ["battery-full", "battery"],
                ["audio-volume-high"], ["bluetooth-active", "bluetooth"], ["computer"],
                ["drive-harddisk"]]),
]
SPECIMEN_SIZE = 48


class Fail(Exception):
    """Anything the user should see as {"ok": false, "error": ...}."""


# --------------------------------------------------------------------------
# theme discovery and icon lookup
# --------------------------------------------------------------------------

@lru_cache(maxsize=None)
def _read_index(root: Path) -> configparser.ConfigParser | None:
    """A theme's index.theme, or None when the dir is not an icon theme.

    A cursor-only theme has [Icon Theme] too, but no Directories: that is
    what tells the two apart. Cached: Papirus's index.theme is large, and the
    inheritance walk asked for it once per icon name - two seconds a specimen."""
    index = root / "index.theme"
    if not index.is_file():
        return None
    parser = configparser.ConfigParser(interpolation=None, strict=False)
    parser.optionxform = str
    try:
        parser.read_string(index.read_text(errors="replace"))
    except configparser.Error:
        return None
    if not parser.has_option("Icon Theme", "Directories"):
        return None
    return parser


def _is_under(path: Path, parent: Path) -> bool:
    try:
        path.resolve().relative_to(parent.resolve())
        return True
    except (ValueError, OSError):
        return False


def _safe_name(name: str) -> bool:
    # Goes into gsettings, ini files and paths: one plain directory name.
    return bool(name) and not name.startswith(".") and not re.search(r"[/\x00-\x1f\x7f]", name)


def _kind_dirs(kind: str) -> list[Path]:
    return THEME_DIRS if kind == "theme" else ICON_DIRS


def _target_dir(kind: str) -> Path:
    return USER_THEMES if kind == "theme" else USER_ICONS


def _scan_depth(base: Path) -> int:
    """How deep to look for themes in `base`.

    Your own folders are often unpacked by hand and end up one level down
    (~/.themes/Pack/Theme/gtk-3.0); the system dirs are flat, and walking
    every icon size there would be slow for nothing.
    """
    return 3 if _is_under(base, HOME) else 1


# Directories a GTK/Qt theme ships. index.theme alone is not enough: icon and
# cursor themes have one too.
_THEME_MARKERS = ("gtk-2.0", "gtk-3.0", "gtk-4.0", "gnome-shell", "cinnamon",
                  "xfwm4", "metacity-1", "openbox-3")


def _is_kind_root(path: Path, kind: str) -> bool:
    """Whether `path` is one installed theme of `kind`."""
    if kind == "icon":
        return _read_index(path) is not None
    if kind == "cursor":
        return (path / "cursors").is_dir()
    return any((path / marker).exists() for marker in _THEME_MARKERS)


def _kind_meta(path: Path) -> tuple[str, str]:
    """(Name, Comment) from index.theme, whichever section the theme uses."""
    index = path / "index.theme"
    if not index.is_file():
        return path.name, ""
    parser = configparser.ConfigParser(interpolation=None, strict=False)
    parser.optionxform = str
    try:
        parser.read_string(index.read_text(errors="replace"))
    except configparser.Error:
        return path.name, ""
    for section in ("X-GNOME-Metatheme", "Icon Theme", "Desktop Entry"):
        if parser.has_section(section):
            return (parser.get(section, "Name", fallback=path.name),
                    parser.get(section, "Comment", fallback=""))
    return path.name, ""


# --------------------------------------------------------------------------
# previews: a real thumbnail for each theme
# --------------------------------------------------------------------------

_THEME_THUMBS = ("thumbnail.png", "thumbnail.jpg", "preview.png", "preview.jpg",
                 "gtk-3.0/thumbnail.png", "gtk-4.0/thumbnail.png",
                 "cinnamon/thumbnail.png", "gnome-shell/thumbnail.png")


def _theme_preview(root: Path) -> str:
    for rel in _THEME_THUMBS:
        path = root / rel
        if path.is_file():
            return str(path)
    return ""


def _icon_preview(root: Path) -> str:
    """The theme's own folder icon, from the largest dir it ships it in."""
    index = _read_index(root)
    dirs: list[str] = []
    if index is not None:
        dirs = [d.strip() for d in index.get("Icon Theme", "Directories").split(",") if d.strip()]
    best: tuple[int, str] | None = None
    for d in dirs:
        size = int(index.get(d, "Size", fallback="0") or 0) if index.has_section(d) else 0
        for name in ("folder.svg", "folder.png"):
            path = root / d / name
            if path.is_file() and (best is None or size > best[0]):
                best = (size, str(path))
                break
    if best is not None:
        return best[1]
    for pattern in ("*/places/folder.svg", "places/*/folder.svg",
                    "*/apps/folder.svg", "apps/*/folder.svg",
                    "*/places/folder.png", "places/*/folder.png"):
        hits = sorted(p for p in root.glob(pattern) if p.is_file())
        if hits:
            return str(hits[0])
    return ""


def _png(width: int, height: int, rgba: bytes) -> bytes:
    def chunk(tag: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    rows = b"".join(b"\x00" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows))
            + chunk(b"IEND", b""))


def _xcursor_image(path: Path) -> tuple[int, int, bytes] | None:
    """The largest image inside an Xcursor file, as straight RGBA."""
    try:
        data = path.read_bytes()
    except OSError:
        return None
    if len(data) < 16 or data[:4] != b"Xcur":
        return None
    header, _version, ntoc = struct.unpack_from("<3I", data, 4)
    best: tuple[int, int, bytes] | None = None
    for i in range(ntoc):
        offset = header + i * 12
        if offset + 12 > len(data):
            break
        _type, _subtype, pos = struct.unpack_from("<3I", data, offset)
        if pos + 36 > len(data):
            continue
        _size, kind, _sub, _ver, width, height, _xh, _yh, _delay = struct.unpack_from(
            "<9I", data, pos)
        if kind != 0xFFFD0002 or width == 0 or height == 0:
            continue
        count = width * height
        pixels = data[pos + 36: pos + 36 + count * 4]
        if len(pixels) < count * 4:
            continue
        if best is not None and count <= best[0] * best[1]:
            continue
        rgba = bytearray(count * 4)
        for j in range(count):
            pixel = struct.unpack_from("<I", pixels, j * 4)[0]
            alpha = (pixel >> 24) & 0xFF
            red, green, blue = (pixel >> 16) & 0xFF, (pixel >> 8) & 0xFF, pixel & 0xFF
            if 0 < alpha < 255:  # Xcursor premultiplies; PNG does not
                red, green, blue = (min(255, c * 255 // alpha) for c in (red, green, blue))
            rgba[j * 4:j * 4 + 4] = bytes((red, green, blue, alpha))
        best = (width, height, bytes(rgba))
    return best


# What a cursor theme shows first: the arrow, a hand and a text cursor.
_CURSOR_SAMPLES = (("default", "left_ptr"), ("hand2", "pointing_hand", "pointer"),
                   ("xterm", "text"))


def _scale_rgba(rgba: bytes, width: int, height: int, target: int) -> tuple[int, int, bytes]:
    """Nearest-neighbour scale; cursors are flat shapes, so this is enough."""
    if height == target:
        return width, height, rgba
    new_width = max(1, round(width * target / height))
    out = bytearray(new_width * target * 4)
    for y in range(target):
        source_row = (y * height // target) * width * 4
        for x in range(new_width):
            source = source_row + (x * width // new_width) * 4
            target_offset = (y * new_width + x) * 4
            out[target_offset:target_offset + 4] = rgba[source:source + 4]
    return new_width, target, bytes(out)


def _with_shadow(rgba: bytes, width: int, height: int, pad: int = 4) -> tuple[int, int, bytes]:
    """Dark soft shadow so light cursors stay visible on any background."""
    nw, nh = width + pad * 2, height + pad * 2
    out = bytearray(nw * nh * 4)
    for y in range(height):
        for x in range(width):
            a = rgba[(y * width + x) * 4 + 3]
            if a == 0:
                continue
            for dx, dy in ((1, 1), (2, 2), (1, 2)):
                sx, sy = x + pad + dx, y + pad + dy
                if sx >= nw or sy >= nh:
                    continue
                i = (sy * nw + sx) * 4
                sa = min(140, (a * 2) // 5)
                if sa > out[i + 3]:
                    out[i:i + 4] = bytes((0, 0, 0, sa))
    for y in range(height):
        for x in range(width):
            src = (y * width + x) * 4
            sa = rgba[src + 3]
            if sa == 0:
                continue
            dst = ((y + pad) * nw + (x + pad)) * 4
            sr, sg, sb = rgba[src], rgba[src + 1], rgba[src + 2]
            dr, dg, db, da = out[dst], out[dst + 1], out[dst + 2], out[dst + 3]
            oa = sa + (da * (255 - sa)) // 255
            if oa == 0:
                continue
            out[dst] = (sr * sa + (dr * da * (255 - sa)) // 255) // oa
            out[dst + 1] = (sg * sa + (dg * da * (255 - sa)) // 255) // oa
            out[dst + 2] = (sb * sa + (db * da * (255 - sa)) // 255) // oa
            out[dst + 3] = oa
    return nw, nh, bytes(out)


def _cursor_strip(root: Path, name: str) -> str:
    """The arrow, hand and text cursor of a theme, side by side, as one PNG."""
    cursors = root / "cursors"
    if not cursors.is_dir():
        return ""
    target = PREVIEW_DIR / f"cursor-{re.sub(r'[^\w.+-]', '_', name)}-strip.png"
    try:
        newest = max((p.stat().st_mtime for p in cursors.iterdir() if p.is_file()), default=0)
    except OSError:
        newest = 0
    try:
        if target.is_file() and target.stat().st_mtime >= newest:
            return str(target)
    except OSError:
        pass

    picks: list[tuple[int, int, bytes]] = []
    seen: set[Path] = set()
    for group in _CURSOR_SAMPLES:
        for candidate in group:
            path = cursors / candidate
            if not path.is_file():
                continue
            try:
                key = path.resolve()
            except OSError:
                key = path
            if key in seen:
                continue
            image = _xcursor_image(path)
            if image is None:
                continue
            seen.add(key)
            picks.append(image)
            break
    if not picks:  # a theme with other names still gets its first cursor
        for path in sorted(p for p in cursors.iterdir() if p.is_file() and not p.name.startswith(".")):
            image = _xcursor_image(path)
            if image is not None:
                picks.append(image)
                break
    if not picks:
        return ""

    height = min(64, max(image[1] for image in picks))
    scaled = [_scale_rgba(rgba, width, source_height, height)
              for width, source_height, rgba in picks]
    scaled = [_with_shadow(rgba, width, h) for width, h, rgba in scaled]
    gap = 10
    total = sum(width for width, _height, _rgba in scaled) + gap * (len(scaled) - 1)
    strip = bytearray(total * height * 4)
    x_offset = 0
    for width, _height, rgba in scaled:
        for y in range(height):
            source = y * width * 4
            destination = (y * total + x_offset) * 4
            strip[destination:destination + width * 4] = rgba[source:source + width * 4]
        x_offset += width + gap
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    target.write_bytes(_png(total, height, bytes(strip)))
    return str(target)


def _cursor_preview(root: Path, name: str) -> str:
    return _cursor_strip(root, name)


def find_kind_root(kind: str, name: str) -> Path:
    for base in _kind_dirs(kind):
        if not base.is_dir():
            continue
        for root in _find_roots(base, kind, _scan_depth(base)):
            if root.name == name:
                return root
    raise Fail(f"{kind} theme not found: {name}")


def list_kind(kind: str) -> dict:
    """Installed themes of one kind, in the shape the panel already draws."""
    if kind == "icon":
        return {"ok": True, "themes": list_themes()}
    found: dict[str, dict] = {}
    target = _target_dir(kind)
    for base in _kind_dirs(kind):
        if not base.is_dir():
            continue
        for entry in _find_roots(base, kind, _scan_depth(base)):
            if entry.name in found or entry.name.startswith(".") or entry.name == "default":
                continue
            title, comment = _kind_meta(entry)
            preview = _theme_preview(entry) if kind == "theme" else _cursor_preview(entry, entry.name)
            found[entry.name] = {
                "name": entry.name, "title": title, "comment": comment,
                "path": str(entry), "removable": _is_under(entry, target),
                "preview": preview, "parent": "", "needs": [], "missing": [],
            }
    return {"ok": True, "themes": sorted(found.values(), key=lambda t: t["title"].lower())}


def list_themes() -> list[dict]:
    themes: dict[str, dict] = {}
    for base in ICON_DIRS:
        if not base.is_dir():
            continue
        for entry in sorted(base.iterdir()):
            # hicolor is every theme's fallback, never a choice; dot-entries
            # are install leftovers.
            if entry.name in themes or entry.name.startswith(".") or entry.name in ("hicolor", "default"):
                continue
            index = _read_index(entry)
            if index is None:
                continue
            removable = _is_under(entry, USER_ICONS)
            themes[entry.name] = {
                "name": entry.name,
                "title": index.get("Icon Theme", "Name", fallback=entry.name),
                "comment": index.get("Icon Theme", "Comment", fallback=""),
                "inherits": index.get("Icon Theme", "Inherits", fallback=""),
                "path": str(entry),
                "removable": removable,
                "folder_color": _folder_color(entry) if removable else "",
                "preview": _icon_preview(entry),
                "needs": sorted(_links_into(entry)),
            }
    names = {n.lower(): n for n in themes}
    for theme in themes.values():
        name = theme["name"]
        # A variant names itself after its theme: WhiteSur-light, Papirus-Dark,
        # breeze-dark. The longest such name wins, so Tela-purple-dark goes
        # under Tela-purple when both are there.
        parents = [n for low, n in names.items()
                   if n != name and name.lower().startswith(low + "-")]
        theme["parent"] = max(parents, key=len) if parents else ""
        base = Path(theme["path"]).parent
        theme["missing"] = [n for n in theme["needs"] if not (base / n).is_dir()]
    return sorted(themes.values(), key=lambda t: t["title"].lower())


def _links_into(root: Path) -> set[str]:
    """The sibling themes whose files this one links into.

    WhiteSur-light is little more than links: its apps/, places/ and the rest
    point at ../WhiteSur/, so removing WhiteSur empties it. Links sit at the
    top or one level down; deeper ones are within-theme aliases.
    """
    base, own = root.parent, root.resolve()
    found: set[str] = set()

    def visit(folder: Path, depth: int) -> None:
        try:
            entries = list(os.scandir(folder))
        except OSError:
            return
        for entry in entries:
            if entry.is_symlink():
                target = Path(os.path.normpath(Path(folder) / os.readlink(entry.path)))
                try:
                    rel = target.relative_to(base)
                except ValueError:
                    continue
                if rel.parts and rel.parts[0] != root.name and not str(target).startswith(str(own)):
                    found.add(rel.parts[0])
            elif depth < 2 and entry.is_dir(follow_symlinks=False):
                visit(Path(entry.path), depth + 1)

    visit(root, 1)
    return found


@lru_cache(maxsize=None)
def _theme_roots(name: str) -> tuple[Path, ...]:
    """Every base dir copy of a theme; the spec lets one theme span several."""
    return tuple(base / name for base in ICON_DIRS if (base / name).is_dir())


@lru_cache(maxsize=None)
def _theme_dirs(name: str) -> tuple[tuple[str, dict], ...]:
    for root in _theme_roots(name):
        index = _read_index(root)
        if index is None:
            continue
        dirs = []
        for d in (x.strip() for x in index.get("Icon Theme", "Directories").split(",")):
            if d and index.has_section(d):
                dirs.append((d, {k.lower(): v for k, v in index.items(d)}))
        return tuple(dirs)
    return ()


def _chain(name: str) -> list[str]:
    """The theme, then everything it inherits (breadth first), then hicolor."""
    order, queue = [], [name]
    while queue:
        theme = queue.pop(0)
        if theme in order:
            continue
        order.append(theme)
        for root in _theme_roots(theme):
            index = _read_index(root)
            if index is not None:
                queue += [t.strip() for t in index.get("Icon Theme", "Inherits", fallback="").split(",") if t.strip()]
                break
    if "hicolor" not in order:
        order.append("hicolor")
    return order


def _distance(spec: dict, size: int) -> int:
    """The spec's DirectorySizeDistance, at scale 1."""
    if int(spec.get("scale", "1") or 1) != 1:
        return 10_000  # @2x copies only as a last resort
    nominal = int(spec.get("size", "0") or 0)
    kind = spec.get("type", "Threshold").lower()
    if kind == "fixed":
        return abs(nominal - size)
    if kind == "scalable":
        low = int(spec.get("minsize", nominal) or nominal)
        high = int(spec.get("maxsize", nominal) or nominal)
    else:
        threshold = int(spec.get("threshold", "2") or 2)
        low, high = nominal - threshold, nominal + threshold
    return 0 if low <= size <= high else min(abs(low - size), abs(high - size))


@lru_cache(maxsize=None)
def _dir_files(path: Path) -> frozenset[str]:
    # One listdir per icon dir instead of a stat per name and extension: a
    # Papirus specimen went from over a second to a fraction of one.
    try:
        return frozenset(os.listdir(path))
    except OSError:
        return frozenset()


def find_icon(names: list[str], theme: str, size: int = SPECIMEN_SIZE) -> tuple[str, str] | None:
    """(name, path) for the first of `names` the theme chain has, else None."""
    for name in names:
        for t in _chain(theme):
            best, best_distance = None, None
            for root in _theme_roots(t):
                for d, spec in _theme_dirs(t):
                    files = _dir_files(root / d)
                    for ext in (".svg", ".png"):
                        path = root / d / f"{name}{ext}"
                        if f"{name}{ext}" in files and path.is_file():
                            dist = _distance(spec, size)
                            if best_distance is None or dist < best_distance:
                                best, best_distance = path, dist
            if best is not None:
                return name, str(best)
    return None


def find_theme(name: str) -> Path:
    for root in _theme_roots(name):
        if _read_index(root) is not None:
            return root
    raise Fail(f"icon theme not found: {name}")


def _recolored(path: str, color: str) -> str:
    """The same Papirus folder icon in another colour, read off the link."""
    link = Path(path)
    if not link.is_symlink():
        return path
    m = re.match(r"^(folder|user)-[a-z]+(-.+)?\.svg$", os.readlink(link))
    if not m:
        return path
    other = link.parent / f"{m.group(1)}-{color}{m.group(2) or ''}.svg"
    return str(other) if other.is_file() else path


CURSOR_SPECIMEN = [
    ("left_ptr", "default", "arrow"),
    ("hand2", "pointing_hand", "pointer"),
    ("xterm", "text"),
    ("watch", "wait", "progress"),
    ("crosshair", "cross"),
    ("grab", "openhand"),
    ("not-allowed", "no-drop", "forbidden"),
    ("size_all", "fleur", "move"),
    ("ew-resize", "sb_h_double_arrow", "size_hor"),
    ("ns-resize", "sb_v_double_arrow", "size_ver"),
    ("nesw-resize", "size_bdiag"),
    ("nwse-resize", "size_fdiag"),
]

# Representative assets shipped by GTK themes (names vary a bit across themes).
THEME_SPECIMEN = [
    ("window", [
        (["gtk-3.0/assets/titlebutton-close.png","gtk-3.0/assets/titlebutton-close-dark.png","gtk-3.0/assets/window-close.png","assets/close.png","cinnamon/close.svg","labwc/close-active.png","xfwm4/close-active.png"], "close"),
        (["gtk-3.0/assets/titlebutton-minimize.png","gtk-3.0/assets/titlebutton-minimize-dark.png","gtk-3.0/assets/window-minimize.png","assets/minimize.png","cinnamon/minimize.svg","labwc/iconify-active.png","xfwm4/hide-active.png"], "minimize"),
        (["gtk-3.0/assets/titlebutton-maximize.png","gtk-3.0/assets/titlebutton-maximize-dark.png","gtk-3.0/assets/window-maximize.png","assets/maximize.png","cinnamon/maximize.svg","labwc/max-active.png","xfwm4/maximize-active.png"], "maximize"),
    ]),
    ("controls", [
        (["gtk-3.0/assets/checkbox-checked.png","gtk-3.0/assets/checkbox-checked-dark.png","assets/checkbox-checked.png","cinnamon/checkbox.svg"], "checkbox"),
        (["gtk-3.0/assets/radio-checked.png","gtk-3.0/assets/radio-checked-dark.png","assets/radio-checked.png","cinnamon/radio.svg"], "radio"),
        (["gtk-3.0/assets/switch-active.png","gtk-3.0/assets/switch-active-dark.png","assets/switch-on.png","cinnamon/toggle-on.svg"], "switch"),
    ]),
]


def _cursor_png_for(root: Path, names: tuple[str, ...], size: int = 64) -> str:
    """A cached PNG of one named cursor, scaled to size."""
    cursors = root / "cursors"
    if not cursors.is_dir():
        return ""
    for name in names:
        path = cursors / name
        if not path.is_file():
            continue
        image = _xcursor_image(path)
        if image is None:
            continue
        width, height, rgba = image
        width, height, rgba = _scale_rgba(rgba, width, height, size)
        width, height, rgba = _with_shadow(rgba, width, height)
        PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
        target = PREVIEW_DIR / f"cursor-{re.sub(r'[^\w.+-]', '_', root.name)}-{re.sub(r'[^\w.+-]', '_', name)}-{size}.png"
        try:
            fresh = target.is_file() and target.stat().st_mtime >= path.stat().st_mtime
        except OSError:
            fresh = False
        if not fresh:
            target.write_bytes(_png(width, height, rgba))
        return str(target)
    return ""


def specimen(theme: str, folder_color: str | None = None, kind: str = "icon") -> dict:
    """The sample icons. With a folder colour, the folders as they would look
    in it - a preview: nothing on disk changes until `folders` is run."""
    if kind == "cursor":
        root = find_kind_root("cursor", theme)
        icons = []
        for names in CURSOR_SPECIMEN:
            path = _cursor_png_for(root, names)
            icons.append({"name": names[0], "path": path})
        return {"ok": True, "theme": theme, "kind": "cursor", "groups": [{"group": "cursors", "icons": icons}]}
    if kind == "theme":
        root = find_kind_root("theme", theme)
        preview = _theme_preview(root)
        groups = []
        for group, slots in THEME_SPECIMEN:
            icons = []
            for rels, name in slots:
                path = ""
                for rel in rels:
                    candidate = root / rel
                    if candidate.is_file():
                        path = str(candidate)
                        break
                icons.append({"name": name, "path": path})
            groups.append({"group": group, "icons": icons})
        return {"ok": True, "theme": theme, "kind": "theme", "preview": preview, "groups": groups}

    find_theme(theme)
    groups = []
    for group, slots in SPECIMEN:
        icons = []
        for names in slots:
            hit = find_icon(names, theme)
            path = hit[1] if hit else ""
            if path and folder_color and group == "folders":
                path = _recolored(path, folder_color)
            icons.append({"name": hit[0] if hit else names[0], "path": path})
        groups.append({"group": group, "icons": icons})
    return {"ok": True, "theme": theme, "folder_color": folder_color or "", "groups": groups}


# --------------------------------------------------------------------------
# small ini helpers (edit one key, keep everything else byte for byte)
# --------------------------------------------------------------------------

def _ini_get(path: Path, section: str, key: str) -> str:
    if not path.is_file():
        return ""
    current = ""
    for line in path.read_text(errors="replace").splitlines():
        header = re.match(r"^\s*\[(.+?)\]\s*$", line)
        if header:
            current = header.group(1)
            continue
        m = re.match(rf"^\s*{re.escape(key)}\s*=\s*(.*?)\s*$", line)
        if m and current == section:
            return m.group(1)
    return ""


def _ini_set(path: Path, section: str, key: str, value: str | None) -> bool:
    """Set (or with None, drop) one key in one section. True if the file changed."""
    text = path.read_text(errors="replace") if path.is_file() else ""
    lines = text.splitlines()
    out, current, done, in_section, insert_at = [], "", False, False, None
    for line in lines:
        header = re.match(r"^\s*\[(.+?)\]\s*$", line)
        if header:
            if in_section and not done and value is not None and insert_at is None:
                insert_at = len(out)
            current = header.group(1)
            in_section = current == section
            out.append(line)
            continue
        if in_section and re.match(rf"^\s*{re.escape(key)}\s*=", line):
            if not done and value is not None:
                out.append(f"{key}={value}")
            done = True
            continue
        out.append(line)
    if value is not None and not done:
        if insert_at is None and in_section:
            insert_at = len(out)
        if insert_at is not None:
            # After the section's last real line, not after its blank separator.
            while insert_at > 0 and not out[insert_at - 1].strip():
                insert_at -= 1
            out.insert(insert_at, f"{key}={value}")
        else:
            if out and out[-1].strip():
                out.append("")
            out += [f"[{section}]", f"{key}={value}"]
    new = "\n".join(out) + "\n" if out else ""
    if new == text or (not text and value is None):
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(new)
    return True


# --------------------------------------------------------------------------
# reading and applying
# --------------------------------------------------------------------------

def _skipped(reason: str) -> dict:
    """A layer this box simply does not have - never reported as a failure."""
    return {"ok": False, "skipped": True, "reason": reason}


def _gsettings(*args: str) -> dict:
    if not shutil.which("gsettings"):
        return _skipped("gsettings not installed")
    proc = subprocess.run(["gsettings", *args], capture_output=True, text=True, timeout=10)
    if proc.returncode != 0:
        reason = proc.stderr.strip()
        # glib without gsettings-desktop-schemas, or with no schemas at all
        missing = "No such schema" in reason or "No schemas installed" in reason
        return _skipped(reason) if missing else {"ok": False, "reason": reason}
    return {"ok": True, "value": proc.stdout.strip().strip("'\"")}


def _layer(apply, *args) -> dict:
    """One layer's result, never an exception: a read-only settings.ini (Home
    Manager) fails that layer while the others still land."""
    try:
        return apply(*args)
    except (OSError, subprocess.SubprocessError) as exc:
        return {"ok": False, "reason": str(exc)}


def _outcome(ok: bool, layers: dict, **extra) -> dict:
    failed = {name: layer.get("reason", "") for name, layer in layers.items()
              if not layer["ok"] and not layer.get("skipped")}
    result = {"ok": ok, **extra, "layers": layers, "failed": failed}
    if not ok:
        result["error"] = "; ".join(f"{n}: {r}" for n, r in failed.items()) or "no layer could be written"
    return result


def _gtk_files() -> list[Path]:
    return [CONFIG / "gtk-3.0" / "settings.ini", CONFIG / "gtk-4.0" / "settings.ini"]


def _set_gtk(key: str, value: str | None) -> dict:
    for path in _gtk_files():
        if value is None and not path.is_file():
            continue
        _ini_set(path, "Settings", key, value)
    return {"ok": True}


def _set_gtk_cursor(theme: str | None) -> dict:
    """Name and size together: GTK apps ignore a size that does not match."""
    size = None if theme is None else _cursor_size()
    for path in _gtk_files():
        if theme is None and not path.is_file():
            continue
        _ini_set(path, "Settings", "gtk-cursor-theme-size", size)
        _ini_set(path, "Settings", GTK_CURSOR_KEY, theme)
    return {"ok": True}


def _set_qt(path: Path, section: str, key: str, value: str | None) -> dict:
    # Only a file the user already has: creating qt6ct.conf would not make
    # Qt read it (that takes QT_QPA_PLATFORMTHEME), it would just be litter.
    if not path.is_file():
        return {"ok": True}
    _ini_set(path, section, key, value)
    return {"ok": True}


def _cursor_default_file() -> Path:
    """The Inherits file Xcursor reads: ~/.icons/default wins over XDG."""
    if (HOME / ".icons").is_dir():
        return HOME / ".icons" / "default" / "index.theme"
    return USER_ICONS / "default" / "index.theme"


def _set_cursor_default(theme: str | None) -> dict:
    path = _cursor_default_file()
    if theme is None:
        if path.is_file():
            _ini_set(path, "Icon Theme", "Inherits", None)
        return {"ok": True}
    _ini_set(path, "Icon Theme", "Name", "default")
    _ini_set(path, "Icon Theme", "Inherits", theme)
    return {"ok": True}


def _cursor_size() -> str:
    # gsettings is the desktop-wide setting; the env var is next for boxes
    # without the schema, and 24 is the usual default.
    gs = _gsettings("get", "org.gnome.desktop.interface", "cursor-size")
    if gs["ok"] and gs.get("value", "").isdigit():
        return gs["value"]
    size = os.environ.get("XCURSOR_SIZE", "")
    if size.isdigit():
        return size
    return "24"


NIRI_CONFIG = CONFIG / "niri" / "config.kdl"


def _set_niri_cursor(theme: str | None) -> dict:
    """Niri reads the cursor from its own config; env/default alone are not enough.
    Only used when niri config exists (auto-detect). On other desktops this is skipped."""
    if not NIRI_CONFIG.is_file():
        return _skipped("niri config not found")
    text = NIRI_CONFIG.read_text(errors="replace")
    if theme is None:
        # Leave the block alone on reset; gsettings/gtk/default/env are enough.
        return {"ok": True}
    size = _cursor_size()
    pattern = re.compile(r'(cursor\s*\{[^}]*?xcursor-theme\s+")([^"]*)(")', re.S)
    if not pattern.search(text):
        return _skipped("no cursor block in niri config")
    new_text = pattern.sub(lambda m: m.group(1) + theme + m.group(3), text, count=1)
    # also size if present
    new_text = re.sub(r'(cursor\s*\{[^}]*?xcursor-size\s+)(\d+)', lambda m: m.group(1) + str(size), new_text, count=1, flags=re.S)
    if new_text != text:
        NIRI_CONFIG.write_text(new_text)
    # Live reload; niri does NOT re-theme the cursor on reload (needs relogin).
    if shutil.which("niri"):
        try:
            subprocess.run(["niri", "msg", "action", "load-config-file"],
                           capture_output=True, text=True, timeout=5)
        except (OSError, subprocess.SubprocessError):
            pass
    return {"ok": True, "note": "niri needs relogin to show cursor"}


NIRI_CONFIG = CONFIG / "niri" / "config.kdl"


def _set_niri_cursor(theme: str | None) -> dict:
    """Niri reads the cursor from its own config; env/default alone are not enough.
    Only used when niri config exists (auto-detect). On other desktops this is skipped."""
    if not NIRI_CONFIG.is_file():
        return _skipped("niri config not found")
    text = NIRI_CONFIG.read_text(errors="replace")
    if theme is None:
        # Leave the block alone on reset; gsettings/gtk/default/env are enough.
        return {"ok": True}
    size = _cursor_size()
    pattern = re.compile(r'(cursor\s*\{[^}]*?xcursor-theme\s+")([^"]*)(")', re.S)
    if not pattern.search(text):
        return _skipped("no cursor block in niri config")
    new_text = pattern.sub(lambda m: m.group(1) + theme + m.group(3), text, count=1)
    # also size if present
    new_text = re.sub(r'(cursor\s*\{[^}]*?xcursor-size\s+)(\d+)', lambda m: m.group(1) + str(size), new_text, count=1, flags=re.S)
    if new_text != text:
        NIRI_CONFIG.write_text(new_text)
    # Live reload; niri does NOT re-theme the cursor on reload (needs relogin).
    if shutil.which("niri"):
        try:
            subprocess.run(["niri", "msg", "action", "load-config-file"],
                           capture_output=True, text=True, timeout=5)
        except (OSError, subprocess.SubprocessError):
            pass
    return {"ok": True, "note": "niri needs relogin to show cursor"}


def _set_cursor_env(theme: str | None) -> dict:
    """XCURSOR_THEME for the compositor and non-GTK apps, read at login."""
    if theme is None:
        if CURSOR_ENV_FILE.is_file():
            kept = [line for line in CURSOR_ENV_FILE.read_text().splitlines()
                    if not line.startswith(("XCURSOR_THEME=", "XCURSOR_SIZE="))]
            if any(line.strip() for line in kept):
                CURSOR_ENV_FILE.write_text("\n".join(kept) + "\n")
            else:
                CURSOR_ENV_FILE.unlink()
        return {"ok": True}
    CURSOR_ENV_FILE.parent.mkdir(parents=True, exist_ok=True)
    CURSOR_ENV_FILE.write_text(f"XCURSOR_THEME={theme}\nXCURSOR_SIZE={_cursor_size()}\n")
    return {"ok": True}


def read_current(kind: str = "icon") -> dict:
    layers = {}
    if kind == "icon":
        gs = _gsettings("get", "org.gnome.desktop.interface", "icon-theme")
        if gs["ok"]:
            layers["gsettings"] = gs["value"]
        for label, path in zip(("gtk3", "gtk4"), _gtk_files()):
            layers[label] = _ini_get(path, "Settings", GTK_KEY)
        for label, path in QT_FILES.items():
            if path.is_file():
                layers[label] = _ini_get(path, "Appearance", "icon_theme")
        if KDEGLOBALS.is_file():
            layers["kdeglobals"] = _ini_get(KDEGLOBALS, "Icons", "Theme")
    elif kind == "theme":
        gs = _gsettings("get", "org.gnome.desktop.interface", "gtk-theme")
        if gs["ok"]:
            layers["gsettings"] = gs["value"]
        for label, path in zip(("gtk3", "gtk4"), _gtk_files()):
            layers[label] = _ini_get(path, "Settings", GTK_THEME_KEY)
    else:
        gs = _gsettings("get", "org.gnome.desktop.interface", "cursor-theme")
        if gs["ok"]:
            layers["gsettings"] = gs["value"]
        for label, path in zip(("gtk3", "gtk4"), _gtk_files()):
            layers[label] = _ini_get(path, "Settings", GTK_CURSOR_KEY)
        if KDEGLOBALS.is_file():
            layers["kdeglobals"] = _ini_get(KDEGLOBALS, "General", "cursorTheme")
        default = _cursor_default_file()
        if default.is_file():
            layers["xcursor"] = _ini_get(default, "Icon Theme", "Inherits")
        if CURSOR_ENV_FILE.is_file():
            for line in CURSOR_ENV_FILE.read_text().splitlines():
                if line.startswith("XCURSOR_THEME="):
                    layers["environment"] = line.split("=", 1)[1]
        if NIRI_CONFIG.is_file():
            m = re.search(r'cursor\s*\{[^}]*?xcursor-theme\s+"([^"]*)"', NIRI_CONFIG.read_text(errors="replace"), re.S)
            if m:
                layers["niri"] = m.group(1)
    # What Aurora itself shows: gsettings first, then the GTK files.
    theme = ""
    for key in ("gsettings", "gtk3", "gtk4", "kdeglobals"):
        if layers.get(key):
            theme = layers[key]
            break
    present = [v for v in layers.values() if v]
    return {"ok": True, "kind": kind, "theme": theme, "layers": layers,
            "consistent": len(set(present)) <= 1 and len(present) == len(layers)}


def apply_theme(theme: str, kind: str = "icon") -> dict:
    if not _safe_name(theme):
        raise Fail(f"refusing an unsafe theme name: {theme!r}")
    if kind == "icon":
        find_theme(theme)
        info = next((t for t in list_themes() if t["name"] == theme), None)
        if info and info["missing"]:
            gone = ", ".join(info["missing"])
            raise Fail(f"{theme} uses files from {gone}, which is not installed: "
                       f"install {gone} again or remove {theme}")
        layers = {
            "gsettings": _layer(_gsettings, "set", "org.gnome.desktop.interface", "icon-theme", theme),
            "gtk": _layer(_set_gtk, GTK_KEY, theme),
            **{label: _layer(_set_qt, path, "Appearance", "icon_theme", theme)
               for label, path in QT_FILES.items()},
            "kdeglobals": _layer(_set_qt, KDEGLOBALS, "Icons", "Theme", theme),
        }
    elif kind == "theme":
        find_kind_root(kind, theme)
        layers = {
            "gsettings": _layer(_gsettings, "set", "org.gnome.desktop.interface", "gtk-theme", theme),
            "gtk": _layer(_set_gtk, GTK_THEME_KEY, theme),
        }
    else:
        root = find_kind_root(kind, theme)
        if not (root / "cursors").is_dir():
            raise Fail(f"invalid cursor theme: {theme!r} has no cursors/ folder")
        layers = {
            "gsettings": _layer(_gsettings, "set", "org.gnome.desktop.interface", "cursor-theme", theme),
            "gtk": _layer(_set_gtk_cursor, theme),
            "kdeglobals": _layer(_set_qt, KDEGLOBALS, "General", "cursorTheme", theme),
            "xcursor": _layer(_set_cursor_default, theme),
            "environment": _layer(_set_cursor_env, theme),
            "niri": _layer(_set_niri_cursor, theme),
        }
    for layer in layers.values():
        layer.pop("value", None)
    extra = {"relogin": True} if kind == "cursor" else {}
    return _outcome(any(l["ok"] for l in layers.values()), layers, theme=theme, kind=kind, **extra)


def reset(kind: str = "icon") -> dict:
    """Back to the system defaults: every key this plugin set, removed."""
    if kind == "icon":
        layers = {
            "gsettings": _layer(_gsettings, "reset", "org.gnome.desktop.interface", "icon-theme"),
            "gtk": _layer(_set_gtk, GTK_KEY, None),
            **{label: _layer(_set_qt, path, "Appearance", "icon_theme", None)
               for label, path in QT_FILES.items()},
            "kdeglobals": _layer(_set_qt, KDEGLOBALS, "Icons", "Theme", None),
        }
    elif kind == "theme":
        layers = {
            "gsettings": _layer(_gsettings, "reset", "org.gnome.desktop.interface", "gtk-theme"),
            "gtk": _layer(_set_gtk, GTK_THEME_KEY, None),
        }
    else:
        layers = {
            "gsettings": _layer(_gsettings, "reset", "org.gnome.desktop.interface", "cursor-theme"),
            "gtk": _layer(_set_gtk_cursor, None),
            "kdeglobals": _layer(_set_qt, KDEGLOBALS, "General", "cursorTheme", None),
            "xcursor": _layer(_set_cursor_default, None),
            "environment": _layer(_set_cursor_env, None),
        }
    for layer in layers.values():
        layer.pop("value", None)
    return _outcome(all(l["ok"] or l.get("skipped") for l in layers.values()), layers, kind=kind)


# --------------------------------------------------------------------------
# installing
# --------------------------------------------------------------------------

def _stage(name: str, kind: str = "icon") -> tuple[Path, Path, Path]:
    target = _target_dir(kind)
    root, staging, retired = (target / name, target / f".{name}.partial",
                              target / f".{name}.old")
    target.mkdir(parents=True, exist_ok=True)
    for path in (root, staging, retired):
        if not _is_under(path, target):
            raise Fail(f"refusing to write outside {target}: {path}")
    for path in (staging, retired):
        if path.is_symlink() or path.is_file():
            path.unlink()
        elif path.exists():
            shutil.rmtree(path)
    return root, staging, retired


def _swap_in(root: Path, staging: Path, retired: Path) -> None:
    """Rename the finished copy into place; a killed run leaves only dot-dirs."""
    if root.exists() or root.is_symlink():
        root.rename(retired)
    staging.rename(root)
    if retired.exists():
        shutil.rmtree(retired, ignore_errors=True)


def _find_roots(root: Path, kind: str, max_depth: int = 4) -> list[Path]:
    found = []

    def walk(path: Path, depth: int) -> None:
        if _is_kind_root(path, kind):
            found.append(path)
            return  # a theme's own subdirs are sizes or widgets, not more themes
        if depth >= max_depth:
            return
        try:
            children = sorted(p for p in path.iterdir() if p.is_dir() and not p.is_symlink())
        except OSError:
            return
        for child in children:
            walk(child, depth + 1)

    walk(root, 0)
    return found


def _tar_filter(member: tarfile.TarInfo, path: str) -> tarfile.TarInfo | None:
    """tarfile's "data" filter, but a link that points out of the archive is
    dropped rather than failing the whole theme.

    "data" keeps relative links (Papirus is half symlinks) and refuses
    absolute paths, `..` escapes and device files - those still refuse the
    archive. Real themes ship the odd link into the author's own disk
    (Candy Icons: 1 of 2,702, to /usr/share/icons/breeze-dark/...), which
    would only ever dangle here.
    """
    try:
        return tarfile.data_filter(member, path)
    except (tarfile.AbsoluteLinkError, tarfile.LinkOutsideDestinationError):
        return None


def _extract(archive: Path, dest: Path) -> None:
    name = archive.name.lower()
    if name.endswith(".zip"):
        with zipfile.ZipFile(archive) as zf:
            for member in zf.namelist():
                parts = Path(member).parts
                if member.startswith("/") or ".." in parts:
                    raise Fail(f"refusing an archive member outside the archive: {member}")
            zf.extractall(dest)
        return
    if not hasattr(tarfile, "data_filter"):
        raise Fail("extracting archives needs a Python with tarfile's data filter (3.12+)")
    try:
        with tarfile.open(archive) as tf:
            tf.extractall(dest, filter=_tar_filter)
    except tarfile.FilterError as exc:
        raise Fail(f"refusing an unsafe archive: {exc}") from None
    except (tarfile.TarError, EOFError) as exc:
        raise Fail(f"cannot read {archive.name}: {exc}") from None


def _archive_name(path: Path) -> str:
    name = path.name
    lower = name.lower()
    for suffix in ARCHIVES:
        if lower.endswith(suffix):
            return name[: -len(suffix)]
    return name


def install(source: Path, kind: str = "icon", archive_ok: bool = False,
            conflict: str = "ask") -> dict:
    """Install every theme of `kind` found in a folder or archive.

    From disk it takes folders only: the user extracts an archive themselves.
    `fetch` (and a kept download after a conflict) passes archive_ok.
    `conflict` decides what happens when the name is taken: ask (report it
    back), overwrite, or rename to name_1, name_2...
    """
    source = source.expanduser()
    if not source.exists():
        raise Fail(f"not found: {source}")
    if source.is_file() and not archive_ok:
        raise Fail(f"{source.name} is a file: extract it first, then choose the folder")
    workdir = None
    try:
        if source.is_file():
            if not source.name.lower().endswith(ARCHIVES):
                raise Fail(f"not a .tar or .zip archive: {source.name}")
            EXTRACT_DIR.mkdir(parents=True, exist_ok=True)
            workdir = Path(tempfile.mkdtemp(dir=EXTRACT_DIR))
            _extract(source, workdir)
            roots = _find_roots(workdir, kind)
        else:
            roots = _find_roots(source, kind)
        if not roots:
            if kind == "cursor":
                raise Fail(f"invalid cursor theme: {source.name} has no cursors/ folder")
            raise Fail(f"no {kind} theme found in {source.name}")
        target = _target_dir(kind)
        installed, replaced, conflicts = [], [], []
        for theme_root in roots:
            # An archive that keeps index.theme/cursors at its very top has no
            # folder to name the theme after; its own filename is the name.
            name = (_archive_name(source) if workdir is not None and theme_root == workdir
                    else theme_root.name)
            if (not _safe_name(name) or (kind == "icon" and name == "hicolor")
                    or (kind != "theme" and name == "default")):
                raise Fail(f"refusing an unsafe theme name: {name!r}")
            final = name
            root = target / final
            if root.exists() or root.is_symlink():
                if conflict == "ask":
                    conflicts.append(name)
                    continue
                if conflict == "rename":
                    n = 1
                    while (target / f"{name}_{n}").exists():
                        n += 1
                    final = f"{name}_{n}"
                    root = target / final
                else:
                    replaced.append(name)
            root, staging, retired = _stage(final, kind)
            # symlinks=True: themes are full of alias links, and copying their
            # targets would double the size and break recolouring.
            shutil.copytree(theme_root, staging, symlinks=True)
            _swap_in(root, staging, retired)
            installed.append(final)
        for cached in (_read_index, _theme_roots, _theme_dirs, _dir_files):
            cached.cache_clear()
        return {"ok": True, "kind": kind, "installed": installed, "replaced": replaced,
                "conflicts": conflicts}
    finally:
        if workdir is not None:
            shutil.rmtree(workdir, ignore_errors=True)


def remove(theme: str, kind: str = "icon") -> dict:
    """Remove a theme; for icons, every variant built on its files.

    Removing WhiteSur alone left WhiteSur-light as a shell of dangling links,
    and the next apply broke every icon on screen. So the variants go with it,
    and nothing in the family may be the theme in use.
    """
    if kind != "icon":
        root = find_kind_root(kind, theme)
        target = _target_dir(kind)
        if not _is_under(root, target):
            raise Fail(f"only themes in {target} can be removed: {root}")
        if read_current(kind).get("theme") == theme:
            raise Fail(f"{theme} is in use; use another theme before removing it")
        shutil.rmtree(root)
        return {"ok": True, "removed": [theme], "kind": kind}
    find_theme(theme)
    themes = {t["name"]: t for t in list_themes()}
    family, queue = [], [theme]
    while queue:
        name = queue.pop(0)
        if name in family:
            continue
        family.append(name)
        queue += [n for n, t in themes.items() if name in t["needs"]]
    current = _gsettings("get", "org.gnome.desktop.interface", "icon-theme")
    in_use = current.get("value") if current["ok"] else None
    if in_use in family:
        raise Fail(f"{in_use} is in use; use another theme before removing {theme}")
    roots = [find_theme(name) for name in family]
    for root in roots:
        if not _is_under(root, USER_ICONS):
            raise Fail(f"only themes in {USER_ICONS} can be removed: {root}")
    for root in reversed(roots):  # variants first, the theme they need last
        shutil.rmtree(root)
    return {"ok": True, "removed": family}


# --------------------------------------------------------------------------
# Papirus folder colours
# --------------------------------------------------------------------------

def _places_dirs(root: Path) -> list[Path]:
    return sorted(p for p in root.glob("*/places") if p.is_dir())


def _folder_color(root: Path) -> str:
    """The colour `folder.svg` points at, for a Papirus-style theme, else ""."""
    for places in _places_dirs(root):
        link = places / "folder.svg"
        if link.is_symlink():
            m = re.match(r"^folder-([a-z]+)\.svg$", os.readlink(link))
            if m:
                return m.group(1)
    return ""


def _folder_colors(root: Path) -> list[dict]:
    """Each colour with its own folder icon, which the panel shows as the swatch."""
    places_dirs = _places_dirs(root)
    # The swatch is the 48px folder when there is one, any size otherwise.
    places_dirs.sort(key=lambda p: p.parent.name != "48x48")
    for places in places_dirs:
        names = {m.group(1) for f in places.glob("folder-*.svg")
                 if not f.is_symlink() and (m := re.match(r"^folder-([a-z]+)\.svg$", f.name))}
        # A real colour comes as a whole set; folder-remote.svg is not one.
        names = sorted(c for c in names if (places / f"folder-{c}-documents.svg").exists())
        if names:
            return [{"name": c, "path": str(places / f"folder-{c}.svg")} for c in names]
    return []


def folders(theme: str, color: str | None) -> dict:
    root = find_theme(theme)
    current = _folder_color(root)
    if not current:
        raise Fail(f"{theme} has no folder colours to choose from")
    colors = _folder_colors(root)
    if color is None or color == current:
        return {"ok": True, "theme": theme, "color": current, "colors": colors, "changed": 0}
    if color not in {c["name"] for c in colors}:
        raise Fail(f"{theme} has no {color} folders")
    if not _is_under(root, USER_ICONS) or not os.access(root, os.W_OK):
        raise Fail(f"{theme} belongs to the system; install it from Get more to recolour it")
    pattern = re.compile(rf"^(folder|user)-{re.escape(current)}(-.+)?\.svg$")
    changed = 0
    for places in _places_dirs(root):
        for link in places.iterdir():
            if not link.is_symlink():
                continue
            m = pattern.match(os.readlink(link))
            if not m:
                continue
            target = f"{m.group(1)}-{color}{m.group(2) or ''}.svg"
            if not (places / target).exists():
                continue
            tmp = link.with_name(f".{link.name}.tmp")
            tmp.unlink(missing_ok=True)
            tmp.symlink_to(target)
            os.replace(tmp, link)  # atomic: a reader never sees a missing icon
            changed += 1
    # Aurora watches theme roots; a new mtime makes it reload the icons.
    os.utime(root, None)
    return {"ok": True, "theme": theme, "color": color, "colors": colors, "changed": changed,
            "reloaded": _nudge_icon_theme(theme)}


def _nudge_icon_theme(theme: str) -> bool:
    """Make running apps redraw a theme whose files changed under the same name.

    GTK only notices a changed theme dir the next time it looks an icon up,
    so Files kept the old folder colour until you clicked somewhere else. A
    changed icon-theme setting makes every GTK app - and, through the portal,
    every Flatpak - reload at once, so the setting steps aside and comes back.
    """
    current = _gsettings("get", "org.gnome.desktop.interface", "icon-theme")
    if not current["ok"] or current.get("value") != theme:
        return False  # not in use, nothing on screen to refresh
    # The theme it inherits from, not a bare fallback: if an app does catch the
    # moment between the two writes, it draws near-identical icons.
    fallback = next((t for t in _chain(theme)[1:] if t != theme), "hicolor")
    _gsettings("set", "org.gnome.desktop.interface", "icon-theme", fallback)
    return _gsettings("set", "org.gnome.desktop.interface", "icon-theme", theme)["ok"]


# --------------------------------------------------------------------------
# gnome-look (OCS API)
# --------------------------------------------------------------------------

def _ocs(path: str, params: dict) -> dict:
    url = f"{OCS_URL}/{path}?{urllib.parse.urlencode({**params, 'format': 'json'})}"
    request = urllib.request.Request(url, headers=HEADERS)
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            payload = json.load(response)
    except (OSError, ValueError) as exc:
        raise Fail(f"gnome-look did not answer: {exc}") from None
    if str(payload.get("statuscode")) != "100":
        raise Fail(f"gnome-look said: {payload.get('message') or payload.get('status')}")
    return payload


def _files(item: dict) -> list[dict]:
    files, i = [], 1
    while item.get(f"downloadname{i}") or item.get(f"downloadlink{i}"):
        name = item.get(f"downloadname{i}") or f"file {i}"
        if name.lower().endswith(ARCHIVES):
            files.append({"index": i, "name": name, "kb": int(item.get(f"downloadsize{i}") or 0)})
        i += 1
    return files


def browse(query: str, sort: str, page: int, kind: str = "icon") -> dict:
    params = {"categories": OCS_CATEGORIES[kind], "page": page, "pagesize": 20,
              "sortmode": {"new": "new", "rating": "high"}.get(sort, "down")}
    if query:
        params["search"] = query
    payload = _ocs("content/data", params)
    items = []
    for item in payload.get("data") or []:
        items.append({
            "id": str(item.get("id")), "name": item.get("name", ""),
            "author": item.get("personid", ""), "summary": item.get("summary", ""),
            "downloads": int(item.get("downloads") or 0), "score": int(item.get("score") or 0),
            "preview": item.get("smallpreviewpic1") or item.get("previewpic1") or "",
            "url": item.get("detailpage", ""), "files": _files(item),
        })
    return {"ok": True, "total": int(payload.get("totalitems") or 0), "page": page, "items": items}


def _write_state(path: Path | None, **state) -> None:
    if path is None:
        return
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(state))
    os.replace(tmp, path)  # the panel never reads half a file


def _download(link: str, dest: Path, state: Path | None) -> None:
    # The first request to a freshly signed pling link hangs without an
    # answer (seen every time, header-independent); the same link answers
    # at once on a second try. So: a short wait for the response, a retry.
    for attempt in range(1, 5):
        _write_state(state, state="downloading", done=0, total=0)
        request = urllib.request.Request(link, headers=HEADERS)
        try:
            # The first try is the one that stalls, so it gets a short leash:
            # a healthy server answers in well under a second.
            wait = min(DOWNLOAD_TIMEOUT, 4) if attempt == 1 else DOWNLOAD_TIMEOUT
            with urllib.request.urlopen(request, timeout=wait) as response, \
                    dest.open("wb") as out:
                total = int(response.headers.get("Content-Length") or 0)
                done, last = 0, 0.0
                while chunk := response.read(256 * 1024):
                    out.write(chunk)
                    done += len(chunk)
                    if time.monotonic() - last > 0.3:
                        _write_state(state, state="downloading", done=done, total=total)
                        last = time.monotonic()
            return
        except TimeoutError:
            if attempt == 4:
                raise Fail("download failed: gnome-look did not answer, try again later") from None
        except OSError as exc:
            if "timed out" not in str(exc) or attempt == 4:
                raise Fail(f"download failed: {exc}") from None


def fetch(item_id: str, index: int, state: Path | None, kind: str = "icon",
          conflict: str = "ask") -> dict:
    """Download one file of a gnome-look item and install it as `kind`.

    Runs detached from the panel (a big theme outlives runAsync's 60s), so
    progress and the final answer also go to `state` for the panel to poll.
    On a name conflict the archive is kept and its path returned, so the panel
    can resolve it (overwrite / rename) without downloading again.
    """
    try:
        if not re.fullmatch(r"\d+", item_id):
            raise Fail(f"not a gnome-look id: {item_id}")
        _write_state(state, state="starting")
        data = (_ocs(f"content/data/{item_id}", {}).get("data") or [{}])[0]
        # Links are signed and expire, so they are read fresh, never cached.
        link, name = data.get(f"downloadlink{index}"), data.get(f"downloadname{index}") or ""
        if not link or not name.lower().endswith(ARCHIVES):
            raise Fail("that file is not a .tar or .zip archive")
        parsed = urllib.parse.urlparse(link)
        # https only; plain http just for a test server on this machine.
        if parsed.scheme != "https" and parsed.hostname not in ("127.0.0.1", "localhost"):
            raise Fail("refusing a non-https download link")
        DOWNLOAD_DIR.mkdir(parents=True, exist_ok=True)
        dest = DOWNLOAD_DIR / re.sub(r"[^\w.+-]", "_", Path(name).name)
        _download(link, dest, state)
        _write_state(state, state="installing")
        result = install(dest, kind=kind, archive_ok=True, conflict=conflict)
        if result.get("conflicts") and conflict == "ask":
            result["archive"] = str(dest)  # kept for the panel's overwrite/rename
        else:
            dest.unlink(missing_ok=True)
        result["source"] = data.get("name", "")
    except Fail as exc:
        result = {"ok": False, "error": str(exc)}
    except Exception as exc:  # noqa: BLE001 - the panel must always get an answer
        result = {"ok": False, "error": f"{type(exc).__name__}: {exc}"}
    _write_state(state, state="done", result=result)
    return result


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------

def _conflict_mode(args: argparse.Namespace) -> str:
    if getattr(args, "overwrite", False):
        return "overwrite"
    if getattr(args, "rename", False):
        return "rename"
    return "ask"


def _kind_arg(p: argparse.ArgumentParser) -> None:
    p.add_argument("--type", choices=KINDS, default="icon")


def _conflict_args(p: argparse.ArgumentParser) -> None:
    group = p.add_mutually_exclusive_group()
    group.add_argument("--overwrite", action="store_true", help="replace an existing theme")
    group.add_argument("--rename", action="store_true", help="install as name_1 instead")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="iconmgr")
    sub = parser.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("list", help="list installed themes")
    _kind_arg(p)
    p = sub.add_parser("current", help="the theme each layer holds")
    _kind_arg(p)
    p = sub.add_parser("specimen", help="the sample icons of a theme")
    p.add_argument("theme")
    p.add_argument("--folder-color", help="preview the folders in this Papirus colour")
    p.add_argument("--type", choices=tuple(OCS_CATEGORIES), default="icon")
    p = sub.add_parser("apply", help="use a theme everywhere")
    p.add_argument("theme")
    _kind_arg(p)
    p = sub.add_parser("uninstall", help="back to the system default")
    _kind_arg(p)
    p = sub.add_parser("install", help="install the themes in a folder or archive")
    p.add_argument("source", type=Path)
    _kind_arg(p)
    p.add_argument("--archive", action="store_true", help="allow a .tar/.zip source")
    _conflict_args(p)
    p = sub.add_parser("remove", help="delete a theme from your home folder")
    p.add_argument("theme")
    _kind_arg(p)
    p = sub.add_parser("folders", help="show or change a Papirus theme's folder colour")
    p.add_argument("theme")
    p.add_argument("color", nargs="?")
    p = sub.add_parser("browse", help="search gnome-look for icon themes, themes or cursors")
    p.add_argument("--query", default="")
    p.add_argument("--sort", choices=("popular", "new", "rating"), default="popular")
    p.add_argument("--page", type=int, default=0)
    p.add_argument("--type", choices=tuple(OCS_CATEGORIES), default="icon")
    p = sub.add_parser("fetch", help="download and install one gnome-look file")
    p.add_argument("item")
    p.add_argument("index", type=int)
    p.add_argument("--state", type=Path)
    _kind_arg(p)
    _conflict_args(p)
    args = parser.parse_args(argv)

    try:
        if args.cmd == "list":
            result = list_kind(args.type)
        elif args.cmd == "current":
            result = read_current(args.type)
        elif args.cmd == "specimen":
            result = specimen(args.theme, args.folder_color, args.type)
        elif args.cmd == "apply":
            result = apply_theme(args.theme, args.type)
        elif args.cmd == "uninstall":
            result = reset(args.type)
        elif args.cmd == "install":
            result = install(args.source, args.type, archive_ok=args.archive,
                             conflict=_conflict_mode(args))
        elif args.cmd == "remove":
            result = remove(args.theme, args.type)
        elif args.cmd == "folders":
            result = folders(args.theme, args.color)
        elif args.cmd == "browse":
            result = browse(args.query, args.sort, args.page, args.type)
        else:
            result = fetch(args.item, args.index, args.state, args.type,
                           _conflict_mode(args))
    except Fail as exc:
        result = {"ok": False, "error": str(exc)}
    except Exception as exc:  # noqa: BLE001 - the one-JSON-object contract
        result = {"ok": False, "error": f"{type(exc).__name__}: {exc}"}

    json.dump(result, sys.stdout)
    print()
    return 0 if result.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main())
