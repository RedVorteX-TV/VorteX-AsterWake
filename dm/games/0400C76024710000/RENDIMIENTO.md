# PRAGMATA en la Odin 3: por dónde seguir para ganar FPS

Punto de partida: commit `c99d7af9c`, 2026-12-29. Adreno 830 con Turnip (Mesa 26.3.1), perfil de energía Eco (CPU a 1,8-2 GHz, GPU a 1100 MHz fijos), GSR2, sin
FSR 4 ni FrameGen. Otras notas del juego: [ODIN-VELA.md](ODIN-VELA.md).

## Dónde estamos

| | FPS | GPU, mediana | CPU de `vk-replay` |
|---|---|---|---|
| Primera sala | 26 | 28 ms (38 en el 10 % peor) | 18 ms |
| Otras salas del paseo | 20-25 | 37-44 ms | 10-21 ms |

**Manda la GPU.** Para 30 FPS estables hay que bajar de 33 ms: unos 5 ms en los fotogramas malos de la primera sala y unos 10 en las otras.

## En qué se va la GPU

Primera sala, media de 40 fotogramas con `DM_VK_GPUPROF=8`. El medidor pone barreras completas, así que el total sale algo mayor que jugando.

| ms por fotograma | Paso |
|---|---|
| 7,5 | Materiales a 426x240 con 4 destinos: **solo 10 dibujos**, píxel `404186fe590ba5f9`, `4677fd9a4caac3f3` y otros |
| 4,3 | Geometría a los mismos destinos: 339 dibujos, píxel `26144a2a94618592` |
| 2,7 | Cálculo `52794ff6409fc9a2` + `04276325634140b3` |
| 2,6 (máximo 7) | Descarte de mallas `9d5de89b049f5915` + `5318516d206dba46` |
| 1,7 | Un dibujo a pantalla completa, píxel `93590d7bd6125d1c` |
| 1,5 | Cálculo `95656724c5b02299` + `38f5d7f0939babaa` |
| 1,5 (máximo 6, no en todos) | Cálculo `68a086013628c9bd` + `04276325634140b3` |
| 1,4 | Cálculo `ef4ad01151918469` + `c08db9c93b324241` |

No está medido el reparto en las salas más lentas.

## Qué probar, por orden

1. **Repetir esta tabla en una sala lenta.** Allí la GPU tarda 42 ms con la mitad de dibujos, así que el coste puede estar en otro paso y cambiar el orden de lo demás.
2. **Los 10 dibujos de materiales (7,5 ms).** Es mucho para 102.000 píxeles. Con `DM_VK_GPUPROF_SPLIT=1`, ver cuál cuesta; con `DM_VK_SKIP_FS=<clave>`, confirmar cuánto
   se ganaría. Luego mirar en su SPIR-V las lecturas de memoria (`vk_raw_page`) y si sombrea píxeles que no se ven, como pasaba antes de `vk_fs_early`.
3. **El descarte (2,6 ms, picos de 7).** Su coste crece con `vk_ring_idle`: 3,2 ms con 544; 4,8 con 1024; 8,8 con 2048. **No bajar de 512**, los huecos de la cola: se
   perderían mallas. Idea: que un hilo sin trabajo mire con una lectura normal antes de hacer la operación atómica, o que salga el subgrupo entero.
4. **Menos sombreado por píxel (VRS).** `pragmata-android-lab` lo tiene (`DM_VK_VRS`, `vrs_pass` en `vka_draw.c`); aquí no está. Avisan de que a resolución baja se ven bloques en los
   personajes, así que probarlo solo en pases concretos y como opción.
5. **Turnip con su parche** (`turnip-driver/prg-turnip-a830.patch` del lab): arreglos de profundidad y un paquete de rendimiento para la Adreno 830. Parte de sus reescrituras de
   shaders solo se activan con ese controlador. Probarlo sin tocar el del sistema.
6. **Fotogramas generados.** No quita trabajo, pero es de donde sale la fluidez de PRAGMATA Native. Probar ZeroFG y FrameGen de Vela, que ya están y siguen sin probar en este juego,
   cuando los FPS reales se acerquen a 30.
7. **Asterwake oficial.** Al fork le faltaban 93 commits (11-22 de diciembre). Revisar si alguno acelera las mallas. Fusionarlo entero da conflictos en unos 26 archivos y puede
   obligar a repetir Prepare.

En CPU queda menos que rascar: de los 18 ms, unos 8 son grabar los dibujos, y casi todo eso es preparar descriptores (2,5 de los 4,4 µs de cada dibujo). Solo importará si la GPU
baja de unos 20 ms.

## Ya hecho

| Cambio | Interruptor | Efecto |
|---|---|---|
| La tabla de memoria no se rehace en cada envío | `DM_VK_GMEM_KEEP` | 20 → 25 FPS; `vk-replay`, de un núcleo entero a 17 ms |
| Los hilos sin trabajo del descarte salen antes | `vk_ring_idle 544` | el paso, de 4,8 a 3,2 ms |
| Los materiales no sombrean píxeles tapados | `vk_fs_early` | con el primer ajuste del descarte, 9 → 24 FPS |

La mayor parte de la primera mejora no depende de `DM_VK_GMEM_KEEP`: la lista de `nvn_sparse_spans` se guarda siempre. Con el interruptor a 0 se pierde alrededor de 1 FPS.

## Probado sin ganancia: no repetir

- Perfil del motor de `pragmata-android-lab` (`prg_re_config.c`, niveles 1 y 2): 24-25 FPS en los tres casos, en la primera sala.
- Sus reescrituras de SPIR-V: `vka_spv_sbuf_vec` cambió 27.000 sitios y siguió en 25 FPS; `vka_spv_psb_ptr_chain` y `vka_spv_mat_defer` no encontraron nada que cambiar.
- Bajar la resolución: el juego ya dibuja a 426x240 y GSR2 lo escala.
- Subir la frecuencia de la GPU: ya va al máximo.

## Cómo medir sin engañarse

- `DM_LOG=perf,draw DM_VK_PACE_LOG=4000`: línea `pace` con FPS, GPU y CPU. Descartar los primeros 50 segundos (carga y compilación).
- `DM_LOG=perf DM_VK_GPUPROF=8`: coste de cada paso de la GPU. No comparar los FPS con esto encendido.
- Alternar encendido y apagado con el mismo binario, la misma sala y el mismo perfil de energía, al menos dos veces cada uno. Entre partidas iguales hay cerca de 1 FPS de diferencia.
- Mirar una captura de cada partida: si se queda en el título marca 60 FPS y no vale, y el cuerpo del protagonista tiene que verse entero.
- Al terminar, comprobar Elden Ring: comparte casi todo este código.
