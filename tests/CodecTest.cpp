// CodecTest entrada.f32 salida.f32 kbps corte   (float32 estéreo intercalado, 48 kHz)
#include "../Source/CodecSim.h"
#include <fstream>
#include <iostream>
int main (int, char** v)
{
    std::ifstream f (v[1], std::ios::binary); std::vector<char> raw ((std::istreambuf_iterator<char> (f)), {});
    const auto* x = reinterpret_cast<const float*> (raw.data()); const size_t n = raw.size() / 8;
    CodecSim c; c.set (48000, atof (v[3]), atof (v[4]));
    std::vector<float> out; float l[1024], r[1024], ol[1024], orr[1024]; const float* in[2] = { l, r }; float* o[2] = { ol, orr }; double bits = 0; int k = 0;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (size_t i = 0; i + 1024 <= n; i += 1024)
    { for (size_t j = 0; j < 1024; ++j) { l[j] = x[(i + j) * 2]; r[j] = x[(i + j) * 2 + 1]; } c.process (in, o); bits += c.lastBits; ++k; for (int j = 0; j < 1024; ++j) { out.push_back (ol[j]); out.push_back (orr[j]); } }
    std::cout << "kbps " << bits / k * 48000 / 1024 / 1000 << "  x tiempo real " << k * 1024 / 48.0 / (juce::Time::getMillisecondCounterHiRes() - t0) << std::endl;
    std::ofstream g (v[2], std::ios::binary); g.write (reinterpret_cast<char*> (out.data()), (std::streamsize) out.size() * 4);
}
