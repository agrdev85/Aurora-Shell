# Matriz de funcionalidades Aurora — Fase 0

Leyenda:

- **Implementado**: existe código funcional y punto de entrada real.
- **Parcial**: existe base reutilizable, pero falta UI, integración o cobertura.
- **Ausente**: no existe en el repositorio.
- **Decisión**: entran en conflicto con `SCOPE.md` o requieren aprobación de alcance.

La evidencia usa rutas relativas a la raíz del repositorio `/home/metatron/Documentos/Envirotmen_Desktop/aurora-shell`.

## 1. Núcleo técnico

| Ámbito | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Versión y build | Implementado | `VERSION`, `meson.build:1-9`, `justfile:1-58` | Mantener C++23/Meson; no CMake |
| Event loop | Implementado | `ARCHITECTURE.md:5-9` | Nuevos servicios deben ser `PollSource` |
| Renderer | Implementado | `lib/render/`, `ARCHITECTURE.md:90-99` | Prohibido segundo renderer |
| Controls y builders | Implementado | `lib/ui/controls/`, `ARCHITECTURE.md:58-68` | Reutilizar antes de crear |
| IPC / CLI | Implementado | `src/ipc/`, `src/cli/`, `docs/user/ipc/` | Toda acción nueva debe ser real |
| Config TOML | Implementado | `src/config/`, `example.toml`, `docs/user/configuration/` | No aliases ni nuevos formatos |
| Traducciones | Implementado | `assets/translations/` | Cada settings nuevo necesita ES/EN como mínimo |
| Tests C++ | Implementado | `tests/`, `meson.build:1172-1655` | `build-release` con `tests=auto` registra 0 |
| Tests workflows | Implementado | `justfile:56-58` | Ejecutar con `just test-workflows` |
| Lint/format | Implementado | `justfile:88-124` | Requiere clang-format >= 23 y clang-tidy |
| Git local | Ausente | `git status` falla | `format-docs-check` depende de `git ls-files` |

## 2. Presentación y UX

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Barra y widgets | Implementado | `src/shell/bar/widgets/`, `example.toml:442` | No duplicar widgets existentes |
| Dock | Implementado | `src/shell/dock/` | Editor visual ya existe en settings |
| Launcher | Implementado | `src/launcher/`, `src/shell/launcher/` | No crear gestor de aplicaciones nuevo |
| Control Center | Implementado | `src/shell/control_center/control_center_panel.cpp:104-324` | Rediseñar reutilizando tabs/shortcuts |
| Home del CC | Implementado/parcial | `tabs/home_tab.cpp:60,212-281,555-704,1080-1102,1478-1512` | Falta banner de identidad Aurora |
| Gráficos estado | Implementado | `src/shell/visuals/graph.h`, `tabs/system_tab.cpp:220-268,656-703` | Reutilizar para Inicio |
| Settings window | Implementado | `src/shell/settings/` | Buscador, registry, sidebar, advanced tags |
| Modo sencillo/avanzado | Parcial | tags avanzados en registry | Falta switch global y semántica uniforme |
| Buscador global | Implementado | `settings_content.cpp:1327-1356` | Debe seguir encontrando secciones ocultas |
| Banner Aurora Boreal | Ausente | sin asset/componente | Crear con `Image`/`Box`, no QML |
| Footer de identidad Aurora | Ausente | `CREDITS.md` solo doc | Añadir label en UI del CC/settings |

## 3. Navegación y duplicidad

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Red en Ajustes | Implementado | `settings_registry.cpp:193`, `settings_registry_desktop_integration.cpp:254-284` | Ocultar del sidebar, no borrar |
| Audio en Ajustes | Implementado | `settings_registry.cpp:194`, `settings_registry_desktop_integration.cpp:286-297` | Ocultar del sidebar, no borrar |
| Red en CC | Implementado | `tabs/network_tab.cpp:1519-1630` | Mantener acceso por contexto |
| Audio en CC | Implementado | `tabs/audio_tab.cpp:1851-1870,1990-2036` | Mantener acceso por contexto |
| `hidden_tabs` CC | Implementado | `config_types.h:1954`, `example.toml:305-307` | Ya oculta audio/network del menú CC |
| Acceso forzado CC | Implementado | `control_center_panel.cpp:827-832`, `shortcut_registry.cpp:70,247,277` | No romper |
| `hidden_settings_sections` | Ausente | sin config equivalente | Añadir filtro solo al sidebar; conservar `sectionKeys()` |
| Menú exacto solicitado | Opción A | `settings_registry.cpp:24-54` | Ocultar Red/Audio; Inicio y Dispositivos se sirven desde CC y secciones existentes |

