#include "Processor.h"
#include "Editor.h"
#include "Server.h"

PocketRefProcessor::PocketRefProcessor()
    : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
      anData ((size_t) (1 << 15) * 2), anRing ((size_t) SpectrumCalc::size * 2), fifoData ((size_t) (1 << 16) * 2)
{
    server = std::make_unique<PocketServer> (*this);
    analysis.startThread();
}

PocketRefProcessor::~PocketRefProcessor()
{
    analysis.stopThread (3000);
    ++loadId;
    loader.removeAllJobs (true, 10000);
    server.reset();
}

bool PocketRefProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    return out == l.getMainInputChannelSet()
        && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void PocketRefProcessor::prepareToPlay (double sr, int block)
{
    const bool rateChanged = std::abs (streamRate.load() - sr) > 0.5;
    streamRate = sr;
    mixMeter.prepare (sr, 300);                    // últimos 30 s con señal
    mixLufs = -100.0f;
    xfade.reset (sr, 0.008);    xfade.setCurrentAndTargetValue (listenRef ? 1.0f : 0.0f);
    monoAmt.reset (sr, 0.02);   monoAmt.setCurrentAndTargetValue (mono ? 1.0f : 0.0f);
    muteGain.reset (sr, 0.02);  muteGain.setCurrentAndTargetValue (1.0f);
    refGain.reset (sr, 0.25);   refGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (refGainDb.load()));
    rangeNow = range; rangeFilter.set (sr, rangeNow); rangeFade = 1.0f;
    sLL = sRR = sLR = mLL = mMid = 0; peakL = 0; peakR = 0; lufsShort = -100.0f;
    scratch.setSize (2, juce::jmax (block, 64));

    bool needLoad = false;
    {
        const juce::ScopedLock sl (dataLock);
        needLoad = refFile != juce::File() && (rateChanged || refLufs.load() <= -100.0f);
    }
    if (needLoad) startLoad();
}

void PocketRefProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd;
    const int total = buffer.getNumSamples();
    const int chans = juce::jmin (buffer.getNumChannels(), getTotalNumInputChannels());
    if (total == 0 || chans == 0) return;

    // En un bounce offline PocketRef es transparente: ni mutea ni transmite.
    if (isNonRealtime()) return;

    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            hostPlaying = pos->getIsPlaying();
            if (auto t = pos->getTimeInSeconds()) hostTime = *t;
        }

    const auto* inL = buffer.getReadPointer (0);
    const auto* inR = buffer.getReadPointer (chans > 1 ? 1 : 0);

    mixMeter.process (inL, inR, total);
    mixLufs = mixMeter.get();
    lufsShort = mixMeter.getShort();

    {
        const double sr = streamRate.load();
        const float fall = (float) std::pow (10.0, -(double) total / sr);              // 20 dB por segundo
        const double a = 1.0 - std::exp (-1.0 / (0.3 * sr)), b = 1.0 - std::exp (-1.0 / (3.0 * sr));
        float pl = peakL.load() * fall, pr = peakR.load() * fall;
        for (int i = 0; i < total; ++i)
        {
            const float l = inL[i], r = inR[i];
            pl = juce::jmax (pl, std::abs (l)); pr = juce::jmax (pr, std::abs (r));
            const double ll = (double) l * l, rr = (double) r * r, lr = (double) l * r;
            sLL += (ll - sLL) * a; sRR += (rr - sRR) * a; sLR += (lr - sLR) * a;
            mLL += (0.5 * (ll + rr) - mLL) * b; mMid += (0.25 * (ll + rr + 2.0 * lr) - mMid) * b;
        }
        if (pl >= 1.0f || pr >= 1.0f) clipped = true;
        peakL = pl; peakR = pr;
        const double den = std::sqrt (sLL * sRR);
        correlation = den > 1.0e-10 ? (float) juce::jlimit (-1.0, 1.0, sLR / den) : 0.0f;
        monoLoss = mLL > 1.0e-9 ? (float) juce::jmax (-40.0, 10.0 * std::log10 (mMid / mLL + 1.0e-6)) : 0.0f;

        if ((editorOpen || listeners.load() > 0) && anFifo.getFreeSpace() >= total)
        {
            const auto w = anFifo.write (total);
            int k = 0;
            for (int i = 0; i < w.blockSize1; ++i, ++k) { auto o = (size_t) (w.startIndex1 + i) * 2; anData[o] = inL[k]; anData[o + 1] = inR[k]; }
            for (int i = 0; i < w.blockSize2; ++i, ++k) { auto o = (size_t) (w.startIndex2 + i) * 2; anData[o] = inL[k]; anData[o + 1] = inR[k]; }
        }
    }

    const bool wantRef = listenRef.load();
    const bool streaming = listeners.load() > 0;

    {
        const juce::SpinLock::ScopedTryLockType tl (refLock);
        const bool have = tl.isLocked() && reference != nullptr && reference->audio.getNumSamples() > 0;

        if (have)
        {
            // La referencia va al loudness de la mezcla, sin pasarse de -1 dBFS.
            const float mixL = mixLufs.load();
            float db = refGainDb.load();
            bool limited = gainLimited.load();
            if (mixL > -70.0f && reference->lufs > -70.0f)
            {
                db = mixL - reference->lufs;
                const float room = -1.0f - juce::Decibels::gainToDecibels (reference->peak, -100.0f);
                limited = db > room;
                db = juce::jlimit (-40.0f, juce::jmax (-40.0f, room), db);
            }
            refGainDb = db; gainLimited = limited;
            refGain.setTargetValue (juce::Decibels::decibelsToGain (db));
        }

        const bool useRef = wantRef && have;
        xfade.setTargetValue (useRef ? 1.0f : 0.0f);
        monoAmt.setTargetValue (mono ? 1.0f : 0.0f);

        if (have)
        {
            const auto len = (juce::int64) reference->audio.getNumSamples();
            const float st = refStart.load();
            if ((useRef && ! wasRef) || std::abs (st - lastStart) > 1.0e-5f)
                refPos = juce::jlimit ((juce::int64) 0, len - 1, (juce::int64) (st * (double) len));
            lastStart = st;
        }
        wasRef = useRef;

        const int wantRange = range.load();
        const float fadeStep = (float) (1.0 / (0.005 * streamRate.load()));

        int done = 0;
        while (done < total)
        {
            const int n = juce::jmin (total - done, scratch.getNumSamples());
            auto* sl = scratch.getWritePointer (0);
            auto* sr = scratch.getWritePointer (1);
            for (int i = 0; i < n; ++i)
            {
                const float x = xfade.getNextValue(), g = refGain.getNextValue(), m = monoAmt.getNextValue();
                float l = inL[done + i] * (1.0f - x), r = inR[done + i] * (1.0f - x);
                if (have && x > 0.0f)
                {
                    const auto len = (juce::int64) reference->audio.getNumSamples();
                    l += reference->audio.getSample (0, (int) refPos) * g * x;
                    r += reference->audio.getSample (1, (int) refPos) * g * x;
                    if (++refPos >= len) refPos = 0;
                }
                // Rango: baja en 5 ms, cambia el filtro y vuelve a subir. Sin clicks.
                if (rangeNow != wantRange)
                {
                    rangeFade -= fadeStep;
                    if (rangeFade <= 0.0f) { rangeFade = 0.0f; rangeNow = wantRange; rangeFilter.set (streamRate.load(), rangeNow); }
                }
                else if (rangeFade < 1.0f) rangeFade = juce::jmin (1.0f, rangeFade + fadeStep);
                if (rangeFilter.active()) { l = rangeFilter.run (0, l); r = rangeFilter.run (1, r); }
                if (rangeFade < 1.0f) { l *= rangeFade; r *= rangeFade; }

                const float mid = 0.5f * (l + r);
                sl[i] = l + (mid - l) * m;
                sr[i] = r + (mid - r) * m;
            }

            if (streaming && fifo.getFreeSpace() >= n)
            {
                const auto w = fifo.write (n);
                int k = 0;
                for (int i = 0; i < w.blockSize1; ++i, ++k) { auto o = (size_t) (w.startIndex1 + i) * 2; fifoData[o] = sl[k]; fifoData[o + 1] = sr[k]; }
                for (int i = 0; i < w.blockSize2; ++i, ++k) { auto o = (size_t) (w.startIndex2 + i) * 2; fifoData[o] = sl[k]; fifoData[o + 1] = sr[k]; }
            }
            done += n;
        }
        streamOnRef = useRef;
    }

    // Solo mutea si hay un celu escuchando: si se desconecta, vuelven los monitores.
    muteGain.setTargetValue (muteMonitors.load() && streaming ? 0.0f : 1.0f);
    if (muteGain.isSmoothing() || muteGain.getTargetValue() < 1.0f)
        muteGain.applyGain (buffer, total);
}

