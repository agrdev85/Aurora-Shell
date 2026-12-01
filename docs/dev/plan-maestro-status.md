# Estado — Plan Maestro Cristal Neón

## Implementado
- Precedencia: defaults → sistema → visual pack → `.aurora-preset` → `*.toml` usuario → `settings.toml`.
- `[aurora_preset]` como sidecar ignorado por merge.
- Reset de preset preserva `settings.toml` y crea backup previo.
- Presets: `list` (bundled+library), `export` (merged/full, omit/blank/keep, `--section`, `schema_version`, `sha256`), `import` (validación metadata, schema, límite 512KB, ruta canónica, checksum, backup `.bak` + rollback), `apply` (library antes que bundled), `save-preset` a librería local, `backup-config`/`restore-config` incluyendo `state/settings.toml`.
- CLI: `config list-presets/save-preset/backup-config/restore-config`, `export-preset --section ...`.
- IPC: `preset-list/save/backup/restore`.
- Ajustes: sección "Presets & backups" (export/import/apply/backup), reset con doble confirmación, diálogo de restauración con doble confirmación, selección config/config+settings, informe de resultado y rollback pre-restore.
- Validación schema: `aurora_preset` validado (`validateAuroraPreset`).
- Glass UI (base): tokens (`aurora_glass_tokens.h`), helpers públicos neon (`radiusScale/opacityScale/glowIntensityScale`), blur compositor real en Settings toplevel (`ext-background-effect-v1`), CC ya usaba blur de LayerSurface.
- Glass UI (refinamiento): `glassActiveFill` compartido para estados activos translúcidos; navegación activa de Ajustes sin azul opaco; tarjetas del CC, sidebar de Ajustes, panel/toolbar/tiles de Wallpaper alineados a tokens glass.
- Control Center compacto: perfil, atajos, navegación inferior, tarjetas de sistema y footer reducidos; porcentajes con elipsis y sin desbordamiento; altura preferida 700.
- Menú tres puntos de Ajustes: Exportar configuración, Importar preset, Restaurar backup e Informe de soporte, con separadores y glifos.
- Nombres visibles: "Comunidad" → "Galería Aurora" en contextos de Wallpaper/temas; esquemas M3 con nombres espirituales. Sin cambios de IDs, claves ni formato TOML.
- Firmas de presets y migraciones formales: `schema_version`, SHA-256, Ed25519, trust store, migración de versión string→int; los presets migrados actualizan su `schema_version`.
- Reordenables: `layout.control_center.tab_order`, `layout.settings.sidebar_order`; ya existían `bottomNavOrder`, `bar.order`, `widget_order`.
- i18n: claves nuevas en todos los locales; `i18n-check` OK (1122 tr keys).
- Tests: precedencia, sidecar, reset preserva settings, rechazo tamaño/path traversal import, backup/restore, ordering, firmas, migraciones y tokens glass.
- Docs: `docs/user/configuration/presets.mdx`, `docs/user/configuration/visual-packs.mdx` + enlaces.

## Parcial / pendiente
- Verificación visual real en hardware/Niri de los nuevos estados glass y de la compactación del CC.
- Editor visual de presets, preview visual antes de aplicar, catálogo "Explorar" con gestión completa dentro de Ajustes.
- Cobertura "total" de reordenables: verificar cada lista configurable restante y exponer en UI donde falte.
- Suite completa: 196/215 OK; fallos restantes en tests de entorno/permisos previos (log, plugins, secret store, plantillas, etc.), no en los módulos tocados.
- QA de rendimiento: mediciones RAM/CPU antes/después en sesión real.
