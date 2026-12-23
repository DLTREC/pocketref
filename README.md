# PocketRef 0.3 (prototipo)

Escuchá tu mezcla en el celu desde el DAW y comparala con una referencia al mismo nivel.

## Instalar en Mac
1. Descomprimí la carpeta.
2. Abrí Terminal, escribí `bash ` (con el espacio), arrastrá `instalar_mac.sh` a la ventana y dale Enter.
3. Reabrí Logic o Ableton.

En Windows todavía no hay instalador. `.github/workflows/build.yml` compila las dos versiones si el proyecto se sube a GitHub.

## Usar
1. Poné PocketRef último en el master.
2. Escaneá el QR. La compu y el celu tienen que estar en el mismo Wi-Fi.
3. Tocá **Escuchar**.
4. Cargá una referencia en el plugin y tocá la pantalla para pasar de MIX a REF.

Si no conecta: permití conexiones entrantes para el DAW en el firewall, probá **Otra red** y evitá las redes de invitados.

## Notas
- Tocá a un integrante de la banda para anotar Bajo, Voz o Brillo. **Escribir una nota** abre una nota libre.
- En el plugin, escribí en el campo de Notas y dale Enter.
- El minuto se fija cuando empezás a escribir. Las notas se guardan con la sesión del DAW.
- Tocá una nota para tildarla como resuelta. **Copiar notas** las deja listas para pegar.

## La banda
Compara tu mezcla con la REF, siempre contra los medios (500 Hz a 2 kHz), promediando los últimos segundos.
- **Bafi**: graves que un celu llega a reproducir (100 a 300 Hz).
- **Mica**: presencia (2 a 6 kHz). Mide la mezcla entera, no la voz separada.
- **Auri**: brillo (6 a 16 kHz).

Sin REF usa un balance general, más tolerante. Es una guía, no una nota.

## Rangos
Sub 20-60, Graves 60-250, Medios bajos 250-500, Medios 500-2k, Presencia 2k-6k y Brillo 6k-20k Hz, con filtros de 24 dB/oct. Afectan solo a lo que va al celu, en MIX y en REF.

## Detalles
- La REF se ajusta al loudness de los últimos 30 s de tu mezcla (BS.1770). Nunca se sube por encima de -1 dBFS.
- La REF suena solo en el celu. Los monitores siguen con tu mezcla, salvo que los mutees.
- **Mutear monitores** se desactiva si no hay un celu conectado y no afecta el bounce offline. Sacalo antes de un bounce en tiempo real.
- El audio viaja sin comprimir y sin cifrar por tu red local. El link lleva una clave que cambia cada vez que se abre el plugin.
- El celu tiene que quedar con la pantalla prendida y PocketRef al frente.

## Licencias
Usa JUCE 8 (AGPLv3 o licencia comercial de JUCE) y QR Code generator de Project Nayuki (MIT). Tipografías Jersey 15 y Rubik (OFL).
Antes de distribuirlo con código cerrado hay que cumplir la licencia comercial de JUCE.