## 4. Apariencia y tema

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Paleta Aurora | Implementado | `src/theme/theme_service.cpp:454-577`, `lib/ui/palette.cpp:162-175` | Separar claramente de GTK |
| Modo apps / shell_mode | Implementado | `theme_service.h:29-31,49-54` | Documentar mejor en UI |
| Paletas builtin/community/custom | Implementado | `src/theme/builtin_palettes.cpp`, `community_palettes.cpp`, `custom_schemes.cpp` | Copia al editar ya implementada |
| Palette Studio | Implementado | `settings_content.cpp`, registry Appearance | Mantener copy-on-write |
| Previsualizaciones iconos/cursores/tema | Implementado | `desktop_shell_manager.cpp:345-371,950-965`, select/context menu preview images | Verificar visualmente en runtime |
| Tema GTK3/GTK4 | Parcial | `desktop_shell_manager.cpp:967-1003` | Merge incremental, schema check, reset, XSettings opcional |
| Color-scheme sync | Parcial | `application_services.cpp:117-133` | Resultado ignorado; coherencia con modo/GTK |
| Templates GTK | Implementado pero no activo | `assets/templates/builtin.toml:144-158`, `gtk/apply.sh:4-81` | No activar sin decisión; puede pelear con `gtk-theme` |
| Luciole template | Implementado como doc/template | `docs/user/templates/official/luciole.mdx:8-24` | Requiere activación; `builtin_ids` hoy `[ 'niri' ]` |
| Firefox theme | Implementado | `src/theme/firefox_theme/`, `docs/user/theming/app-theming.mdx:113-130` | Depende de template/extensión |
| XSettings gestionado | Ausente | archivo externo `~/.config/xsettingsd/xsettingsd.conf` con otro tema | Integración opcional, no dependencia nueva |
| Apply inicial desktopIntegration | Ausente | `application_services.cpp:836-899` | Reaplicar estado persistido al arrancar |
| Reset de tema vacío | Ausente | `applyGtkAppearance()` omite valores vacíos | Ejecutar `gsettings reset` o mostrar error explícito |
| Transparencia/blur/sombras/radio | Implementado/parcial | `ShellConfig`, `settings_registry_shell.cpp`, `lib/render/` | Unificar tokens, no duplicar controles |
| Tipografía y escala | Implementado | `config_schema_shell.cpp:496-500`, `system_font.cpp` | settings.ini sobrescrito puede perder fuente |

## 5. Escritorio, paneles y widgets

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Fondo por monitor y slideshow | Implementado | `src/shell/wallpaper/`, settings Appearance | No duplicar |
| Widgets del escritorio | Implementado | `src/shell/desktop/` | Integrar gestor nativo sin plugins externos |
| Editor de paneles/dock | Implementado | `src/shell/settings/settings_registry_panels.cpp`, `src/shell/panel/` | Ampliar, no rehacer |
| Catálogo interno de widgets | Parcial | definiciones en `src/shell/bar/widgets/` | Formalizar catálogo reutilizable |
| Gestor visual de widgets | Ausente/parcial | no hay manager dedicado | Diseñar sobre definiciones existentes |

## 6. Niri y administración de ventanas

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Backend Niri | Implementado | `src/compositors/niri/` | Mantener |
| IPC Niri y respuestas | Implementado/parcial | `niri_runtime.cpp`, `niri_workspace_backend.cpp` | Verificar cada acción antes de exponerla |
| Workspaces/monitores/foco | Implementado | backends Niri | Reutilizar en UI |
| Eventos en tiempo real | Implementado/parcial | backends y event loop | Documentar cobertura real |
| Config persistente KDL | Parcial | `assets/templates/niri/apply.sh`, `undo.sh` | Bloques gestionados, backup, validación |
| Editor visual de reglas | Fuera del core (Opción A) | `SCOPE.md:20-21` | Solo plugin opt-in o documento de viabilidad |
| Gestos | Parcial | depende de Niri | No prometer soporte no verificado |
| Config temp salidas | Parcial | backend output | Confirmar/revertir antes de aplicar |

