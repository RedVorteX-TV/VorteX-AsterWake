# PRAGMATA en la Odin 3 con Vela: notas para la sesión de Claude Code

Escrito el 2026-12-27, sobre la rama `elden-ring` (`7d70e7f`). **No se ha ejecutado nunca con el juego.** Comprobado: el perfil carga, pasan sus tests
y el host de este título compila para aarch64 con el proveedor de Vela (`NX_FSR4`). El enlazado se hizo con bibliotecas del sistema simuladas.

## Empieza aquí

Los cambios ya están aplicados en la rama `pragmata-vela`, que sale de `elden-ring`: no hace falta ningún parche. Adrian aún no tiene el juego copiado en la
Odin (previsto para el 28 de diciembre). El objetivo es dejar la AppImage lista antes.

**Ahora, sin el juego:**

1. `git status` y `git log origin/elden-ring..elden-ring`: si en la Odin hay trabajo de `elden-ring` sin subir, no lo pierdas; pásalo a esta rama con merge o cherry-pick.
2. `git fetch origin && git switch pragmata-vela`.
3. `NX_SOURCE_URL=https://github.com/RedVorteX-TV/VorteX-AsterWake sh linux/appimage/odin-build-appimage.sh`
   (sin esa variable se detiene, porque el perfil difiere del oficial). Si aun así pide `NX_SOURCE_URL`, es que `toolbox` no la ha pasado:
   `toolbox run -c asterwake env NX_IN_TOOLBOX=1 NX_SOURCE_URL=https://github.com/RedVorteX-TV/VorteX-AsterWake sh linux/appimage/odin-build-appimage.sh`. Para una prueba rápida solo con este juego, añade `0400C76024710000`; esa AppImage no lleva los demás
   y sustituye a `~/Games/Asterwake-aarch64.AppImage`, así que la última compilación debe ser la completa.
4. Comprueba que en la AppImage están `usr/bin/nxhost_0400C76024710000` y `usr/lib/vela/libawvela.so`, que el lanzador abre y que Elden Ring sigue arrancando.
5. Comprueba qué commit y qué repo nombra `usr/share/asterwake/source`: ese commit tiene que estar subido y ser público, o «Prepare» no podrá descargarlo.

**Cuando esté el juego:** el orden de prueba de más abajo.

## Estado (2026-12-28)

- Prepare completo en la Odin: 36.779 shaders encontrados (DLC incluido), 36.715 correctos. Fallan 64: 55 en spirv-val (`OpLoad Result Type`) y 9 sin traducir (mesh).
- Primer arranque: llega a 60 FPS con la pantalla en negro, y pulsar A no lo salta. En el log: `movie: AVC has no SPS / PPS, no pictures` y `nn::codec H.264 … could not decode a packet`.
  Siguiente paso: por qué `Initialize` de H.264 (`dm/host/hle_codec_video.c`) no recibe los parámetros. También `virtual pool …: aliasing physical pool pages is not yet on Android`.

## Qué cambia

- `game.tsv`: región de alias de 64 GiB (la anterior, de iPhone, era de 4,38 GiB y el juego reserva 38,41 GiB), claves para 12 GB o menos
  (`low_ram_*`), `fps_limit 60` y las opciones de Vela, las mismas de Elden Ring. Sin ninguna opción activada, el reescalador es GSR2.
- `shader_facts.tsv`, `shader_pairs.tsv`: 535 filas de mesh shaders y 2 parejas que faltaban. Solo se añaden filas.
- `linux/appimage/linux-games`: PRAGMATA entra en la AppImage.

Origen de la memoria y las tablas: [KintsugiVK/pragmata-android-lab](https://github.com/KintsugiVK/pragmata-android-lab), commit `9cdb992`, MIT.
No se ha tocado el código común ni las herramientas de shaders: los demás juegos no tienen que volver a prepararse.

## Orden de prueba

Update **v196608**. Hay que preparar el juego con este perfil. Si haces commits nuevos, súbelos antes de compilar la AppImage definitiva: «Prepare» descarga el que ella nombra.

1. **GSR2, sin FrameGen**, límite a 30. ¿Arranca, llega al juego, cuántos FPS reales en exploración y en combate?
2. **FSR 4 (Vela, NPU)**. Buscar en el log `DLSS stand-in: Vela FSR 4.1.1`: da tamaños de entrada y salida, profundidad y escala de los vectores.
3. **Vela FrameGen** con una base estable de 30. Buscar `Vela FrameGen: motion marks on`; el log de la capa es `vela-fg.log`.

## Qué puede fallar

- `no sampled depth (...) or RG16F motion copyable (...)`: los vectores no son `R16G16_SFLOAT` o no se pueden copiar, y se usa GSR2. En `vka_dlss_run`
  (`vka_dlss.c`) hay que convertirlos con un pase de cómputo en lugar de `vkCmdCopyImage`.
- Estelas o temblor con FSR 4: signo de `DM_VK_GSR2_MV`, `DM_VK_DLSS_JX`, `DM_VK_DLSS_JY`.
- FrameGen con movimiento al revés: `DM_VK_VELAFG_MV=-1`. Profundidad no invertida: `DM_VK_VELAFG_DINV=0`. Vectores con jitter: `DM_VK_VELAFG_JMV=1`.
- FrameGen con el tamaño mal: `vela_fg_mark_emit` pone como `display_w/h` el tamaño de la textura de vectores. En Elden Ring es 1920x1080; aquí puede
  ser el de render. Si el log muestra `display` igual a `render`, hay que pasar el tamaño de la pantalla.
- HUD deformado en los fotogramas generados: falta el equivalente de `vka_velafg_preui_key` (el dibujo que deja la imagen sin interfaz). Sacarlo con
  `DM_VK_PASSLOG` y probarlo con `DM_VK_VELAFG_HUDLESS=1 DM_VK_VELAFG_HUDLESS_PS=<16 hex>`.
- La GPU se cuelga (`DEVICE_LOST`): el lab ordena las operaciones atómicas de una cola persistente en el shader `251426e9d44fd558`
  (`shader_vk_queue_order`; `order_persistent_queue` en `dm/gfx/tools/vk_android_spv.py` y su llamada en `vk_android_build.py`). No está aquí a propósito:
  cambiar esas herramientas cambia la versión de shaders de **todos** los juegos y obliga a prepararlos otra vez.
- Destellos o manchas negras o blancas en luces fuertes: falta `nvnCommandBufferSetFloatBlendClamp`, que el lab implementa (`hle_nvn.c`,
  `OP_FLOAT_BLEND_CLAMP`) y este repo no.
- Cierre por memoria: no bajar `low_ram_app_pool_mb` de 6656 (con 5632 el juego abortaba tras el primer jefe). Sin swap y con 12 GB o menos, AppRun pone
  `DM_VK_IMG_LIMIT_MB=2300`, que manda sobre el tope de 1024 del perfil: probar `DM_VK_IMG_LIMIT_MB=1024`.

Referencia del lab en un POCO F8 Pro con ventilador, con FSR 4 por NPU y shaders que no publicó: unos 30 FPS reales y 20-24 en combates cargados.
