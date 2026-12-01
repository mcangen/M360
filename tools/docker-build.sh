#!/usr/bin/env bash
# Se ejecuta dentro del devkit (ver build.ps1). /src es el proyecto y /work un volumen de Linux.
set -euo pipefail
mode=${1:-build}
export JOBS=2 TUBE360_BUILD_ENV=/dev/null
deps=/opt/devkit/.deps/tube360/.work

# Copia las fuentes y borra las que ya no existen, sin tocar lo compilado. rsync no viene en la imagen.
mkdir -p /work/m360
cd /work/m360
rm -rf client/src client/third_party client/shaders client/assets tests tools bench
(cd /src && tar cf - --exclude=.git --exclude=dist --exclude=.work --exclude='client/build*' .) | tar xf -
mkdir -p .work/src
# La imagen ya trae el código de mbedTLS, curl y FFmpeg: no se descarga nada.
for item in mbedtls-3.6.8 mbedtls-3.6.8.tar.bz2 curl-xenon.tar.gz curl-xenon-a6b70bd06820e1c625f47fe0e592e08c5daaa6b4 ffmpeg-7.1.5.tar.xz; do
  [[ -e .work/src/$item ]] || cp -a "$deps/src/$item" .work/src/
done

echo '== PC: pruebas'
cmake -S client -B client/build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build client/build -j"$JOBS"
client/build/m360-test
if [[ $mode == live ]]; then
  export SDL_AUDIO_DRIVER=dummy
  client/build/live-probe api
  client/build/live-probe play 60
  client/build/live-probe seek
  client/build/live-probe end
  exit
fi
[[ $mode != pc ]] || exit 0

echo '== Xbox 360: FFmpeg con MP3'
# La FFmpeg de la imagen no tiene MP3: se compila aquí y solo se repite si cambia la receta.
recipe=$(python3 tools/ffmpeg-x360/source-id.py --cc "$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-gcc")
export FFMPEG_PREFIX=/work/m360/.work/ffmpeg-xbox
if [[ ! -f $FFMPEG_PREFIX/.tube360-source-id || $(cat "$FFMPEG_PREFIX/.tube360-source-id") != "$recipe" ]]; then
  bash tools/build-ffmpeg-x360.sh xbox
fi

echo '== Xbox 360: XEX'
bash tools/build-xbox.sh
out=/src/dist/M360
mkdir -p "$out"
cp client/build-x360/tube360.xex "$out/default.xex"
cp client/assets/*.ttf client/assets/OFL-*.txt client/assets/LICENSE-lucide.txt LICENSE LICENSE-Tube360-MIT.txt THIRD_PARTY.md README.md "$out/"
cp tools/ffmpeg-x360/COPYING.LGPLv2.1 "$out/"
# Solo añade el aviso: la música que ya haya en la carpeta no se toca.
mkdir -p "$out/musica"
cp client/assets/musica.txt "$out/musica/LEEME.txt"
ls -l "$out"
sha256sum "$out/default.xex"
