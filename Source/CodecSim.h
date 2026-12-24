#pragma once
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

// Pérdida de un codificador por transformada (familia AAC / Vorbis), sin generar el archivo:
// MDCT con bloques largos y cortos, enmascaramiento, M/S y cuantización ajustada al bitrate.
// Entra y sale de a 1024 frames. No va en el hilo de audio.
class CodecSim
{
public:
    static constexpr int N = 1024, S = 128, delay = 2 * N;

    CodecSim() : fftL (11), fftS (8)
    {
        for (int i = 0; i < 2 * N; ++i) winL[(size_t) i] = (float) std::sin (pi * (i + 0.5) / (2 * N));
        for (int i = 0; i < 2 * S; ++i) winS[(size_t) i] = (float) std::sin (pi * (i + 0.5) / (2 * S));
        for (int q = 0; q < (int) bitsFor.size(); ++q) bitsFor[(size_t) q] = q == 0 ? 0.28f : 2.35f + 1.75f * std::log2 ((float) q);
        reset();
    }

    void set (double sampleRate, double kbps, double lowpassHz)
    {
        if (sampleRate == sr && kbps == rate && lowpassHz == cut) return;
        sr = sampleRate; rate = kbps; cut = lowpassHz;
        frameBits = kbps * 1000.0 * N / sr;
        reservoirMax = frameBits * 1.0;
        setup (longB, N, longEdges, (int) std::size (longEdges) - 1);
        setup (shortB, S, shortEdges, (int) std::size (shortEdges) - 1);
        reset();
    }

    void reset()
    {
        for (auto& c : ch) { std::fill (c.hist.begin(), c.hist.end(), 0.0f); std::fill (c.over.begin(), c.over.end(), 0.0f); c.prevThr.fill (1.0e30); c.env = 1.0e-9; }
        reservoir = 0; global = 1.0; shape = Long; nextTransient = false;
    }

    // in/out: L y R de N muestras. La salida corresponde a la entrada de hace `delay` muestras.
    void process (const float* const* in, float* const* out)
    {
        for (size_t c = 0; c < 2; ++c)
        {
            auto& h = ch[c].hist;                          // 3N: ventana actual (2N) + adelanto (N)
            std::copy (h.begin() + N, h.end(), h.begin());
            std::copy (in[c], in[c] + N, h.begin() + 2 * N);
        }
        // Un ataque en el bloque que viene obliga a pasar a bloques cortos, como en AAC.
        const bool soon = transient();
        Shape next = Long;
        if (shape == Start || (shape == Short && nextTransient)) next = Short;
        else if (shape == Short) next = Stop;
        if (nextTransient && next != Short) next = Short;
        if (next != Short && soon) next = next == Stop ? Short : Start;
        shape = next; nextTransient = soon;

        const bool isShort = shape == Short;
        const int blocks = isShort ? 8 : 1, n = isShort ? S : N;
        auto& B = isShort ? shortB : longB;
        for (size_t c = 0; c < 2; ++c) analyse (ch[c]);

        quantise (B, blocks, n);

        for (size_t c = 0; c < 2; ++c) synthesise (ch[c], out[c]);
    }

private:
    static constexpr double pi = 3.14159265358979323846;
    enum Shape { Long, Start, Short, Stop };
    struct Bands { std::vector<int> edge; std::vector<double> bark, quiet; int count = 0, top = 0; };
    struct Channel
    {
        std::vector<float> hist = std::vector<float> (3 * N), over = std::vector<float> (2 * N), coef = std::vector<float> (N);
        std::array<double, 64> prevThr {};
        double env = 1.0e-9;
    };

    static constexpr int longEdges[] = { 0,4,8,12,16,20,24,28,32,36,40,48,56,64,72,80,88,96,108,120,132,144,160,176,196,216,240,264,292,320,352,384,416,448,480,512,544,576,608,640,672,704,736,768,800,832,864,896,928,1024 };
    static constexpr int shortEdges[] = { 0,4,8,12,16,20,28,36,44,56,68,80,96,112,128 };

