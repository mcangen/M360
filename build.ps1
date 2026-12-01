# Compila M360 dentro de la imagen oficial del devkit. Necesita Docker Desktop abierto.
#   .\build.ps1        prueba sin red + XEX, y deja lista la carpeta dist\M360
#   .\build.ps1 -Live  prueba Audius, LRCLIB y canciones reales; no genera el XEX
param([switch]$Live)
$ErrorActionPreference = 'Stop'
$image = (Get-Content "$PSScriptRoot\.github\devkit-image.txt" -Raw).Trim()
$mode = if ($Live) { 'live' } else { 'build' }
# El volumen guarda la compilacion dentro de Linux: es mucho mas rapido que una carpeta de Windows.
docker run --rm --memory 4g --cpus 2 -v "${PSScriptRoot}:/src" -v m360-build:/work $image bash /src/tools/docker-build.sh $mode
if ($LASTEXITCODE -ne 0) { throw "La compilacion fallo (codigo $LASTEXITCODE)" }
