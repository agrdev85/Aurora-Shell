# Hoja de ruta Aurora — Fase 0 completada

Fecha: 2026-11-28  
Estado actual: solo Fase 0 ejecutada. No se ha modificado código ni configuración del sistema.

## 0. Decisión de alcance

**Decisión registrada el 2026-11-28: Opción A — mantener Aurora como shell**, con el potencial de personalización de KDE dentro de los límites del shell.

Consecuencias inmediatas:

- No se cambia `SCOPE.md`, `README.md` ni `ARCHITECTURE.md`.
- Red/Audio se ocultan del sidebar de Ajustes, pero siguen accesibles por búsqueda, IPC, barra y CC.
- Inicio y CC reciben identidad Aurora reutilizando HomeTab, Graph y controles existentes.
- El arreglo de tema GTK se ejecuta como Fase 1B antes de ampliar otras áreas.
- Editor de reglas Niri, gestor de aplicaciones, XSettings como dependencia y accesibilidad avanzada quedan como plugin, integración opcional o estudio de viabilidad.

Alternativa no elegida:

### Opción A — Mantener Aurora como shell (recomendada)

- Aurora sigue siendo la capa shell alrededor de Niri.
- Red/Audio se ocultan del menú de Ajustes, pero permanecen accesibles.
- Editor de reglas Niri, gestor de aplicaciones, XSettings y accesibilidad avanzada quedan como plugin, integración opcional o estudio de viabilidad.
- No se cambia `SCOPE.md`.

### Opción B — Cambiar el alcance a entorno de escritorio

- Requiere actualizar `SCOPE.md`, `README.md`, `ARCHITECTURE.md`, docs, roadmap y criterios de soporte.
- Acepta mantener reglas de compositor, dotfiles, gestor de aplicaciones y servicios del sistema.
- No se ejecuta sin aprobación explícita.

La hoja de ruta siguiente asume **Opción A** salvo indicación contraria.

---

## Fase 0 — Auditoría

**Estado: completada.**

Entregables:

- `AURORA_AUDIT.md`
- `AURORA_ARCHITECTURE.md`
- `AURORA_FEATURE_MATRIX.md`
- `AURORA_ROADMAP.md`

Resultado:

- Versión confirmada: `1.0.1`.
- Stack confirmado: C++23, Meson, Wayland, EGL, GLES, TOML, IPC propio.
- Inventario de implementado/parcial/ausente completado.
- Causa raíz del tema GTK identificada como múltiples capas, no un solo setting.
- Riesgo de alcance documentado antes de tocar código.

Criterio de aceptación cumplido: no se modificó código.

---

## Fase 1 — Coherencia visual y navegación

### Objetivo

Reducir duplicidad y dar identidad Aurora al Inicio sin destruir funcionalidad existente.

### Archivos probables

- `src/shell/settings/settings_registry.cpp`
- `src/shell/settings/settings_window_scene.cpp`
- `src/shell/settings/settings_sidebar.cpp`
- `src/shell/settings/settings_content.cpp`
- `src/config/config_types.h`
- `src/config/schema/config_schema_control_center.cpp` o schema equivalente
- `src/shell/control_center/tabs/home_tab.cpp`
- `src/shell/control_center/control_center_panel.cpp`
- `assets/translations/es.json`
- `assets/translations/en.json`
- `example.toml`
- `tests/` para navegación y paths

### Reutilizar

- `sectionKeys()` y `settingsSectionFromId()`.
- `buildSettingsSidebar()`.
- `SearchPicker` y búsqueda global.
- `HomeTab` grid, avatar, uptime, scrim y `Graph`.
- `distro_info`, `hardware_info`, `system_monitor_service`.

### Cambios previstos

1. Añadir configuración de secciones ocultadas del sidebar de Ajustes.
2. Filtrar solo el vector entregado al sidebar; no quitar secciones de `sectionKeys()`.
3. Ocultar `network` y `audio` por defecto en Ajustes.
4. Mantener `settings-open network/audio`, búsqueda global y contexts del CC.
5. Rediseñar `HomeTab` con banner Aurora Boreal, avatar, uptime, kernel/niri, accesos 2x2 y gráfico CPU/RAM.
6. Añadir footer “AuroraShell: escritorio Wayland independiente para Niri”.
7. Añadir switch global Modo sencillo/avanzado apoyado en tags avanzados.

