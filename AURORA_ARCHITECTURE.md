# Arquitectura Aurora — Mapa operativo

Este documento describe la arquitectura real que debe conservarse durante la evolución de Aurora. Toda nueva funcionalidad debe encajar en estos límites antes de escribir código.

## 1. Invariantes

- Aurora es un shell Wayland nativo, no un DE basado en Qt/GTK.
- Stack obligatorio: C++23, Meson >= 1.1, Wayland, EGL, OpenGL ES, TOML, IPC propio.
- Prohibido: Qt, QML, GTK, CMake, Electron, segundo renderer y reescritura total.
- `lib/` no depende de `src/`.
- `src/shell/` usa controles existentes; no crea nodos crudos salvo `InputArea`.
- Preferir builders `ui::*`; usar direct construction solo cuando el builder no exprese la propiedad o el ciclo de vida.
- Layout y mutación del scene graph nunca durante Render.
- Si una acción de compositor no existe en IPC, no inventarla: verificar, documentar y usar bloques gestionados o plugin opt-in.

Referencias: `ARCHITECTURE.md:5-9,11-31,43-68,90-99`, `SCOPE.md:18-30`, `meson.build:1-9`.

## 2. Estructura de directorios

| Ruta | Responsabilidad |
| --- | --- |
| `lib/core/` | Identidad, paths, strings de UI, utilidades base |
| `lib/i18n/` | Traducciones y catálogos de la librería |
| `lib/render/` | Backend GLES, primitivas, texturas, codecs, animación |
| `lib/ui/` | Scene graph, controls, builders, estilos, input |
| `lib/util/` | Utilidades reutilizables |
| `lib/wayland/` | Conexión, superficies, seat, protocolos generados |
| `src/app/` | Arranque, servicios compartidos, ciclo de aplicación |
| `src/config/` | TOML, esquemas, overrides, migraciones, export |
| `src/theme/` | Paletas, modos, templates, KDE/Firefox/GTK theme |
| `src/compositors/` | `CompositorPlatform`, backends por compositor |
| `src/ipc/` y `src/cli/` | IPC local, comandos `aurora-shell msg` |
| `src/dbus/` | NetworkManager, BlueZ, UPower, logind, notificaciones, MPRIS |
| `src/pipewire/` | Audio, mixer WirePlumber, spectrum |
| `src/net/` y `src/system/` | Red, hardware, energía, brillo, sensores, procesos |
| `src/shell/` | Barra, paneles, CC, launcher, settings, wallpaper, lock screen |
| `assets/` | Tema por defecto, templates, plugins offline, iconos, traducciones |
| `tests/` | Suites C++ y scripts de integración |
| `tools/` | Formateo, lint y utilidades de mantenimiento |

Regla: si una pieza solo la usa el shell, vive en `src/`, aunque parezca genérica (`ARCHITECTURE.md:58`).

## 3. Event loop

`MainLoop` usa `PollSource`. Wayland, D-Bus, inotify y timers exponen file descriptors y se pollan juntos. Un servicio nuevo:

1. Implementa `PollSource`.
2. Se añade como miembro de `Application`.
3. Se devuelve desde `buildPollSources()`.

No crear un segundo loop ni hilos que muten el scene graph.

## 4. Fases de UI

Cada superficie ejecuta:

1. `PrepareFrame`: animaciones y frame callbacks.
2. `Update`: sincronización de datos y estado.
3. `Layout`: geometría y reconstrucciones estructurales.
4. `Render`: solo pintura.

Solicitudes:

- `requestUpdate()` para datos/estado.
- `requestLayout()` para geometría/estructura.
- `requestRedraw()` para cambios visuales.
- `requestFrameTick()` para animaciones alimentadas por datos.

Hooks: `doLayout()`, `doMeasure()`, `doArrange()`, `doUpdate()`. Dentro del hook se llama al hook padre, nunca al entry point público.

## 5. Capas de presentación

### Librería `aurora-ui`

- Autocontenida; encuentra sus propias dependencias, flags, protocolos, fuentes y vendors.
- La aplicación inyecta identidad, assets, textos y decodificadores mediante `configureSharedLibrary()`.
- No contiene políticas del shell.

### Shell

- `src/shell/settings/` registry, sidebar, contenido, mutaciones y popups.
- `src/shell/control_center/` panel, tabs, shortcuts.
- `src/shell/bar/`, `dock/`, `launcher/`, `osd/`, `notification/`, `desktop/`.
- `src/shell/controls/` controles propios: `MarkdownView`, `SearchPicker`, `ColorPicker`, `GlyphPicker`.
- `src/shell/visuals/graph.h` para gráficos CPU/RAM/GPU/temperatura.
- `src/shell/render/` para `CustomDrawNode` específico del shell.

