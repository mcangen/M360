<div align="center">

# M360

**Música para tu Xbox 360, con un diseño de escritorio moderno.**

Tu propia música desde USB o disco duro, y música independiente de Audius por internet.
Sin PC encendido, sin cuenta y sin Xbox Live.

![Plataforma](https://img.shields.io/badge/Xbox%20360-RGH%20%7C%20JTAG%20%7C%20BadUpdate-107C10?style=flat-square)
![Versión](https://img.shields.io/badge/versión-0.2.0-f2a33c?style=flat-square)
![Licencia](https://img.shields.io/badge/licencia-GPL--3.0-333?style=flat-square)
![Formatos](https://img.shields.io/badge/formatos-MP3%20%C2%B7%20M4A%20%C2%B7%20FLAC-555?style=flat-square)

![Inicio de M360](docs/capturas/inicio.jpg)

</div>

M360 es un prototipo de app de música para Xbox 360 con RGH, JTAG o BadUpdate. Lleva a C++ y al mando el diseño de
[ytm-rs](https://github.com/grapedjuice/ytm-rs), sobre el motor de [Tube360](https://github.com/revive360/tube360).

Reproduce música de dos sitios:

- **Tu carpeta `musica`**, en el USB o disco duro donde instales M360. Funciona sin internet.
- **[Audius](https://audius.co)**, por internet. Tiene sobre todo artistas independientes, remixes y sesiones: muchas
  canciones comerciales no están. **No usa YouTube Music.**

## Capturas

| | |
|:---:|:---:|
| ![Búsqueda](docs/capturas/buscar.jpg) | ![Página de artista](docs/capturas/artista.jpg) |
| **Búsqueda:** mejor resultado, canciones, artistas y listas | **Artista:** reproducir en orden o en aleatorio |
| ![Reproductor](docs/capturas/reproductor.jpg) | ![Cola](docs/capturas/cola.jpg) |
| **Reproductor:** el fondo se anima con los colores de la portada | **Cola:** lo que viene después, sin salir de la canción |
| ![Mi música](docs/capturas/mi-musica.jpg) | ![Televisor 4:3](docs/capturas/tv-4-3.jpg) |
| **Mi música:** carpetas, álbumes y artistas de tu USB o disco duro | **Televisor 4:3:** la barra lateral se queda en iconos |

<sub>Capturas tomadas en el PC con el mismo código de la consola. Las portadas y los nombres de Audius pertenecen a sus
artistas. "Mi música" muestra tonos y portadas generados para las pruebas.</sub>

> Solo se ha probado en PC. Falta comprobar en una consola real el sonido, la fluidez, el uso de memoria y la lectura de
> USB y disco duro.

## Instalar

1. Compila el proyecto (ver abajo). El resultado queda en `dist/M360`.
2. Copia **toda** la carpeta `dist/M360` a `Hdd1:\Games\M360\` o `Usb0:\Apps\M360\`. `default.xex` necesita las
   fuentes `.ttf` que están a su lado.
3. Revisa la **fecha y la hora** de la consola: si están mal, fallará la conexión segura.
4. Abre `default.xex` desde Aurora, FSD o XeXMenu. El Title ID es `0x584D3336`: puede convivir con K360, T360 y Tube360.

## Tu música

Copia canciones o carpetas en **`musica`**, junto a `default.xex`. Si no existe, la app la crea al abrirse. Por ejemplo:

```text
M360\
  default.xex
  musica\
    Canción suelta.mp3
    Rock\
      Un disco\
        01 - Primera.flac
        cover.jpg
```

En la app, abre **Biblioteca > Mi música**. Verás **carpetas, álbumes, artistas y todas las canciones**. Una carpeta
incluye también lo que hay en sus subcarpetas. Si cambias archivos con la app abierta, elige otra vez **Biblioteca** en
la barra lateral para actualizar.

- **Formatos:** MP3, M4A (AAC) y FLAC. No admite WAV, WMA, OGG, OPUS, ALAC ni archivos protegidos, como las descargas de
  Spotify, Deezer o Apple Music.
- **Datos:** usa las etiquetas del archivo. Si no tiene título, usa el nombre: entiende `Artista - Título.mp3` y
  `01 - Título.mp3`.
- **Portadas:** usa la incluida en la canción; las canciones de un mismo álbum y carpeta comparten una. Si no hay, busca
  `cover`, `folder`, `front` o `portada` (`.jpg`, `.jpeg` o `.png`) en la misma carpeta. Máximo 2048×2048 y 8 MB.
- **Límites:** 2.000 canciones, 20.000 archivos y carpetas, 7 niveles de subcarpetas y menos de 2 GB por archivo. Encima
  de la lista se ve cuántos elementos se omitieron y si se alcanzó un límite.
- **Nombres:** la ruta desde `musica` admite hasta 240 caracteres, y los que tienen acentos ocupan dos. En el **disco
  interno (FATX), cada nombre admite hasta 42 caracteres**, contando la extensión. Con los nombres largos, es más fácil
  usar un USB en FAT32. Falta comprobar en la consola los nombres con acentos: si una canción no aparece, quítaselos al
  archivo. Los de las etiquetas no afectan.
- **Índice:** la primera lectura puede tardar. Después, `m360-musica.json` permite abrir solo los archivos nuevos o
  modificados. Se puede borrar y se vuelve a crear.

M360 solo lee los archivos de `musica`: no los modifica ni los borra, y no los envía por internet. Si mueves una canción
o le cambias el nombre, su "me gusta" anterior deja de funcionar.

## Controles

| Botón | En las pantallas | En el reproductor completo |
|---|---|---|
| Cruceta o stick izquierdo | Moverse | Izquierda y derecha: elegir control. Arriba y abajo: volumen |
| A | Abrir o reproducir. En la canción que suena, abre el reproductor | Usar el control elegido |
| B | Volver. En Inicio, Explorar y Biblioteca, ir a la barra lateral | Cerrar |
| X | Pausar o seguir | Pausar o seguir |
| Y | Abrir la cola | Abrir la cola |
| LB / RB | Canción anterior / siguiente | Canción anterior / siguiente |
| LT / RT | Retroceder / avanzar 10 s | Retroceder / avanzar 10 s |
| Back | Guardar o quitar de "me gusta" la canción que suena | Igual |
| Start | Abrir el reproductor completo | Cerrar |

- **Buscar:** sube hasta el buscador y pulsa A. En el teclado, A escribe, X borra, Y pone un espacio, Start busca y B
  cierra.
- **Anterior:** si han sonado más de 3 s, LB vuelve al principio de la canción.
- **Actualizar:** elige otra vez la misma sección en la barra lateral.
- **Salir:** última opción de la barra lateral.

## Qué incluye

- **Inicio:** selección rápida, listas del momento, música latina, artistas emergentes y filtros por género.
- **Explorar:** siete géneros.
- **Buscar:** mejor resultado, canciones, artistas y listas.
- **Biblioteca:** tu música, hasta 200 "me gusta" y las últimas 40 canciones que sonaron, guardados en la consola. Los
  "me gusta" y recientes pueden mezclar tu música con Audius.
- **Listas y artistas:** reproducir en orden o en aleatorio. Pide hasta 60 canciones por lista y 40 por artista.
- **Cola:** aleatorio, repetir todo o repetir una canción.
- **Letras** sincronizadas por línea cuando existen. Solo aparecen si coinciden el título, el artista y la duración (con
  hasta 3 s de diferencia). Las de Audius casi nunca tienen. En tu música dependen de las
  etiquetas. Buscarlas necesita internet.
- **Fondo animado** y color de acento sacados de la portada, con cambio gradual.
- **Cortes de red (Audius):** tiene unos 6 s de audio en reserva y hace hasta 2 reintentos desde donde se quedó. Si una canción
  no está disponible, prueba la siguiente, hasta 3 veces. Sin red, no recorre la cola.

Los datos se guardan en `m360-data.json`, junto al XEX. **Para actualizar, copia la carpeta nueva sobre la anterior**, sin
borrarla, y conservarás los datos y tu música. Si el archivo se daña, la app lo guarda como `m360-data.json.bad` (solo la última copia) y empieza con
uno nuevo.

## Diferencias con ytm-rs

- **Audio:** no usa YouTube. En una prueba con un cliente anónimo, YouTube pidió confirmar que no era un bot. M360 no
  intenta superar esa comprobación y no incluye el método de Tube360 para obtener el audio.
- **Fondo:** usa el mismo ruido que ytm-rs, pero lo calcula en una malla de 16×9 en vez de en cada píxel, y la GPU
  interpola entre los puntos. La portada se desenfoca una sola vez. La idea es que sea más ligero para la consola.
- **Barra lateral:** muestra los botones del mando en lugar del inicio de sesión. "Salir" ocupa el lugar de Ajustes. En
  un televisor 4:3 solo muestra iconos.
- **Marca:** tiene nombre, logo y color inicial propios.
- **No incluye** cuentas, temas, escuchar en grupo, letras palabra por palabra, traducciones, descargas, radios ni
  videos.

## Límites

- La búsqueda solo busca en Audius, no en tu música.
- Tu música solo se lee de la carpeta `musica` que está junto al XEX, no de otras unidades.
- De Audius, solo ofrece canciones que permite escuchar sin cuenta ni pago.
- La fuente tiene letras latinas y árabes. No se ven las cirílicas, griegas, chinas, japonesas ni coreanas, ni los
  emojis: **un título escrito solo con ellas queda en blanco**.
- Solo muestra portadas JPEG o PNG. Si un servidor no responde en 5 s, prueba hasta dos copias: la portada puede tardar
  o quedar con el icono de una nota. Los "me gusta" y recientes no guardan la dirección de esas copias.
- La música depende de Audius y las letras de LRCLIB. Pueden cambiar o dejar de funcionar. **Revisa sus condiciones
  antes de publicar la app.**
- Si falla, guarda los `.log` de la carpeta **antes de volver a abrirla**. M360 no envía reportes ni busca
  actualizaciones.

## Privacidad

- **Audius y los servidores que usa** reciben tu IP y lo que pides: búsquedas, portadas y canciones. Las portadas y el
  audio pueden venir de servidores de terceros.
- **LRCLIB** recibe tu IP, además del título y el artista de cada canción que se empieza a cargar, **también los de tu
  música**. Si falta el artista, no se envía nada.
- M360 no tiene cuentas, cookies ni estadísticas propias. Solo acepta direcciones HTTPS con certificado válido y nombre
  público, y comprueba cada redirección.

## Compilar

Con Docker Desktop abierto:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Para probar desde el PC las consultas a Audius y LRCLIB y canciones reales (no genera el XEX):

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Live
```

La imagen (`.github/devkit-image.txt`) ocupa 4,78 GB y es la misma de K360 y T360. El volumen de Docker `m360-build`
guarda la compilación y se puede borrar. La imagen ya trae el código de FFmpeg, curl y Mbed TLS.

- `client/src/music.hpp`: fuente de música. Es la única parte que conoce Audius, junto con los textos de error
- `client/src/local.hpp`: carpeta `musica`, etiquetas, portadas e índice
- `client/src/audio.hpp`: reproductor de MP3, AAC y FLAC
- `client/src/lyrics.hpp`, `queue.hpp` y `store.hpp`: letras, cola y datos guardados
- `client/src/art.hpp`: color de acento y fondo
- `client/src/loader.hpp`: trabajo en segundo plano y caché de portadas
- `client/src/ui.hpp` y `main.cpp`: interfaz
- `tests/m360_test.cpp` (sin red) y `tests/live_probe.cpp` (con red)

Para probar la interfaz en el PC sin mando, `XT_KEYS` pulsa botones y `XT_SHOT` guarda capturas. Los detalles están en
`run()`, en `main.cpp`.

## Licencia

**GPL-3.0** (`LICENSE`), porque adapta diseño y código de ytm-rs. Las partes de Tube360 conservan su licencia MIT. El
fondo se basa en Kawarp, de Better Lyrics. `THIRD_PARTY.md` tiene la lista completa y **lo que debes entregar si
compartes el XEX**.