### Riesgos

- Romper `settings-open network/audio`.
- Ocultar secciones de la búsqueda por filtrar en el lugar equivocado.
- Duplicar componentes visuales ya existentes.

### Criterios de aceptación

- El menú lateral de Ajustes ya no muestra Red ni Audio.
- Búsqueda global, IPC y CC siguen abriendo Red/Audio.
- Inicio muestra identidad Aurora y datos reales.
- Footer visible y traducido.
- `meson compile -C build-release` OK y `just test debug` OK.

---

## Fase 1B — Arreglo de raíz del tema GTK

### Objetivo

Hacer que “Tema GTK” signifique exactamente lo que puede cumplir y que cada capa sea coherente.

### Archivos probables

- `src/system/desktop_shell_manager.cpp`
- `src/system/desktop_shell_manager.h`
- `src/app/application_services.cpp`
- `src/theme/theme_service.cpp`
- `src/shell/settings/settings_registry_desktop_integration.cpp`
- `src/shell/settings/settings_window_scene.cpp`
- `assets/templates/gtk/apply.sh`
- `assets/templates/builtin.toml`
- `assets/translations/es.json`
- `assets/translations/en.json`
- `tests/` para resolver temas, merge INI y estado por capa

### Reutilizar

- `applyGtkAppearance()`.
- `syncGSettingsColorScheme()`.
- `ThemeService` y `ui::Palette`.
- `ThemePreviewSetting` y previsualizaciones existentes.
- `template_apply_service`.

### Cambios previstos

1. Separar en UI cinco capas: paleta Aurora, tema GTK3/4, color-scheme, iconos/cursores y templates de app.
2. Derivar `color-scheme` desde tema/paleta; eliminar `gtk` oscuro con `prefer-light`.
3. Verificar schema de `gsettings` antes de `set`; fallback real a `dconf`.
4. Hacer merge incremental de `gtk-3.0/settings.ini` y `gtk-4.0/settings.ini`.
5. Soportar reset cuando la selección se vacía.
6. Reaplicar `desktopIntegration` persistido al iniciar sesión.
7. Sincronizar XSettings solo si ya existe una instancia; no crear dependencia nueva.
8. Informar si un tema no tiene GTK4 o si Luciole/Firefox necesita template/extension.
9. Evitar que `gtk/apply.sh` pelee con la selección del usuario salvo decisión explícita.

### Riesgos

- Cambios silenciosos en apps GTK4 o XWayland.
- Sobrescribir configuración GTK del usuario.
- Confundir “tema de app” con “paleta de Aurora”.

### Criterios de aceptación

- Cambiar tema GTK produce estado verificable por capa.
- Aurora usa su paleta interna y no pretende ser GTK.
- `color-scheme` coherente con el tema elegido.
- `settings.ini` conserva claves desconocidas.
- Fallos de gsettings/dconf/tema GTK4 muestran mensaje, no silencio.
- Thunar y apps GTK soportadas cambian; navegador/Luciole muestran estado honesto según integración disponible.

---

## Fase 2 — Apariencia, escritorio, paneles y widgets

### Objetivo

Convertir Apariencia en personalizador visual completo y formalizar widgets/paneles nativos.

### Archivos probables

- `src/shell/settings/settings_registry_appearance.cpp`
- `src/shell/settings/settings_registry_panels.cpp`
- `src/shell/settings/settings_content.cpp`
- `src/theme/`
- `src/shell/bar/widgets/`
- `src/shell/desktop/`
- `assets/templates/`
- `tests/`

### Reutilizar

- Palette Studio y copy-on-write.
- `ThemeService`, `TemplateEngine`, `TemplateApplyService`.
- Panel/dock editors existentes.
- Definiciones de widgets y catálogo implícito.

### Criterios de aceptación

- Sin controles ficticios.
- Previsualización en vivo para cambios seguros.
- Perfiles visuales guardados/restaurados sobre `[include]`/`config export`.
- Tests de esquema y regresión visual automatizada donde aplique.

