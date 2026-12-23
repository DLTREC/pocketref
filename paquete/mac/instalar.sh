#!/bin/bash
# Instala PocketRef para tu usuario. No pide contraseña.
set -euo pipefail
cd "$(dirname "$0")"
AU="$HOME/Library/Audio/Plug-Ins/Components"; V3="$HOME/Library/Audio/Plug-Ins/VST3"
instalar() {  # nombre, carpeta
  mkdir -p "$2" 2>/dev/null && [ -w "$2" ] && rm -rf "$2/$1" 2>/dev/null && cp -R "$1" "$2/" 2>/dev/null || return 1
  # La app no tiene la firma paga de Apple: esto permite que el DAW la abra.
  xattr -dr com.apple.quarantine "$2/$1" 2>/dev/null || true
}
if instalar PocketRef.component "$AU"; then echo "AU: instalado (Logic y Ableton)."; else echo "AU: la carpeta $AU no deja escribir."; fi
if instalar PocketRef.vst3 "$V3"; then echo "VST3: instalado (FL y Ableton)."; else echo "VST3: la carpeta $V3 no deja escribir."; fi
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "Cerrá y volvé a abrir tu DAW."