int PocketRefProcessor::pullStream (float* out, int maxFrames, bool& onRef)
{
    const auto r = fifo.read (juce::jmin (maxFrames, fifo.getNumReady()));
    const size_t a = (size_t) r.blockSize1 * 2, b = (size_t) r.blockSize2 * 2;
    if (a) std::memcpy (out, fifoData.data() + (size_t) r.startIndex1 * 2, a * sizeof (float));
    if (b) std::memcpy (out + a, fifoData.data() + (size_t) r.startIndex2 * 2, b * sizeof (float));
    onRef = streamOnRef;
    return r.blockSize1 + r.blockSize2;
}

void PocketRefProcessor::loadReference (const juce::File& f)
{
    {
        const juce::ScopedLock sl (dataLock);
        refFile = f;
        refName = f.getFileNameWithoutExtension();
        refError.clear();
    }
    startLoad();
}

void PocketRefProcessor::startLoad()
{
    const int id = ++loadId;
    juce::File file;
    { const juce::ScopedLock sl (dataLock); file = refFile; }
    const double sr = streamRate.load();
    refLoading = true;

    loader.addJob ([this, id, file, sr]
    {
        juce::String error;
        auto ref = std::make_unique<Reference>();
        SpectrumCalc::Power spectrum;
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

        if (! file.existsAsFile())                                         error = juce::String::fromUTF8 ("No encuentro el archivo");
        else if (reader == nullptr || reader->lengthInSamples <= 0)        error = juce::String::fromUTF8 ("No puedo leer ese formato");
        else if (reader->lengthInSamples / reader->sampleRate > 15 * 60)   error = juce::String::fromUTF8 ("Máximo 15 minutos");
        else
        {
            const int inLen = (int) reader->lengthInSamples;
            juce::AudioBuffer<float> raw (2, inLen + 8);
            raw.clear();
            reader->read (&raw, 0, inLen, 0, true, true);
            if (reader->numChannels == 1) raw.copyFrom (1, 0, raw, 0, 0, inLen);

            const double ratio = reader->sampleRate / sr;
            if (std::abs (ratio - 1.0) < 1.0e-9) { raw.setSize (2, inLen, true); ref->audio = std::move (raw); }
            else
            {
                const int outLen = juce::jmax (1, (int) (inLen / ratio));
                ref->audio.setSize (2, outLen);
                for (int c = 0; c < 2; ++c)
                {
                    juce::WindowedSincInterpolator in;
                    in.process (ratio, raw.getReadPointer (c), ref->audio.getWritePointer (c), outLen, inLen, 0);
                }
            }
            LoudnessMeter m;
            m.prepare (sr, 0);
            m.process (ref->audio.getReadPointer (0), ref->audio.getReadPointer (1), ref->audio.getNumSamples());
            ref->lufs = m.compute();
            ref->peak = ref->audio.getMagnitude (0, ref->audio.getNumSamples());
            ref->rate = sr;

            // Espectro promedio del tema, salteando los silencios.
            SpectrumCalc c; SpectrumCalc::Power one, sum ((size_t) SpectrumCalc::bins, 0.0);
            int count = 0;
            const int len = ref->audio.getNumSamples();
            for (int at = 0; at + SpectrumCalc::size <= len && id == loadId.load(); at += SpectrumCalc::size)
            {
                const auto* l = ref->audio.getReadPointer (0, at); const auto* r = ref->audio.getReadPointer (1, at);
                c.run ([l, r] (int i, float& a, float& b) { a = l[i]; b = r[i]; }, one);
                double t = 0; for (auto v : one) t += v;
                if (t > 1.0e-6) { for (size_t k = 0; k < sum.size(); ++k) sum[k] += one[k]; ++count; }
            }
            if (count > 0) for (auto& v : sum) v /= count; else sum.clear();
            spectrum = std::move (sum);
        }

        if (id != loadId.load()) return;           // ya se pidió otra

        if (error.isEmpty())
        {
            { const juce::ScopedLock sl (dataLock); refPower = std::move (spectrum); }
            refLufs = ref->lufs;
            refSeconds = ref->audio.getNumSamples() / sr;
            const juce::SpinLock::ScopedLockType sl (refLock);
            std::swap (reference, ref);
        }
        else { const juce::ScopedLock sl (dataLock); refError = error; }
        refLoading = false;
    });                                            // la referencia vieja se libera acá, no en el hilo de audio
}

