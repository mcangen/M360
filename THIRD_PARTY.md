# Software y recursos de terceros

M360 usa la licencia **GPL-3.0** (`LICENSE`), porque adapta diseño y código de ytm-rs. Las partes de Tube360 conservan
su licencia MIT (`LICENSE-Tube360-MIT.txt`).

| Componente | Uso en M360 | Licencia |
|---|---|---|
| [ytm-rs](https://github.com/grapedjuice/ytm-rs), commit `bb29b81` | Diseño, colores, medidas, color de acento y fondo animado, pasados de Rust a C++ (`main.cpp`, `ui.hpp`, `art.hpp`). No se usan su nombre ni su logo | GPL-3.0 (`LICENSE`) |
| Kawarp, de [Better Lyrics](https://github.com/better-lyrics) | Base del fondo animado de ytm-rs | MIT |
| [Tube360](https://github.com/revive360/tube360), commit `d4324c5` | Motor gráfico, red, arranque y sistema de compilación. No se usa su cliente de YouTube | MIT (`LICENSE-Tube360-MIT.txt`) |
| [Lucide](https://lucide.dev) | `client/assets/lucide.ttf`, fuente de iconos | ISC (`LICENSE-lucide.txt`) |
| [Inter](https://rsms.me/inter/), Rasmus Andersson | `client/assets/inter-*.ttf` | SIL OFL 1.1 (`OFL-Inter.txt`) |
| [Noto Sans Arabic 2.012](https://github.com/notofonts/arabic) | `client/assets/noto-sans-arabic-*.ttf` | SIL OFL 1.1 (`OFL-NotoSansArabic.txt`) |
| [FFmpeg 7.1.5](https://ffmpeg.org/releases/ffmpeg-7.1.5.tar.xz) | MP3, AAC y FLAC, enlazado de forma estática. La receta de Tube360 también compila H.264, que M360 no usa | LGPL-2.1 o posterior (`COPYING.LGPLv2.1`) |
| [GNU FriBidi 1.0.16](https://github.com/fribidi/fribidi/releases/tag/v1.0.16) | Texto árabe. El código está en `client/third_party/fribidi/` | LGPL-2.1 o posterior |
| [curl-xenon, a6b70bd](https://github.com/xenosworks/curl-xenon/tree/a6b70bd06820e1c625f47fe0e592e08c5daaa6b4) | HTTP | Licencia de curl |
| [Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8) | TLS | Apache-2.0 o GPL-2.0 o posterior |
| [stb_image y stb_truetype](https://github.com/nothings/stb), Sean Barrett | Imágenes JPEG y PNG, y fuentes | MIT o dominio público |
| [picojson 1.3.0](https://github.com/kazuho/picojson/tree/v1.3.0) | JSON | BSD de 2 cláusulas (aviso en el archivo) |
| [Certificados raíz de Mozilla](https://curl.se/docs/caextract.html) | 22 certificados en `client/src/roots.pem`, sacados del paquete que trae Tube360 | MPL-2.0 |
| [xsdk](https://github.com/xenosworks/xsdk) y [vulkan4xenon](https://github.com/xenosworks/vulkan4xenon) | Compilación y GPU de Xbox 360 | MIT |
| [SDL-xenon](https://github.com/xenosworks/SDL-xenon) | Mando y sonido | zlib |
| X11 misc-fixed 10x20, Markus Kuhn y colaboradores | Pantalla de error de arranque | Dominio público |

Los cambios de FFmpeg para Xenon (`tools/ffmpeg-x360/`) son LGPL-2.1 o posterior, no MIT.

## Servicios

- **[Audius](https://audius.co):** catálogo, portadas y audio. Cada obra pertenece a sus titulares y tiene sus propias
  condiciones. M360 no está afiliado a Audius.
- **[LRCLIB](https://lrclib.net):** letras, que también pertenecen a sus titulares. M360 no está afiliado a LRCLIB.

YouTube Music es una marca de Google LLC. M360 no usa YouTube y no está afiliado a Google, Microsoft, ytm-rs ni Tube360.

## Si distribuyes el XEX

Si solo usas M360 en tu propia consola, no hace falta entregar nada de esto. Si se lo das a otra persona:

1. **GPL-3.0:** entrega también el código fuente completo de esa misma versión, con sus scripts de compilación y los
   avisos de licencia. Quien lo reciba debe conservar los derechos que da esa licencia.
2. **LGPL (FFmpeg y FriBidi):** entrega el código de ambas bibliotecas, con los cambios y la receta de compilación, y lo
   necesario para volver a enlazar la app con una versión modificada. `tools/ffmpeg-x360/relink.sh` viene de Tube360 y
   **no se ha adaptado a M360**.
3. **Avisos:** conserva los archivos de licencia de `dist/M360` y este documento. Añade las licencias de curl, Mbed TLS,
   FriBidi, xsdk, vulkan4xenon y SDL-xenon, y el aviso MIT de Kawarp: no están en esa carpeta.

Esto es un resumen, no asesoría legal. **La carpeta `dist/M360` por sí sola no basta para distribuir la app.**
