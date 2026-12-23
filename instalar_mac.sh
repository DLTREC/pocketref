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
# Cada formato va por separado: si una carpeta no deja escribir, el otro se instala igual.
instalar() {  # origen, carpeta, nombre
  if mkdir -p "$2" 2>/dev/null && [ -w "$2" ] && rm -rf "$2/$3" 2>/dev/null && cp -R "$1" "$2/" 2>/dev/null \
     && codesign --force --deep -s - "$2/$3" 2>/dev/null; then return 0; fi
  return 1
}
if instalar "$ART/AU/PocketRef.component" "$AU" PocketRef.component; then OK_AU=1; else OK_AU=0; fi
if instalar "$ART/VST3/PocketRef.vst3" "$V3" PocketRef.vst3; then OK_V3=1; else OK_V3=0; fi
echo
if [ "$OK_V3" = 1 ]; then echo "VST3: instalado."
else echo "VST3: tu carpeta $V3 no deja escribir, así que lo salteé. Logic y Ableton usan la versión AU."; fi
if [ "$OK_AU" = 0 ]; then echo "AU: no se pudo copiar a $AU. Mandale a Claude este mensaje."; exit 1; fi
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 2
echo "Validando la versión AU con la herramienta de Apple…"
if auval -v aufx Pkrf Dltr > "$WORK/auval.txt" 2>&1; then echo "LISTO: instalado y validado. Reabrí tu DAW."
else tail -15 "$WORK/auval.txt"; echo "Se instaló, pero la validación de Apple falló. Mandale a Claude las líneas de arriba."; fi