void PocketRefProcessor::addNote (const juce::String& raw, double time, bool onRef)
{
    const auto text = raw.replaceCharacters ("\r\n\t", "   ").trim().substring (0, 280);
    if (text.isEmpty()) return;
    const juce::ScopedLock sl (dataLock);
    if (notes.size() >= 500) return;
    Note n { nextNoteId++, std::isfinite (time) && time >= 0.0 ? time : -1.0, text, onRef, false };
    notes.insert (std::upper_bound (notes.begin(), notes.end(), n, [] (const Note& a, const Note& b) { return a.time < b.time; }), n);
    ++notesRevision;
}

void PocketRefProcessor::setNoteDone (int id, bool d)
{
    const juce::ScopedLock sl (dataLock);
    for (auto& n : notes) if (n.id == id) { n.done = d; ++notesRevision; }
}

void PocketRefProcessor::removeNote (int id)
{
    const juce::ScopedLock sl (dataLock);
    if (std::erase_if (notes, [id] (const Note& n) { return n.id == id; }) > 0) ++notesRevision;
}

void PocketRefProcessor::removeDoneNotes()
{
    const juce::ScopedLock sl (dataLock);
    if (std::erase_if (notes, [] (const Note& n) { return n.done; }) > 0) ++notesRevision;
}

std::vector<Note> PocketRefProcessor::getNotes() const { const juce::ScopedLock sl (dataLock); return notes; }

juce::String PocketRefProcessor::clock (double s)
{
    return s < 0 ? juce::String::fromUTF8 ("–") : juce::String ((int) s / 60) + ":" + juce::String ((int) s % 60).paddedLeft ('0', 2);
}

juce::String PocketRefProcessor::notesAsText() const
{
    juce::String s;
    for (auto& n : getNotes())
        s << (n.done ? "[x] " : "[ ] ") << clock (n.time) << "  " << n.text << (n.onRef ? " (en la REF)" : "") << "\n";
    return s;
}

juce::String PocketRefProcessor::notesJson() const
{
    juce::Array<juce::var> arr;
    for (auto& n : getNotes())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", n.id);     o->setProperty ("time", n.time);
        o->setProperty ("text", n.text); o->setProperty ("ref", n.onRef);
        o->setProperty ("done", n.done);
        arr.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    juce::var v (root);
    root->setProperty ("notes", arr);
    return juce::JSON::toString (v, true);
}

juce::String PocketRefProcessor::getRefName() const { const juce::ScopedLock sl (dataLock); return refName; }
juce::String PocketRefProcessor::getRefError() const { const juce::ScopedLock sl (dataLock); return refError; }

juce::String PocketRefProcessor::stateJson() const
{
    auto* o = new juce::DynamicObject();
    juce::var v (o);
    o->setProperty ("ref", listenRef.load());
    o->setProperty ("mono", mono.load());
    o->setProperty ("mute", muteMonitors.load());
    o->setProperty ("hasRef", refLufs.load() > -100.0f);
    o->setProperty ("refName", getRefName());
    o->setProperty ("refStart", refStart.load());
    o->setProperty ("refSeconds", refSeconds.load());
    o->setProperty ("mixLufs", mixLufs.load());
    o->setProperty ("refLufs", refLufs.load());
    o->setProperty ("gain", refGainDb.load());
    o->setProperty ("limited", gainLimited.load());
    o->setProperty ("range", range.load());
    o->setProperty ("tint", tint.load());
    const auto vw = getView();
    juce::Array<juce::var> mood;
    for (auto m : vw.mood) mood.add (m);
    o->setProperty ("mood", mood);
    o->setProperty ("says", vw.says);
    o->setProperty ("time", hostTime.load());
    o->setProperty ("playing", hostPlaying.load());
    return juce::JSON::toString (v, true);
}