### Controls

- `lib/ui/controls/` posee los nodos crudos.
- Usar `VirtualGridView` para celdas fijas y `VirtualListView` para listas variables.
- `Label::measure(Renderer&)` debe ejecutarse tras fijar texto y fuente, antes de posicionar.

## 6. Render

- `RenderContext` recorre la escena y delega en `RenderBackend`.
- `createDefaultRenderBackend()` y `createDefaultTextureManager()` son los puntos de creación.
- El shell trabaja con conceptos tipados: `TextureId`, `TextureHandle`, `RenderFramebuffer`, `RenderSurfaceTarget`; `GLuint`/EGL quedan dentro de infraestructura.
- `lib/render` dibuja primitivas genéricas; `src/shell/render` dibuja efectos propios.
- Texto: Pango/Cairo → textura → `drawGlyph()`.
- Imágenes de archivo: decodificación asíncrona vía `AsyncTextureCache`; usar `ImageSourceOptions::targetSize`.
- Escalado fraccionario: `set_buffer_scale(1)`, renderizar al scale preferido y `wp_viewport.set_destination()`.

No introducir GTK, Qt ni otro backend de render para “simplificar” pantallas.

## 7. Configuración

### Modelo

- TOML es el único formato de configuración (`SCOPE.md:25`).
- `ConfigService` carga, valida, aplica esquemas, mantiene overrides y dispara callbacks.
- `/home/metatron/.local/state/aurora-shell/settings.toml` actúa como sidecar efectivo sobre `~/.config/aurora-shell/config.toml`.
- `config-get` / `config-set` operan sobre la tabla TOML resultante.
- `ConfigChangeSet` clasifica cambios para callbacks de aplicación.
- `config export`, `[include]` y `AURORA_CONFIG_HOME` son la base para perfiles.

### Reglas para nuevas opciones

1. Añadir el campo a `config_types.h`.
2. Añadir el field al esquema correspondiente en `src/config/schema/`.
3. Actualizar `example.toml`, documentación y traducciones.
4. Añadir test de lectura/escritura y de ruta conocida.
5. Definir si el cambio es inmediato, recarga, servicio o logout.
6. No crear aliases ni compatibilidad silenciosa para renames.

## 8. Tema, paleta y color-scheme

### Modelo real

- `ThemeService` resuelve `source` (builtin/community/custom/wallpaper) y genera `GeneratedPalette`.
- `mode` controla apps/templates; `shell_mode` controla la UI nativa de Aurora.
- `setPalette()` emite `paletteChanged()`; los controles se repintan desde `ui::Palette`.
- Templates escriben configuración de apps y pueden invocar `apply.sh`.
- `sync_color_scheme` escribe `gsettings`/`dconf` y dispara `ColorsChanged`.

### Modelo objetivo para Fase 1B

“Apariencia → Temas del sistema” debe presentar cinco capas:

| Capa | Fuente de verdad | Efecto esperado |
| --- | --- | --- |
| Paleta Aurora | `ThemeService` / `ui::Palette` | UI nativa de Aurora |
| Tema GTK3/GTK4 | `gtk-theme` + `settings.ini` + XSettings si existe | Apps GTK3/GTK4 que soporten el tema |
| Color-scheme | `prefer-light` / `prefer-dark` + portal | Navegador, portales y apps que siguen el esquema |
| Iconos/cursores | `icon-theme`, `cursor-theme`, environment.d, Niri KDL | Iconos y cursor del escritorio |
| Templates de app | `builtin_ids` / community templates | Luciole, Firefox, KDE, terminales |

Reglas:

- Aurora no debe afirmar que `gtk-theme` cambia su UI nativa.
- `color-scheme` debe derivarse del tema/paleta; no dejar tema oscuro con `prefer-light`.
- Hacer merge incremental de `settings.ini`.
- Verificar schema de `gsettings` antes de `set`; fallback a `dconf` si el comando falla.
- Reaplicar `desktopIntegration` persistido al iniciar sesión.
- Si el tema no tiene GTK4 o la app requiere extensión/template, mostrar estado honesto.

## 9. Compositor y Niri

