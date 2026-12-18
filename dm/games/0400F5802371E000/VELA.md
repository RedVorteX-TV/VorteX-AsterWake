# Elden Ring + Vela: FrameGen con los vectores del juego y FSR 4 en la NPU

Plan para la sesión de Claude Code en la Odin 3 (ArmadaOS). Rama: `elden-ring`. Escrito el 2026-12-18 a partir de
[zrprod9-cmyk/vela](https://github.com/zrprod9-cmyk/vela) commit `980d1a5` (Vela 0.30.0). Nada de esto está implementado todavía.

Objetivo: que Elden Ring use, como opciones del juego,

1. **Fase 1:** el FrameGen de Vela en la NPU alimentado con los vectores de movimiento y la profundidad reales del juego (en vez del flujo óptico que estima Vela).
2. **Fase 2:** FSR 4 / FSR 4 Fast de Vela (red de AMD en la NPU) como reescalador, en lugar del GSR2 del sustituto del DLSS.

Requisito en la Odin: Vela instalado con el paquete NPU (`fsr4npud` y las capas `VK_LAYER_VELA_npu` / `VK_LAYER_VELA_mlfifg`).

## Dónde están los datos en nuestro host

Elden Ring (Tarnished Edition, Switch 2) llama al DLSS de NVN. `dm/gfx/vk_android/vka_dlss.c`, `vka_dlss_run()`, es el sustituto:

- `o->tex[DLSS_DEPTH]`, `o->tex[DLSS_MOTION]` y el color de entrada (`s`, rectángulo `sx, sy, iw, ih`); el jitter en `o->jitter[]`; la salida es `d` (1536×864).
- El log de GSR2 (`VLOGQ(present, "DLSS stand-in: GSR2 depth VkFormat ...")`) ya imprime formato y tamaño de profundidad y vectores, la escala de los vectores y los flags. `DM_VK_GSR2_MV` y los signos de jitter dicen hacia dónde apuntan.
- Resolución real de render: `DM_ER_SCENE` (50 % por defecto = 960×540 dentro de objetivos de 1920×1080) y `DM_VK_DLSS_IN_PCT` (loader.c, `elden_resolution`). Con la escala dinámica del juego no sabemos el rectángulo real: **todo esto solo con escala fija**.
- Las imágenes de `vka_tex.c` se crean con `TRANSFER_SRC | TRANSFER_DST` (línea ~698): la capa de Vela puede copiarlas.

## Fase 1: FrameGen de Vela con GameMV

### Cómo funciona en Vela

- `npu-layer/npufg/vela_mlfifg_layer.cpp`: capa Vulkan implícita, nativa aarch64, sobre el swapchain. Se carga solo con `VELA_NPUFG=1`
  (manifiesto con `enable_environment`, ver `plugin/py_modules/npu_extra.py`, `sync_manifests`). Ajustes por variables: `VELA_FG_MULT` (2, 3, 4, `auto`),
  `VELA_FG_QUALITY`, `VELA_FG_LATENCY`, `VELA_FG_HUD_AUTO`...
- Sin datos del juego genera con flujo óptico (FSR 4.0.2 ML FG / RIFE en la NPU). Con **GameMV** usa los vectores del juego.
- Los recibe por una marca de 256 bytes grabada con `vkCmdUpdateBuffer` en cualquier buffer (`vl_CmdUpdateBuffer`, línea ~15355): si `dataSize == 256`
  y `magic == "VELAFGM1"`, copia las imágenes de vectores y profundidad a su anillo. Sin la capa es una escritura inofensiva.
- El formato está en `npu-layer/npufg/vela_fg_abi.h` (`VelaFgMetaCmd`). El emisor de referencia es `provider/overlay/ov2/provider/ffx_vk_provider.cpp`
  (~línea 190): `op = VELA_FG_OP_MOTION`, `flags = DEPTH_INVERTED | MV_NORM_UV | ...`, handles `VkImage` en `mvImage` / `depthImage`, formatos, tamaños,
  `renderW/H`, `displayW/H`, layouts, `mvScaleX/Y`, `jitterX/Y`.
- Condiciones de la capa: `renderW >= 320`, `renderH >= 180`, FG activo (`gFgActive`) y GameMV activado (`gameMvEnabled`, ajuste en vivo `gm`).

### Qué hay que hacer

1. `vka_dlss.c`: si `VELA_NPUFG=1` (o un `DM_ER_VELAFG`), en cada `vka_dlss_run` grabar la marca **antes** de los pases del sustituto, en el mismo
   command buffer, sobre un buffer propio de 256 bytes con `TRANSFER_DST`. Reproducir solo la estructura (no copiar código de Vela, que es GPL-3.0).
   - `mvImage`, `depthImage`: los `VkImage` de `o->tex[DLSS_MOTION]` / `o->tex[DLSS_DEPTH]`; `mvFormat`, `depthFormat`, `mvW/H`, `depthW/H`.
   - `renderW/H`: el rectángulo real (p. ej. 960×540); `displayW/H`: 1920×1080 (la pantalla, no la salida de DLSS).
   - `mvLayout`, `depthLayout`: el layout en que están en ese momento (comprobar en vka_dlss.c; si es GENERAL, `VK_IMAGE_LAYOUT_GENERAL`).
   - `flags`: `VELA_FG_F_DEPTH_INVERTED` si la profundidad del juego va invertida (1 = cerca), `VELA_FG_F_JITTERED_MV` si los vectores llevan jitter,
     `VELA_FG_F_RESET` en cortes de cámara si el DLSS de NVN nos da el reset, `VELA_FG_F_MV_NORM_UV` si pasamos `mvScale` que lleva a delta en UV.
   - `mvScaleX/Y`, `jitterX/Y`: los que ya usa GSR2 (con sus signos).
   - `seq`: contador creciente.
2. `linux/appimage/AppRun`: opción que ponga `VELA_NPUFG=1`, `VELA_FG_MULT` y **apague** nuestro LSFG/ZeroFG (`DM_LSFG=0`, `DM_ZEROFG=0`): nunca dos generadores a la vez.
3. `dm/games/0400F5802371E000/game.tsv`: opción «Vela FrameGen (NPU) con los vectores del juego», `restart`. Documentarla en `docs/env_switches.tsv` y en `README.md`.

### Pruebas en la Odin

- Log de la capa: `VELA_NPU_LOG_FILE=~/vela-fg.log` (y el de FG, ver `LOGF` en la capa). Buscar `VELAFGM1 ring realloc` y que `gameMvFrames` suba.
- Comparar con GameMV apagado (solo flujo óptico) girando la cámara rápido y con niebla/partículas: con los vectores correctos debe haber menos
  arrastre en bordes y en el personaje.
- Si el movimiento sale al revés o a medias: signo y escala de `mvScaleX/Y`, `VELA_FG_F_JITTERED_MV`, profundidad invertida. La capa tiene un detector
  de «GameMV muerto» que vuelve al flujo óptico: si salta siempre, los vectores están mal interpretados.

## Fase 2: FSR 4 de Vela como reescalador

### Cómo funciona en Vela

- `provider/` = [dvj5411/fsr4vk](https://github.com/dvj5411/fsr4vk) (`391f62b`) + cambios de Vela en `provider/overlay/`. C++ con Vulkan detrás de la API
  FFX de AMD. Para el plugin se compila como DLL de Windows (`build/dll_build_prv.sh`), pero `build/build_bench_prv.sh` lo compila **nativo aarch64**
  (`native/dispatch-smoke.cpp` con el proveedor dentro): esa es la receta para meterlo en nuestro host.
- NPU: el proveedor graba marcas (`overlay/ov2/vela_npu_abi.h`, `vela_npu_ext.h`) que `VK_LAYER_VELA_npu` (`npu-layer/vela_npu_layer.cpp`, se carga con
  `VELA_NPU=1`) pasa a `fsr4npud`. Si la NPU no contesta, la red corre en la GPU (más lento, nunca sin imagen).
- Modelos: FSR 4.1.1 INT8 (`fsr4`) y FSR 4.1.2 Lite (`fsr4fast`). El 4.0.2 no se incluye.

### Requisitos del proveedor (`provider/fsr4vk/provider/INTEGRATION-CONTRACT.md`)

- Al crear el dispositivo (`vka_dev.c`), además de lo que ya pedimos: `VK_EXT_mutable_descriptor_type`, `VK_EXT_descriptor_buffer`,
  `VK_KHR_compute_shader_derivatives` (`computeDerivativeGroupLinear`); `shaderInt16`, `shaderStorageImageRead/WriteWithoutFormat`; 1.2: `shaderFloat16`,
  `shaderInt8`, `storageBuffer8BitAccess`, `runtimeDescriptorArray`, `descriptorBindingVariableDescriptorCount`, `bufferDeviceAddress`; 1.3:
  `synchronization2`, `shaderIntegerDotProduct`. Comprobar en Turnip / Adreno 830 con `vulkaninfo` (Vela ya funciona ahí, deberían estar).
  Activarlas solo con la opción puesta, para no cambiar nada al resto de juegos.
- Entradas del tamaño **exacto** del render (64..3840 × 64..2160, entrada ≤ salida): no acepta subrectángulos. Copiar el rectángulo de color,
  profundidad y vectores (960×540 al 50 %) a imágenes propias de ese tamaño antes de llamar (Vela lo hace en su parche OptiScaler 0011 «live sub-rect»).
- Profundidad invertida y vectores a resolución de render (no de pantalla); entradas en estado COMPUTE_READ, salida UNORDERED_ACCESS
  (la salida necesita `STORAGE`: si la nuestra no la tiene, escribir en una imagen intermedia y copiarla, como el parche 0021 de Vela con R9G9B9E5).
- Exposición: automática o R16/R32 externa. Salidas de tamaño par (1536×864 lo es).

### Qué hay que hacer

1. Traer `provider/fsr4vk` + `provider/overlay` como `dm/third_party/fsr4vk/` (anotar commit de Vela y de fsr4vk, licencias GPL-3.0, AMD MIT, BSD de zstd,
   GPL-2.0+ de los kernels SR4; ver `provider/README.md`, apartado License). Añadir sus avisos al AppImage.
2. `linux/host/CMakeLists.txt`: compilar el proveedor como hace `build_bench_prv.sh` (copiar `overlay/ov` y `overlay/ov2` encima, C++20), detrás de una opción
   `NX_FSR4` (como `NX_LSFG`).
3. `vka_dlss.c`: modo nuevo (junto a GSR2 y FSR 1): crear el contexto FFX de upscale (input = render real, output = 1536×864) al primer uso o al cambiar
   tamaño; en cada evaluación, copiar las entradas, `ffxDispatch` con jitter, `mvScale`, reset y sharpness; si algo falla, volver a GSR2 con un `VRED_ONCE`.
4. Seleccionar modelo con la clave del proveedor (`fsr4` / `fsr4fast`, ver los parches 0010/0018 de `fork/` y cómo el proveedor lee el modelo).
5. AppRun / game.tsv: opción «Reescalado: FSR 4 (NPU)» y «FSR 4 Fast (NPU)», que ponga `VELA_NPU=1` y `DM_VK_DLSS_MODE` (o la variable que elijamos).
   Compatible con la fase 1: Vela reparte la NPU entre FSR 4 y FrameGen; empezar con FSR 4 Fast si van juntos.

### Pruebas en la Odin

- `VELA_NPU_LOG_FILE`: debe ver las marcas y contestar OK (si no, la red va por GPU y bajarán mucho los FPS).
- Comparar en la misma escena (Stormveil, cámara quieta y girando): GSR2 vs FSR 4 vs FSR 4 Fast, FPS, tiempo de NPU (`DM_VK_GPUPROF` para el lado GPU),
  temperatura. Capturas para el vídeo.
- Escalas: 50 % y 62,5 % primero (al 75 % casi no hay reescalado hasta 1536×864).

## Orden recomendado

Fase 1 primero: es poco código, no toca la creación del dispositivo y su resultado se ve enseguida. Después la fase 2. Compilar y probar cada fase por separado,
commit por fase en `elden-ring`, y anotar en `README.md` de este juego qué se ha probado de verdad en la Odin.
