#pragma once
#include <juce_core/juce_core.h>
#include <cmath>

struct ListenRange { const char* name; const char* shortName; const char* hz; const char* tip; double lo, hi; };

inline constexpr int numRanges = 7;
inline const ListenRange listenRanges[numRanges] = {
    { "Todo",         "Todo",       "",               "",                              0,    0 },
    { "Sub",          "Sub",        "20 a 60 Hz",     "En el parlante casi no suena",  20,   60 },
    { "Graves",       "Graves",     "60 a 250 Hz",    "Bombo y cuerpo del bajo",       60,   250 },
    { "Medios bajos", "Med. bajos", "250 a 500 Hz",   "Acá se junta el barro",         250,  500 },
    { "Medios",       "Medios",     "500 Hz a 2 kHz", "Lo que más tira el celu",       500,  2000 },
    { "Presencia",    "Presencia",  "2 a 6 kHz",      "Voz al frente y ataque",        2000, 6000 },
    { "Brillo",       "Brillo",     "6 a 20 kHz",     "Aire, hats y eses",             6000, 20000 } };

// Pasabanda Butterworth de 24 dB/oct por lado. Solo para lo que va al celu.
class RangeFilter
{
public:
    void set (double sr, int range)
    {
        on = range > 0 && range < numRanges;
        for (auto& c : z) for (auto& s : c) s[0] = s[1] = 0.0;
        if (! on) return;
        const auto& r = listenRanges[range];
        const double q[2] = { 0.54119610, 1.30656296 };
        for (int i = 0; i < 2; ++i)
        {
            make (b[i], sr, r.lo, q[i], true);
            make (b[2 + i], sr, juce::jmin (r.hi, sr * 0.45), q[i], false);
        }
    }
    bool active() const { return on; }
    float run (int ch, float x)
    {
        double v = x;
        for (int i = 0; i < 4; ++i)
        {
            const auto& c = b[i]; auto* s = z[ch][i];
            const double y = c[0] * v + s[0];
            s[0] = c[1] * v - c[3] * y + s[1];
            s[1] = c[2] * v - c[4] * y;
            v = y;
        }
        return (float) v;
    }

private:
    static void make (double* c, double sr, double f, double q, bool hp)
    {
        const double w = juce::MathConstants<double>::twoPi * f / sr, cs = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
        const double k = hp ? 1.0 + cs : 1.0 - cs;
        c[0] = c[2] = 0.5 * k / a0; c[1] = (hp ? -k : k) / a0;
        c[3] = -2.0 * cs / a0; c[4] = (1.0 - al) / a0;
    }
    double b[4][5] {}, z[2][4][2] {};
    bool on = false;
};