## 7. Sistema, dispositivos y servicios

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Audio PipeWire/WirePlumber | Implementado | `src/pipewire/` | Reutilizar en CC |
| NetworkManager | Implementado | `src/dbus/network/`, `src/net/` | No guardar secretos |
| Bluetooth BlueZ | Implementado | `src/dbus/bluetooth/` | Si falta el servicio, degradar con elegancia y desactivar controles |
| UPower/logind | Implementado | `src/dbus/upower/`, `src/dbus/logind/` | Footer CC reutiliza acciones |
| Brillo/gamma | Implementado | `src/system/brightness_service.cpp`, `gamma_service.cpp` | Slider CC reutiliza |
| Pantallas y multi-monitor | Implementado | compositor output backends, `output_management_globals.cpp` | UI ya parcial; no romper hotplug |
| Teclado/XKB/atajos | Implementado | keyboard backends, `keybinds.niri`, settings Teclado | Editor de combinaciones puede ampliarse |
| Ratón/touchpad/gestos | Parcial | `config_schema_*`, `libinput` vía sistema | Derivar a herramientas del sistema si no hay API Aurora |
| CPU/RAM/GPU/temp | Implementado | `src/system/system_monitor_service.cpp`, `sysmon_widget.cpp` | Reutilizar en Inicio/Rendimiento |
| Procesos/servicios | Parcial | `src/system/`, `src/dbus/` | Panel de diagnóstico puede ampliarse |
| Accesibilidad básica | Implementado | `ui_scale`, `font_scale`, `high_contrast`, `reduceMotion` | No inventar screen reader |
| Accesibilidad avanzada | Parcial / Opción A | `config_schema_shell.cpp:496-500`, `motion_service.cpp:36` | Ampliar solo básica; resto depende de servicios del sistema |
| Gestor de aplicaciones | Fuera del core (Opción A) | `src/launcher/app_provider.cpp`, `SCOPE.md:22` | Mantener launcher; no crear gestor de paquetes |

## 8. Datos, perfiles y seguridad

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| Config export | Implementado | `src/config/config_export.cpp` | Base para perfiles |
| Includes / profiles | Parcial | `docs/user/configuration/index.mdx:86-94`, `AURORA_CONFIG_HOME` | Diseñar UX antes de nuevo formato |
| Backups por archivo | Parcial | existen en flujos puntuales | Formalizar política central |
| Gestor de perfiles visual | Ausente | `src/shell/profile/` solo avatar | Fase 6 |
| Comparación/importación/exportación | Ausente | no hay UI completa | Fase 6 sobre export/include |
| Secretos | Parcial | libsecret/libsodium | Nunca guardar contraseñas Wi-Fi en TOML |
| Polkit/PAM | Implementado | `polkit_agent_dep`, `pam_dep` | Mantener permisos mínimos |
| Root | Restricción | reglas de seguridad | Aurora nunca corre como root |

## 9. Instalación y documentación

| Módulo | Estado | Evidencia | Vacío / acción |
| --- | --- | --- | --- |
| `meson install` | Implementado | `justfile:60-67` | Base del instalador |
| Setup wizard | Implementado | `src/shell/setup_wizard/setup_wizard_panel.cpp` | Reutilizar |
| BUILDING/PACKAGING | Implementado | `BUILDING.md`, `PACKAGING.md` | Mantener distros soportadas |
| Instalador integral Niri+Aurora | Parcial / externo | `install-niri-aurora.sh` fuera del repo shell | Integrar sin convertir en gestor de paquetes |
| AURORA_* docs | Implementado | esta Fase 0 | No son código; creados los cuatro archivos previstos |

## 10. Prioridad de corrección

1. **Tema GTK/color-scheme/coherencia de apps** — Fase 1B.
2. **Ocultar Red/Audio del sidebar de Ajustes sin perder acceso** — Fase 1.
3. **Home con identidad Aurora y estado real** — Fase 1.
4. **CC con sliders y accesos coherentes reutilizando tabs** — Fase 1/2.
5. **Unificar tokens visuales y modo sencillo/avanzado** — Fase 1/2.
6. **Niri IPC/UI solo tras decisión de alcance** — Fase 3.
7. **Perfiles y backups sobre infraestructura existente** — Fase 6.
8. **Instalador y pruebas limpias** — Fase 7.
