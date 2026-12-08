<p align="center">
  <img src="assets/aurora-shell.svg" alt="Aurora Logo" style="width: 192px" />
</p>

<h1 align="center">Aurora Shell</h1>

<p align="center">
  Un shell de escritorio nativo para Wayland: rápido, configurable y coherente, sin depender de Qt ni GTK.
</p>

<p align="center">
  <a href="https://docs.aurora.dev/aurora/getting-started/installation/">
    <img src="https://img.shields.io/badge/Instalar_Aurora-FFF59B?style=for-the-badge&labelColor=FFF59B" alt="Install Aurora" />
  </a>
</p>

<p align="center">
  <a href="https://github.com/AGRStudio/aurora-shell/commits"><img src="https://img.shields.io/github/last-commit/AGRStudio/aurora-shell?style=for-the-badge&labelColor=FFF59B&color=FFF59B&logo=git&logoColor=070722&label=commit" alt="Last commit" /></a>
  <a href="https://github.com/AGRStudio/aurora-shell/stargazers"><img src="https://img.shields.io/github/stars/AGRStudio/aurora-shell?style=for-the-badge&labelColor=FFF59B&color=FFF59B&logo=github&logoColor=070722" alt="GitHub stars" /></a>
  <a href="https://docs.aurora.dev"><img src="https://img.shields.io/badge/docs-FFF59B?style=for-the-badge&logo=gitbook&logoColor=070722&labelColor=FFF59B" alt="Documentation" /></a>
  <a href="https://discord.aurora.dev"><img src="https://img.shields.io/badge/discord-FFF59B?style=for-the-badge&labelColor=FFF59B&logo=discord&logoColor=070722" alt="Discord" /></a>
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
- Referencia: [documentación](https://docs.aurora.dev/aurora/).
- Plantilla de integración Niri + Aurora (sin consola): [`assets/niri/aurora.kdl`](assets/niri/aurora.kdl).

## Contribuir

Guía de desarrollo y estilo: [CONTRIBUTING.md](CONTRIBUTING.md). Arquitectura: [ARCHITECTURE.md](ARCHITECTURE.md). Bugs, fixes, docs, temas y ejemplos de config son bienvenidos; charla y soporte en [Discord](https://discord.aurora.dev).

## Créditos

Aurora nace como fork de **[Noctalia](https://github.com/noctalia-dev/noctalia)** (equipo `noctalia-dev`). Su trabajo —la base nativa en C++/Wayland, la arquitectura y la dirección original— hizo posible este proyecto. Gracias también a quienes prueban, reportan y aportan a Aurora.

## Donaciones (opcionales)

<p>
  <a href="https://www.buymeacoffee.com/aurora"><img src="https://img.shields.io/badge/Buy_Me_a_Coffee-FFF59B?style=for-the-badge&logo=buymeacoffee&logoColor=070722&labelColor=FFF59B" alt="Buy Me a Coffee"></a>
  <a href="https://ko-fi.com/auroradev"><img src="https://img.shields.io/badge/Ko--fi-FFF59B?style=for-the-badge&logo=kofi&logoColor=070722&labelColor=FFF59B" alt="Ko-fi"></a>
</p>

## Licencia

MIT. Ver [LICENSE](LICENSE). Notas de empaquetado: [PACKAGING.md](PACKAGING.md).
