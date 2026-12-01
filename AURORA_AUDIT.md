# Auditoría Aurora — Fase 0

Fecha: 2026-11-28  
Estado: auditoría completada; sin cambios de código ni configuración del sistema.

## 1. Propósito

Este documento registra el estado real del fork Aurora antes de cualquier refactorización. Es la base para decidir qué se amplía, qué se oculta, qué queda como plugin/opción y qué contradice la arquitectura actual.

La Fase 0 no modifica código. Solo produce:

- `AURORA_AUDIT.md`
- `AURORA_ARCHITECTURE.md`
- `AURORA_FEATURE_MATRIX.md`
- `AURORA_ROADMAP.md`

## 2. Identidad exacta del proyecto

| Dato | Valor real | Evidencia |
| --- | --- | --- |
| Nombre | Aurora Shell | `README.md:32` |
| Versión | `1.0.1` | `VERSION:1`, `meson.build:2` |
| Lenguaje | C++23, sin extensiones | `meson.build:4-9`, `justfile:6` |
| Build | Meson >= 1.1 | `meson.build:3` |
| Renderer | Wayland + EGL + OpenGL ES propio | `README.md:36`, `ARCHITECTURE.md:90-99` |
| UI | `lib/ui/controls/` + builders `ui::*` | `SCOPE.md:24`, `ARCHITECTURE.md:58-68` |
| Config | TOML con overrides y hot reload | `README.md:50`, `src/config/` |
| Stack prohibido | Qt, QML, GTK, CMake, Electron, segundo renderer | `SCOPE.md:24`, `ARCHITECTURE.md:43-68` |

El repositorio local no tiene metadatos Git: `git status` falla con `no es un repositorio git`. `just format-docs-check` usa `git ls-files`, por lo que no es ejecutable tal cual en este árbol sin inicializar Git o adaptar el comando.

## 3. Alcance real frente al deseo de “entorno completo”

`README.md:59-61` y `SCOPE.md:3,18-30` definen Aurora como un **shell**, no como un desktop environment completo:

- Aurora posee barra, dock, launcher, control center, notificaciones, wallpaper, lock screen, OSD, sesión, portapapeles y widgets.
- El compositor gestiona ventanas, reglas, monitores y dotfiles; Aurora debe apoyarse en lo que expone, no convertirse en compositor (`SCOPE.md:20-21`).
- Las funciones no esenciales para el shell viven en plugins (`SCOPE.md:23`).
- No se deben introducir toolkits ni segundo renderer (`SCOPE.md:24`).

Por tanto, el prompt de trabajo debe resolver una decisión antes de Fase 1:

1. **Mantener Aurora como shell:** las peticiones de editor de reglas Niri, gestor de aplicaciones, XSettings y accesibilidad avanzada quedan como plugin, integración opcional o documento de viabilidad.
2. **Cambiar oficialmente el alcance a DE:** requiere actualizar `SCOPE.md`, `README.md`, `ARCHITECTURE.md`, documentación, roadmap, dependencias y criterios de mantenimiento.

Decisión registrada el 2026-11-28: se elige la **Opción A**. Aurora sigue siendo un shell con personalización de nivel KDE dentro de sus límites; la Opción B queda descartada por ahora.

## 4. Arquitectura confirmada

### Event loop y fases

- `MainLoop` + `PollSource`: Wayland, D-Bus, inotify y timers comparten el mismo poll (`ARCHITECTURE.md:5-9`).
- Cada superficie ejecuta `PrepareFrame`, `Update`, `Layout`, `Render` (`ARCHITECTURE.md:11-31`).
- Los cambios se programan con `requestUpdate()`, `requestLayout()`, `requestRedraw()` y `requestFrameTick()`; nunca se reconstruye el árbol durante Render.

### Límites de capas

- `lib/` es la librería autocontenida `aurora-ui`; no depende de `src/` (`ARCHITECTURE.md:45-52`).
- `src/shell/` usa controles de `lib/ui/controls/` y controles propios de `src/shell/controls/`; no crea nodos crudos salvo `InputArea` (`ARCHITECTURE.md:58-62`).
- Preferir builders declarativos `ui::row`, `ui::column`, `ui::button`, etc. (`ARCHITECTURE.md:68`).
- El render genérico vive en `lib/render`; el dibujo específico del shell vive en `src/shell/render` mediante `CustomDrawNode` (`ARCHITECTURE.md:90-99`).

### Render y texto

- `RenderContext` + `RenderBackend`; backend por defecto creado por `createDefaultRenderBackend()`.
- Texto con Pango/Cairo y texturas vía `TextureManager`.
- Imágenes de archivo se decodifican asíncronamente; `ImageSourceOptions::targetSize` debe reflejar el tamaño de display.
- Escalado fraccionario con `wp_fractional_scale_v1` y `wp_viewporter`.

