<p align="center">
  <img src="assets/aurora-shell.png" alt="Aurora Logo" width="192" />
</p>

<h1 align="center">Aurora Shell</h1>

<p align="center">
  Un shell de escritorio nativo para Wayland: rápido, configurable y coherente, sin depender de Qt ni GTK.
</p>

<p align="center">
  <a href="https://agrdev85.github.io/Aurora-Shell/"><strong>Página web</strong></a> ·
  <a href="https://agrdev85.github.io/Aurora-Shell/#donar"><strong>Donar</strong></a> ·
  <a href="https://github.com/agrdev85/Aurora-Shell/releases"><strong>Releases</strong></a>
</p>

<p align="center">
  <a href="#qué-es-aurora">Qué es</a> ·
  <a href="#por-qué-usarla">Características</a> ·
  <a href="#incluye">Incluye</a> ·
  <a href="#compilar-desde-código">Instalación</a> ·
  <a href="#donaciones">Donar</a> ·
  <a href="#donantes">Créditos</a>
</p>

## Qué es Aurora

Aurora es una capa de escritorio para compositores Wayland. En lugar de armar la experiencia con una barra por aquí, un launcher por allá, otro demonio de notificaciones, un lock screen y scripts sueltos, Aurora integra lo esencial en un solo shell: barras y widgets, dock, launcher, centro de control, notificaciones, wallpaper, pantalla de bloqueo, sesión, portapapeles, OSD, bandeja y widgets de escritorio.

Está escrita en C++23 sobre Wayland + EGL + OpenGL ES, con su propio render y su propio modelo de configuración/IPC. Eso permite que la interfaz, los temas y el comportamiento sean consistentes y livianos, no un collage de piezas.

## Por qué usarla

- **Todo en una pieza:** las superficies del escritorio se ven y se configuran como un sistema, no como paquetes desconectados.
- **Nativa de verdad:** sin Qt, sin GTK, sin Electron. Arranque rápido y huella acotada.
- **Configurable en caliente:** configuración en TOML con recarga en vivo, paletas/temas y control por IPC (`aurora-shell msg ...`).
- **Pensada para Wayland moderno:** layer-shell, session lock, idle, portapapeles, toplevels/workspaces, escalado fraccional y backends por compositor.

## Incluye

- Barras multi-monitor con widgets (workspaces, taskbar, bandeja, media, red, batería, brillo, clima, portapapeles, scripts).
- Dock, launcher, centro de control, notificaciones (toast + historial), selector de wallpaper, OSD, lock screen, panel de sesión y widgets de escritorio.
- Temas/paletas, plantillas y un flujo de personalización (iconos/temas/cursores) integrado por plugins.

## Compositores

Funciona en compositores Wayland con los protocolos de layer-shell que Aurora necesita. Integraciones actuales: **Niri, Hyprland, Sway, Scroll, Mango, Labwc, dwl** y otros compatibles. El soporte de workspaces/ventanas depende de lo que exponga cada compositor.

## Alcance

Aurora es un shell, no un entorno de escritorio completo: no reemplaza al compositor ni a las apps. Las funciones no esenciales viven en plugins. Ver [SCOPE.md](SCOPE.md).

## Compilar desde código

Dependencias, paquetes por distro, modos de build e instalación: [BUILDING.md](BUILDING.md).

## Configuración

- Punto de partida: [example.toml](example.toml).
- Plantilla de integración Niri + Aurora (sin consola): [`assets/niri/aurora.kdl`](assets/niri/aurora.kdl).


## Contribuir

Guía de desarrollo y estilo: [CONTRIBUTING.md](CONTRIBUTING.md). Arquitectura: [ARCHITECTURE.md](ARCHITECTURE.md). Bugs, fixes, docs, temas y ejemplos de config son bienvenidos.

## Créditos

Aurora nace como fork de **[Noctalia](https://github.com/noctalia-dev/noctalia)** (equipo `noctalia-dev`). Su trabajo —la base nativa en C++/Wayland, la arquitectura y la dirección original— hizo posible este proyecto. Gracias también a quienes prueban, reportan y aportan a Aurora.

## Donaciones

Aurora es MIT y no tiene edición Pro. Las donaciones son voluntarias y ayudan a sostener desarrollo, pruebas y mantenimiento.

- Página de donación: [agrdev85.github.io/Aurora-Shell/#donar](https://agrdev85.github.io/Aurora-Shell/#donar)
- USDT BEP20: `0x40b0c9F670d07f7439AE291E9De9b0Bd8CeD4e6e`

## Donantes

<!-- supporters:start -->
- Aún no hay donantes verificados.
<!-- supporters:end -->


## Licencia

MIT. Ver [LICENSE](LICENSE). Notas de empaquetado: [PACKAGING.md](PACKAGING.md).
