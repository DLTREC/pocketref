// Host de prueba: hace de DAW, manda audio en tiempo real al plugin y expone la URL.
#include "../Source/Processor.h"
#include "../Source/Server.h"
#include "../Source/Editor.h"
#include <iostream>

struct Head : juce::AudioPlayHead
{
    double t = 0;
    juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setIsPlaying (true); p.setTimeInSeconds (t); return p; }
};
static void fill (juce::AudioBuffer<float>& b, juce::Random& r, float g, float& lp)
{
    for (int i = 0; i < b.getNumSamples(); ++i)
    { lp += 0.15f * ((r.nextFloat() * 2 - 1) - lp); b.setSample (0, i, lp * g); b.setSample (1, i, lp * g); }
}
#define CHECK(c) do { if (! (c)) { std::cout << "FALLA: " #c << std::endl; return 1; } std::cout << "ok: " #c << std::endl; } while (0)

// Nivel en dB de lo que sale para el celu con un seno de entrada.
static float tone (PocketRefProcessor& p, float hz, double sr, float amp = 0.5f)
{
    juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m; bool r; std::vector<float> o (2048); double e = 0; int n = 0; juce::int64 t = 0;
    for (int k = 0; k < 500; ++k)
    {
        for (int i = 0; i < 256; ++i, ++t) { const float v = amp * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) t / sr); b.setSample (0, i, v); b.setSample (1, i, v); }
        p.listeners = 1; p.processBlock (b, m);
        for (int g; (g = p.pullStream (o.data(), 1024, r)) > 0;) if (k > 300) for (int i = 0; i < g; ++i) { e += o[(size_t) i * 2] * o[(size_t) i * 2]; ++n; }
    }
    p.listeners = 0;
    return (float) (10.0 * std::log10 (e / juce::jmax (1, n) * 2.0 / (amp * amp) + 1e-12));
}
// Ruido con un corte de graves opcional
static void noise (juce::AudioBuffer<float>& b, juce::Random& r, float g, float (&z)[4], bool thin)
{
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const float w = r.nextFloat() * 2 - 1;
        z[0] += 0.05f * (w - z[0]); float v = z[0] * 3 + w * 0.15f;
        if (thin) { z[1] += 0.06f * (v - z[1]); z[2] += 0.06f * (z[1] - z[2]); v -= z[1] * 2 - z[2]; }
        b.setSample (0, i, v * g); b.setSample (1, i, v * g);
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::MidiBuffer midi;
    const double sr = 48000; const int bs = 256;
    PocketRefProcessor p;
    Head head; p.setPlayHead (&head);
    p.setRateAndBufferSizeDetails (sr, bs); p.prepareToPlay (sr, bs);
    juce::File tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Tema de referencia.wav");

    { // Calibración: seno 997 Hz a 0 dBFS en un canal = -3,01 LUFS
        LoudnessMeter m; m.prepare (sr, 0); std::vector<float> a (48000 * 5), z (48000 * 5);
        for (size_t i = 0; i < a.size(); ++i) a[i] = (float) std::sin (2 * juce::MathConstants<double>::pi * 997 * (double) i / sr);
        m.process (a.data(), z.data(), (int) a.size());
        std::cout << "LUFS seno: " << m.compute() << std::endl; CHECK (std::abs (m.compute() + 3.01f) < 0.05f);
    }
    { // Referencia a 44,1 kHz y bastante más fuerte que la mezcla
        tmp.deleteFile(); juce::AudioBuffer<float> b (2, 44100 * 20); juce::Random r (7); float lp = 0; fill (b, r, 1.6f, lp);
        juce::WavAudioFormat w; std::unique_ptr<juce::AudioFormatWriter> wr (w.createWriterFor (new juce::FileOutputStream (tmp), 44100, 2, 24, {}, 0));
        wr->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    p.loadReference (tmp);
    for (int i = 0; i < 200 && p.refLoading; ++i) juce::Thread::sleep (20);
    CHECK (p.refLufs > -60.0f); CHECK (std::abs (p.refSeconds.load() - 20.0) < 0.01);

    juce::Random rnd (3); float lp = 0;
    juce::AudioBuffer<float> b (2, bs), in (2, bs);
    p.muteMonitors = true;                         // sin celu conectado no tiene que mutear
    for (int i = 0; i < 400; ++i) { fill (in, rnd, 0.3f, lp); b.makeCopyOf (in); p.processBlock (b, midi); }
    bool same = true; for (int i = 0; i < bs; ++i) same &= b.getSample (0, i) == in.getSample (0, i);
    CHECK (same);
    p.setNonRealtime (true); p.listeners = 1; fill (in, rnd, 0.3f, lp); b.makeCopyOf (in); p.processBlock (b, midi);
    same = true; for (int i = 0; i < bs; ++i) same &= b.getSample (0, i) == in.getSample (0, i);
    CHECK (same);                                  // el bounce sale intacto aunque el mute esté puesto
    p.listeners = 0; p.setNonRealtime (false); p.muteMonitors = false;

    { juce::MemoryBlock mb; p.addNote (juce::String::fromUTF8 ("Más tarde"), 90.0, false); p.addNote ("  Voz tapada\n", 12.0, true); p.addNote ("   ", 5.0, false); p.setNoteDone (p.getNotes()[0].id, true); p.getStateInformation (mb); PocketRefProcessor q; q.setStateInformation (mb.getData(), (int) mb.getSize());
      CHECK (q.getNotes().size() == 2); CHECK (q.getNotes()[0].text == "Voz tapada" && q.getNotes()[0].done && q.getNotes()[0].onRef); CHECK (q.getNotes()[1].time == 90.0); CHECK (q.getRefName() == "Tema de referencia"); CHECK (q.getServer().getPort() != p.getServer().getPort()); }
    while (! p.getNotes().empty()) p.removeNote (p.getNotes()[0].id);

    { // Rangos
        PocketRefProcessor q; q.setRateAndBufferSizeDetails (sr, bs); q.prepareToPlay (sr, bs);
        q.getServer().paused = true; juce::Thread::sleep (30);
        for (int r = 0; r < numRanges; ++r)
        {
            q.range = r; std::cout << listenRanges[r].shortName << ":";
            for (float hz : { 40.f, 120.f, 350.f, 1000.f, 3500.f, 10000.f }) std::cout << " " << juce::String (tone (q, hz, sr), 1);
            std::cout << std::endl;
        }
        q.range = 5; CHECK (std::abs (tone (q, 3500, sr)) < 0.3f); CHECK (tone (q, 350, sr) < -50.0f); CHECK (std::abs (tone (q, 2000, sr) + 3.0f) < 0.4f);
        q.range = 0; CHECK (std::abs (tone (q, 350, sr)) < 0.01f);
        CHECK (q.clipped == false || q.peakL >= 0.99f);
        CHECK (std::abs (q.correlation - 1.0f) < 0.01f && std::abs (q.monoLoss) < 0.05f);
    }
    { // Plataformas: volumen que aplica cada una a una mezcla fuerte y a una baja
        for (float loud : { 0.5f, 0.05f })
        {
            PocketRefProcessor q; q.setRateAndBufferSizeDetails (sr, bs); q.prepareToPlay (sr, bs); q.getServer().paused = true; juce::Thread::sleep (30);
            std::cout << "entrada " << juce::String (juce::Decibels::gainToDecibels (loud), 1) << " dBFS:";
            for (int k = 0; k < numPlatforms; ++k)
            {
                q.platform = k; const float d = tone (q, 1000, sr, loud);
                const float want = platformGainDb (k, q.lufsTotal, juce::Decibels::gainToDecibels (q.peakTotal.load()));
                std::cout << " " << platforms[k].name << " " << juce::String (d, 2) << " (" << juce::String (want, 2) << ")"; if (std::abs (d - want) > 0.15f) { std::cout << " FALLA" << std::endl; return 1; }
            }
            std::cout << "  | " << q.platformInfo() << std::endl;
        }
    }
    { // Mensajes: igual que la referencia, sin graves, y con brillo de más
        for (int kind = 0; kind < 3; ++kind)
        {
            PocketRefProcessor q; q.setRateAndBufferSizeDetails (sr, bs); q.prepareToPlay (sr, bs); q.editorOpen = true;
            juce::File f = tmp.getSiblingFile ("humor.wav"); f.deleteFile();
            { juce::AudioBuffer<float> n (2, 48000 * 10); float z[4] {}; juce::Random r (5); noise (n, r, 0.5f, z, false); juce::WavAudioFormat w;
              std::unique_ptr<juce::AudioFormatWriter> wr (w.createWriterFor (new juce::FileOutputStream (f), 48000, 2, 24, {}, 0)); wr->writeFromAudioSampleBuffer (n, 0, n.getNumSamples()); }
            q.loadReference (f); while (q.refLoading) juce::Thread::sleep (10);
            juce::AudioBuffer<float> n (2, bs); float z[4] {}, last = 0; juce::Random r (9);
            for (int i = 0; i < 1500; ++i)
            {
                noise (n, r, 0.2f, z, kind == 1);
                if (kind == 2) for (int k = 0; k < bs; ++k) { const float x = n.getSample (0, k), y = x + 1.6f * (x - last); last = x; n.setSample (0, k, y); n.setSample (1, k, y); }
                q.processBlock (n, midi); if (i % 20 == 19) juce::Thread::sleep (12);
            }
            juce::Thread::sleep (1700); const auto v = q.getView();
            std::cout << "mensaje: " << v.mood << " " << v.says << " / " << v.detail << std::endl;
            if (kind == 0) CHECK (v.mood == 2); if (kind == 1) CHECK (v.mood == 0 && v.says.contains ("graves") && v.detail.contains ("menos")); if (kind == 2) CHECK (v.mood == 0 && v.detail.contains (juce::String::fromUTF8 ("más")));
        }
    }
    { // Estéreo: ruido independiente = correlación 0 y 3 dB menos en mono
        PocketRefProcessor q; q.setRateAndBufferSizeDetails (sr, bs); q.prepareToPlay (sr, bs); juce::Random r (4); juce::AudioBuffer<float> n (2, bs);
        for (int i = 0; i < 3000; ++i) { for (int c = 0; c < 2; ++c) for (int k = 0; k < bs; ++k) n.setSample (c, k, (r.nextFloat() * 2 - 1) * 0.3f); q.processBlock (n, midi); }
        std::cout << "corr " << q.correlation << " mono " << q.monoLoss << " LUFS S " << q.lufsShort << " vs 30 s " << q.mixLufs << std::endl;
        CHECK (std::abs (q.correlation) < 0.05f && std::abs (q.monoLoss + 3.0f) < 0.2f); CHECK (std::abs (q.lufsShort - q.mixLufs) < 0.2f);
    }

    std::cout << "URL http://127.0.0.1:" << p.getServer().getPort() << "/?k=" << p.getServer().getKey() << std::endl;
    const double secs = argc > 1 ? juce::String (argv[1]).getDoubleValue() : 0;
    const auto t0 = juce::Time::getMillisecondCounterHiRes(); juce::int64 n = 0;
    while (n < (juce::int64) (secs * sr))
    {
        fill (b, rnd, 0.3f, lp); head.t = 60.0 + (double) n / sr; p.processBlock (b, midi); n += bs;
        const double wait = t0 + 1000.0 * (double) n / sr - juce::Time::getMillisecondCounterHiRes();
        if (wait > 1) juce::Thread::sleep ((int) wait);
    }
    if (argc > 2)
    {
        std::cout << p.notesAsText();
        auto ed = std::unique_ptr<PocketRefEditor> (static_cast<PocketRefEditor*> (p.createEditor()));
        {   // pantalla de conexión, como la primera vez
            const int keep = p.listeners; p.listeners = 0; auto e2 = std::unique_ptr<juce::AudioProcessorEditor> (p.createEditor()); p.listeners = keep;
            auto img = e2->createComponentSnapshot (e2->getLocalBounds(), true, 1.5f);
            juce::File f (juce::String (argv[2]) + "qr.png"); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (img, o);
        }
        for (int k = 0; k < 4; ++k)
        {
            p.tint = k == 3 ? 4 : k; p.who = k == 3 ? 4 : k; p.range = k == 2 ? 3 : 0; p.platform = k; p.listenRef = k == 3; if (k > 0) ed->showMeters();
            p.editorOpen = true;
            for (int i = 0; i < 400; ++i) { fill (b, rnd, 0.3f, lp); p.processBlock (b, midi); if (i % 20 == 19) juce::Thread::sleep (12); }
            juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.5f);
            juce::File f (juce::String (argv[2]) + juce::String (k) + ".png"); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (img, o);
        }
        ed.reset();
    }
    std::cout << "FIN" << std::endl;
    return 0;
}