    void setup (Bands& b, int n, const int* e, int count)
    {
        b.edge.assign (e, e + count + 1); b.count = count; b.bark.clear(); b.quiet.clear();
        b.top = juce::jlimit (4, n, (int) std::lround (cut / (sr * 0.5) * n));
        for (int i = 0; i < count; ++i)
        {
            const double f = juce::jmax (20.0, 0.5 * (e[i] + e[i + 1]) / n * sr * 0.5), k = f / 1000.0;
            b.bark.push_back (13.0 * std::atan (0.00076 * f) + 3.5 * std::atan (f * f / 7500.0 / 7500.0));
            const double db = 3.64 * std::pow (k, -0.8) - 6.5 * std::exp (-0.6 * (k - 3.3) * (k - 3.3)) + 1.0e-3 * std::pow (k, 4.0);
            // Umbral en silencio, tomando 0 dBFS como 96 dB SPL; en potencia MDCT por coeficiente.
            b.quiet.push_back (std::pow (10.0, (juce::jmin (db, 60.0) - 104.0) / 10.0) * n * 0.5);
        }
    }

    bool transient()
    {
        bool hit = false;
        for (auto& c : ch)
        {
            float z = c.hist[2 * N - 1];
            for (int k = 0; k < 8; ++k)
            {
                double e = 1.0e-9;
                for (int i = 0; i < S; ++i) { const float x = c.hist[(size_t) (2 * N + k * S + i)]; const float d = x - 0.95f * z; z = x; e += (double) d * d; }
                if (e > 10.0 * c.env && e > 1.0e-4) hit = true;
                c.env = juce::jmax (e, c.env * 0.6 + e * 0.4);
            }
        }
        return hit;
    }

    float window (int i) const
    {
        const int flat = (N - S) / 2;
        if (i < N)
        {
            if (shape != Stop) return winL[(size_t) i];
            return i < flat ? 0.0f : i < flat + S ? winS[(size_t) (i - flat)] : 1.0f;
        }
        const int j = i - N;
        if (shape != Start) return winL[(size_t) i];
        return j < flat ? 1.0f : j < flat + S ? winS[(size_t) (S + j - flat)] : 0.0f;
    }

    void mdct (juce::dsp::FFT& f, int n, const float* x, float* X)
    {
        const double n0 = 0.5 + n * 0.5;
        for (int i = 0; i < 2 * n; ++i) a[(size_t) i] = std::polar ((float) x[i], (float) (-pi * i / (2 * n)));
        f.perform (a.data(), b.data(), false);
        for (int k = 0; k < n; ++k) X[k] = (b[(size_t) k] * std::polar (1.0f, (float) (-pi * n0 * (k + 0.5) / n))).real();
    }
    void imdct (juce::dsp::FFT& f, int n, const float* X, float* y)
    {
        const double n0 = 0.5 + n * 0.5;
        for (int k = 0; k < n; ++k) a[(size_t) k] = std::polar ((float) X[k], (float) (-pi * n0 * k / n));
        std::fill (a.begin() + n, a.begin() + 2 * n, std::complex<float>());
        f.perform (a.data(), b.data(), false);
        for (int i = 0; i < 2 * n; ++i) y[i] = (b[(size_t) i] * std::polar (1.0f, (float) (-pi * (i + n0) / (2 * n)))).real() * 2.0f / (float) n;
    }

    void analyse (Channel& c)
    {
        if (shape == Short)
            for (int k = 0; k < 8; ++k)
            {
                const int at = (N - S) / 2 + k * S;
                for (int i = 0; i < 2 * S; ++i) t[(size_t) i] = c.hist[(size_t) (at + i)] * winS[(size_t) i];
                mdct (fftS, S, t.data(), c.coef.data() + k * S);
            }
        else
        {
            for (int i = 0; i < 2 * N; ++i) t[(size_t) i] = c.hist[(size_t) i] * window (i);
            mdct (fftL, N, t.data(), c.coef.data());
        }
    }

    void synthesise (Channel& c, float* out)
    {
        std::copy (c.over.begin() + N, c.over.end(), c.over.begin());
        std::fill (c.over.begin() + N, c.over.end(), 0.0f);
        if (shape == Short)
            for (int k = 0; k < 8; ++k)
            {
                const int at = (N - S) / 2 + k * S;
                imdct (fftS, S, c.coef.data() + k * S, t.data());
                for (int i = 0; i < 2 * S; ++i) c.over[(size_t) (at + i)] += t[(size_t) i] * winS[(size_t) i];
            }
        else
        {
            imdct (fftL, N, c.coef.data(), t.data());
            for (int i = 0; i < 2 * N; ++i) c.over[(size_t) i] += t[(size_t) i] * window (i);
        }
        std::copy (c.over.begin(), c.over.begin() + N, out);
    }