## 5. Inventario ejecutivo de funcionalidades

La matriz detallada está en `AURORA_FEATURE_MATRIX.md`.

### Implementado

- IPC, CLI `msg`, Wayland layer-shell, protocolos, renderer y controles.
- Config TOML, esquemas, overrides, migraciones, export, hot reload.
- Backends de compositor, incluido Niri, Hyprland, Sway, Mango, Labwc, dwl, KDE y Umbriel.
- Barra, dock, launcher, control center, notificaciones, wallpaper, lock screen, OSD.
- Tema, paletas, templates, generación de colores, integraciones KDE/Firefox/GTK.
- Audio PipeWire/WirePlumber, red NetworkManager, Bluetooth BlueZ, energía UPower/logind, brillo/gamma.
- Monitor del sistema con CPU/RAM/GPU/temperatura y gráficos `Graph`.

### Parcial

- Perfiles y backups: hoy se apoyan en `[include]`, `AURORA_CONFIG_HOME`, `config export`; no hay gestor visual de perfiles.
- Accesibilidad: `ui_scale`, `font_scale`, `high_contrast`, `reduceMotion`; falta gestión avanzada dependiente del sistema.
- Instalación: `meson install`, `justfile`, `BUILDING.md`, `PACKAGING.md`, setup wizard; no hay instalador de sistema dentro del core.
- Modo sencillo/avanzado: existen tags avanzados en settings; falta un switch global y una semántica coherente.

### Ausente o requiere decisión

- Editor visual de reglas Niri en core: hoy fuera de `SCOPE.md:20-21`.
- Gestor de aplicaciones en core: hoy fuera de `SCOPE.md:22`.
- XSettings gestionado por Aurora: no existe código propio; hay un archivo externo obsoleto en el sistema.
- Documentos `AURORA_*.md`: se crean en esta Fase 0.

## 6. Hallazgo prioritario: coherencia del tema GTK

El síntoma reportado es que “Tema GTK” cambia Thunar, pero no cambia ventanas nativas de Aurora, Luciole ni el navegador. No es un único bug: son cuatro pipelines distintas.

### 6.1 Capas reales

1. **Paleta interna Aurora.** Aurora no es GTK; pinta su UI con `lib/ui/palette.cpp` y el renderer GLES. Un `gtk-theme` externo no puede repintar barras, paneles ni launcher.
2. **Nombre de tema GTK3/GTK4.** `applyGtkAppearance()` escribe `gsettings` y `settings.ini` (`src/system/desktop_shell_manager.cpp:967-1003`).
3. **Color-scheme del portal/desktop.** Se sincroniza en `src/app/application_services.cpp:117-133` desde el modo de tema.
4. **Iconos y cursores.** Se escriben por separado en `gsettings`, `settings.ini`, `environment.d` y Niri KDL.
5. **Templates por aplicación.** GTK/Luciole/Firefox/KDE requieren activar plantillas; no están incluidas automáticamente en “Tema GTK” (`docs/user/theming/app-theming.mdx:16-24`).

### 6.2 Estado actual observado

| Valor | Resultado |
| --- | --- |
| `desktop_integration.gtk_theme` | `'windows-dez-dark'` |
| `gsettings gtk-theme` | `'windows-dez-dark'` |
| `gsettings color-scheme` | `'prefer-light'` |
| `theme.mode` | `'light'` |
| `theme.source` | `'community'` |
| `theme.templates.builtin_ids` | `[ 'niri' ]` |
| `~/.themes/windows-dez-dark` | Tiene `gtk-2.0`, `gtk-3.0`, `index.theme`, `xfce-notify-4.0`, `xfwm4`; no GTK4 |
| `~/.config/xsettingsd/xsettingsd.conf` | `Net/ThemeName "Celestial-Azul-Dark"` |
| `~/.config/luciole/colors.toml` | No existe |
| `~/qt6ct/qt6ct.conf` | No existe |
| `aurora-qt.conf` | No existe |

### 6.3 Causas probables