---

## Fase 3 — Integración profunda con Niri

### Condición

Solo bajo Opción B o como plugin opt-in. No implementar en core bajo Opción A.

### Archivos probables

- `src/compositors/niri/`
- `src/config/schema/config_schema_niri.cpp`
- `assets/templates/niri/`
- `src/shell/settings/` o plugin equivalente
- `tests/niri_*`

### Reutilizar

- `niri_runtime`, `niri_workspace_backend`, `niri_output_backend`, `niri_keyboard_backend`.
- Respuestas JSON y eventos reales verificados.
- Bloques gestionados KDL y `niri validate`.

### Criterios de aceptación

- Ninguna API asumida.
- Backup y validación antes de escribir KDL.
- Comentarios y bloques desconocidos preservados.
- Cambio temporal confirmado o revertido.
- Estado claro cuando se requiere logout/recarga.

---

## Fase 4 — Sistema y dispositivos

### Objetivo

Unificar audio, red, Bluetooth, energía, pantallas, teclado, ratón y notificaciones en el CC/Ajustes sin duplicar.

### Reutilizar

- `src/pipewire/`, `src/dbus/network/`, `src/dbus/bluetooth/`, `src/dbus/upower/`.
- Tabs `audio`, `network`, `monitor`, `power`, `bluetooth`, `notifications`.
- Shortcuts existentes.

### Criterios de aceptación

- Si NetworkManager/PipeWire/BlueZ falta, UI muestra estado y desactiva controles.
- No se almacenan contraseñas Wi-Fi en Aurora.
- Sliders y selectores del CC usan servicios reales.
- Sin crashear por ausencia de hardware.

---

## Fase 5 — Administración avanzada

### Objetivo

Reforzar diagnóstico, rendimiento, servicios y seguridad sobre lo ya existente.

### Reutilizar

- `system_monitor_service`, `sysmon_widget`, `Graph`.
- `src/system/`, `src/dbus/`, Polkit/PAM.
- Logs y estado del servicio Aurora.

### Restricciones

- No optimizaciones agresivas automáticas.
- No desactivar servicios del usuario.
- Recomendaciones deben explicar efecto y riesgo.

---

## Fase 6 — Perfiles y restauración

### Objetivo

Gestor de perfiles Aurora sin inventar un formato nuevo.

### Reutilizar

- `[include]`, `AURORA_CONFIG_HOME`, `config export`.
- Backups existentes por archivo.
- `ConfigService` y validación.

### Criterios de aceptación

- Guardar, duplicar, renombrar, exportar, importar, comparar y restaurar.
- Solo archivos de Aurora.
- Confirmación antes de sobrescribir.
- Punto de restauración automático antes de importar/restaurar.

---

## Fase 7 — Instalador y pruebas

### Objetivo

Integrar con `install-niri-aurora.sh` y verificar instalación limpia, actualización y recuperación.

### Reutilizar

- `meson install`, `justfile`, `setup_wizard`.
- `BUILDING.md`, `PACKAGING.md`.
- `just test debug`, `just test-workflows`, `just format-check`, `just lint`.
- `aurora-shell config validate`, `niri validate`.

### Criterios de aceptación

- Idempotente.
- No destruye configuraciones previas.
- Detecta servicios/hardware ausentes.
- Verificación manual del CC, Apariencia y temas.
- Documentación actualizada.

---

## Definición global de terminado

Una fase solo se marca completa cuando:

1. Explica archivos tocados y componentes reutilizados.
2. Compila con `meson compile -C build-release`.
3. Pasa tests con `just test debug`.
4. Pasa `just test-workflows`.
5. Pasa `just format-check` y `just lint` cuando las herramientas estén disponibles.
6. Pasa `aurora-shell config validate` y `niri validate`.
7. No deja controles visuales sin acción.
8. No contradice `AURORA_ARCHITECTURE.md`.
9. Actualiza `AURORA_FEATURE_MATRIX.md` y esta roadmap.
10. Registra riesgos o decisiones pendientes.

## Registro de ejecución

| Fecha | Fase | Resultado |
| --- | --- | --- |
| 2026-11-28 | 0 | Completada; documentos creados; sin código modificado |
