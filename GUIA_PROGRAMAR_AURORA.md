# Cómo programar Aurora Shell

Esta guía es para ti si nunca has programado o si vienes de otro mundo (Qt, HTML/CSS, Python) y quieres entender **dónde está cada cosa**, **qué hace** y **cómo se cambia** en Aurora Shell.

No hace falta memorizar. Léela con el repositorio abierto y ve saltando a los archivos que se mencionan. Al final hay una ruta de aprendizaje de 7 días y una lista de ejercicios.

> Regla número uno: en Aurora casi todo se escribe en **C++**. No hay archivos `.qml`, no hay Qt, no hay HTML/CSS para la interfaz. La interfaz se construye con código y se dibuja directamente con Wayland + OpenGL ES.

Cómo usar esta guía:

- Si tienes 10 minutos: lee las secciones 1 a 4.
- Si quieres tocar código: sigue con 5 a 8.
- Si quieres cambiar ajustes o efectos: salta a 9 y 10.
- Si buscas una receta: ve a la chuleta de la sección 18.

### Contenido

1. [Qué es Aurora y qué no es](#1-qué-es-aurora-y-qué-no-es)
2. [Vocabulario mínimo](#2-vocabulario-mínimo)
3. [Preparar el taller](#3-preparar-el-taller)
4. [El viaje de un clic](#4-el-viaje-de-un-clic-cómo-funciona-todo-por-dentro)
5. [Mapa del repositorio](#5-mapa-del-repositorio)
6. [Cómo se construye una pantalla](#6-cómo-se-construye-una-pantalla)
7. [Caso real: un widget de barra](#7-caso-real-cómo-está-hecho-un-widget-de-barra)
8. [Ejercicio: crear un widget](#8-ejercicio-guiado-crear-un-widget-nuevo)
9. [Ajustes, configuración y TOML](#9-ajustes-configuración-y-toml)
10. [Colores, tema y efectos](#10-colores-tema-y-efectos)
11. [Barra, paneles y centro de control](#11-barra-paneles-y-centro-de-control)
12. [Servicios, D-Bus e IPC](#12-servicios-d-bus-e-ipc)
13. [Plugins en Luau](#13-plugins-en-luau)
14. [Probar, formatear y depurar](#14-probar-formatear-y-depurar)
15. [Convenciones](#15-convenciones-que-te-van-a-salvar)
16. [Ruta de aprendizaje de 7 días](#16-ruta-de-aprendizaje-de-7-días)
17. [Ejercicios](#17-ejercicios-para-practicar)
18. [Chuleta de archivos](#18-chuleta-de-archivos)
19. [Cómo seguir aprendiendo](#19-cómo-seguir-aprendiendo)
20. [Glosario rápido](#20-glosario-rápido)

---

## 1. Qué es Aurora y qué no es

Aurora **no es un compositor**. El compositor es Niri (o Hyprland, Sway, labwc, Mango, etc.): es quien mueve las ventanas, da el foco y recibe el teclado y el ratón.

Aurora es un **cliente Wayland** que dibuja la capa de encima: la barra, los paneles, el centro de control, los ajustes, las notificaciones, el bloqueo de pantalla, el fondo de pantalla, los widgets de escritorio y los OSD.

```text
┌──────────────────────────────────────────────┐
│ Niri u otro compositor                       │
│ ventanas · foco · workspaces · entrada       │
└──────────────────┬───────────────────────────┘
                   │ Wayland
┌──────────────────▼───────────────────────────┐
│ Aurora Shell                                 │
│ barra · paneles · ajustes · bloqueo · OSD    │
│ escena de nodos → layout → render GLES       │
└──────────────────┬───────────────────────────┘
                   │ D-Bus
┌──────────────────▼───────────────────────────┐
│ Servicios del sistema                        │
│ UPower · NetworkManager · BlueZ · PipeWire   │
└──────────────────────────────────────────────┘
```

Aurora usa tres “lenguajes” según lo que quieras hacer:

| Quiero... | Uso... | Dónde |
| --- | --- | --- |
| Cambiar el aspecto o el comportamiento sin compilar | TOML | `~/.config/aurora-shell/config.toml` |
| Añadir o modificar la interfaz de verdad | C++ | `src/` y `lib/` |
| Crear una extensión sin tocar C++ | Luau | `~/.local/share/aurora-shell/plugins/` |

Aurora se apoya en una librería propia, `aurora-ui`, que está en `lib/`. Esa librería contiene la escena, los controles, el render, Wayland y las animaciones. La aplicación “shell” está en `src/`.

---

## 2. Vocabulario mínimo

Si vienes de cero, estas palabras te van a aparecer todo el rato:

| Palabra | Qué es en la práctica |
| --- | --- |
| **Repositorio** | La carpeta del proyecto con todo el código. |
| **Compilar** | Traducir C++ a un programa que la máquina entiende. |
| **Ejecutar** | Arrancar el programa compilado. |
| **Dependencia** | Librería externa que Aurora necesita para compilar o funcionar. |
| **Header / `.h`** | Declaración: “esto existe y tiene esta forma”. Es el contrato. |
| **Fuente / `.cpp`** | Implementación: “así funciona por dentro”. |
| **Clase / `class` / `struct`** | Un molde para crear objetos. Un objeto es una cosa hecha con ese molde. |
| **Método** | Una función que pertenece a una clase. |
| **Miembro** | Un dato que vive dentro de una clase. Suele empezar por `m_`. |
| **Namespace** | Una especie de apellido para evitar nombres repetidos. Ejemplo: `ui::`, `aurora::neon::`. |
| **`#include`** | “Trae las declaraciones de este otro archivo”. |
| **`const`** | “Esto no se modifica”. |
| **Referencia `&`** | Un alias al objeto real, no una copia. |
| **`std::unique_ptr`** | Un puntero que es dueño de un objeto y lo destruye solo. |
| **Puntero crudo `*`** | Un préstamo: apunta a algo que es dueño otro. No se borra a mano. |
| **`std::move`** | Transferir la propiedad de un objeto, no copiarlo. |
| **`std::optional`** | Un valor que puede estar o no estar. |
| **`std::string_view`** | Texto prestado; no es dueño de la memoria. |
| **Lambda** | Una función pequeña que se pasa como argumento: `[](auto&) { ... }`. |
| **`override`** | “Estoy reemplazando un método del padre”. |
| **Evento** | Algo que ocurre: una tecla, un clic, un cambio de configuración, un tick de reloj. |
| **Layout** | Calcular tamaños y posiciones. |
| **Render** | Pintar píxeles. |
| **Escena / scene graph** | El árbol de nodos que forma la interfaz. |
| **TOML** | Formato de configuración legible por humanos. |
| **IPC** | Comunicación entre procesos; aquí, `aurora-shell msg ...`. |
| **Plugin** | Extensión en Luau que Aurora carga en tiempo de ejecución. |

Nombres que verás en el código:

- `PascalCase` para clases: `WidgetFactory`, `ControlCenterPanel`.
- `camelCase` para funciones y variables: `createWidget`, `busName`.
- `m_camelCase` para miembros privados: `m_label`.
- `kPascalCase` o `k` para constantes: `kHomeAvatarScale`.
- Archivos y carpetas en `snake_case`: `text_widget.cpp`, `control_center/`.

---

## 3. Preparar el taller

### 3.1 Dependencias

Las instrucciones por distribución están en [`BUILDING.md`](BUILDING.md). Lo mínimo habitual es:

- `meson`
- `ninja`
- `just`
- un compilador C++23 (GCC 13+ o Clang 16+)
- las librerías de Wayland, EGL, OpenGL ES, Pango/Cairo, D-Bus, PipeWire, etc.

### 3.2 Compilar y ejecutar

Desde la raíz del repositorio:

```sh
just configure
just build
just run
```

Puedes compilar sin sesión gráfica, pero para ejecutar Aurora necesitas una sesión Wayland (Niri, Hyprland, Sway, labwc, Mango, etc.).

Qué hace cada uno:

| Comando | Qué hace |
| --- | --- |
| `just configure` | Meson prepara la carpeta `build-debug/`. |
| `just build` | Ninja compila `build-debug/aurora-shell`. |
| `just run` | Compila si hace falta y arranca ese binario. |
| `just test` | Compila y ejecuta las pruebas unitarias. |

Para una versión optimizada:

```sh
just configure release
just build release
just run release
```

Para instalarla en el sistema:

```sh
just configure release
just build release
sudo just install release
```

`just install` exige que digas la modalidad (`release`, `debug`, etc.) a propósito. El binario instalado no funciona solo: necesita la carpeta `assets/` y el helper de PAM. Por eso, mientras desarrollas, es mejor usar `just run`.

### 3.3 Comprobar que arranca

```sh
./build-debug/aurora-shell --version
./build-debug/aurora-shell --help
./build-debug/aurora-shell msg --help
```

Si ya instalaste Aurora, también puedes usar `aurora-shell` directamente. Mientras desarrollas, acostúmbrate a `./build-debug/aurora-shell` o a `just run` para no confundirte con la versión instalada.

Si ya tienes Aurora instalado y quieres probar tu compilación, arranca la versión de `build-debug/` desde una sesión Wayland. Para Niri, el arranque normal es:

```kdl
spawn-at-startup "aurora-shell --daemon"
```

Y un par de atajos útiles:

```kdl
Mod+Space { spawn-sh "aurora-shell msg panel-toggle launcher"; }
Mod+S { spawn-sh "aurora-shell msg panel-toggle control-center"; }
Mod+Shift+Comma { spawn-sh "aurora-shell msg settings-toggle"; }
```

### 3.4 Debug y release

- `build-debug/`: tiene símbolos, assertions y es más lento. Es el que quieres para programar.
- `build-release/`: optimizado, sin símbolos. Es el que quieres para usar.
- `build-asan/`: con AddressSanitizer y UBSan, para cazar errores de memoria. Se configura con `just configure asan`, se compila con `just build asan` y se ejecuta con `just run asan`.

Nunca edites a mano nada dentro de `build-*`: son archivos generados. Si algo se queda raro, `just clean` y vuelve a configurar.

---

## 4. El viaje de un clic: cómo funciona todo por dentro

Esta es la parte más importante para entender Aurora. Si comprendes este recorrido, el resto son detalles.

### 4.1 Arranque

Todo empieza en [`src/main.cpp`](src/main.cpp):

1. Lee los argumentos (`msg`, `config`, `theme`, `plugins`, `--daemon`, etc.).
2. Si no es un subcomando, crea `Application app;` y llama a `app.run(...)`.
3. `Application` está en [`src/app/application.h`](src/app/application.h). Es el dueño de los servicios: Wayland, configuración, barra, dock, paneles, bloqueo, ajustes, notificaciones, audio, red, batería, etc.
4. `Application::buildPollSources()` reúne todas las fuentes de eventos.
5. `MainLoop` hace `poll()` sobre todos los descriptores de archivo y reparte los eventos.

### 4.2 El bucle de eventos

Aurora no tiene un “while (true) dibuja” a lo bruto. Tiene un bucle basado en `poll()`:

```text
hay un fd listo (tecla, D-Bus, inotify, timer...)
        ↓
PollSource correspondiente
        ↓
callback de C++
        ↓
¿hay que actualizar datos?  → requestUpdate()
¿hay que recalcular tamaños? → requestLayout()
¿solo hay que repintar?     → requestRedraw()
¿animación que necesita datos? → requestFrameTick()
        ↓
siguiente frame
```

Cada superficie (barra, panel, ajustes) ejecuta cuatro fases por frame:

| Fase | Pregunta | Qué se hace | Qué no se hace |
| --- | --- | --- | --- |
| `PrepareFrame` | ¿Qué animaciones y callbacks tocan? | Avanzar animaciones, frame callbacks. | Reconstruir la escena. |
| `Update` | ¿Cambiaron los datos? | Sincronizar estado: hora, batería, texto, listas. | Cambiar geometría por capricho. |
| `Layout` | ¿Dónde va cada cosa? | Medir, posicionar, reconstruir subárboles. | Pintar. |
| `Render` | ¿Qué se pinta? | Dibujar lo que ya está calculado. | Crear nodos, borrar nodos o hacer layout. |

La regla de oro:

> Los setters y callbacks **no reconstruyen directamente**. Piden trabajo con `requestUpdate()`, `requestLayout()`, `requestRedraw()` o `requestFrameTick()`. El frame siguiente hace el trabajo en la fase correcta.

Esto evita el caos clásico de “estoy pintando y de repente cambio el árbol”, que produce crashes y parpadeos.

### 4.3 Ejemplo real: la hora

1. Pasa un segundo.
2. El `TimePollSource` despierta al `MainLoop`.
3. El reloj de la barra recibe el tick.
4. `ClockWidget::doUpdate()` formatea la hora y cambia el texto del `Label`.
5. El layout mide el nuevo texto si hace falta.
6. `Render` pinta el `Label`.

Archivos: [`src/time/`](src/time/), [`src/shell/bar/widgets/clock_widget.cpp`](src/shell/bar/widgets/clock_widget.cpp).

### 4.4 Ejemplo real: un clic

1. Wayland entrega el evento de puntero a la superficie.
2. `InputDispatcher` busca el `InputArea` que está debajo del cursor.
3. El control (`Button`, `InputArea`, etc.) ejecuta su callback.
4. El callback llama a un servicio, a una acción IPC o pide un cambio de estado.
5. Se programa el trabajo con `requestUpdate()` / `requestLayout()` / `requestRedraw()`.
6. En el siguiente frame se actualiza, se hace layout y se pinta.

Archivos: [`lib/render/scene/`](lib/render/scene/), [`lib/ui/controls/`](lib/ui/controls/), [`src/shell/`](src/shell/).

### 4.5 Ejemplo real: cambia la configuración

1. Guardas `~/.config/aurora-shell/config.toml`.
2. inotify avisa a `ConfigPollSource`.
3. `ConfigService` vuelve a leer, mezcla capas y valida.
4. Los suscriptores reciben el cambio.
5. Las superficies piden `requestLayout()` o `requestRedraw()`.
6. Unos 150 ms después, el cambio está aplicado.

Archivos: [`src/config/config_service.h`](src/config/config_service.h), [`src/config/config_poll_source.h`](src/config/config_poll_source.h), [`docs/user/configuration/index.mdx`](docs/user/configuration/index.mdx).

### 4.6 Ejemplo real: la batería

1. UPower manda una señal por D-Bus.
2. `UPowerService` actualiza su estado.
3. El widget de batería se entera.
4. `doUpdate()` cambia el icono y el porcentaje.
5. `Render` pinta.

Archivos: [`src/dbus/upower/`](src/dbus/upower/), [`src/shell/bar/widgets/battery_widget.cpp`](src/shell/bar/widgets/battery_widget.cpp).

---

## 5. Mapa del repositorio

```text
aurora-shell/
├── lib/                  Librería aurora-ui: escena, controles, render, Wayland
│   ├── core/             Identidad, logs, timers, rutas, inputs
│   ├── i18n/             Traducciones
│   ├── render/           Animación, backend GLES, escena, texto, imágenes
│   ├── ui/               Controles reutilizables y builders
│   ├── util/             Ayudas genéricas
│   ├── wayland/          Conexión Wayland, superficies, asientos, texto
│   └── assets/           Fuente de iconos y metadatos que carga la librería
├── src/                  Aplicación Aurora
│   ├── main.cpp          Entrada
│   ├── app/              Application, main loop, servicios, poll sources
│   ├── auth/             PAM y huella
│   ├── calendar/         CalDAV, Google Calendar, iCalendar
│   ├── capture/          Capturas de pantalla
│   ├── compositors/      Adaptadores para Niri, Hyprland, Sway, labwc...
│   ├── config/           Configuración TOML, esquema, validación, hot reload
│   ├── dbus/             Integraciones D-Bus
│   ├── hooks/            Hooks de usuario
│   ├── idle/             Inhibidores y gestión de inactividad
│   ├── ipc/              Comandos `aurora-shell msg`
│   ├── launcher/         Proveedores del lanzador
│   ├── notification/     Modelo y gestor de notificaciones
│   ├── pipewire/         Audio y espectro
│   ├── scripting/        Plugins Luau
│   ├── shell/            Barra, paneles, ajustes, bloqueo, OSD...
│   ├── system/           Entradas de escritorio, brillo, clima, hardware
│   ├── theme/            Paletas, plantillas y servicio de tema
│   └── time/             Hora y formato
├── assets/               Traducciones, plugins oficiales, plantillas, sonidos
├── docs/user/            Documentación de usuario (MDX)
├── tests/                Pruebas unitarias
├── meson.build           Lista de fuentes de la aplicación
├── justfile              Atajos de compilación
├── ARCHITECTURE.md       Invariantes técnicos
├── CONTRIBUTING.md       Estilo, pruebas, commits, layout
└── BUILDING.md           Dependencias y compilación
```

### 5.1 `lib/` frente a `src/`

- `lib/` es la librería `aurora-ui`. Es autocontenida: no puede incluir código de `src/`. Contiene la escena, los controles, el render, Wayland y las animaciones. Se puede copiar a otra aplicación.
- `src/` es la aplicación Aurora. Contiene la barra, los paneles, los ajustes, los servicios y la política de la shell.
- `lib/meson.build` lista las fuentes de la librería. El `meson.build` de la raíz lista las fuentes de `src/`. **No hay más archivos de build por carpeta.**
- `lib/` y `src/` son las raíces de los `#include`. Por eso ves `#include "ui/builders.h"` (está en `lib/ui/builders.h`) y `#include "app/application.h"` (está en `src/app/application.h`).

### 5.2 “Quiero tocar X, ¿dónde voy?”

| Quiero... | Voy a... |
| --- | --- |
| Cambiar la barra | [`src/shell/bar/`](src/shell/bar/) y `[bar.*]` en TOML |
| Añadir un widget de barra | [`src/shell/bar/widgets/`](src/shell/bar/widgets/), [`src/shell/bar/widget_factory.cpp`](src/shell/bar/widget_factory.cpp) y `meson.build` |
| Cambiar el centro de control | [`src/shell/control_center/`](src/shell/control_center/) |
| Añadir una pestaña | [`src/shell/control_center/tabs/`](src/shell/control_center/tabs/) y `control_center_panel.*` |
| Cambiar Ajustes | [`src/shell/settings/`](src/shell/settings/) |
| Añadir un ajuste nuevo | `src/config/config_types.h`, `src/config/schema/`, `src/shell/settings/settings_registry*.cpp` |
| Cambiar colores o tema | [`src/theme/`](src/theme/), [`lib/ui/palette.h`](lib/ui/palette.h) |
| Cambiar glow, cristal o bordes | [`src/shell/aurora_neon_style.*`](src/shell/aurora_neon_style.h) y `[shell.effects]` |
| Cambiar el lanzador | [`src/launcher/`](src/launcher/), [`src/shell/launcher/`](src/shell/launcher/) |
| Cambiar notificaciones | [`src/notification/`](src/notification/), [`src/shell/notification/`](src/shell/notification/) |
| Cambiar el bloqueo | [`src/shell/lockscreen/`](src/shell/lockscreen/), [`src/auth/`](src/auth/) |
| Añadir un comando IPC | [`src/ipc/`](src/ipc/), [`docs/user/ipc/`](docs/user/ipc/) |
| Añadir un servicio | `src/<área>/`, `Application`, `buildPollSources()` |
| Añadir un plugin | [`docs/user/plugins/development/`](docs/user/plugins/development/) |
| Añadir un texto traducido | [`assets/translations/en.json`](assets/translations/en.json) |
| Añadir una prueba | [`tests/`](tests/) |

---

## 6. Cómo se construye una pantalla

### 6.1 La escena es un árbol

La interfaz es un árbol de **nodos**. Cada nodo sabe su posición, tamaño, visibilidad, opacidad y orden de dibujo. Los controles (`Label`, `Button`, `Box`, `Flex`, etc.) son nodos especializados que crean sus propios hijos.

```text
root (Node)
├── Box            fondo redondeado
├── Flex           fila
│   ├── Label      "Hola, Aurora"
│   └── Button     "Abrir"
└── InputArea      zona que recibe clics
```

Un `Label` no es un dibujo suelto: es un control que compone nodos internos y sabe medirse y pintarse.

### 6.2 Controles que vas a usar

| Control | Para qué |
| --- | --- |
| `Box` | Fondo, borde, radio, sombra. |
| `Flex` | Fila o columna con alineación, separación y padding. |
| `Label` | Texto. |
| `Button` | Botón con texto/icono y callback. |
| `InputArea` | Zona invisible que recibe clics, teclas, scroll o hover. |
| `Glyph` | Icono de la fuente de iconos. |
| `Image` | Imagen (carga asíncrona). |
| `ScrollView` | Contenedor con scroll. |
| `VirtualGridView` / `VirtualListView` | Listas y cuadrículas grandes que reciclan celdas. |
| `Slider`, `Toggle`, `Select`, `Stepper` | Controles de ajustes. |
| `Separator` | Línea divisoria. |
| `Spacer` | Espacio flexible. |

La lista completa está en [`lib/ui/controls/`](lib/ui/controls/).

Regla del proyecto: no crees nodos crudos como `TextNode`, `RectNode` o `IconNode` a mano. Usa los controles. La única excepción es `InputArea`, que se usa para zonas interactivas.

### 6.3 Builders: la forma declarativa

Para no escribir `new` y setters a mano, Aurora usa builders de `ui::`:

```cpp
auto row = ui::row({
    .gap = Style::spaceSm,
});

row->addChild(ui::label({
    .text = "Hola",
    .fontSize = Style::fontSizeBody,
    .color = colorSpecFromRole(ColorRole::OnSurface),
}));

row->addChild(ui::button({
    .text = "Abrir",
    .onClick = [] { /* hacer algo */ },
}));
```

Los builders están en [`lib/ui/builders.h`](lib/ui/builders.h). Cada builder devuelve un `std::unique_ptr` del control. El padre adopta a los hijos con `addChild()`.

### 6.4 Propiedad y memoria

Esta es la parte que más asusta al principio:

- `std::unique_ptr<Node>` es el **dueño** del árbol.
- `addChild()` devuelve un puntero crudo (`Label*`, `Button*`). Ese puntero es **prestado**: el dueño sigue siendo el árbol.
- Cuando el padre se destruye, destruye a sus hijos.
- No hagas `delete` sobre un puntero crudo que te dio `addChild()`.
- `std::move(root)` transfiere la propiedad. Después de moverlo, no uses `root` como si siguiera siendo tuyo.
- Si guardas un `Label* m_label`, ese miembro es solo una referencia para no buscar el nodo cada vez. El árbol lo destruye; tú no.

Ejemplo:

```cpp
void TextWidget::create() {
  auto root = ui::node({});
  root->addChild(ui::label({
      .out = &m_label,   // recibe el puntero prestado
      .text = m_text,
  }));
  setRoot(std::move(root)); // el widget pasa a ser dueño del árbol
}
```

### 6.5 Layout: medir y colocar

El layout no es “pintar”. Es calcular.

- Un `Label` debe medirse **después** de poner el texto y la fuente: `m_label->measure(renderer);`.
- `measure()` calcula el tamaño natural.
- Luego se le da posición y tamaño al nodo raíz del widget.
- En un `Widget` de barra, el método que implementas es `doLayout(Renderer&, float containerWidth, float containerHeight)`.
- En un nodo normal, se implementan `doMeasure()` y `doArrange()`, no `measure()` y `arrange()`.
- No sobreescribas `layout()` ni `update()`: son los envoltorios públicos que fijan la fase. Sobreescribe `doLayout()` y `doUpdate()`.
- Dentro de un hook, llama al hook del padre (por ejemplo `Flex::doLayout()`), no al envoltorio público.

Regla: si cambias texto, fuente o contenido que afecta al tamaño, vuelve a medir. Si solo cambias color, no hace falta medir.

### 6.6 Render: solo pintar

El `Render` recorre la escena y dibuja. En esta fase:

- No crees nodos.
- No borres nodos.
- No cambies la estructura.
- No llames a `requestLayout()` desde dentro del render.

Si solo cambió un color, usa `requestRedraw()`. Si cambió el texto, probablemente necesites `requestLayout()` porque el tamaño puede cambiar.

### 6.7 Del nodo al píxel

El recorrido completo del dibujo es:

```text
árbol de Nodes
    ↓
RenderContext recorre la escena
    ↓
RenderBackend (GLES) dibuja primitivas
    ↓
EGL surface de Wayland
    ↓
wl_surface.commit()
```

- `lib/render` dibuja primitivas genéricas: rectángulos, texto, imágenes, iconos, spinners, blur.
- `lib/render/backend/` contiene el backend GLES, las texturas y los framebuffers.
- El texto se rasteriza con Pango y Cairo, se sube como textura y se dibuja con `drawGlyph()`.
- Las imágenes se cargan de forma asíncrona. `Image::setSourceFile()` pide el trabajo y avisa cuando está listo; no bloquees el hilo de UI esperando.
- El dibujo específico de la shell (fondo de pantalla, visualizadores, gráficas, efectos de clima, transiciones) vive en `src/shell/render/` como `CustomDrawNode` con su propio programa GLES.
- `lib/render` no conoce código de `src/`. Si algo solo lo usa la shell, va en `src/shell/render/`.

### 6.8 Animaciones

Las animaciones no se hacen con `sleep()` ni con un hilo aparte. Se hacen con el `AnimationManager`:

- Vive en `lib/render/animation/`.
- Se avanza en `PrepareFrame`.
- Los controles piden `requestFrameTick()` cuando necesitan un tick por frame.
- `Style::animFast`, `animNormal` y `animSlow` son duraciones base.

Si una animación necesita datos nuevos antes de pintar, usa `requestFrameTick()`. Si solo necesita repintar, `requestRedraw()`.

### 6.9 Rendimiento

Aurora intenta mantenerse ligera. Al programar:

- No reserves memoria en `Render` si puedes evitarlo.
- No reconstruyas el árbol en cada frame; solo cuando cambie la estructura.
- Usa `VirtualGridView` o `VirtualListView` para listas largas.
- Carga imágenes de forma asíncrona.
- No midas texto en cada frame si el texto y la fuente no cambiaron.
- Reutiliza texturas y cachés.
- Si algo es solo visual, `requestRedraw()`; no fuerces un layout completo.

---

## 7. Caso real: cómo está hecho un widget de barra

Vamos a leer el widget más simple del proyecto: el widget de texto. Te va a enseñar el patrón que se repite en todos los demás.

### 7.1 Los tres archivos

```text
src/shell/bar/widgets/text_widget.h
src/shell/bar/widgets/text_widget.cpp
src/shell/bar/widgets/text_widget_definition.h
src/shell/bar/widgets/text_widget_definition.cpp
```

- `.h`: declara la clase y sus opciones.
- `.cpp`: construye la interfaz y hace el layout.
- `_definition`: dice qué claves de TOML acepta el widget y cómo se llaman.

### 7.2 El header

```cpp
class TextWidget : public Widget {
public:
  struct Options {
    std::string text;
  };

  explicit TextWidget(Options options);

  void create() override;

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;

  std::string m_text;
  Label* m_label = nullptr;
};
```

Qué significa:

- `public Widget`: es un widget de barra y hereda el comportamiento común.
- `Options`: lo que se puede configurar desde TOML.
- `create()`: construye el árbol de nodos. Es obligatorio.
- `doLayout()`: calcula tamaño y posición. Es obligatorio.
- `m_text`: el texto configurado.
- `m_label`: puntero prestado al `Label` real. El árbol es el dueño.

### 7.3 La implementación

```cpp
TextWidget::TextWidget(Options options) : m_text(std::move(options.text)) {}

void TextWidget::create() {
  auto root = ui::node({});
  root->addChild(ui::label({
      .out = &m_label,
      .text = m_text,
      .fontSize = Style::fontSizeBody * fontScale(),
      .fontWeight = labelFontWeight(),
      .fontFamily = labelFontFamily(),
      .color = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)),
      .maxLines = 1,
      .visible = !m_text.empty(),
  }));
  setRoot(std::move(root));
}

void TextWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  auto* rootNode = root();
  if (m_label == nullptr || rootNode == nullptr) {
    return;
  }

  if (m_text.empty()) {
    m_label->setVisible(false);
    rootNode->setSize(0.0F, 0.0F);
    return;
  }

  const bool isVertical = containerHeight > containerWidth;
  m_label->setVisible(true);
  m_label->setFontSize((isVertical ? Style::fontSizeCaption : Style::fontSizeBody) * fontScale());
  m_label->setFontWeight(labelFontWeight());
  m_label->setFontFamily(labelFontFamily());
  m_label->setTextAlign(isVertical ? TextAlign::Center : TextAlign::Start);
  m_label->setMaxWidth(isVertical ? containerWidth : 0.0F);
  m_label->setColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  m_label->setText(m_text);
  m_label->measure(renderer);

  const float width = m_label->width();
  const float height = m_label->height();
  m_label->setPosition(0.0F, 0.0F);
  rootNode->setSize(width, height);
}
```

Cosas importantes:

1. `create()` se llama una vez para construir el árbol.
2. `ui::node({})` crea un nodo raíz vacío.
3. `ui::label({...})` crea el `Label` y `.out = &m_label` guarda el puntero prestado.
4. `setRoot(std::move(root))` entrega la propiedad al widget.
5. `doLayout()` se llama cuando hay que recalcular.
6. `measure(renderer)` calcula el tamaño del texto.
7. `setPosition()` y `setSize()` colocan las cosas.
8. Si el texto está vacío, el widget se hace de tamaño cero.

### 7.4 La definición de configuración

```cpp
const aurora::bar::WidgetDefinition<TextWidget::Options>& textWidgetDefinition() {
  using aurora::bar::field;
  using Options = TextWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "text",
      .fields = {
          field<&Options::text>({
              .key = "text",
          }),
      },
  };
  return definition;
}
```

Esto dice:

- El tipo se llama `text`.
- Acepta una clave `text`.
- Esa clave se guarda en `Options::text`.

### 7.5 El factory

En [`src/shell/bar/widget_factory.cpp`](src/shell/bar/widget_factory.cpp) hay una tabla de widgets incorporados. La entrada del texto es:

```cpp
{"text", [](const WidgetFactory&, const BuiltinWidgetContext& context) {
      return createWidget<TextWidget>(
          context.contentScale, textWidgetDefinition().resolve(context.config, context.settingContext)
      );
    }},
```

El factory:

1. Mira el nombre del widget en la barra.
2. Si existe `[widget.<nombre>]`, usa su `type`.
3. Busca el tipo en la tabla.
4. Resuelve las opciones desde TOML.
5. Construye el widget.

### 7.6 Cómo se usa desde TOML

```toml
[bar.default]
start = ["mi_texto"]

[widget.mi_texto]
type = "text"
text = "Hola, Aurora"
```

- `mi_texto` es el nombre de la instancia.
- `type = "text"` elige el widget.
- `text` es la opción que lee `TextWidget::Options`.

Si el nombre coincide con el tipo, puedes omitir el `[widget.*]` y poner `start = ["text"]`, pero entonces no puedes personalizar el texto.

---

## 8. Ejercicio guiado: crear un widget nuevo

Vamos a crear `saludo`, un widget que muestra un saludo configurable. Copiamos el widget de texto y lo renombramos. Es el camino más seguro para aprender.

### Paso 1: copiar los archivos

```sh
cp src/shell/bar/widgets/text_widget.h src/shell/bar/widgets/saludo_widget.h
cp src/shell/bar/widgets/text_widget.cpp src/shell/bar/widgets/saludo_widget.cpp
cp src/shell/bar/widgets/text_widget_definition.h src/shell/bar/widgets/saludo_widget_definition.h
cp src/shell/bar/widgets/text_widget_definition.cpp src/shell/bar/widgets/saludo_widget_definition.cpp
```

### Paso 2: renombrar

En los cuatro archivos nuevos:

- `TextWidget` → `SaludoWidget`
- `textWidgetDefinition` → `saludoWidgetDefinition`
- `text_widget.h` → `saludo_widget.h`
- `text_widget_definition.h` → `saludo_widget_definition.h`
- `.type = "text"` → `.type = "saludo"`
- El texto por defecto, si quieres, ponlo en `"Hola, Aurora"`.

No cambies los nombres de los archivos originales. Solo los nuevos.

### Paso 3: registrar en el factory

En `src/shell/bar/widget_factory.cpp`:

1. Añade el include:

```cpp
#include "shell/bar/widgets/saludo_widget.h"
#include "shell/bar/widgets/saludo_widget_definition.h"
```

2. Añade una entrada en `kBuiltinWidgets`, cerca de `"text"`:

```cpp
{"saludo", [](const WidgetFactory&, const BuiltinWidgetContext& context) {
      return createWidget<SaludoWidget>(
          context.contentScale, saludoWidgetDefinition().resolve(context.config, context.settingContext)
      );
    }},
```

### Paso 4: añadir a Meson

En el `meson.build` de la raíz, busca las líneas de `text_widget.cpp` y añade las dos nuevas:

```meson
'src/shell/bar/widgets/saludo_widget.cpp',
'src/shell/bar/widgets/saludo_widget_definition.cpp',
```

Si no añades los `.cpp` aquí, el código no se compila y el linker dirá que faltan símbolos.

### Paso 5: usarlo

```toml
[bar.default]
start = ["saludo"]

[widget.saludo]
type = "saludo"
text = "Hola desde mi widget"
```

### Paso 6: compilar y mirar

```sh
just build
just run
```

Si no aparece:

- Revisa que `just build` no haya dado errores.
- Revisa que el nombre en `start` coincida con `[widget.saludo]`.
- Revisa que el factory tenga la entrada `"saludo"`.
- Revisa que `meson.build` tenga los dos `.cpp`.
- Revisa los logs de la shell.

---

## 9. Ajustes, configuración y TOML

### 9.1 Las capas de configuración

Aurora mezcla varias capas, de menor a mayor prioridad:

1. Valores por defecto en C++.
2. Valores del sistema en `/etc/xdg/aurora/`.
3. Tus archivos en `~/.config/aurora-shell/` (todos los `*.toml`, ordenados y mezclados).
4. Overrides que escribe la interfaz gráfica en `~/.local/state/aurora-shell/settings.toml`.

Por eso, si cambias `config.toml` y no ves el cambio, revisa `settings.toml`: lo que hayas tocado en Ajustes gana.

### 9.2 Dónde se declara un ajuste

Un ajuste completo toca varias capas:

| Capa | Archivo | Qué hace |
| --- | --- | --- |
| Dato | `src/config/config_types.h` | El campo en la estructura `Config`. |
| Esquema | `src/config/schema/config_schema_*.cpp` | Cómo se lee, valida y escribe la clave TOML. |
| Valores por defecto | El mismo `config_types.h` | El valor inicial del campo. |
| Interfaz | `src/shell/settings/settings_registry*.cpp` | La fila que aparece en Ajustes. |
| Textos | `assets/translations/en.json` | Título y descripción. |
| Documentación | `docs/user/configuration/` | Explicación para el usuario. |
| Prueba | `tests/` | Si el contrato lo merece. |

### 9.3 Ejemplo real: `glow_intensity`

Este ajuste ya existe. Vamos a seguirlo de punta a punta.

**1. El dato** en [`src/config/config_types.h`](src/config/config_types.h):

```cpp
struct EffectsConfig {
  bool enabled = true;
  std::string activePreset = "aurora-nebula";
  float masterIntensity = 1.0F;
  float glowIntensity = 1.0F;
  float glowSize = 1.0F;
  std::optional<ColorSpec> glowColor;
  // ...
};
```

**2. El esquema** en [`src/config/schema/config_schema_shell.cpp`](src/config/schema/config_schema_shell.cpp):

```cpp
field(&ShellConfig::EffectsConfig::glowIntensity, "glow_intensity", kEffectsIntensityRange),
```

**3. La fila de Ajustes** en [`src/shell/settings/settings_registry_effects.cpp`](src/shell/settings/settings_registry_effects.cpp):

```cpp
addSlider(entries, "glow", "glow.intensity", "glow_intensity", fx.glowIntensity, kEffectsIntensityRange);
```

El path `{"shell", "effects", "glow_intensity"}` corresponde a:

```toml
[shell.effects]
glow_intensity = 1.0
```

**4. El runtime** en [`src/shell/aurora_neon_style.cpp`](src/shell/aurora_neon_style.cpp):

```cpp
runtime.glowIntensity = config.glowIntensity;
```

**5. El uso** en el mismo archivo:

```cpp
float glowFactor(EffectSurface surface) noexcept {
  return surfaceFactor(surface) * std::max(0.0F, g_effectsRuntime.glowIntensity);
}
```

**6. Los textos** en `assets/translations/en.json`, dentro de `settings.effects.glow.intensity`:

```json
"intensity": {
  "title": "Glow intensity",
  "description": "Strength of avatar, accent, and text glow."
}
```

**7. La conexión** en [`src/app/application_services.cpp`](src/app/application_services.cpp): cuando cambia la configuración, se llama a `setEffectsRuntime(...)`.

Ese es el patrón: **dato → esquema → interfaz → runtime → dibujo**.

### 9.4 Cómo añadir un ajuste nuevo

1. Añade el campo a la estructura correcta en `config_types.h`.
2. Añade la clave al esquema en `src/config/schema/config_schema_*.cpp`.
3. Añade la fila en el registro de Ajustes (`settings_registry_*.cpp`).
4. Añade los textos en `assets/translations/en.json`.
5. Usa el valor en el código que dibuja o decide.
6. Añade documentación si el usuario necesita saberlo.
7. Añade una prueba si el parseo o la migración lo merecen.
8. Ejecuta `python3 tools/i18n-check.py`.

### 9.5 Comandos útiles de configuración

```sh
aurora-shell config validate
aurora-shell config export > mi-config.toml
aurora-shell config export full > mi-config-completa.toml
aurora-shell msg config-reload
```

- `config validate` revisa sintaxis y claves.
- `config export` saca tu configuración.
- `config export full` saca la configuración efectiva completa, incluidos defaults.
- `config-reload` fuerza una recarga sin esperar al inotify.

### 9.6 Textos y traducciones

Los textos visibles se escriben con `i18n::tr()`:

```cpp
label->setText(i18n::tr("settings.effects.glow.intensity.title"));
```

La clave usa puntos, pero el JSON está anidado. En `assets/translations/en.json` se ve así:

```json
{
  "settings": {
    "effects": {
      "glow": {
        "intensity": {
          "title": "Glow intensity",
          "description": "Strength of avatar, accent, and text glow."
        }
      }
    }
  }
}
```

Reglas:

- Añade o cambia solo el texto inglés en `assets/translations/en.json`.
- No traduzcas a mano los demás idiomas; el equipo de traducción se encarga.
- No dupliques la misma cadena en varios sitios si es una acción común.
- Después de añadir o renombrar claves, ejecuta `python3 tools/i18n-check.py`.

---

## 10. Colores, tema y efectos

### 10.1 Usa roles, no colores sueltos

Aurora tiene una paleta con roles semánticos:

- `ColorRole::Primary`
- `ColorRole::OnSurface`
- `ColorRole::SurfaceContainer`
- `ColorRole::OutlineVariant`

Y un `ColorSpec` que puede ser un rol con alpha o un color fijo. Para crear uno a partir de un rol:

```cpp
ColorSpec color = colorSpecFromRole(ColorRole::Primary);
```

Para resolverlo a un color real:

```cpp
Color resolved = resolveColorSpec(color);
```

Regla del proyecto: no mezcles un rol con un alpha hardcodeado para inventarte un color. Si falta un rol, propón uno nuevo. El alpha se usa para transparencia real: sombras, scrims, overlays, hover, disabled.

Archivos: [`lib/ui/palette.h`](lib/ui/palette.h), [`src/theme/`](src/theme/).

### 10.2 Efectos: glow, cristal y bordes

En esta versión los efectos **sí son configurables**. Están bajo `[shell.effects]` y se aplican por superficie.

```toml
[shell.effects]
enabled = true
active_preset = "aurora-nebula"

master_intensity = 1.0
glow_intensity = 1.0
glow_size = 1.0
glow_color = ""              # vacío = usar el color del tema

wash_intensity = 1.0
wash_size = 1.0
wash_color = ""

text_glow_enabled = true
text_glow_intensity = 1.0
nav_glow_enabled = true

glass_intensity = 1.0
glass_opacity = 1.0
border_alpha = 1.0
border_width = 1.0
radius_scale = 1.0
softness = 1.0

hue_shift = 0.0
saturation = 1.0
lightness = 0.0
```

Y por superficie:

```toml
[shell.effects.bar]
enabled = true
intensity = 1.0
opacity = 1.0
border_alpha = 1.0
radius_scale = 1.0
```

Las superficies disponibles son `control_center`, `settings`, `bar`, `dock`, `notifications`, `osd` y `window`.

Presets incorporados:

- `aurora-nebula` (el de por defecto)
- `neon-intense`
- `soft-glass`
- `minimal`
- `custom` (cuando los valores ya no coinciden con ningún preset)

Puedes elegirlos en **Ajustes → Efectos**. También puedes guardar tu propio preset desde ahí; se guarda en el estado de Aurora.

El flujo del efecto es:

```text
config_types.h
    ↓
config_schema_shell.cpp
    ↓
ConfigService
    ↓
application_services.cpp → setEffectsRuntime()
    ↓
aurora_neon_style.cpp
    ↓
barra, paneles, ajustes, OSD...
```

Archivos clave:

- [`src/config/config_types.h`](src/config/config_types.h): `ShellConfig::EffectsConfig`.
- [`src/config/schema/config_schema_shell.cpp`](src/config/schema/config_schema_shell.cpp): lectura y escritura TOML.
- [`src/shell/aurora_neon_style.h`](src/shell/aurora_neon_style.h): runtime y funciones de dibujo.
- [`src/shell/aurora_neon_style.cpp`](src/shell/aurora_neon_style.cpp): cálculos de glow, cristal, bordes y color.
- [`src/shell/settings/settings_registry_effects.cpp`](src/shell/settings/settings_registry_effects.cpp): filas de Ajustes.
- [`src/shell/settings/effects_presets.cpp`](src/shell/settings/effects_presets.cpp): presets y valores administrados.
- [`src/app/application_services.cpp`](src/app/application_services.cpp): aplica el runtime al cambiar la configuración.

### 10.3 Cambiar un efecto sin compilar

1. Abre `~/.config/aurora-shell/config.toml`.
2. Añade o edita `[shell.effects]`.
3. Guarda.
4. Espera unos 150 ms o ejecuta `aurora-shell msg config-reload`.

Ejemplo para un glow más fuerte:

```toml
[shell.effects]
glow_intensity = 1.6
glow_size = 1.3
text_glow_intensity = 1.4
```

Si no ves el cambio, revisa que no tengas un override en `~/.local/state/aurora-shell/settings.toml`.

### 10.4 Tema y paletas

El tema decide los colores base. `ThemeService` carga la paleta y la expone como roles. Las fuentes pueden ser:

- `builtin`: paletas incluidas (Aurora, Catppuccin, Nord, etc.).
- `wallpaper`: colores generados a partir del fondo.
- `community`: paletas descargadas y cacheadas.

En TOML:

```toml
[theme]
mode = "dark"        # dark | light | auto
source = "builtin"   # builtin | wallpaper | community
builtin = "Aurora"
```

El flujo es:

```text
fondo de pantalla / paleta elegida
        ↓
ThemeService
        ↓
roles de color (Primary, Surface, OnSurface...)
        ↓
ColorSpec en los controles
        ↓
Render
```

Las plantillas de tema (`assets/templates/`) generan archivos de configuración para otras apps (Alacritty, GTK, Qt, Niri, etc.). No son la paleta de Aurora: son la traducción de esa paleta a otros formatos.

Archivos: `src/theme/theme_service.*`, `src/theme/`, `assets/templates/`, `docs/user/theming/`.

---

## 11. Barra, paneles y centro de control

### 11.1 La barra

La barra se define en TOML con tablas `[bar.*]`. Cada barra se crea en cada monitor y tiene tres carriles:

```toml
[bar.default]
position = "top"
start = ["launcher", "workspaces"]
center = ["clock"]
end = ["media", "tray", "notifications", "volume", "control-center"]
```

- `start`, `center`, `end` son listas de nombres de widgets.
- Cada nombre puede ser un tipo directo (`"clock"`) o una instancia configurada (`[widget.mi_reloj]`).
- `[bar.default]` es el nombre convencional; puedes tener varias barras con otros nombres.

En C++:

- [`src/shell/bar/bar.cpp`](src/shell/bar/bar.cpp) crea las superficies.
- [`src/shell/bar/widget_factory.cpp`](src/shell/bar/widget_factory.cpp) construye los widgets.
- [`src/shell/bar/widgets/`](src/shell/bar/widgets/) contiene las implementaciones.

### 11.2 El centro de control

El centro de control es un panel con pestañas. Cada pestaña es una clase que hereda de `Tab`.

- Panel: [`src/shell/control_center/control_center_panel.cpp`](src/shell/control_center/control_center_panel.cpp).
- Pestañas: [`src/shell/control_center/tabs/`](src/shell/control_center/tabs/).
- Atajos: [`src/shell/control_center/shortcut_registry.cpp`](src/shell/control_center/shortcut_registry.cpp).

Para añadir una pestaña:

1. Crea `mi_tab.h` y `mi_tab.cpp` copiando una pestaña simple.
2. Añade el `TabId` y el título en `control_center_panel.h`.
3. Instancia la pestaña en el constructor de `ControlCenterPanel`.
4. Añade los textos a `en.json`.
5. Añade los `.cpp` al `meson.build`.
6. Si debe aparecer en el lanzador o en los atajos, actualiza el catálogo correspondiente.

### 11.3 Ajustes

La ventana de Ajustes es un `ToplevelSurface` normal. Su contenido se construye a partir de un **registro de ajustes**: una lista de `SettingEntry` con título, descripción, path TOML y control.

- Ventana: [`src/shell/settings/settings_window.h`](src/shell/settings/settings_window.h).
- Registro: [`src/shell/settings/settings_registry.h`](src/shell/settings/settings_registry.h).
- Secciones: [`src/shell/settings/settings_registry_*.cpp`](src/shell/settings/).
- Escritura de cambios: [`src/shell/settings/settings_window_mutations.cpp`](src/shell/settings/settings_window_mutations.cpp).

Un `SettingEntry` se ve así:

```cpp
makeEntry(
    SettingsSection::Effects,
    "glow",
    "Glow intensity",
    "How strongly the neon glow is applied.",
    {"shell", "effects", "glow_intensity"},
    SliderSetting{1.0, 0.0, 2.0, 0.01, false}
)
```

El path `{"shell", "effects", "glow_intensity"}` es la clave TOML. El control decide cómo se edita. Cuando el usuario cambia el valor, la ventana escribe un override y `ConfigService` lo aplica.

### 11.4 Otras partes de la shell

| Parte | Qué hace | Dónde vive |
| --- | --- | --- |
| Lanzador | Busca apps, emoji, calculadora, ventanas, sesiones y plugins. | `src/launcher/` (proveedores) y `src/shell/launcher/` (UI) |
| Notificaciones | Recibe notificaciones D-Bus, las filtra, guarda historial y muestra toasts. | `src/notification/`, `src/dbus/notification/`, `src/shell/notification/` |
| Bloqueo | Bloquea la sesión con PAM y dibuja la pantalla de bloqueo. | `src/shell/lockscreen/`, `src/auth/` |
| Fondo de pantalla | Dibuja y cambia el fondo; extrae colores para el tema. | `src/shell/wallpaper/`, `src/theme/` |
| OSD | Muestra volumen, brillo, teclado, medios y privacidad. | `src/shell/osd/` |
| Dock | Barra de apps fijadas y ventanas. | `src/shell/dock/` |
| Bandeja | Iconos de apps en la barra. | `src/dbus/tray/`, `src/shell/tray/` |
| Portapapeles | Historial y pegado. | `src/shell/clipboard/`, `src/shell/wayland/clipboard_service.*` |
| Widgets de escritorio | Widgets que viven en el fondo, no en la barra. | `src/shell/desktop/` |
| Capturas | Captura de región, anotación y guardado. | `src/capture/`, `src/shell/` |
| Sesión y energía | Cerrar sesión, apagar, suspender, perfiles de energía. | `src/shell/session/`, `src/dbus/logind/`, `src/dbus/power/` |
| Overview | Integración con el overview del compositor. | `src/shell/overview/`, `src/compositors/` |

Todas siguen el mismo patrón: un servicio o modelo de datos, una superficie que lo muestra, y acciones IPC para controlarlo.

### 11.5 Superficies Wayland

Aurora crea varias clases de superficies:

| Superficie | Protocolo | Ejemplo |
| --- | --- | --- |
| Barra y paneles | `zwlr-layer-shell-v1` | Barra, centro de control, lanzador |
| Ventana normal | `xdg-shell` | Ajustes |
| Bloqueo | `ext-session-lock-v1` | Pantalla de bloqueo |
| Popups | `xdg-popup` | Menús, tooltips, selectores |
| Fondo | layer shell en la capa de fondo | Fondo de pantalla |

La conexión base está en `lib/wayland/`: registra globals, asientos, teclado, puntero, texto y superficies xdg. Las extensiones que solo usa la shell están en `src/shell/wayland/`: layer shell, blur, workspaces, portapapeles, captura, idle, outputs y focus grab.

Si añades un protocolo nuevo:

1. Copia el XML en `protocols/` (shell) o `lib/protocols/` (librería).
2. Añádelo al `meson.build` correspondiente para que `wayland-scanner` genere los bindings.
3. Envuelve el global en una clase de `lib/wayland/` o `src/shell/wayland/`.
4. Conecta sus eventos al `MainLoop` si expone file descriptors.
5. No metas código de shell en `lib/`.

### 11.6 Paneles

Un panel es una superficie que se abre y se cierra: lanzador, centro de control, portapapeles, fondo de pantalla, sesión, polkit, etc.

- La clase base está en `src/shell/panel/panel.h`.
- `PanelManager` los registra, los abre y los cierra.
- Pueden ser `attached` (pegados a la barra) o `floating` (flotando).
- La posición, el borde, la sombra y el “abrir cerca del clic” se configuran en `[shell.panel]`.
- Se controlan con `aurora-shell msg panel-toggle <id>`.

Para añadir uno:

1. Crea una clase que herede de `Panel`.
2. Créala y regístrala en `PanelManager` / `Application`.
3. Dale un id IPC y, si hace falta, campos en `ShellConfig::PanelConfig`.
4. Añade sus `.cpp` al `meson.build`.
5. Documenta el panel y su comando.

---

## 12. Servicios, D-Bus e IPC

### 12.1 Servicios

Un servicio es una clase que habla con el mundo exterior: UPower, NetworkManager, BlueZ, MPRIS, PipeWire, notificaciones, portapapeles, etc.

Normalmente:

1. Vive en `src/<área>/`.
2. Se declara como miembro en `Application`.
3. Se inicializa en `src/app/application_services.cpp`.
4. Si necesita escuchar file descriptors, implementa `PollSource`.
5. Se añade a `Application::buildPollSources()`.
6. Se añaden sus `.cpp` al `meson.build`.

Ejemplos:

- [`src/dbus/upower/`](src/dbus/upower/)
- [`src/dbus/network/`](src/dbus/network/)
- [`src/dbus/bluetooth/`](src/dbus/bluetooth/)
- [`src/dbus/mpris/`](src/dbus/mpris/)
- [`src/pipewire/`](src/pipewire/)
- [`src/notification/`](src/notification/)

### 12.2 IPC

Los comandos `aurora-shell msg ...` son la interfaz de automatización. Sirven para atajos del compositor, scripts y hooks.

```sh
aurora-shell msg panel-toggle launcher
aurora-shell msg panel-toggle control-center
aurora-shell msg settings-toggle
aurora-shell msg volume-up
aurora-shell msg config-reload
aurora-shell msg plugins list
```

El cliente y el servidor están en [`src/ipc/`](src/ipc/). Los comandos se registran con `bind()` y se documentan en [`docs/user/ipc/`](docs/user/ipc/).

Para añadir un comando:

1. Define el comando y sus argumentos en el esquema CLI.
2. Registra el handler en `IpcService`.
3. Documenta el comando en `docs/user/ipc/`.
4. Si el comando debe aparecer en el editor de acciones, marca las opciones correspondientes.

### 12.3 Hooks

Los hooks son comandos que se ejecutan cuando ocurre un evento de Aurora. Se configuran en `[hooks]` y se documentan en [`docs/user/automation/hooks.mdx`](docs/user/automation/hooks.mdx).

Son útiles para cosas como “cuando la batería baje del 20 %, ejecuta este script”, sin escribir C++.

---

## 13. Plugins en Luau

Si lo que quieres es una extensión pequeña, un widget propio o una integración personal, **no empieces por C++**. Mira los plugins.

Un plugin es una carpeta con:

```text
mi-plugin/
├── plugin.toml
└── main.luau
```

Puede aportar:

- widgets de barra
- widgets de escritorio
- paneles
- atajos del centro de control
- proveedores del lanzador
- servicios en segundo plano

Los plugins son scripts Luau que corren en máquinas virtuales aisladas. Son código de confianza: instala solo plugins que entiendas.

Desarrollo local:

```text
~/.local/share/aurora-shell/plugins/mi-plugin/
```

Después hay que habilitarlo en **Ajustes → Plugins** o con:

```sh
aurora-shell msg plugins list
aurora-shell msg plugins enable autor/mi-plugin
```

Documentación completa: [`docs/user/plugins/development/`](docs/user/plugins/development/).

Cuándo elegir cada opción:

| Quiero... | Mejor opción |
| --- | --- |
| Cambiar un color, un tamaño o un comportamiento existente | TOML |
| Un widget simple solo para mí | Plugin Luau |
| Una función que debe venir con Aurora | C++ en `src/` |
| Un control reutilizable para varias apps | C++ en `lib/ui/controls/` |
| Una integración con un servicio del sistema | C++ en `src/` + D-Bus |

---

## 14. Probar, formatear y depurar

### 14.1 Pruebas

```sh
just test
```

Para ejecutar una prueba concreta:

```sh
meson test -C build-debug nombre_de_la_prueba
meson test -C build-debug --list
```

Las pruebas están en [`tests/`](tests/). Usan `TEST_CHECK` de [`tests/test_check.h`](tests/test_check.h), no `assert`.

No se añaden pruebas para todo. El proyecto prefiere probar contratos deterministas: parseo de configuración, migraciones, estado persistente, seguridad, parsers, máquinas de estado. Los cambios visuales se prueban en la shell real, no con mocks frágiles.

### 14.2 Formato y lint

```sh
just format
just format-check
just lint
just role-alpha-check
python3 tools/i18n-check.py
```

- `just format`: aplica clang-format 23 y el formateador de Markdown.
- `just format-check`: comprueba sin escribir.
- `just lint`: clang-tidy con warnings como errores.
- `just role-alpha-check`: vigila los colores hardcodeados.
- `i18n-check.py`: comprueba las claves de traducción.

Si añades o renombras textos, ejecuta el check de i18n.

### 14.3 Leer errores del compilador

- **Primer error**: empieza por el primero, no por el último. Los siguientes suelen ser consecuencia.
- **`No such file or directory`**: falta un include o el archivo no está en la ruta.
- **`undefined reference`**: declaraste algo pero no lo implementaste, o no añadiste el `.cpp` al `meson.build`.
- **`expected ';'`**: error de sintaxis cerca de esa línea.
- **`cannot convert`**: estás pasando un tipo donde se espera otro.
- **`is private`**: estás tocando un miembro o método que no es público.
- **`Segmentation fault`**: acceso a memoria inválida. Compila en debug o ASan y usa un depurador.

### 14.4 Depurar

```sh
gdb --args ./build-debug/aurora-shell
```

Dentro de gdb:

```text
run
bt
```

`bt` muestra la pila de llamadas: desde dónde se llegó al fallo. Para errores de memoria, usa la build de ASan:

```sh
just configure asan
just build asan
just run asan
```

También hay un servicio D-Bus de debug:

```sh
gdbus call --session --dest dev.agrstudio.Debug --object-path /dev/aurora/Debug --method dev.agrstudio.Debug.SetVerboseLogs true
```

### 14.5 Problemas comunes

| Síntoma | Qué revisar |
| --- | --- |
| No compila y faltan símbolos | ¿Añadiste los `.cpp` al `meson.build`? |
| El widget no aparece | ¿Está en `start`/`center`/`end`? ¿El factory tiene el tipo? ¿El `.cpp` está en Meson? |
| El texto no se ve | ¿Llamaste a `measure()`? ¿El tamaño es cero? ¿El color tiene alpha cero? ¿Está fuera del padre? |
| El cambio de TOML no se aplica | ¿Sintaxis TOML? ¿`config validate`? ¿Un override en `settings.toml`? |
| La barra no sale | ¿El compositor soporta layer-shell? ¿Aurora está corriendo? ¿Hay otra instancia? |
| Crash después de un cambio | Build debug, `bt`, o ASan. |
| El cambio no se ve | ¿Compilaste? ¿Estás ejecutando `build-debug` o el instalado? |

---

## 15. Convenciones que te van a salvar

- **Un cambio por PR**: no mezcles una feature con un refactor.
- **Nombres canónicos**: una clave tiene un solo nombre. No añadas alias ni fallbacks silenciosos.
- **No toques `third_party/` ni `lib/third_party/`**: son copias de dependencias. Los cambios se pierden al actualizar.
- **No edites `build-*`**: son generados.
- **No uses `assert` en pruebas**: usa `TEST_CHECK`.
- **No hardcodees colores**: usa roles de paleta.
- **No reconstruyas la escena en `Render`**: usa `requestLayout()`.
- **No bloquees el hilo de UI**: las imágenes se cargan de forma asíncrona.
- **Documenta lo que el usuario necesita saber**: `docs/user/` en el mismo cambio.
- **Traduce solo `en.json`**: el equipo de traducción se encarga del resto.

Convenciones de nombres:

| Elemento | Convención | Ejemplo |
| --- | --- | --- |
| Archivos | `snake_case` | `widget_factory.cpp` |
| Carpetas | `snake_case` | `control_center/` |
| Clases | `PascalCase` | `ControlCenterPanel` |
| Funciones | `camelCase` | `createWidget()` |
| Variables | `camelCase` | `busName` |
| Miembros privados | `m_camelCase` | `m_label` |
| Enumeradores | `PascalCase` | `TextAlign::Center` |
| Constantes | `kPascalCase` | `kHomeAvatarScale` |

---

## 16. Ruta de aprendizaje de 7 días

### Día 1: compilar y configurar

- Instala dependencias con `BUILDING.md`.
- Ejecuta `just configure`, `just build`, `just run`.
- Abre `~/.config/aurora-shell/config.toml` y cambia algo visual.
- Ejecuta `aurora-shell msg config-reload`.
- Meta: entender que puedes cambiar mucho sin compilar.

### Día 2: entender el arranque

- Lee `src/main.cpp`.
- Lee `src/app/application.h` y `ARCHITECTURE.md`.
- Busca `buildPollSources()`.
- Sigue el flujo de la hora: `src/time/` → `ClockWidget`.
- Meta: saber cómo se pasa de un evento a un frame.

### Día 3: escena y builders

- Lee `lib/ui/builders.h`.
- Lee `lib/ui/controls/label.h` y `flex.h`.
- Dibuja en papel el árbol de `TextWidget`.
- Meta: entender `Node`, `addChild`, `setRoot`, `measure`, `setPosition`.

### Día 4: tu primer widget

- Haz el ejercicio de `saludo` de la sección 8.
- Cámbialo para que tenga un icono o un color distinto.
- Meta: saber añadir un widget y registrarlo.

### Día 5: ajustes y configuración

- Sigue el ejemplo de `glow_intensity` de la sección 9.
- Añade un texto nuevo a `en.json`.
- Ejecuta `python3 tools/i18n-check.py`.
- Meta: entender el viaje dato → esquema → interfaz → runtime.

### Día 6: IPC y plugins

- Ejecuta `aurora-shell msg --help`.
- Crea un atajo en Niri para abrir el lanzador.
- Lee `docs/user/plugins/development/`.
- Meta: saber automatizar sin tocar C++.

### Día 7: probar y compartir

- Ejecuta `just test`, `just format-check` y `just lint`.
- Haz un cambio pequeño y bien delimitado.
- Escribe un commit `feat(bar): ...` o `fix(settings): ...`.
- Meta: dejar el cambio limpio y verificable.

---

## 17. Ejercicios para practicar

### Ejercicio 1: configurar sin miedo

Añade un widget de texto a la barra:

```toml
[bar.default]
start = ["texto"]

[widget.texto]
type = "text"
text = "Hola, Aurora"
```

Cambia el texto, el color y la posición. Recarga la configuración.

### Ejercicio 2: cambiar un valor visual

Busca `Style::fontSizeBody` en `lib/ui/style.h` y cambia el tamaño base. Compila y observa qué cambia. Vuelve a dejarlo como estaba.

### Ejercicio 3: cambiar el glow

Añade a tu configuración:

```toml
[shell.effects]
glow_intensity = 1.7
glow_size = 1.4
text_glow_intensity = 1.5
```

Prueba también `[shell.effects.bar]` con `intensity = 0.5` y observa cómo cambia solo la barra.

### Ejercicio 4: crear un widget

Haz el `saludo` de la sección 8. Después añade una opción `mayusculas` que convierta el texto a mayúsculas. Para eso tendrás que tocar `Options`, la definición y `doLayout`.

### Ejercicio 5: añadir un ajuste

Añade un ajuste nuevo, por ejemplo un multiplicador de tamaño para un widget, y úsalo en el dibujo. Sigue el patrón de `glow_intensity`: dato, esquema, fila de Ajustes, texto y uso. Comprueba que aparece y que cambia algo visible.

### Ejercicio 6: escribir un plugin

Crea un plugin Luau que muestre un saludo en la barra. Empieza por la documentación de desarrollo y copia un ejemplo oficial de `assets/plugins/`.

---

## 18. Chuleta de archivos

| Archivo | Para qué |
| --- | --- |
| `src/main.cpp` | Entrada, subcomandos, daemon. |
| `src/app/application.h` | Dueño de servicios y superficies. |
| `src/app/application_services.cpp` | Inicialización y aplicación de configuración. |
| `src/app/application.cpp` | `buildPollSources()` y bucle. |
| `ARCHITECTURE.md` | Fases, capas, render, escena, invariantes. |
| `CONTRIBUTING.md` | Estilo, layout, pruebas, commits. |
| `BUILDING.md` | Dependencias y compilación. |
| `lib/ui/builders.h` | Builders declarativos. |
| `lib/ui/controls/` | Controles reutilizables. |
| `lib/ui/palette.h` | Roles de color. |
| `lib/render/scene/` | Nodos, escena, input. |
| `lib/render/backend/` | GLES, texturas, framebuffers. |
| `src/shell/bar/` | Barra y widgets. |
| `src/shell/bar/widget_factory.cpp` | Registro de widgets. |
| `src/shell/control_center/` | Centro de control. |
| `src/shell/settings/` | Ventana y registro de Ajustes. |
| `src/shell/aurora_neon_style.*` | Glow, cristal, bordes. |
| `src/config/config_types.h` | Estructuras de configuración. |
| `src/config/schema/` | Esquema TOML. |
| `src/config/config_service.h` | Lectura, mezcla, validación y hot reload. |
| `src/ipc/` | Comandos `msg`. |
| `src/scripting/` | Plugins Luau. |
| `src/theme/` | Paletas y plantillas. |
| `assets/translations/en.json` | Textos nuevos. |
| `tests/` | Pruebas unitarias. |
| `meson.build` | Lista de fuentes de `src/`. |
| `lib/meson.build` | Lista de fuentes de `lib/`. |

---

## 19. Cómo seguir aprendiendo

1. **Elige una cosa visible** que quieras cambiar.
2. **Busca su texto o su clave** con `rg`:

```sh
rg "glow_intensity" src
rg "panel-toggle" src docs
rg --files | rg widget
```

3. **Sigue el hilo**: de la clave TOML al esquema, del esquema al runtime, del runtime al dibujo.
4. **Haz un cambio pequeño**.
5. **Compila y mira**.
6. **Si algo no se ve**, revisa la sección de problemas comunes.
7. **Lee una prueba** parecida para entender el contrato.
8. **Documenta** lo que el usuario necesita saber.

No necesitas entender cientos de miles de líneas. Necesitas entender **un flujo** y luego repetirlo. Empieza por el widget de texto, luego el reloj, luego la batería, luego los ajustes. Todos siguen el mismo patrón: construir, actualizar, medir, pintar.

---

## 20. Glosario rápido

- **Wayland**: protocolo de comunicación entre el compositor y las aplicaciones.
- **Compositor**: el programa que gestiona ventanas y entrada (Niri, Hyprland, Sway...).
- **Layer shell**: protocolo Wayland para superficies como barras y paneles.
- **EGL**: capa que conecta Wayland con OpenGL ES.
- **GLES**: OpenGL ES, el API de dibujo que usa Aurora.
- **Scene graph**: árbol de nodos que representa la interfaz.
- **Node**: unidad básica de la escena.
- **Control**: nodo especializado con comportamiento (Label, Button...).
- **Layout**: cálculo de tamaños y posiciones.
- **Render**: dibujo de píxeles.
- **PollSource**: fuente de eventos que expone file descriptors.
- **MainLoop**: bucle que espera eventos y los reparte.
- **ConfigService**: servicio que lee, mezcla, valida y recarga la configuración.
- **Override**: valor que la GUI guarda y que gana sobre `config.toml`.
- **IPC**: comunicación entre procesos; aquí, `aurora-shell msg`.
- **Plugin**: extensión Luau cargada en tiempo de ejecución.
- **D-Bus**: bus de mensajes del sistema y de la sesión.
- **PAM**: sistema de autenticación de Linux.
- **Polkit**: sistema de permisos para acciones privilegiadas.
- **Pango/Cairo**: librerías de texto y dibujo 2D.
- **Luau**: lenguaje de scripting derivado de Lua.
- **TOML**: formato de configuración.
- **Meson/Ninja**: sistema de build y ejecutor de compilación.
- **`just`**: atajos para no escribir los comandos de Meson a mano.

Si llegaste hasta aquí, ya tienes el mapa. Ahora elige un archivo, ábrelo y cambia una cosa pequeña. Es la única forma de aprender.
