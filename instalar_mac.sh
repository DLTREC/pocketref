#!/bin/bash
# Compila PocketRef en esta Mac y lo instala solo para tu usuario.
set -euo pipefail
cd "$(dirname "$0")"
if ! xcode-select -p >/dev/null 2>&1; then
  echo "Faltan las herramientas de Apple. Aceptá la ventana que se abre y, cuando termine, corré esto de nuevo."
  xcode-select --install || true
  exit 1
fi
WORK="$HOME/Library/Caches/PocketRefBuild"
mkdir -p "$WORK"
if ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; then
  echo "Preparando CMake y Ninja en una carpeta aparte…"
  python3 -m venv "$WORK/venv"
  "$WORK/venv/bin/pip" install -q --upgrade pip cmake ninja
  export PATH="$WORK/venv/bin:$PATH"
fi
echo "Compilando. La primera vez tarda unos minutos."
cmake -S . -B "$WORK/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/build" --target PocketRef_AU PocketRef_VST3
ART="$WORK/build/PocketRef_artefacts/Release"
AU="$HOME/Library/Audio/Plug-Ins/Components"; V3="$HOME/Library/Audio/Plug-Ins/VST3"
mkdir -p "$AU" "$V3"
rm -rf "$AU/PocketRef.component" "$V3/PocketRef.vst3"
cp -R "$ART/AU/PocketRef.component" "$AU/"
cp -R "$ART/VST3/PocketRef.vst3" "$V3/"
codesign --force --deep -s - "$AU/PocketRef.component" "$V3/PocketRef.vst3"
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "Validando para Logic…"
if auval -v aufx Pkrf Dltr > "$WORK/auval.txt" 2>&1; then echo "LISTO: instalado y validado. Reabrí tu DAW."
else echo "Se instaló, pero la validación de Apple falló. Mandale a Claude este archivo: $WORK/auval.txt"; fi
