# Plan para la Odin 3: perfiles de Switch 1, lo útil de Banana Native 0.4.0 Preview, PR #14 de Elden Ring y Vela FrameGen

Plan para la sesión de Claude Code en la Odin 3 (ArmadaOS). Repo: `RedVorteX-TV/VorteX-AsterWake`, rama `elden-ring` (último commit
`e836f19`, 2026-12-19). Escrito el 2026-12-20. Reúne en un solo documento:

1. Perfiles a la carta: no borrar los de Switch 1 (Adrian usa Peanuts Native para Switch 1), descargar solo los que el usuario elija.
2. Lo que merece la pena traer de [Banana Native 0.4.0 Preview](https://git.eden-emu.dev/Wick3dPhant0m/BananaNative/releases/tag/r0.4.0-preview)
   (Wick3dPhant0m, 2026-12-19). **Selectivo**: solo lo que mejora ArmadaOS en la Odin 3.
3. El plan completo de `dm/games/0400F5802371E000/PR14.md` (Elden Ring: 720p real, rendimiento, teselación y medidas), sin cambios.
4. Mejoras a nuestra integración de Vela FrameGen (`vka_dlss.c`, `vela_fg_mark_emit`).

Orden de trabajo recomendado: 1 → 2 (arreglos de Vulkan y guardado primero) → 3 → 4. Cada bloque en sus propios commits, con el mensaje
diciendo de dónde viene. No publicar una release nueva sin que Adrian lo pida. Resultados de todo el documento en
`dm/games/0400F5802371E000/PLAN-ODIN-RESULTADOS.md` (los de Elden Ring, en `PR14-RESULTADOS.md` como dice su sección).

Reglas comunes: AGENTS.md del repo manda (notas de juego, `docs/reference/*`, `docs_symptoms.py`). Copia de la partida, nunca la original.
Sin rutas locales ni datos de juegos en el repositorio.

---

## 1. Perfiles: no borrar nada, descargar solo los que el usuario elija

### Lo que hay hoy (comprobado en el código)

- `dm/games/` tiene 135 perfiles de Switch 1 (ID `0100…`, 309 MB) y 21 de Switch 2 (ID `0400…`, 136 MB). Las ediciones Switch 2 tienen
  ID propio `0400…001` (Kirby, Mario Wonder), así que el prefijo separa bien.
- La AppImage **ya** compila solo Switch 2: `odin-build-appimage.sh` toma `nxGames` de `android/app/gradle.properties` (13 IDs, todos
  `0400`) más `linux/appimage/linux-games` (Elden Ring). Ningún `nxhost_0100…` entra en la imagen.
- Donde sí pesan: el **Prepare** baja el repo entero (`launcher_core.py` ≈ línea 432 y `AppRun` ≈ línea 174:
  `curl …/archive/<commit>.tar.gz | tar -xz`). Más de la mitad de lo que se baja y se descomprime son perfiles de Switch 1 que nadie usa aquí.
  Además, `linux-pack.sh` acepta cualquier volcado con perfil, también de Switch 1, aunque luego no haya host para él.

### Por qué no borrar las carpetas

**Update Asterwake...** (`--update`) fusiona el fork con Link-248/asterwake y cancela todo si hay un conflicto. El repo oficial (y Banana Native)
sigue tocando perfiles de Switch 1: borrarlos aquí convertiría cada cambio suyo en un conflicto modificar/borrar y rompería la actualización
automática.

### Qué hacer (decidido con Adrian el 2026-12-20: filtrar sin borrar, y que el usuario elija qué perfiles bajar)

1. **Separar herramientas y perfiles en la descarga del Prepare.** Al publicar una release, subir como assets:
   - `asterwake-pack-tools-<commit>.tar.gz`: `git archive` de lo que `linux-pack.sh` necesita, **sin** `dm/games/` (ni `wiki/`,
     `android/app/src/main/res` ni nada que el empaquetado no lea: compruébalo leyendo `linux-pack.sh` y `scripts/pack_android.py`).
   - Un `asterwake-profile-<ID>.tar.gz` por perfil (`dm/games/<ID>/`) y un `profiles.tsv` (ID, nombre, Switch 1/2, tamaño, estado de
     `readiness.tsv`).
   Si la release no tiene esos assets, el Prepare vuelve al `archive/<commit>.tar.gz` de siempre (nada se rompe con releases antiguas).
2. **El usuario elige.** En el launcher (`launcher_gtk.py`) y en `launcher_core.py`:
   - El Prepare de un volcado baja solo las herramientas (una vez por commit) y el perfil de **ese** juego. Nada más.
   - Una pantalla o diálogo **Perfiles de juego** con la lista de `profiles.tsv`: marcar los que se quieran tener descargados, ver tamaño y
     borrar los que sobren. Switch 2 se muestran siempre; Switch 1 ocultos tras un interruptor «Mostrar perfiles de Switch 1» con la nota
     «Para Switch 1 se recomienda Peanuts Native».
   - Un volcado de Switch 1 sin perfil descargado: el Prepare se para antes de empezar y ofrece descargar el perfil o usar Peanuts Native
     (no se bloquea: el usuario decide). Recordar que la AppImage no lleva host para Switch 1 (ver arriba): si no hay `nxhost_<ID>`, decirlo
     claramente en vez de preparar algo que no se podrá jugar.
3. Mínimo si lo anterior se alarga: `--wildcards --exclude='*/dm/games/0100*'` en el `tar -xz` de los dos sitios (ahorra disco y tiempo de
   descompresión, no descarga) y el aviso del punto 2. Actualizar el texto de la etapa («about 130 MB») con el tamaño real.
4. Probar: Prepare de Ocarina of Time y de Elden Ring desde cero (borrando `src-*` del entorno de empaquetado), mismo resultado que antes;
   la pantalla de perfiles descarga y borra; una release sin los assets nuevos sigue funcionando; un volcado de Switch 1 da la elección.
   Anotar MB descargados y descomprimidos antes y después.

---

## 2. Banana Native 0.4.0 Preview: qué traer

**Contexto.** Banana Native pasó de moceure a Wick3dPhant0m el 30-11. La release solo publica el APK de Android y el código; no hay binarios de
Linux. Asterwake se separó de una Banana Native más antigua, así que **no se fusiona**: se añade el remoto y se copian los cambios a mano,
adaptados a nuestro código, como con elden-native.

    git remote add banana https://git.eden-emu.dev/Wick3dPhant0m/BananaNative.git   # si falla la red, avisar a Adrian
    git fetch banana --tags && git log --oneline r0.4.0-preview -80

Para cada punto: localizar el commit, decir en el resultado de qué commit viene, medir si aplica. Por prioridad:

### 2.1 Imprescindible

- **Crash por falta de memoria de Vulkan en Qualcomm** (en las notas: «Qualcomm Vulkan out-of-memory crash», relacionado con el mapeo de
  memoria). Es lo primero: la Odin 3 es Adreno 830. Comprobar si nuestro código tiene el mismo fallo (`vka_hostmem.c`, `vka_imgmem.c`,
  `VK_EXT_map_memory_placed`) y si los cuelgues que conocemos en Turnip y en el driver del sistema encajan.
- **Guardado seguro**: impedir que dos procesos escriban la misma partida, escribir los archivos entrantes antes de sustituir el conjunto activo,
  y copia de seguridad antes de actualizar activada por defecto. Traer la lógica del host (`dm/host/hle_fs.c` o equivalente) y, en el launcher
  de Linux, la copia antes de actualizar (`--update` y Prepare de un juego ya preparado).

### 2.2 Prepare y shaders (encaja con el fallo del Prepare de la Odin 3 Portal)

- Saltarse escaneos de shaders innecesarios; usar archivos `.nx` directamente; leer datos `.nup` en LZ4B.
- Empaquetado según temperatura y RAM (pausa por temperatura, menos memoria al escanear carpetas). En la Odin importa: el Prepare corre en la
  propia consola.
- Reutilizar shaders compatibles de otro pack. Fast Fusion ya construye los 2.976 shaders: comprobar si nuestro pack de Fast Fusion tiene menos.
- Actualizaciones automáticas de shaders: solo si el mecanismo sirve sin la tienda de Android; si no, anotarlo y no traerlo.
- Shaders de mods RomFS preparados antes de arrancar y mods dirigidos a DLC concretos: solo si es una copia limpia.

### 2.3 Caché de pipelines

Nosotros ya guardamos la caché entre sesiones (`vka_pso.c`: cada 20 s mientras se crean pipelines, 3 s tras uno lento, más la lista de
precalentamiento). La 0.4.0 dice «se guarda tras el calentamiento». Mirar qué cambia exactamente y traerlo **solo** si reduce los tirones de la
primera partida o el tamaño del archivo. Medir: tiempo hasta un fotograma estable y número de pipelines creadas en el camino del fotograma
(log `pso`) en la segunda sesión de Ocarina of Time, antes y después.

### 2.4 Perfiles y gráficos de Switch 2

- Perfiles: Xenoblade Chronicles X: Definitive Edition – Nintendo Switch 2 Edition (nuevo, soportado), DRAGON BALL FighterZ (traerlo solo si su
  ID es `0400…`; si es de Switch 1, no, por la sección 1), Hyrule Warriors: Age of Imprisonment (ascendido: traer los cambios de su perfil),
  Mario Kart World 1.9.0 y Pokémon Pokopia 3.0.0. Ocarina of Time: solo cambia la etiqueta a 1.1.1 (misma build v131072); copiarla, nada más.
  Los perfiles nuevos se añaden a `nxGames` solo si arrancan en la Odin.
- Opción de 900p en los juegos compatibles: traerla a las opciones del launcher de Linux si el perfil la marca.
- Algunos juegos usan directamente el driver Vulkan del sistema: ver si alguno de nuestros 14 está en esa lista.
- Su **frame generation nativa** (vectores de movimiento y profundidad, con aviso sobre la frecuencia de refresco): **no integrarla**; usamos
  Vela. Pero léela y anota en el resultado: si corre en la GPU, cuántos ms cuesta, cómo usa la profundidad, cómo trata el HUD y el ritmo de
  fotogramas. Sirve para la sección 4.

### 2.5 Menor, si es copia directa

Escaneo de red inalámbrica local con el ID de red del juego; el teclado muestra el texto inicial; más códigos de Horizon y tiempos de GPU en
los informes de error; los logs no guardan valores del jugador.

### 2.6 No traer

Mandos AYN y remapeo (ya funcionan bien en ArmadaOS), la nueva clave de firma y el nombre «Preview», capturas a la galería, movimiento por
DSU del móvil, VP8/VP9 por el decodificador de Android, pantalla táctil como ratón, la encuesta de puesta en marcha para desarrolladores y
el runtime nativo único para los 117 perfiles (cambio de arquitectura grande: solo anotar si nos ahorraría algo, sin integrarlo ahora).

---

## 3. Elden Ring: plan del PR #14 (copia de `PR14.md`)


Plan para la sesión de Claude Code en la Odin 3 (ArmadaOS). Rama: `elden-ring`. Escrito el 2026-12-19 a partir de
[0xm3trix/elden-native#14](https://github.com/0xm3trix/elden-native/pull/14) (autor s7oth, 10 commits del 2026-12-16, sin fusionar todavía;
elden-native es MIT, como el resto de lo que ya trajimos). Nada de esto está implementado todavía en esta rama.

Objetivo de Adrian, por orden:

1. **720p de verdad**: que el 3D y el sustituto del DLSS rendericen a 1280×720, no a 1536×864 reducido.
2. **Rendimiento**: solo los cambios que den más FPS o menos tiempo de fotograma.
3. **Corrección de la teselación** (commit `65c7013`).
4. **Medir** cuánto gana el modo 720p con el framerate desbloqueado a 60 (sin el tope de 40) y subir los resultados a
   `dm/games/0400F5802371E000/PR14-RESULTADOS.md` en esta misma rama, para que Adrian los lea desde otra sesión.

Fuera de alcance (no traer): el generador de fotogramas propio por flujo óptico, el Frame Warp, la nitidez RCAS, Eco Mode, Thermal Guard,
`DM_VK_ADPF_SPAN_AUTO` y los avisos de 60/120 Hz (son de Android: KGSL y ADPF; en ArmadaOS ya está `NX_GPU_MAX`), los trucos, los cambios del
launcher de Android y los scripts de compilación de Windows (`build.ps1`, `test-phone.ps1`, `build-standalone.py`).

### Traer el PR

    cd ~/src/asterwake && git checkout elden-ring && git pull
    git fetch https://github.com/0xm3trix/elden-native pull/14/head:er-pr14
    git log --oneline er-pr14 -10

El PR parte de una elden-native muy antigua (≈ v0.12; esta rama trae v0.14 + v0.23 fusionadas), así que **no se fusiona entero**: se
copian a mano los trozos de abajo (`git show <commit> -- <archivo>`) y se adaptan a nuestro código. En elden-native 0.27 un `merge` del PR da
12 archivos en conflicto.

### Qué traer

#### 1. 720p real (commit `bebeecf`, `runtime/dm/host/loader.c`, `er_handheld_res_apply`)

**Por qué falla hoy.** En modo portátil (`DM_OPMODE` handheld, el predeterminado de nuestro launcher) el juego fija el tamaño del 3D y del
DLSS en 1536×864 con dos `MOVZ` del ejecutable: `main+0x2c94d78` (`mov w8, #432`, mitad) y `main+0x2c94df4` (`mov x8, #864`, máximo).
Nuestro `DM_ER_OUTPUT=720` (loader.c, `elden_resolution`) solo cambia el framebuffer de salida (`main+0x4306800`), así que el DLSS se queda
en 1536×864 y el 3D sale cortado y ampliado: es lo que dice la nota del juego (`README.md`, tabla de opciones) y por eso se quitó la opción en
la 1.0.6.

**Qué hace el PR.** Antes de sellar `.text` como RX, con el build ID `ae47a0f46afa8322153bc8541855a908` y los opcodes esperados comprobados
(`0x52803608`, `0xd2806c08`, `0x54fffd80`; si no coinciden, línea `[RED]` y no toca nada):

- `main+0x2c94d78` → `mov w8, #(h/2)` y `main+0x2c94df4` → `mov x8, #h`.
- `main+0x2c99270` → `nop`: deja que 720 entre en la tabla de pasos de la resolución dinámica (si no, 720 se redondea a 684 = 95 % y queda un
  borde del 5 % abajo y a la derecha).
- Acepta alturas pares de 360 a 862 (también 540).

**Cómo integrarlo aquí.**

- Que el `DM_ER_OUTPUT=720` existente haga las dos cosas (framebuffer **y** estos tres parches), en vez de leer `DM_GRAPHICS_SIZE` como el PR.
  Así el interruptor roto pasa a funcionar sin añadir otro. Llamarlo desde `map_image` igual que el PR (junto a `window_apply`), antes de los
  `mprotect`.
- Comprobar cómo se combina con `DM_ER_SCENE` y `DM_VK_DLSS_IN_PCT` (nuestro arreglo de la 1.0.7: el sustituto lee la zona que el juego pinta
  de verdad). El PR trae su propia versión de eso, `DM_ER_DLSS_FULL_RECT` (en `vka_exec.c` guarda el viewport real de cada objetivo de color y
  profundidad en el fotograma, `vp_frame`/`vp_w`/`vp_h` en `vka_img`, y `vka_dlss_run` lo usa como rectángulo de entrada). Quedarse con **una**
  de las dos: la que dé la imagen entera y centrada a 720p con escala fija y con escala dinámica. Decir en el resultado cuál y por qué.
- Confirmar en el log los tamaños reales: la línea `er_res:`/la nuestra equivalente y la del sustituto (`DLSS stand-in ... → 1280x720`).
- Volver a poner la opción **720p** en las opciones del juego del launcher (`launcher_gtk.py`) cuando funcione, y corregir la fila de
  `DM_ER_OUTPUT` en `README.md` y en `docs/env_switches.tsv`.

#### 2. Rendimiento (commit `bebeecf` salvo que se diga otro)

- **`DM_VK_SUBMIT_DEPTH` 12 → 24 para Elden Ring** (`vka_exec.c`, ≈ línea 865). Según el autor, en la Odin 3 el juego envía unos 22-23 command
  buffers por fotograma y con 12 se pierden 14-19 ms por fotograma esperando hueco. Es un interruptor en vivo: medir 12 contra 24 antes de
  cambiar el valor por defecto.
- **`DM_ER_PAIRED_OQ` activado por defecto para Elden Ring** (`vka_exec.c`, ≈ línea 242; hoy `0`) y el interruptor nuevo `DM_VK_OQ_PRECISE`
  (`VK_QUERY_CONTROL_PRECISE_BIT` en las consultas de oclusión; `0` prueba las no precisas de Adreno). Medir cada uno por separado.
- **`DM_ER_RGBA8_FMTLIST`**: en el PR, activado por defecto para Elden Ring (`vka_tex.c`); aquí depende de Turnip y `0x44050000`. Solo cambiar si
  hay un motivo medido (fallos de vista sRGB en la primera partida o con resolución dinámica).
- **Memoria 656 + 2032 MiB** (`patches.py` del PR): mira si la rama ya tiene la prueba `DM_ER_POOL_2032` de elden-native 0.27; si no, tráela como
  opción (no como predeterminado) y anota si cambia algo en Limgrave con Torrent.
- **Ritmo del CSFlipper** (`hle_fpslock.c`, filas `SECS_LIMIT_F32` sobre `main+0x344aa70` y `main+0x344aa94`): ya tenemos `DM_ER_TIMING`. Solo
  traer lo del PR si con `DM_ER_TIMING=60` el juego no va a velocidad 1.0x o el ritmo es peor que con el PR.

#### 3. Teselación (commit `65c7013`, `vka.h`, `vka_draw.c`, `vka_shader.c`)

Esta rama tiene el mismo fallo que corrige el PR: `vka_draw.c` (≈ línea 3197) busca el modo de teselación con
`tess_ctl(d->bst[4], 4)` y `tess_ctl(d->bst[3], 3)`, es decir, pasa el **índice de etapa NVN** a `nvn_prog_ctl`, cuando hay que pasar la
**posición del shader dentro del programa**. El PR:

- añade `uint16_t tess[2]` a `vka_progsh` (`[0]` = hull, etapa 3; `[1]` = domain, etapa 4);
- en `vka_prog_shaders` (`vka_shader.c`) los rellena con `vka_tess_decl(nvn_prog_ctl(p, i))`, con `i` el índice del shader en el programa;
- en `vka_draw.c` añade `resolve_tess()` (usa la caché `g_pm` de programas como `resolve()`) y calcula `k.tess_mode` con ella.

Adaptarlo a nuestro `tess_ctl` (aquí `nvn_prog_ctl` tiene un tercer argumento de tamaño y se exige `n >= 0x78`). Comprobar: cuántas claves de
pipeline con `patch_cp` cambian de `tess_mode` antes y después (log), y que no haya regresiones en `DM_ER_FOG_QUADS` ni en los quads de las
Gracias. Si es un arreglo general (lo es: afecta a cualquier juego con teselación NVN2), apúntalo como entrada en `docs/reference/rendering.md`
y `python3 dm/tools/docs_symptoms.py`, como pide AGENTS.md.

### Pruebas de rendimiento (lo que Adrian quiere ver)

Condiciones iguales en todas las tandas:

- AppImage compilada en la Odin desde esta rama; driver Turnip (Mesa del sistema) y una tanda de control con el otro driver si da tiempo.
- Modo portátil, **framerate desbloqueado a 60**: `DM_ER_TIMING=60` y el tope de FPS del launcher en 60 o "el del juego" (`NX_FPS_CAP`),
  **nunca 40** (ni `DM_ER_TIMING=40`/`40only`). Comprobar que el juego va a velocidad 1.0x.
- `NX_GPU_MAX=1` en todas las tandas (o en ninguna, pero igual en todas). Vela FrameGen apagado, generación de fotogramas apagada.
  Reescalador GSR2 (y, si da tiempo, una tanda extra con FSR 4 en la NPU a 720p).
- Copia de la partida (nunca la original), mismo sitio (Limgrave abierto, con hierba y algún enemigo), carrera con guion de 60-90 s con giros de
  cámara a los dos lados, 3 repeticiones por configuración, consola fría o a la misma temperatura al empezar.

Configuraciones:

| id | resolución | otros |
|---|---|---|
| A | actual (DLSS 1536×864), `DM_ER_SCENE` por defecto (50 %) | todo como hoy: la referencia |
| B | **720p real** (DLSS 1280×720), mismo `DM_ER_SCENE` | solo el parche de resolución |
| C | 720p real, `DM_ER_SCENE=100` (render nativo 1280×720) | para ver el coste de no reescalar |
| D | 720p real + submit depth 24 + paired OQ | B con los cambios de rendimiento |
| E | D + teselación corregida | lo que quedaría como predeterminado |

Medir en cada una: FPS medio, 1 % bajo y 0,1 % bajo, tiempo de fotograma p50/p95/p99 y el peor, porcentaje de tiempo por encima de 16,7 ms,
frecuencia media de la GPU, temperaturas (CPU, GPU, batería) y consumo (sysfs de la batería, W). Más el tamaño real de render y de salida del DLSS
leído del log, y si se ve algún fallo (bordes, imagen ampliada, parpadeos, teselación rota).

### Resultados: `dm/games/0400F5802371E000/PR14-RESULTADOS.md`

Súbelo a esta rama (`elden-ring`) con push cuando termines, aunque algo haya salido mal: lo que falla también es resultado. Formato:

1. Resumen de 3-5 líneas: cuánto gana 720p real a 60 FPS frente a A (en FPS y en %), qué cambios se quedan y cuáles no.
2. Tabla con A-E (media de las 3 repeticiones y la desviación), las columnas de arriba.
3. Medidas aisladas: submit depth 12 frente a 24, paired OQ 0 frente a 1, OQ precise 1 frente a 0.
4. Teselación: qué cambió (claves, sitios del juego), si se ve diferencia y si hubo regresiones.
5. Qué se integró (commits de esta rama), qué se descartó y por qué, qué queda abierto.
6. Versión de la AppImage, driver, versión de Mesa, temperatura al empezar.

Lo que se aprenda va también, una sola vez, a la nota del juego (`README.md`) en su sección, como pide AGENTS.md. Sin rutas locales ni datos
del juego en el repositorio. No publicar una release nueva sin que Adrian lo pida.

---

## 4. Vela FrameGen en Elden Ring: imagen sin HUD y comprobaciones

### Lo que ya hay (comprobado en `dm/gfx/vk_android/vka_dlss.c`)

`vela_fg_mark_emit` graba la marca `VELAFGM1` (ABI 1) con `op = MOTION`: vectores, profundidad, `renderW/H`, escala de vectores, jitter y los
flags `MV_NORM_UV`, `DEPTH_INVERTED` (`DM_VK_VELAFG_DINV`, 1 por defecto), `JITTERED_MV` (`DM_VK_VELAFG_JMV`, 0 por defecto) y `RESET`
(`o->reset`). Con el FSR 4 de Vela no grabamos marca propia: la escribe su proveedor con el retraso de un fotograma de la NPU. Con GSR2 la
salida es del fotograma actual, así que **no** hace falta `VELA_FG_F_DELAYED_1FRAME`. Los campos `hudless_*` y `ui_img` van a 0.

### 4.1 Imagen sin HUD (lo que más mejora la claridad)

En la capa de Vela (`npu-layer/npufg/vela_mlfifg_layer.cpp`, `vl_CmdUpdateBuffer`, ≈ línea 18713) una segunda marca con
`op = VELA_FG_OP_HUDLESS` y `hudlessImage`, `hudlessFormat`, `hudlessLayout`, `hudlessW/H` (mínimo 320×180) copia esa imagen a su anillo de
"sin HUD". Con ella, Vela compara con el fotograma final y protege barra de vida, texto, iconos y brújula en los giros de cámara, en vez de
adivinar el HUD.

1. Elegir la imagen: la escena terminada **justo antes de que el juego dibuje la interfaz**, con el mismo tono que la imagen final.
   - Primer candidato: la salida del sustituto del DLSS (`d` en `vka_dlss_run`). Es la escena 3D sin HUD, pero comprobar si el juego aplica
     después tone map, bloom, viñeta o corrección de color: si es así, no vale (los colores no coincidirían con el fotograma final y la máscara
     de HUD saldría mal).
   - Si no vale: el objetivo de color donde el juego compone la interfaz, capturado al primer dibujo de interfaz del fotograma (detectarlo en
     `vka_exec.c`/`vka_draw.c`: cambio de pase o de programa al de la UI; dejarlo documentado por `main+0x…` o por shader).
2. Grabar la marca `HUDLESS` en el mismo command buffer **después** de que esa imagen esté escrita y antes de la interfaz, con su propio
   `seq` creciente y el layout real (normalmente `GENERAL`). Reutilizar el buffer de 256 bytes de la marca de movimiento solo si no hay
   problema de orden; si no, un segundo buffer.
3. Interruptor en vivo `DM_VK_VELAFG_HUDLESS` (1 por defecto si funciona), documentado en `docs/env_switches.tsv` y en la nota del juego.
   Reproducir solo la estructura publicada (`vela_fg_abi.h`); no copiar código de Vela (GPL-3.0).
4. Comprobar en el log de la capa (`VELA_NPU_LOG_FILE`) que la captura sin HUD se activa y que `gameMvFrames` sigue subiendo.

### 4.2 Comprobar lo que ya enviamos

- **Profundidad invertida**: confirmar con una captura (cerca = 1) que `DM_VK_VELAFG_DINV=1` es lo correcto en Elden Ring. Si está al revés, la
  ampliación por profundidad de Vela (`fg10_mv.comp`) elige mal el objeto de delante y los bordes empeoran.
- **Jitter**: comprobar si los vectores del juego llevan jitter; si sí, `DM_VK_VELAFG_JMV=1` por defecto en el perfil.
- **Reset**: que `o->reset` llegue de verdad en cortes de cámara, cargas, menús, muertes y viaje rápido (contar resets en el log en una
  partida de 5 minutos con esos eventos). Si el juego no lo da, añadir uno propio en las cargas (pantalla negra / cambio de mapa).
- **Tras el PR #14** (sección 3): con 720p real cambian `renderW/H` y el tamaño de los vectores; repetir estas comprobaciones a 720p.

### 4.3 Medir

Misma zona y guion que la sección 3 (Limgrave, giros de cámara rápidos a los dos lados, hierba, niebla, Torrent), Vela FrameGen 2× con GSR2:

| id | sin HUD | notas |
|---|---|---|
| V0 | no | como hoy (referencia) |
| V1 | sí | 4.1 |
| V2 | sí | 4.1 + los ajustes de 4.2 que hayan hecho falta |

Anotar FPS reales y generados, tiempo de GPU por fotograma, carga de NPU si la capa la da, y capturas o un vídeo corto de: texto y barras del
HUD en un giro rápido, bordes del personaje contra el cielo, hierba y partículas. Si hay comparación con el framegen de la 0.4.0 (sección
2.4), ponerla aquí.

---

## Resultados: `dm/games/0400F5802371E000/PLAN-ODIN-RESULTADOS.md`

Súbelo a la rama `elden-ring` aunque algo falle. Formato:

1. Resumen de 5-8 líneas: qué se integró de cada sección y qué se descartó.
2. Sección 1: MB descargados y descomprimidos por el Prepare antes y después; prueba de la pantalla de perfiles y del volcado de Switch 1.
3. Sección 2: tabla con cada punto (commit de origen en Banana Native, commit nuestro o «descartado» y por qué, medida si la hay).
4. Sección 3: el resumen de `PR14-RESULTADOS.md` y el enlace.
5. Sección 4: tabla V0-V2 y lo que se ve en las capturas.
6. Versión de la AppImage, driver, versión de Mesa, temperatura al empezar.
