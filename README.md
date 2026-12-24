# PocketRef 0.4 (prototipo)

Escuchá tu mezcla en el celu desde el DAW y comparala con una referencia al mismo nivel.

## Instalar en Mac
1. Descomprimí la carpeta.
2. Abrí Terminal, escribí `bash ` (con el espacio), arrastrá `instalar_mac.sh` a la ventana y dale Enter.
3. Reabrí Logic o Ableton.

En Windows todavía no hay instalador. `.github/workflows/build.yml` compila las dos versiones si el proyecto se sube a GitHub.

## Usar
1. Poné PocketRef último en el master.
2. Escaneá el QR. La compu y el celu tienen que estar en el mismo Wi-Fi.
3. Tocá **Escuchar** y dale play a tu mezcla.
4. Cargá una referencia en el plugin y alterná entre **Tu mezcla** y **Referencia**.

Si no conecta: permití conexiones entrantes para el DAW en el firewall, probá **Otra red** y evitá las redes de invitados.

## Cómo suena en
Aplica dos cosas a lo que va al celu: el volumen de cada plataforma y una compresión equivalente.

| Plataforma | Volumen | Compresión |
|---|---|---|
| Spotify | -14 LUFS. Sube los temas bajos si hay margen de pico | Media |
| Tidal | -14 LUFS, solo baja | Ninguna |
| YouTube | -14 LUFS, solo baja | Media |
| Instagram | Cerca de -14 LUFS, solo baja | La más fuerte, con corte cerca de 16 kHz |

Es una aproximación. La compresión es un modelo propio, comparado con codificadores AAC, Vorbis y Opus reales. Instagram no publica sus valores: se usan mediciones de terceros. El volumen se calcula con todo lo que sonó: tocá el número de LUFS para medir de nuevo.

## Medidores
- **Diferencia:** qué te sobra y qué te falta contra la referencia. Cada bloque son 1,5 dB. Compara color, no volumen.
- **Espectro:** tu mezcla en bloques y la referencia en rayitas.
- **El mensaje** marca la diferencia más grande, promediando los últimos segundos. Es una guía, no una nota.

## Escuchar solo
Sub 20-60, Graves 60-250, Medios bajos 250-500, Medios 500-2k, Presencia 2k-6k y Brillo 6k-20k Hz, con filtros de 24 dB/oct.

## Notas
El minuto se fija cuando empezás a escribir. Las notas se guardan con la sesión del DAW y se ven en el plugin y en el celu.

## Detalles
- Nada de esto toca tus monitores ni el bounce: plataforma, rango y mono afectan solo a lo que va al celu.
- **Mutear monitores** se desactiva si no hay un celu conectado y no afecta el bounce offline. Sacalo antes de un bounce en tiempo real.
- El audio viaja sin cifrar por tu red local. El link lleva una clave que cambia cada vez que se abre el plugin.
- El celu tiene que quedar con la pantalla prendida y PocketRef al frente.

## Licencias
Usa JUCE 8 (AGPLv3 o licencia comercial de JUCE) y QR Code generator de Project Nayuki (MIT). Tipografías Jersey 15 y Rubik (OFL).
Antes de distribuirlo con código cerrado hay que cumplir la licencia comercial de JUCE.
