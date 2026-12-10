# ROADMAP - Editor visual de Lockscreen Looks (V3)

## Objetivo

Convertir la galería de estilos de la V2 en un editor visual de composición para looks de pantalla de bloqueo. El usuario debe poder abrir un look, mover sus widgets sobre un canvas, ajustar el fondo y guardar el resultado en el mismo bundle autocontenido (`look.toml` + assets) sin editar TOML a mano.

## Principios

- El bundle sigue siendo el documento: manifest, wallpaper y assets viajan juntos.
- Los looks integrados son inmutables; editarlos crea una copia de usuario.
- Aplicar un look sigue sin tocar `enabled`, `fingerprint`, contraseñas, DND, grace period ni monitores.
- El canvas debe reutilizar la composición real de la lockscreen, no una segunda maqueta que pueda divergir.
- La galería V2 sigue siendo el punto de entrada; el editor es una vista adicional, no un reemplazo.

## Alcance V3

### 1. Modelo de edición

- Borrador en memoria con `[look]`, `[lockscreen]`, `[lockscreen_widgets]` y assets.
- Identidad estable del bundle y detección de cambios sin guardar.
- Validación antes de escribir: geometría, tipos de widget, colores, rutas y límites.
- Guardado atómico mediante las rutas de configuración existentes.
- Deshacer/rehacer acotado a la sesión de edición.

### 2. Canvas de composición

- Preview grande de la lockscreen con la misma resolución lógica que `placement_width`/`placement_height`.
- Selección de widgets con marco, asas de redimensionado y guías.
- Arrastrar y soltar reloj, fecha, avatar, panel de login, botones de sesión y widgets extra.
- Activar/desactivar widgets desde el canvas o desde el inspector.
- Snap a cuadrícula y alineación respecto a márgenes y centro.
- Manejo de solapes y z-order predecible.
- Navegación por teclado y foco visible para las acciones del editor.

### 3. Fondo y atmósfera

- Tamaño y posición del wallpaper: cover, contain, stretch y offset.
- Opacidad del wallpaper.
- Controles de blur y tinte ya existentes, con preview inmediato.
- Soporte de fondos sólidos `color:#RRGGBB`.

### 4. Inspector de propiedades

- Propiedades por tipo de widget: posición, tamaño, enabled, color, tipografía, sombra y opacidad.
- Ajustes específicos del login: layout, radios, opacidades, avatar y botones de sesión.
- Ajustes de reloj/fecha: formato, color, alineación y sombra.
- Acciones de duplicar, restablecer y eliminar solo para looks de usuario.
- Mensajes de error localizados, sin bloquear el resto del editor.

### 5. Preview y persistencia

- Preview en vivo con el renderer real de la lockscreen.
- Guardar como look de usuario; sobrescribir solo tras confirmación.
- Exportar e importar `.aurora-look` desde el editor con las mismas garantías de la V2.
- Actualizar la galería y el look activo después de guardar.
- Mantener el look activo como etiqueta, sin aplicar cambios de seguridad.

### 6. Integración con Ajustes

- Acciones **Editar** y **Duplicar** en las tarjetas de la galería.
- Entrada al editor desde el grupo **Estilos** de Pantalla de bloqueo.
- Salida con confirmación si hay cambios sin guardar.
- Persistencia del estado de edición solo mientras el editor está abierto.

## Fases

1. **Modelo y borrador:** cargar un bundle en memoria, validar y guardar sin cambios.
2. **Canvas base:** preview real, selección, movimiento, resize y snap.
3. **Fondo e inspector:** wallpaper, blur/tinte y propiedades por widget.
4. **Drag & drop:** activar/desactivar y reordenar reloj, avatar, login y botones de sesión.
5. **Persistencia y UX:** guardar, duplicar, exportar/importar, undo/redo y avisos.
6. **Verificación:** compilación, pruebas manuales de cada look y regresión de seguridad.

## Criterios de aceptación

- Abrir un look integrado y guardarlo crea una copia de usuario sin modificar el original.
- Mover y redimensionar widgets actualiza el preview en vivo y persiste tras guardar.
- El look guardado se puede aplicar, exportar e importar sin pérdida de geometría ni assets.
- Aplicar desde el editor no cambia ajustes de seguridad ni configuración de otros apartados.
- Los widgets desactivados desaparecen del canvas y de la lockscreen.
- La galería sigue mostrando thumbnails correctos para looks creados en el editor.
- La UI es usable con teclado y no introduce trampas de foco.

## Fuera de alcance V3

- Animaciones declarativas por widget.
- Scripts o plugins dentro de un look.
- Composición distinta por monitor.
- Editor de efectos de cristal en tiempo real más allá de blur/tinte existentes.
- Edición directa de looks integrados.

## Verificación (la ejecuta el usuario)

```bash
just build release
./build-release/aurora-shell config validate
./build-release/aurora-shell config list-lockscreen-looks
./build-release/aurora-shell config apply-lockscreen-look minimal
./build-release/aurora-shell config export-lockscreen-look minimal /tmp/minimal.aurora-look
./build-release/aurora-shell config import-lockscreen-look /tmp/minimal.aurora-look
```

Después, abrir Ajustes → Pantalla de bloqueo → Estilos y comprobar selección, movimiento, guardado, duplicado y aplicación.
