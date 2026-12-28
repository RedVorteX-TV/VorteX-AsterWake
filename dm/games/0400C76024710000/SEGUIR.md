# PRAGMATA en la Odin 3: por dónde seguir

Estado a 2026-12-29, commit `c99d7af9c` (`main` y `pragmata-vela`). Guía general y ajustes: [ODIN-VELA.md](ODIN-VELA.md).

## Qué funciona

- Prepare completo (36.779 shaders, DLC incluido) y el juego desde el vídeo inicial hasta las primeras salas, con el cuerpo del protagonista bien.
- Primera sala: ~26 FPS (antes 20). Paseo de 4 minutos por varias salas: 20-26. Medido con el perfil de energía Eco (CPU a 1,8-2 GHz).
- Elden Ring, con el mismo código: título a 40 FPS.

## Qué limita ahora

La GPU: 28 ms de mediana en la primera sala, 42 en otras. El hilo `vk-replay` tarda unos 18 ms. El juego dibuja a 426x240 y GSR2 lo escala.

| Paso de la GPU (primera sala) | Coste aproximado |
|---|---|
| Materiales, pases de 426x240 con 4 destinos (píxel `4677fd9a4caac3f3`, `fabce160de8ddba6`, `26144a2a94618592`) | 15 ms en total |
| Descarte, `9d5de89b049f5915` + `5318516d206dba46` | 3,2 ms de media, 7 de máximo |
| Cálculo `52794ff6409fc9a2` + `04276325634140b3` | 3,5 ms |

## Siguientes pasos, por orden

1. **Materiales.** Ver con `DM_VK_GPUPROF_SPLIT=1` qué dibujos cuestan más y por qué: lecturas de memoria, texturas o píxeles que no se ven.
2. **Descarte.** Los hilos sin trabajo aún sondean la cola 544 veces. No bajar `vk_ring_idle` de 512 (los huecos de la cola): se perderían mallas. Haría falta
   otra forma de saber que no queda trabajo.
3. **Generación de fotogramas.** Probar primero lo que ya hay (ZeroFG y FrameGen de Vela), con tope de 30 FPS solo si los FPS reales llegan. La 0.1.6 de PRAGMATA
   Native usa un generador propio con GSR2 (`vka_framegen.c`, `astra_native.inc` y su `shaders.patch`), sin portar.
4. **Shaders de la 0.1.6.** Sin revisar: lecturas de imágenes, `gather`, tamaños de textura y cuatro mallas del DLC. Cambian la versión de shaders de todos los
   juegos, así que obligarían a repetir Prepare.
5. **Avisos de memoria de la GPU** (`gpu fault`, lecturas `source=CCU`): sueltos en algunas partidas, ya antes de estos cambios. Causa desconocida, sin fallo visible.
6. **Asterwake oficial.** Al fork le faltaban 93 commits (del 11 al 22 de diciembre); solo se han traído dos. Fusionarlo da conflictos en unos 26 archivos.

Sin probar: combates, sonido, el resto del juego, FSR 4 y FrameGen de Vela.

## Probado y descartado

- Perfil de ajustes del motor (`prg_re_config.c`) y reescrituras de SPIR-V (`vka_spv_psb_ptr_chain`, `vka_spv_mat_defer`, `vka_spv_sbuf_vec`) de
  [pragmata-android-lab](https://github.com/KintsugiVK/pragmata-android-lab): funcionan, sin ganancia medible aquí.
- Bajar la resolución: ya es de 426x240.
- Para el cuerpo ausente: `TU_DEBUG=flushall`, ordenar la cola y los arreglos de mallas del oficial no lo curaban. Lo cura `DM_VK_SPARSE_ONE_VA`.

## Cómo medir

- Comparar siempre el mismo binario, la misma sala y el mismo perfil de energía, alternando encendido y apagado: los fallos y los FPS varían de una partida a otra.
- `DM_LOG=perf,draw` y `DM_VK_PACE_LOG=4000`: FPS, GPU y CPU por fotograma. `DM_VK_GPUPROF=8`: coste de cada paso de la GPU.
- Mirar siempre una captura: una partida que se queda en el título marca 60 FPS y no vale.
- Interruptores de las mejoras: `DM_VK_GMEM_KEEP`, `DM_VK_RING_IDLE`, `DM_VK_SPARSE_ONE_VA`, `DM_VK_RING_ORDER`.
