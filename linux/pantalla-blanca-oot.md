# Pantalla blanca en Ocarina of Time (Odin 3, Linux): investigación

Estado: **abierto**, menos frecuente que antes. Última actualización: 2026-12-10.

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
