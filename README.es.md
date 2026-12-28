<p align="center"><img src="android/images/asterwake-icon.png" alt="El dron de Asterwake sobre un fondo de estrellas" width="144"></p>

<h1 align="center">VorteX Asterwake</h1>

<p align="center">Asterwake para <b>ArmadaOS en la AYN Odin 3</b>: juegos de Switch 2 desde tus propios dumps, funcionando de
forma nativa en Linux ARM con un solo AppImage.<br>
Un fork de <a href="https://github.com/Link-248/asterwake">Link-248/asterwake</a> hecho por RedVorteX-TV.</p>

<p align="center"><b><a href="https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.14">Descargar VorteX Asterwake 1.0.14 (AppImage)</a></b> ·
<a href="#instalación">Instalación</a> · <a href="#qué-añade-este-fork">Qué añade este fork</a> · <a href="linux/ODIN.md">Compilar en la Odin</a> ·
<a href="https://github.com/RedVorteX-TV/vortex-asterwake/releases">Todas las versiones</a> · <a href="README.md">English</a></p>

> [!NOTE]
> No oficial y experimental. Sin relación con Nintendo, y no es una versión oficial de Asterwake: los problemas de este
> AppImage se reportan aquí, no en el proyecto original. No incluye dumps de juegos, firmware, claves ni bibliotecas de
> shaders traducidas completas: usa tu propio dump, sacado de tu propia consola. [Más información (en inglés)](docs/players/about.md).

## Qué es