void PocketRefProcessor::getStateInformation (juce::MemoryBlock& mb)
{
    juce::XmlElement x ("PocketRef");
    {
        const juce::ScopedLock sl (dataLock);
        x.setAttribute ("ref", refFile.getFullPathName());
        for (auto& n : notes)
        {
            auto* e = x.createNewChildElement ("note");
            e->setAttribute ("t", n.time); e->setAttribute ("text", n.text);
            e->setAttribute ("onRef", n.onRef); e->setAttribute ("done", n.done);
        }
    }
    x.setAttribute ("start", refStart.load());
    x.setAttribute ("mono", mono.load());
    x.setAttribute ("tint", tint.load());
    // MIX/REF, el rango y el mute no se guardan: una sesión siempre abre sonando normal.
    copyXmlToBinary (x, mb);
}

void PocketRefProcessor::setStateInformation (const void* d, int n)
{
    auto x = getXmlFromBinary (d, n);
    if (x == nullptr || ! x->hasTagName ("PocketRef")) return;
    refStart = juce::jlimit (0.0f, 1.0f, (float) x->getDoubleAttribute ("start"));
    mono = x->getBoolAttribute ("mono");
    tint = juce::jlimit (0, 4, x->getIntAttribute ("tint"));
    {
        const juce::ScopedLock sl (dataLock);
        notes.clear();
        for (auto* e : x->getChildIterator())      // "mark" es el formato de la 0.1
            if (e->hasTagName ("note") || e->hasTagName ("mark"))
                notes.push_back ({ nextNoteId++, e->getDoubleAttribute ("t", -1.0), e->getStringAttribute (e->hasTagName ("note") ? "text" : "tag"),
                                   e->getBoolAttribute ("onRef"), e->getBoolAttribute ("done") });
        std::stable_sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.time < b.time; });
        ++notesRevision;
    }
    const auto path = x->getStringAttribute ("ref");
    if (juce::File::isAbsolutePath (path)) loadReference (juce::File (path));
}

// Nivel de graves audibles, presencia y brillo contra los medios, en dB.
std::array<float, 3> PocketRefProcessor::balance (const SpectrumCalc::Power& p, double sr)
{
    const float mid = SpectrumCalc::db (SpectrumCalc::band (p, sr, 500, 2000));
    return { SpectrumCalc::db (SpectrumCalc::band (p, sr, 100, 300)) - mid,
             SpectrumCalc::db (SpectrumCalc::band (p, sr, 2000, 6000)) - mid,
             SpectrumCalc::db (SpectrumCalc::band (p, sr, 6000, 16000)) - mid };
}

