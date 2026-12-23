#!/bin/bash
# Instala PocketRef para tu usuario. No pide contraseña.
set -euo pipefail
cd "$(dirname "$0")"
AU="$HOME/Library/Audio/Plug-Ins/Components"; V3="$HOME/Library/Audio/Plug-Ins/VST3"
mkdir -p "$AU" "$V3"
rm -rf "$AU/PocketRef.component" "$V3/PocketRef.vst3"
cp -R PocketRef.component "$AU/"
cp -R PocketRef.vst3 "$V3/"
# La app no tiene la firma paga de Apple: esto permite que el DAW la abra.
xattr -dr com.apple.quarantine "$AU/PocketRef.component" "$V3/PocketRef.vst3" 2>/dev/null || true
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "Listo. Cerrá y volvé a abrir tu DAW."
