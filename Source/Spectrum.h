#pragma once
#include <juce_dsp/juce_dsp.h>
#include <vector>

// Potencia L+R por bin. Con ventana Hann, la suma de bins da el valor cuadrático medio.
class SpectrumCalc
{
public:
    static constexpr int order = 13, size = 1 << order, bins = size / 2 + 1, bars = 44;
    using Power = std::vector<double>;

    SpectrumCalc() : fft (order), in ((size_t) size), out ((size_t) size), win ((size_t) size)
    {
        double s = 0;
        for (int i = 0; i < size; ++i)
        {
            win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / size));
            s += (double) win[(size_t) i] * win[(size_t) i];
        }
        norm = 1.0 / (s * size);
    }

    template <typename Get> void run (Get&& get, Power& p)
    {
        for (int i = 0; i < size; ++i)
        {
            float l, r; get (i, l, r);
            in[(size_t) i] = { l * win[(size_t) i], r * win[(size_t) i] };   // una sola FFT para los dos canales
        }
        fft.perform (in.data(), out.data(), false);
        p.resize ((size_t) bins);
        for (int k = 0; k < bins; ++k)
        {
            double v = std::norm (out[(size_t) k]);
            if (k > 0 && k < size / 2) v += std::norm (out[(size_t) (size - k)]);
            p[(size_t) k] = v * norm;
        }
    }

    // Potencia entre dos frecuencias, repartiendo los bins que quedan cortados.
    static double band (const Power& p, double sr, double lo, double hi)
    {
        const double w = sr / size;
        double sum = 0;
        for (int k = juce::jmax (0, (int) (lo / w - 0.5)); k < bins; ++k)
        {
            const double a = (k - 0.5) * w, b = (k + 0.5) * w;
            if (a >= hi) break;
            sum += p[(size_t) k] * juce::jmax (0.0, juce::jmin (b, hi) - juce::jmax (a, lo)) / w;
        }
        return sum;
    }
    static float db (double p) { return (float) (10.0 * std::log10 (p + 1.0e-12)); }
    static double barHz (int i) { return 20.0 * std::pow (1000.0, (double) i / bars); }

private:
    juce::dsp::FFT fft;
    std::vector<juce::dsp::Complex<float>> in, out;
    std::vector<float> win;
    double norm = 1;
};
