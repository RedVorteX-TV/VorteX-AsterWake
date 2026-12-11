# Pantalla blanca en Ocarina of Time (Odin 3, Linux): investigación

Estado: **resuelto** (causa en el kernel, apaño en el sistema). Última actualización: 2026-12-11.

## Causa (2026-12-11)

El driver de GPU del kernel (msm) manda a swap (zram) búferes de la GPU cuando hay presión de memoria
(`/sys/module/msm/parameters/enable_eviction`, por defecto `Y`). En ArmadaOS (kernel 7.2.6, zram de 10,7 GB,
swappiness 180), al volver de swap la CPU ve páginas nuevas pero la GPU sigue leyendo las viejas: CPU y GPU dejan de ver
lo mismo en la memoria compartida de Asterwake. Pruebas:

- Con `DM_VK_NANSCAN=1` + `DM_VK_RANGE_WATCH`: en una partida blanca la textura 4x4 RGBA32F de exposición
  (valor de reinicio 50000, la leen el tone map y el bloom) la escribe la CPU cada frame (≈0,63 / −4,2) sin ningún fallo
  de página, la GPU no la escribe nunca, y aun así la GPU sigue leyendo 50000 → exposición enorme → todo blanco. En otra
  partida blanca divergió otra textura (4x4 RGBA8), con el mismo patrón. Por eso el fallo es por partida y para siempre.
- Con `echo N > /sys/module/msm/parameters/enable_eviction` (root): **0 de 10** partidas blancas, mismos fps; el mismo día
  sin el cambio, 6 de 9 blancas.
- Encaja con lo anterior: más presión de memoria (expulsiones del host, `DM_VK_IMG_GPU_PSI=1`) = más blancas.

Arreglo (solo mientras corre un juego de Asterwake, los demás juegos no cambian): el ayudante `asterwake-gpumem`
(`linux/tools/`, también en el AppImage) pone `enable_eviction` a `N` al empezar a jugar y devuelve el valor anterior al
salir. Se instala una vez con el botón **Fix the white screen** del lanzador (pide la contraseña con `pkexec`) o con
`sudo sh install-gpumem-helper.sh $USER` (ver linux/README.md).
No depende de Asterwake; es un fallo del kernel/driver (mapas de la GPU que no siguen a la página tras el swap).

Descartado el 11-12: el reescalador SGSR (con FSR también sale blanco) y registrar la copia de vuelta de texturas lineales
como escritura de la GPU (sin efecto). La comparación de `DM_VK_TEX_STATS` de la sesión anterior solo cubría los frames de
la carga (1398-1403), antes del blanco, así que no descartaba nada.

## Historia de la investigación (antes de encontrar la causa)


## El síntoma

En algunas partidas, unos segundos después de cargar una zona exterior (Kokiri Forest), la escena 3D se vuelve blanca y se
queda así toda la partida. El HUD (corazones, minimapa) se ve bien; debajo se adivina la escena, muy sobreexpuesta. Lo blanco
empieza en las zonas claras (cielo, luz) y se va extendiendo. Pasa con cualquier ajuste probado. Hay partidas que salen
perfectas y otras que no, con la misma configuración.

## Cómo se mide

Kit de pruebas en `~/asterwake-test`:

- `idle.sh <nombre> [VAR=valor...]`: carga una copia de la partida guardada (nunca la tuya), entra al juego con pulsaciones
  de A en frames fijos, se queda quieto en Kokiri Forest, hace captura a los 100 s y **se cierra solo** a los 110 s.
- La captura se mide con su brillo medio: **~0,98 = blanca**, **~0,35 = normal**.
- Las partidas que salen en blanco salen así siempre, entera; no hay estados intermedios.

Con `DM_LOG=tex` el log incluye las líneas de la caché de texturas (por defecto, al lanzar con el AppRun, esos grupos de log
están apagados y los logs de partidas blancas y normales son idénticos).

## Resultados