[Asterwake](https://github.com/Link-248/asterwake) ejecuta juegos de Switch 2 en Android sin emular hardware: el código
ARM64 del propio juego corre en la CPU, Asterwake le da los servicios del sistema que pide y sus gráficos se traducen a
Vulkan. En el proyecto original la versión para Linux es experimental y se compila con Docker en un PC x86_64.

VorteX Asterwake coge esa versión para Linux y la convierte en algo para usar a diario en la Odin 3 con ArmadaOS: se
compila **en la propia consola**, viene en un solo AppImage con un lanzador que se maneja con el mando y un acceso
directo de Steam para el Game Mode, e incluye los arreglos y ajustes medidos en la Odin 3 (Snapdragon 8 Elite, Adreno 830,
Mesa Turnip). Sigue al original: cada versión nueva del original se fusiona aquí (ahora mismo, **la 1.1.0**).

## Instalación

**Necesitas** una AYN Odin 3 con ArmadaOS (otras portátiles Snapdragon con Linux de escritorio y Turnip pueden
funcionar, sin probar) y tu propio dump del juego en un archivo `.nup`.

1. Descarga `Asterwake-aarch64.AppImage` de la [release](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.14),
   ponlo en `~/Games/` y dale permiso de ejecución (`chmod +x ~/Games/Asterwake-aarch64.AppImage`).
2. Ábrelo desde el modo escritorio. La primera vez, pulsa **Fix the white screen** (te pide la contraseña una vez; mira
   [más abajo](#qué-añade-este-fork)).
3. **Add to Steam** crea el acceso directo *Asterwake Launcher*, para usarlo desde el Game Mode con el mando.
4. **Prepare a game**: elige el `.nup` (de cualquier carpeta, también de una tarjeta SD). La primera vez descarga las
   herramientas que preparan el juego. El resultado se guarda en `~/Games/Asterwake/packs/<title ID>`. Los shaders se
   preparan en la propia consola y tarda un rato: Ocarina of Time tardó 1 h 15 min (42.848 shaders). Déjala cargando.
5. **Play**. El primer arranque de cada juego compila sus pipelines (una ventana negra durante varios minutos, solo una
   vez; Ocarina of Time tiene 5.596 pipelines). Después arranca en un par de segundos.

**Actualizar:** el botón **Update Asterwake...** del lanzador descarga lo nuevo de este fork y del original, lo fusiona,
vuelve a compilar en la consola y abre el AppImage nuevo (para un AppImage compilado en la propia consola; mira
[ODIN.md](linux/ODIN.md#update-from-the-appimage)). Si cambió el formato de los shaders, te avisa de que hay que volver a
preparar cada juego.

## Qué añade este fork

**Lanzador (GTK 4, se maneja con el mando)**

- Prepare, Play, **Add to Steam** y **Update Asterwake...** en una sola ventana; en el Game Mode el botón seleccionado
  lleva su propia marca, porque gamescope no le da el foco del teclado a la ventana.
- **Ajustes recomendados para la Odin 3**, aplicados a cada juego antes de su primer arranque.
- **Idioma del juego**: el del sistema por defecto (`es_ES` lo pone en español), o uno por juego con el botón
  **Language** de su tarjeta.
- **Presets de resolución** (`performance`, `medium` y `quality` en Ocarina of Time).
- **GPU siempre a máxima velocidad** (Settings › Memory and device, apagado por defecto): mantiene la GPU a 1100 MHz
  mientras juegas, a través del servicio de energía de ArmadaOS y sin root. El modo por defecto la bajaba a 160-342 MHz
  miles de veces, así que el siguiente frame pesado llegaba tarde. Al salir del juego todo vuelve a como estaba.
- Si el nombre de un archivo no lleva el title ID, se saca de la cabecera del NUP.
- El mando virtual de Steam Input se detecta también fuera de Steam.

**Elden Ring Tarnished Edition (experimental)**

- El perfil y los arreglos del renderizado de [0xm3trix/elden-native](https://github.com/0xm3trix/elden-native) (hasta la
  0.23), en ArmadaOS: archivos de shaders Kraken para Prepare, arreglos para Turnip y teclado en pantalla para el nombre del personaje.
- **Imagen 3D completa y centrada**: el sustituto del DLSS lee la zona que el juego renderiza de verdad (la escala dinámica
  del original salía cortada y ampliada). **Resolución 3D** al 50 % (960×540, por defecto), 62,5, 75, 87,5 o 100 % de 1080p en los ajustes del juego.
- **Salida a 720p** (nuevo en la 1.0.14): la escena y el reescalador a 1280×720, algo menos nítido. Con los 24 envíos a la GPU, ahora por
  defecto, nuestra prueba a 60 FPS sin límite pasó de 48,4 a 52,7 FPS.
- **FPS**: 30, *60 FPS limitado a 40* (40 estables) o 60 experimental.
- **[Vela](https://github.com/zrprod9-cmyk/vela) en la NPU** (necesita el plugin de Decky Vela con su paquete NPU):
  - *Upscaler: FSR 4 (Vela, NPU)*: la red FSR 4.1.1 de AMD en lugar de GSR2, en la NPU Hexagon (unos 4 ms, sin fallos en
    nuestras pruebas), con hierba y hojas mucho más nítidas a los mismos FPS. *FSR 4 at 900p* es algo más rápido;
    *FSR 4 Fast* va de momento por GPU.
  - *Vela FrameGen (NPU) with the game's motion vectors*: la generación de frames de Vela con los vectores de movimiento y la
    profundidad del propio Elden Ring (de su llamada al DLSS) en vez de flujo óptico estimado: unos 70-80 FPS en pantalla con el juego a 40.
  - Sin Vela: *ZeroFG frame generation (2×)*, por GPU, sin Lossless.dll.
- Solo se admite la actualización 1.0.1 del juego. Detalles y medidas: [notas, en inglés](dm/games/0400F5802371E000/README.md).

**PRAGMATA (nuevo en la 1.0.14, EXPERIMENTAL)**

> [!WARNING]
> Se ha probado desde el vídeo inicial hasta las primeras salas de la estación, unos minutos de juego. **Va a 15-24 FPS** andando
> (el título, a 60). No se han probado los combates ni el resto del juego.

- Memoria, ajustes para poca RAM y tablas de shaders de [KintsugiVK/pragmata-android-lab](https://github.com/KintsugiVK/pragmata-android-lab)
  (MIT), con las mismas opciones de FSR 4 y FrameGen de Vela que Elden Ring. Solo la actualización **v196608**. Notas:
  [ODIN-VELA.md](dm/games/0400C76024710000/ODIN-VELA.md).

**Arreglos**

- **Escena 3D en blanco en Ocarina of Time** (resuelto): el driver `msm` del kernel mandaba búferes de la GPU a la swap
  cuando faltaba memoria y la GPU seguía leyendo las páginas viejas. El ayudante de **Fix the white screen** lo desactiva
  solo mientras corre un juego de Asterwake: antes salía en blanco 6 de cada 9 partidas, ahora 0 de 10. Toda la
  investigación: [pantalla-blanca-oot.md](linux/pantalla-blanca-oot.md).
- **Menú de pausa en negro**: cuando falta memoria ya no se tiran imágenes que ha dibujado la GPU (antes en negro 8 de 13
  partidas, ahora 0 de 9).
- **Suelo de tablero de ajedrez en la Ciudadela**: el *LRZ fast clear* de Turnip perdía bloques del mapa de sombras del sol;
  desactivado en la Adreno 830 sin perder fps.
- **La hierba de la Campiña de Hyrule aparecía y desaparecía**: en las Adreno 8xx los argumentos de los mesh draws ya no se
  leen antes de escribirse.
- **Cinemáticas a media velocidad** con el límite a 30 fps: el limitador se aparta mientras se reproduce un vídeo del juego.
- **Vídeos H.264 y sonido AAC** a través del FFmpeg del sistema (la versión de Linux del original no tenía).
- **La caché de pipelines se guarda mientras juegas**, cada 60 s y en todos los juegos: al salir desde Steam se cortaba
  el guardado del final, así que una caché grande perdía lo compilado en cada sesión.

**Rendimiento**

- **Menos tirones al moverte por el mapa**: la biblioteca de shaders se copia una vez de la microSD al almacenamiento
  interno, y siempre hay un bloque de memoria de imágenes de 64 MiB preparado. Frames largos en un paseo de 50 s por el
  Bosque Kokiri: de 24,5 s a 10,0 s.
- **Skip occlusion counts** en la Adreno 830 (la 1.1.0 del original las fuerza en Android): Bosque Kokiri de 27-30 a
  43-45 fps, la Ciudadela de 47,4 a 57,8 fps.
- **Lower vegetation detail** se salta también el trabajo de cómputo de las plantas que recorta.
- **Mario Kart World**: pipelines en segundo plano y guardado de la caché durante la partida recomendados en la Odin 3
  (sus primeras carreras compilan unas 1.300 pipelines).

## Juegos

El AppImage incluye todos los juegos que admite el original (13 perfiles de Switch 2) más Elden Ring Tarnished Edition y PRAGMATA. Los no probados llevan las opciones
que se midieron con Ocarina of Time en la Odin 3.

| Juego | En la Odin 3 |
|---|---|
| The Legend of Zelda: Ocarina of Time (`0400486024DEC000`) | Probado: 43-45 fps quieto en el Bosque Kokiri y unos 58 en la Ciudadela con límite a 60 fps; 28-29 fps de media en un paseo de 50 s con límite a 30 ([notas, en inglés](dm/games/0400486024DEC000/README.md)) |
| ELDEN RING Tarnished Edition (`0400F5802371E000`) | Experimental, probado: 40 FPS estables (límite a 40), FSR 4 en la NPU 37,6-40 FPS, unos 70 en pantalla con el FrameGen de Vela ([notas, en inglés](dm/games/0400F5802371E000/README.md)) |
| PRAGMATA (`0400C76024710000`) | Experimental: vídeo, menús, introducción y primeras salas; 15-24 FPS andando ([notas](dm/games/0400C76024710000/ODIN-VELA.md)) |
| Mario Kart World (`0400C3F00006E000`) | Ajustado para la Odin 3 (pipelines en segundo plano, guardado de la caché) |
| Donkey Kong Bananza, Fire Emblem Fortune's Weave, Pokémon Pokopia, Star Fox, Mario Tennis Fever, Fast Fusion, Hyrule Warriors: Age of Imprisonment, Kirby Air Riders, Super Mario Bros. Wonder (Nintendo Switch 2 Edition), Splatoon Raiders y el resto de la [tabla de juegos](dm/games/README.md#games) | Incluidos, todavía sin probar en la Odin 3 |

## Medido en la Odin 3

Ocarina of Time, perfil de energía Balanced de ArmadaOS, Turnip (Mesa 26.3.1). Cada cambio por separado, comparado con la
misma versión sin él; los detalles están en [ODIN.md](linux/ODIN.md#measured-ocarina-of-time-2026-12-10).

| Cambio | Sin él | Con él | Dónde |
|---|---:|---:|---|
| Skip occlusion counts | 27,2-29,9 fps | 43,3-44,7 fps | Bosque Kokiri, límite a 60 fps |
| Occlusion counts apagadas tras fusionar la 1.1.0 | 47,4 fps | 57,8 fps | La Ciudadela |
| Biblioteca fuera de la SD + bloque de memoria de reserva | 24,5 s de frames largos | 10,0 s | Paseo de 50 s por el Bosque Kokiri |
| Arreglo de la pantalla blanca | 6 de 9 partidas en blanco | 0 de 10 | Bosque Kokiri |
| LRZ fast clear apagado | 57,5 fps | 57,5 fps | La Ciudadela, con el suelo bien |

## Compilación y documentación

- [linux/ODIN.md](linux/ODIN.md) (en inglés): compilar y actualizar en la propia consola (un toolbox,
  `linux/appimage/odin-build-appimage.sh`), todos los arreglos de este fork y las mediciones.
- [linux/README.md](linux/README.md) (en inglés): la versión de Linux, el AppImage y los ayudantes de memoria de la GPU y
  del gobernador de la CPU.
- [Asterwake original](https://github.com/Link-248/asterwake): la app de Android, sus guías y sus versiones.
  [ASTERWAKE.md](ASTERWAKE.md) y [docs/agents](docs/agents/README.md) explican el código.

## Versiones

- **[1.0.14](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.14)** (28-12-2026): Elden Ring a 720p y 24 envíos a la GPU, arreglo de la teselación, «Prepare» con menos
  descarga y página *Game profiles*, copia de las partidas antes de actualizar o preparar, Mario Kart World 1.9.0 (sin jugar) y
  **PRAGMATA, experimental** (15-24 FPS en las primeras salas). Arreglado: «Prepare» de PRAGMATA (lee su DLC, salen sus 36.779 shaders), «Prepare» usa varios núcleos para los shaders, el cierre de Elden Ring al saltar la cinemática de Melina (de elden-native 0.25) y
  «Prepare», que se paraba con `No module named pip` tras actualizar ArmadaOS (ahora lleva su propio Python 3.14 y se repara solo).
- **[1.0.13](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.13)** (18-12-2026): **Elden Ring Tarnished Edition** (experimental): elden-native 0.23,
  opciones de resolución 3D, modo de 40 FPS, FSR 4 de Vela en la NPU, FrameGen de Vela con los vectores del juego y ZeroFG.
  Las versiones 1.0.2 a 1.0.12 fueron compilaciones de prueba y no se publicaron.
- **[1.0.1](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.1)** (13-12-2026): Prepare ya no falla en silencio; aviso de versiones nuevas de este fork.
- **[1.0.0](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.0)** (12-12-2026): la
  primera versión, basada en la 1.1.0 del original. El AppImage compilado en la Odin 3 con todos los juegos admitidos, el
  lanzador con mando y el acceso directo de Steam, el arreglo de la pantalla blanca, ajustes de la Odin 3 para cada juego,
  GPU a máxima velocidad, idioma del juego, H.264/AAC y el trabajo de tirones y de occlusion counts de arriba.

## Licencia y créditos

La app es **GPL-3.0-or-later** en su conjunto; los avisos completos están en [android/NOTICE.md](android/NOTICE.md) y
[dm/third_party](dm/third_party/README.md), y el texto de la GPL en [LICENSE](LICENSE). Los archivos de nxnative mantienen
su licencia MIT ([LICENSE-MIT](LICENSE-MIT)), y el resto del código de terceros mantiene la suya.

**Este fork:** RedVorteX-TV, con [Claude](https://claude.ai) (Anthropic) como codesarrollador a través de Claude Code: escribió y
midió con RedVorteX-TV la mayor parte del trabajo de Linux y de la Odin 3, y sus commits llevan `Co-Authored-By: Claude`.

**Basado en** [Asterwake](https://github.com/Link-248/asterwake) de Link-248, [nxnative](https://github.com/seedds/nxnative)
de seedds (MIT) y [Banana Native](https://git.eden-emu.dev/moceure/BananaNative) con sus colaboradores. La lista completa
de proyectos, bibliotecas y colaboradores está en los [créditos del README en inglés](README.md#licence-and-credits).
Gracias a todos ellos.

Usa solo juegos que tengas. No pidas juegos, claves ni dumps.
