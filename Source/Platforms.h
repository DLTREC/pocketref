#pragma once
#include <juce_core/juce_core.h>

// Qué le hace cada plataforma a un tema. Las cifras de bitrate ya descuentan que el modelo
// rinde un poco mejor que los codificadores reales (ver tests/CodecTest.cpp).
struct Platform { const char* name; double target; bool boosts; double kbps, lowpass; };

inline constexpr int numPlatforms = 5;
inline const Platform platforms[numPlatforms] = {
    { "Original",    0.0, false,   0,     0 },
    { "Spotify",   -14.0, true,  136, 20000 },      // Ogg/AAC; sube los temas bajos si hay margen de pico
    { "Tidal",     -14.0, false,   0,     0 },      // sin pérdida
    { "YouTube",   -14.0, false, 126, 20000 },
    { "Instagram", -14.0, false, 108, 16000 } };    // valores medidos por terceros: Meta no los publica

inline float platformGainDb (int p, float lufs, float peakDb)
{
    if (p <= 0 || p >= numPlatforms || lufs <= -70.0f) return 0.0f;
    const float g = (float) platforms[p].target - lufs;
    if (g <= 0.0f) return g;
    return platforms[p].boosts ? juce::jmax (0.0f, juce::jmin (g, -1.0f - peakDb)) : 0.0f;
}