- **Aurora:** GTK no aplica a su UI nativa; debe derivar su paleta desde `ThemeService`, no desde `gtk-theme`.
- **Navegador:** depende principalmente de `color-scheme`/portal o de integraciones específicas, no de `gtk-theme`. Hoy existe incoherencia: tema GTK oscuro con `prefer-light`.
- **Luciole:** requiere template activo; `builtin_ids` solo contiene `niri`, por lo que no hay sincronización Luciole.
- **GTK4:** el tema seleccionado no incluye directorio GTK4, así que las apps GTK4 caerán en fallback.
- **XSettings:** la configuración externa tiene otro nombre de tema; si algún consumidor XWayland la usa, genera contradicción.
- **Ownership:** `assets/templates/gtk/apply.sh:59-81` puede reescribir `gtk-theme` a `adw-gtk3`/`adw-gtk3-dark` cuando las plantillas GTK estén activas.
- **Apply inicial:** `application_services.cpp:836` inicializa `lastDesktopIntegration` con la config actual; el callback solo actúa sobre cambios en caliente.
- **Errores silenciosos:** `applyGtkAppearance()` comprueba que exista el binario `gsettings`, no que exista el schema; `syncGSettingsColorScheme()` usa `runAsync` sin verificar resultado.
- **Reset incompleto:** la UI permite limpiar selección, pero `applyGtkAppearance()` no ejecuta `gsettings reset`; queda el valor anterior.
- **settings.ini sobrescrito:** `writeIniFile()` reemplaza el archivo completo y puede perder `gtk-font-name`, `gtk-application-prefer-dark-theme`, etc.

### 6.4 Dirección correcta

La Fase 1B debe separar y exponer cada capa, no prometer que un único “Tema GTK” controla todo. Cada capa debe tener estado verificable y mensaje honesto cuando no se puede aplicar.

## 7. Hallazgo prioritario: duplicidad Red/Audio

- En Ajustes: `SettingsSection::Network` y `SettingsSection::Audio` existen en `src/shell/settings/settings_registry.cpp:193-194`.
- En CC: pestañas `audio` y `network` existen y están implementadas (`control_center_panel.h:136,140`, `tabs/audio_tab.cpp`, `tabs/network_tab.cpp`).
- Por defecto ya están ocultas del menú lateral del CC mediante `hiddenTabs{"audio","network"}` (`config_types.h:1954`, `example.toml:305-307`).
- El CC preserva acceso forzado por contexto (`control_center_panel.cpp:827-832`), click derecho en shortcuts (`shortcut_registry.cpp:70,247,277`) y CLI.

La solución correcta no es borrar secciones, sino filtrar solo el sidebar de Ajustes, manteniendo búsqueda global, IPC `settings-open` y contexts del CC.

## 8. Hallazgo prioritario: Inicio y CC

- No existe `SettingsSection::Home`; el “Inicio” actual es una pestaña del CC (`control_center_panel.h:134`).
- `HomeTab` ya tiene grid 2x2 (`home_tab.cpp:60,555-704`), avatar (`269-281`), uptime/compositor (`1490-1512`), scrim/gradiente (`1080-1102`).
- `kernel` existe en `src/system/distro_info.cpp:141-148`; versión de Niri en `hardware_info.cpp:357-360,454-484`.
- El gráfico CPU/RAM existe en `src/shell/visuals/graph.h` y se usa en `system_tab.cpp:220-268,656-703`.
- No existe footer de atribución en la UI; la identidad visual de Aurora es propia.

Conclusión: no hace falta crear un nuevo sistema visual; hay que reutilizar HomeTab, Graph, Image y labels existentes.

## 9. Pruebas y verificación

- El proyecto declara 183 tests C++ en `meson.build` (20 UI, 4 codecs, 159 C++), más tests condicionales e integraciones.
- `build-release` fue configurado con `tests=auto`; en release eso produce 0 tests registrados (`intro-tests.json`).
- Comandos correctos:
  - `meson compile -C build-release`
  - `just test debug` o `meson setup build-debug -Dtests=enabled && meson test -C build-debug`
  - `just test-workflows`
  - `just format-check` si clang-format >= 23 y el toolkit de docs están disponibles
  - `just lint` si `run-clang-tidy` está disponible
  - `aurora-shell config validate`
  - `niri validate`

## 10. Riesgos para fases posteriores

| Riesgo | Impacto | Mitigación |
| --- | --- | --- |
| Cambiar el alcance a DE sin decidirlo | Watch creciente, contradicción con SCOPE.md | Decision gate antes de Fase 1 |
| Duplicar Red/Audio en dos UI | Confusión del usuario | Ocultar del sidebar, no borrar |
| Prometer tema GTK global | Incoherencia visual y tickets falsos | Modelo de 4 capas con estado por capa |
| Editar KDL manualmente | Perder cambios del usuario | Bloques gestionados, backup, validar y recargar |
| Añadir XSettings como dependencia | Rompe SCOPE.md | Integración opcional/solo si ya existe |
| Crear perfil propio sin diseño | Duplicar `[include]` y `config export` | Diseñar sobre infraestructura existente |
| Ejecutar format-docs-check sin Git | Fallo del helper | Decidir si se adapta el comando o se inicializa Git |

## 11. Resultado de Fase 0

Se cumplió la Fase 0:

- Auditoría del repositorio y del estado real.
- Identificación de arquitectura, funcionalidades y vacíos.
- Sin cambios de código.
- Sin cambios de configuración del sistema.
- Sin instalación ni reinicio de servicios.