    struct Unit { float* x; int n; double thr, energy, peak; };

    // Cuantiza una banda (ley de potencia 3/4). Devuelve bits; escribe el resultado si `write`.
    double band (const Unit& u, double allowed, bool write)
    {
        if (u.energy <= allowed || u.peak < 1.0e-9) { if (write) std::fill (u.x, u.x + u.n, 0.0f); return 0.3; }
        // Paso que deja el ruido en lo permitido: ruido ~ paso^2 / 12, corregido por la ley 3/4.
        const double per = allowed / u.n, rms = std::sqrt (u.energy / u.n);
        double step = std::pow (12.0 * per / (16.0 / 9.0 * std::sqrt (rms)), 2.0 / 3.0);
        double bits = 0;
        for (int tries = 0; tries < 12; ++tries)
        {
            const double inv = 1.0 / step; double noise = 0; bits = 3.0;
            for (int i = 0; i < u.n; ++i)
            {
                const double m = std::abs ((double) u.x[i]) * inv;
                const int q = juce::jmin (8191, (int) (std::sqrt (m * std::sqrt (m)) + 0.4054));
                const double y = q * std::cbrt ((double) q) * step, d = std::abs ((double) u.x[i]) - y;
                noise += d * d; bits += q < 1024 ? bitsFor[(size_t) q] : 2.35 + 1.75 * std::log2 ((double) q);
                if (write) tmp[(size_t) i] = (float) (u.x[i] < 0 ? -y : y);
            }
            if (noise <= allowed * 1.15) break;
            step *= juce::jlimit (0.5, 0.95, std::sqrt (allowed / noise));
        }
        if (write) std::copy (tmp.begin(), tmp.begin() + u.n, u.x);
        return bits;
    }