void PocketRefProcessor::analyse()
{
    const double sr = streamRate.load();
    if (std::abs (sr - anRate) > 0.5) { anRate = sr; fastAvg.clear(); slowAvg.clear(); slowSeconds = 0; anNew = 0; }

    constexpr int hop = 2048, N = SpectrumCalc::size;
    while (anFifo.getNumReady() > 0)
    {
        const auto r = anFifo.read (juce::jmin (anFifo.getNumReady(), hop - anNew));
        auto take = [&] (int start, int n)
        {
            for (int i = 0; i < n; ++i)
            {
                anRing[(size_t) anPos * 2] = anData[(size_t) (start + i) * 2];
                anRing[(size_t) anPos * 2 + 1] = anData[(size_t) (start + i) * 2 + 1];
                anPos = (anPos + 1) % N;
            }
            anNew += n;
        };
        take (r.startIndex1, r.blockSize1); take (r.startIndex2, r.blockSize2);
        if (anNew < hop) continue;
        anNew = 0;
        if (anFifo.getNumReady() > hop * 4) continue;               // si se atrasó, se saltea

        calc.run ([this] (int i, float& l, float& rr) { const auto k = (size_t) ((anPos + i) % N) * 2; l = anRing[k]; rr = anRing[k + 1]; }, now);
        double tot = 0; for (auto v : now) tot += v;
        if (fastAvg.empty()) { fastAvg = now; slowAvg = now; }
        const double dt = hop / sr, a = 1.0 - std::exp (-dt / 0.7), b = 1.0 - std::exp (-dt / 8.0);
        for (size_t k = 0; k < now.size(); ++k) fastAvg[k] += (now[k] - fastAvg[k]) * a;
        if (tot > 1.0e-6)                                           // las pausas no cambian el humor
        {
            // Al principio promedia parejo, después olvida de a poco.
            const double g = juce::jmax (b, dt / (slowSeconds + dt));
            for (size_t k = 0; k < now.size(); ++k) slowAvg[k] += (now[k] - slowAvg[k]) * g;
            slowSeconds += dt;
        }
    }

    auto u8 = [] (const char* s) { return juce::String::fromUTF8 (s); };
    const juce::ScopedLock sl (dataLock);
    View v = view;
    const float mixL = mixLufs.load(), refL = refLufs.load();
    v.hasMix = ! fastAvg.empty() && mixL > -70.0f && slowSeconds > 1.0;
    v.hasRef = ! refPower.empty() && refL > -70.0f;

    // Cada curva se dibuja relativa a su loudness: así MIX y REF quedan al mismo nivel.
    auto curve = [sr] (const SpectrumCalc::Power& p, float lufs, std::array<float, SpectrumCalc::bars>& out)
    {
        for (int i = 0; i < SpectrumCalc::bars; ++i)
            out[(size_t) i] = juce::jlimit (0.0f, 1.0f, (SpectrumCalc::db (SpectrumCalc::band (p, sr, SpectrumCalc::barHz (i), SpectrumCalc::barHz (i + 1))) - lufs + 46.0f) / 46.0f);
    };
    if (v.hasMix) curve (fastAvg, mixL, v.mix); else v.mix.fill (0);
    if (v.hasRef) curve (refPower, refL, v.ref); else v.ref.fill (0);

    const bool onRef = streamOnRef.load();
    if (onRef) { v.mood = { 2, 2, 2 }; v.says = u8 ("Así suena la REF"); }
    else if (! v.hasMix) { v.mood = { 1, 1, 1 }; v.says = u8 ("Dale play a tu mezcla"); }
    else
    {
        // Sin REF compara con un balance general de referencia, más tolerante.
        const auto m = balance (slowAvg, sr);
        const auto t = v.hasRef ? balance (refPower, sr) : std::array<float, 3> { 3.0f, -3.5f, -9.0f };
        const float low = v.hasRef ? 4.0f : 7.0f, good = v.hasRef ? 2.0f : 4.0f;
        static const char* const less[3] = { "Bafi no siente el bajo", "A Mica no se la escucha", "A Auri le falta brillo" };
        static const char* const more[3] = { "Bafi está pasado de graves", "Mica está muy al frente", "A Auri le pinchan los oídos" };
        int worst = -1; float worstBy = 0;
        for (size_t i = 0; i < 3; ++i)
        {
            const float d = m[i] - t[i], e = std::abs (d);
            const float stay = 0.7f;                                // para que no parpadee en el borde
            int& mood = v.mood[i];
            if (e > low + (mood == 0 ? -stay : stay))        mood = 0;
            else if (e < good + (mood == 2 ? stay : -stay))  mood = 2;
            else                                             mood = 1;
            if (mood == 0 && e > worstBy) { worst = (int) i; worstBy = e; v.says = u8 (d < 0 ? less[i] : more[i]); }
        }
        if (worst < 0) v.says = v.mood == std::array<int, 3> { 2, 2, 2 } ? u8 ("La banda suena completa") : u8 ("La banda viene bien");
    }
    if (const int r = range.load(); r > 0 && r < numRanges) v.says = u8 (listenRanges[r].tip);
    view = v;
}

PocketRefProcessor::View PocketRefProcessor::getView() const { const juce::ScopedLock sl (dataLock); return view; }

juce::AudioProcessorEditor* PocketRefProcessor::createEditor() { return new PocketRefEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PocketRefProcessor(); }