- `CompositorPlatform` abstrae integración por compositor.
- Niri tiene backends reales en `src/compositors/niri/`: runtime, workspace, output, keyboard.
- Preferir IPC oficial de Niri y respuestas JSON/eventos.
- Para persistencia en `config.kdl`:
  - usar bloques gestionados claramente delimitados;
  - backup antes de escribir;
  - conservar comentarios y bloques desconocidos;
  - validar con `niri validate`;
  - recargar con el mecanismo disponible;
  - informar si hace falta logout.
- Nunca asumir que una acción IPC persistente modifica el archivo de configuración.
- Según `SCOPE.md:20-21`, reglas de ventanas y dotfiles del compositor están fuera del core salvo decisión de alcance o plugin opt-in.

## 10. Servicios del sistema

- D-Bus: `sdbus-c++`; servicios en `src/dbus/`.
- Audio: PipeWire/WirePlumber en `src/pipewire/`.
- Red: NetworkManager en `src/dbus/network/` y `src/net/`.
- Bluetooth: BlueZ en `src/dbus/bluetooth/`.
- Energía: UPower/logind, brillo, gamma, batería.
- Ausencia de servicio es estado normal: desactivar controles y explicar, sin crashear la UI.
- Operaciones privilegiadas: Polkit/D-Bus; Aurora no corre como root.

## 11. IPC y CLI

- `IpcService` expone comandos bajo `aurora-shell msg`.
- `settings-open`, `panel-open`, `config-set`, `color-scheme-set`, `theme-mode-set` son puntos de integración existentes.
- Cualquier nuevo control visible debe tener una acción real y, si procede, su comando IPC.
- No dejar botones decorativos que no hagan nada.

## 12. Navegación y Centro de Control

### Settings

- Secciones definidas en `src/shell/settings/settings_registry.h:27-57` y ordenadas en `settings_registry.cpp:24-54`.
- Sidebar construido en `settings_sidebar.cpp:146-217`.
- Lista visible calculada en `settings_window_scene.cpp:101-118` y entregada al sidebar en `1519-1544`.
- Búsqueda global en `settings_content.cpp:1327-1356`.
- Red/Audio son secciones reales en `settings_registry.cpp:193-194`.

### Control Center

- Panel base: `control_center_panel.cpp:104-324`.
- Tabs en `control_center_panel.h:109-146`.
- Tabs implementadas en `src/shell/control_center/tabs/`.
- Shortcuts en `shortcut_registry.cpp`.
- `hidden_tabs` por defecto oculta `audio` y `network` del menú del CC (`config_types.h:1954`).
- El acceso forzado por contexto se conserva en `control_center_panel.cpp:827-832`.

Regla de oro: ocultar una entrada del menú nunca debe eliminar su acceso funcional.

## 13. Puntos de extensión seguros

| Necesidad | Punto de extensión recomendado |
| --- | --- |
| Nueva opción de settings | Schema + registry + `example.toml` + i18n + test |
| Nuevo control visual | Builder o control en `lib/ui/controls`; solo si no existe equivalente |
| Nuevo servicio D-Bus | `PollSource` + `src/dbus/` + manejo de ausencia |
| Nueva integración Niri | IPC verificado + backend existente + KDL gestionado |
| Nuevo widget | Catálogo/definición en `src/shell/bar/widgets/` |
| Nueva paleta/template | `src/theme/` + `assets/templates/` |
| Nuevo perfil | Apoyarse en `[include]`, `AURORA_CONFIG_HOME`, `config export` |
| Nueva acción CLI | `src/cli/schema_msg.h` + binding IPC + documentación |

## 14. Verificación obligatoria por cambio

```bash
meson compile -C build-release
just test debug
just test-workflows
just format-check
just lint
aurora-shell config validate
niri validate
```

Notas:

- `meson test -C build-release` puede decir `No tests defined` si el build se configuró con `tests=auto` en release.
- `just lint` depende de `run-clang-tidy`; `just format-check` depende de clang-format >= 23 y del helper de docs.
- `just format-docs-check` usa `git ls-files`; este árbol no tiene Git local.

## 15. Cambios de arquitectura prohibidos sin aprobación

- Migrar a Qt/QML/GTK/CMake/Electron.
- Añadir segundo renderer.
- Convertir funciones esenciales en plugins externos obligatorios.
- Mover políticas del shell a `lib/`.
- Incorporar gestor de paquetes, compositor o dotfiles del compositor al core.
- Sustituir el sistema de esquemas TOML por otro formato.
- Borrar configuración del usuario o escribir archivos ajenos sin backup y confirmación.
