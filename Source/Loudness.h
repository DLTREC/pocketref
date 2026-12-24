#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <cmath>
#include <vector>

// Loudness ITU-R BS.1770 (ponderación K, bloques de 400 ms cada 100 ms, doble gate).
class LoudnessMeter
{
public:
    // maxBlocks > 0: ventana móvil. 0: integra todo (solo fuera del hilo de audio).
    void prepare (double sampleRate, int maxBlocks)
    {
        const double pi = juce::MathConstants<double>::pi;
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (pi * f0 / sampleRate), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                      2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (pi * f0 / sampleRate), a0 = 1.0 + K / Q + K * K;
            hp = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
        }
        subLen = juce::jmax (1, (int) std::lround (sampleRate * 0.1));
        limit = maxBlocks;
        blocks.clear();
        blocks.reserve ((size_t) (maxBlocks > 0 ? maxBlocks : 8192));
        reset();
    }

    void reset()
    {
        state = {};
        blocks.clear(); hist.fill (0); integrated = -100.0f;
        head = 0; acc = 0.0; count = 0; subs = {}; shortSubs = {}; shortTerm = -100.0f; numSubs = 0; value = -100.0f;
    }

    void process (const float* l, const float* r, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const double a = run (0, l[i]), b = run (1, r[i]);
            acc += a * a + b * b;
            if (++count == subLen)
            {
                shortSubs[(size_t) (numSubs % 30)] = acc / subLen;
                subs[(size_t) (numSubs++ & 3)] = acc / subLen;
                {
                    double t = 0; for (auto v : shortSubs) t += v;
                    shortTerm = t <= 30.0 * absGate ? -100.0f : (float) (-0.691 + 10.0 * std::log10 (t / 30.0));
                }
                acc = 0.0; count = 0;
                if (numSubs >= 4)
                {
                    push (0.25 * (subs[0] + subs[1] + subs[2] + subs[3]));
                    if (limit > 0) { value = compute(); integrated = fromHistogram(); }
                }
            }
        }
    }

    float compute() const
    {
        double sum = 0; int n = 0;
        for (auto b : blocks) if (b > absGate) { sum += b; ++n; }
        if (n == 0) return -100.0f;
        const double gate = 0.1 * sum / n;
        sum = 0; n = 0;
        for (auto b : blocks) if (b > absGate && b > gate) { sum += b; ++n; }
        return n == 0 ? -100.0f : (float) (-0.691 + 10.0 * std::log10 (sum / n));
    }

    float get() const { return value; }
    float getIntegrated() const { return integrated; }   // desde el último reset, con precisión de 0,1 LU
    void resetIntegrated() { hist.fill (0); integrated = -100.0f; }
    float getShort() const { return shortTerm; }     // LUFS S, últimos 3 s

private:
    struct Bq { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
    static constexpr double absGate = 1.1724653e-7; // -70 LUFS

    static double bq (const Bq& c, double* s, double x)
    {
        const double y = c.b0 * x + s[0];
        s[0] = c.b1 * x - c.a1 * y + s[1];
        s[1] = c.b2 * x - c.a2 * y;
        return y;
    }
    double run (size_t ch, double x) { auto* s = state.data() + ch * 4; return bq (hp, s + 2, bq (shelf, s, x)); }

    void push (double b)
    {
        // Los silencios no entran: así una pausa no borra la medición.
        if (b <= absGate) return;
        ++hist[(size_t) juce::jlimit (0, 799, (int) ((10.0 * std::log10 (b) - 0.691 + 70.0) * 10.0))];
        if (limit > 0 && (int) blocks.size() == limit) { blocks[(size_t) head] = b; head = (head + 1) % limit; }
        else blocks.push_back (b);
    }

    float fromHistogram() const
    {
        static const auto energy = [] { std::array<double, 800> e {}; for (size_t i = 0; i < 800; ++i) e[i] = std::pow (10.0, ((double) i / 10.0 + 0.05 - 70.0 + 0.691) / 10.0); return e; }();
        double sum = 0, n = 0;
        for (size_t i = 0; i < 800; ++i) { sum += energy[i] * hist[i]; n += hist[i]; }
        if (n == 0) return -100.0f;
        const double gate = 0.1 * sum / n; sum = n = 0;
        for (size_t i = 0; i < 800; ++i) if (energy[i] > gate) { sum += energy[i] * hist[i]; n += hist[i]; }
        return n == 0 ? -100.0f : (float) (-0.691 + 10.0 * std::log10 (sum / n));
    }

    std::array<juce::uint32, 800> hist {};
    float integrated = -100.0f;
    Bq shelf, hp;
    std::array<double, 8> state {};
    std::array<double, 4> subs {};
    std::array<double, 30> shortSubs {};
    float shortTerm = -100.0f;
    std::vector<double> blocks;
    double acc = 0;
    int subLen = 4800, count = 0, numSubs = 0, head = 0, limit = 0;
    float value = -100.0f;
};