| Configuración | Partidas blancas |
|---|---|
| Antes del arreglo de la memoria (mañana del 10-12) | ~13 de 22 |
| Con el arreglo (`DM_VK_IMG_GPU_PSI=0` por defecto en Linux) | **8 de 29** |
| Forzando el comportamiento viejo (`DM_VK_IMG_GPU_PSI=1`) | 3 de 3 |
| Prueba descartada: subir siempre las escrituras de la CPU a la textura 1x1 | 4 de 6 (peor, revertido) |
| `DM_VK_WB_FOLLOW=0` | 0 de 3 (muestra demasiado pequeña para concluir nada) |

## Lo que se sabe

1. **Perder contenido de la GPU provoca la pantalla blanca.** Con el comportamiento viejo, la presión de memoria al cargar la
   zona (fallos de página al leer de la SD, aunque queden GB libres) hacía que el host expulsara unas 20 texturas que la GPU
   había dibujado (de 240x135, 480x270, 640x360 y 960x540, varias DEPTH32F, y la cadena de bloom), y volvían vacías (ceros).
   El resultado: blanco en 3 de 3. Es el mismo fallo que dejaba negro el menú de pausa; el arreglo del commit `f8df9345`
   (`DM_VK_IMG_GPU_PSI=0` en Linux) lo corrige y baja la pantalla blanca de más o menos la mitad a más o menos una de cada cuatro.
2. **Pero queda otra causa.** Las partidas que aún salen blancas no expulsan nada (no aparece ninguna línea
   `evicted under memory pressure`). Algo más deja una textura con contenido incorrecto al cargar, y como el juego reutiliza
   ese resultado frame a frame (exposición, bloom o niebla temporal), el error se queda toda la partida.

## Lo que se ha descartado

- **Las texturas 1x1 RGBA32F que se copian de vuelta para la CPU** (las únicas texturas lineales que el juego lee en la CPU).
  Se registró su valor frame a frame: la GPU las rellena solo durante unos 12 frames al cargar, copiando otras 1x1 dibujadas
  por la GPU, con valores del tipo `1  1,015  6..19  20` que varían como tiempos de GPU (probablemente el perfilador de carga
  de la resolución dinámica, no la exposición). Tienen los mismos valores en partidas blancas y normales.
- **La comprobación de "páginas compartidas"** (`img_edges_clean`) que a veces ignora lo que escribe la CPU en esas 1x1: hacer
  que no las ignore empeoró el resultado (4 de 6 blancas), así que se revirtió.
- **Pipelines compilados en segundo plano**: en esta configuración no se salta ningún dibujado esperando un pipeline.
- **Sesión anterior**: las texturas que leen las pasadas a pantalla completa tienen las mismas estadísticas en partidas blancas y
  normales (`DM_VK_TEX_STATS`), y `DM_VK_NANSCAN` marca todos los targets R11G11B10F como NaN en ambos casos, así que no las
  distingue.

## Pistas para seguir

- El juego ya tuvo un caso parecido, corregido: el sombreador de la niebla del suelo escribía NaN y "las pasadas siguientes
  lo extendían en una nube blanca" (perfil `fs_nan_zero`, dos sombreadores). Puede haber otro sombreador con el mismo problema
  que solo aparece según el orden o el tiempo de la carga.
- Comparar con `DM_LOG=tex` las texturas nuevas que se crean al cargar en una partida blanca y en una normal, y vigilar con
  `DM_VK_IMG_WATCH=<serial>` las de 240x135 (bloom) y las de exposición.
- Sin probar: si salir de la zona y volver a entrar (otra carga) quita el blanco. Si es así, al menos hay un apaño para jugar.

## Otra cosa vista durante las pruebas

En 2 de unas 95 partidas el juego se cerró nada más arrancar (SIGSEGV dentro de `ld-linux` al cargar el driver de Vulkan),
antes de dibujar nada. No tiene que ver con la pantalla blanca; si pasa, basta con volver a lanzarlo.