    void quantise (Bands& B, int blocks, int n)
    {
        units.clear();
        const bool isShort = blocks > 1;
        for (int k = 0; k < blocks; ++k)
        {
            float* L = ch[0].coef.data() + k * n; float* R = ch[1].coef.data() + k * n;
            for (int c = 0; c < 2; ++c) std::fill ((c ? R : L) + B.top, (c ? R : L) + n, 0.0f);

            std::array<std::array<double, 64>, 2> thr {};
            for (int c = 0; c < 2; ++c)
            {
                const float* X = c ? R : L;
                std::array<double, 64> e {}, off {};
                for (int i = 0; i < B.count; ++i)
                {
                    double s = 1.0e-12, lg = 0; const int w = B.edge[(size_t) i + 1] - B.edge[(size_t) i];
                    for (int j = B.edge[(size_t) i]; j < B.edge[(size_t) i + 1]; ++j) { const double p = (double) X[j] * X[j] + 1.0e-12; s += p; lg += std::log (p); }
                    e[(size_t) i] = s;
                    const double flat = juce::jlimit (0.0, 1.0, std::exp (lg / w) / (s / w) / 0.45);     // 1 = ruido, 0 = tono
                    // Los codificadores reales cuidan más los graves y sueltan los agudos.
                    const double z = B.bark[(size_t) i];
                    const double tilt = z < 7 ? 9.0 : z < 13 ? 9.0 * (13.0 - z) / 6.0 : z < 16 ? 0.0 : juce::jmax (-7.0, -2.3 * (z - 16.0));
                    off[(size_t) i] = 18.0 - 7.0 * flat + tilt;
                }
                for (int i = 0; i < B.count; ++i)
                {
                    double s = 0;
                    for (int j = 0; j < B.count; ++j)
                    {
                        const double d = B.bark[(size_t) i] - B.bark[(size_t) j];
                        if (d > 8 || d < -3) continue;
                        s += e[(size_t) j] * std::pow (10.0, -(d >= 0 ? 12.0 * d : -27.0 * d) / 10.0 - off[(size_t) j] / 10.0);
                    }
                    const int w = B.edge[(size_t) i + 1] - B.edge[(size_t) i];
                    double v = juce::jmin (s, e[(size_t) i] * 0.5);
                    if (! isShort) { const double was = ch[(size_t) c].prevThr[(size_t) i]; ch[(size_t) c].prevThr[(size_t) i] = v; v = juce::jmin (v, was * 2.5); }   // control de pre-eco
                    thr[(size_t) c][(size_t) i] = juce::jmax (v, B.quiet[(size_t) i] * w);
                }
            }
            for (int i = 0; i < B.count; ++i)
            {
                const int a0 = B.edge[(size_t) i], w = juce::jmin (B.edge[(size_t) i + 1], B.top) - a0;
                if (w <= 0) break;
                double el = 1.0e-12, er = 1.0e-12, em = 1.0e-12, es = 1.0e-12;
                for (int j = a0; j < a0 + w; ++j) { const double l = L[j], r = R[j]; el += l * l; er += r * r; em += 0.5 * (l + r) * (l + r); es += 0.5 * (l - r) * (l - r); }
                const double tl = thr[0][(size_t) i], tr = thr[1][(size_t) i];
                const bool ms = em * es < el * er * 0.7;
                if (ms) for (int j = a0; j < a0 + w; ++j) { const float l = L[j], r = R[j]; L[j] = (l + r) * 0.70710678f; R[j] = (l - r) * 0.70710678f; }
                const double t2 = juce::jmin (tl, tr);
                for (int c = 0; c < 2; ++c)
                {
                    Unit u { (c ? R : L) + a0, w, ms ? t2 : (c ? tr : tl), 0, 0 };
                    for (int j = 0; j < w; ++j) { const double v = u.x[j]; u.energy += v * v; u.peak = juce::jmax (u.peak, std::abs (v)); }
                    units.push_back (u);
                }
                msBand.push_back (ms);
            }
        }

        // Busca cuánto ruido hay que aceptar para entrar en el bitrate (con reserva entre frames).
        const double budget = juce::jmin (frameBits * 1.8, frameBits + reservoir * 0.6) - 60.0;
        auto cost = [this] (double g) { double s = 0; for (auto& u : units) s += band (u, u.thr * g, false); return s; };
        double lo = 0.1, hi = global, used = cost (hi);
        if (used > budget) { while (used > budget && hi < 1.0e4) { lo = hi; hi *= 1.6; used = cost (hi); } }
        else               { while (hi > 0.1) { const double g = hi / 1.6, c = cost (g); if (c > budget) { lo = g; break; } hi = g; used = c; } }
        for (int i = 0; i < 3 && hi > 0.1; ++i) { const double g = std::sqrt (lo * hi), c = cost (g); if (c > budget) lo = g; else { hi = g; used = c; } }
        global = hi;
        for (auto& u : units) band (u, u.thr * hi, true);
        reservoir = juce::jlimit (-frameBits, reservoirMax, reservoir + frameBits - used - 60.0);
        lastBits = used + 60.0;

        size_t m = 0;
        for (size_t i = 0; i + 1 < units.size(); i += 2, ++m)
            if (msBand[m]) for (int j = 0; j < units[i].n; ++j) { const float a1 = units[i].x[j], b1 = units[i + 1].x[j]; units[i].x[j] = (a1 + b1) * 0.70710678f; units[i + 1].x[j] = (a1 - b1) * 0.70710678f; }
        msBand.clear();
    }

public:
    double lastBits = 0;

private:
    juce::dsp::FFT fftL, fftS;
    std::array<float, 2 * N> winL {}, t {};
    std::array<float, 2 * S> winS {};
    std::array<float, 1024> bitsFor {};
    std::array<float, 128> tmp {};
    std::vector<std::complex<float>> a = std::vector<std::complex<float>> (2 * N), b = std::vector<std::complex<float>> (2 * N);
    std::array<Channel, 2> ch;
    std::vector<Unit> units;
    std::vector<bool> msBand;
    Bands longB, shortB;
    Shape shape = Long;
    bool nextTransient = false;
    double sr = 0, rate = 0, cut = 0, frameBits = 0, reservoir = 0, reservoirMax = 0, global = 1.0;
};
