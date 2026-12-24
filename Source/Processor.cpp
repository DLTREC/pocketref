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
    mixGain.reset (sr, 0.25);   mixGain.setCurrentAndTargetValue (1.0f);
    muteGain.reset (sr, 0.02);  muteGain.setCurrentAndTargetValue (1.0f);
    refGain.reset (sr, 0.25);   refGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (refGainDb.load()));
    lufsTotal = -100.0f; peakTotal = 0; holdL = 0; holdR = 0;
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
    if (restartMeasure.exchange (false)) { mixMeter.resetIntegrated(); peakTotal = 0; }
    lufsTotal = mixMeter.getIntegrated();
    const int plat = platform.load();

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
        peakTotal = juce::jmax (peakTotal.load(), pl, pr);
        auto hold = [total, sr, fall] (std::atomic<float>& h, int& left, float p)
        {
            if (p >= h.load()) { h = p; left = (int) (1.5 * sr); }
            else if ((left -= total) <= 0) h = h.load() * fall;
        };
        hold (holdL, holdCountL, pl); hold (holdR, holdCountR, pr);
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
            if (plat > 0) { db = platformGainDb (plat, reference->lufs, juce::Decibels::gainToDecibels (reference->peak, -100.0f)); limited = false; }
            refGainDb = db; gainLimited = limited;
            refGain.setTargetValue (juce::Decibels::decibelsToGain (db));
        }

        const bool useRef = wantRef && have;
        xfade.setTargetValue (useRef ? 1.0f : 0.0f);
        mixGain.setTargetValue (juce::Decibels::decibelsToGain (platformGainDb (plat, lufsTotal, juce::Decibels::gainToDecibels (peakTotal.load(), -100.0f))));

        if (have)
        {
            const auto len = (juce::int64) reference->audio.getNumSamples();
            const float st = refStart.load();
            if ((useRef && ! wasRef) || std::abs (st - lastStart) > 1.0e-5f)
                refPos = juce::jlimit ((juce::int64) 0, len - 1, (juce::int64) (st * (double) len));
            lastStart = st;
        }
        wasRef = useRef;

        int done = 0;
        while (done < total)
        {
            const int n = juce::jmin (total - done, scratch.getNumSamples());
            auto* sl = scratch.getWritePointer (0);
            auto* sr = scratch.getWritePointer (1);
            for (int i = 0; i < n; ++i)
            {
                const float x = xfade.getNextValue(), g = refGain.getNextValue(), mg = mixGain.getNextValue();
                float l = inL[done + i] * mg * (1.0f - x), r = inR[done + i] * mg * (1.0f - x);
                if (have && x > 0.0f)
                {
                    const auto len = (juce::int64) reference->audio.getNumSamples();
                    l += reference->audio.getSample (0, (int) refPos) * g * x;
                    r += reference->audio.getSample (1, (int) refPos) * g * x;
                    if (++refPos >= len) refPos = 0;
                }
                sl[i] = l;
                sr[i] = r;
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
    auto& c = chain;
    if (c.outPos >= c.out.size())
    {
        // Junta un bloque de 1024 y lo pasa por la cadena de escucha.
        const auto r = fifo.read (juce::jmin (CodecSim::N - c.fill, fifo.getNumReady()));
        auto take = [&] (int start, int n)
        {
            for (int i = 0; i < n; ++i, ++c.fill)
            { c.in[0][(size_t) c.fill] = fifoData[(size_t) (start + i) * 2]; c.in[1][(size_t) c.fill] = fifoData[(size_t) (start + i) * 2 + 1]; }
        };
        take (r.startIndex1, r.blockSize1); take (r.startIndex2, r.blockSize2);
        if (c.fill < CodecSim::N) return 0;
        c.f2 = c.f1; c.f1 = c.f0; c.f0 = streamOnRef;
        runChain();
        c.fill = 0; c.outPos = 0; c.outRef = c.f2;
    }
    const int n = juce::jmin (maxFrames, (int) (c.out.size() - c.outPos) / 2);
    std::copy_n (c.out.begin() + (std::ptrdiff_t) c.outPos, n * 2, out);
    c.outPos += (size_t) n * 2;
    onRef = c.outRef;
    return n;
}

void PocketRefProcessor::runChain()
{
    auto& c = chain;
    constexpr int N = CodecSim::N;
    const double sr = streamRate.load();
    if (sr != c.sr) { c.sr = sr; c.loaded = 0; c.warm = 0; c.blend = 0; c.filter.set (sr, c.range); }
    c.out.resize ((size_t) N * 2);

    // Compresión: para cambiar de plataforma vuelve a la señal limpia, carga la otra y entra de nuevo.
    int want = platform.load();
    if (platforms[want].kbps <= 0) want = 0;
    if (want != c.loaded && c.blend <= 0.0f)
    {
        c.loaded = want; c.warm = 0;
        if (want > 0) { c.codec.set (sr, platforms[want].kbps, platforms[want].lowpass); c.codec.reset(); }
    }
    if (c.loaded > 0)
    {
        const float* in[2] = { c.in[0].data(), c.in[1].data() }; float* o[2] = { c.coded[0].data(), c.coded[1].data() };
        c.codec.process (in, o);
        ++c.warm;
    }
    const float goal = c.loaded > 0 && c.loaded == want && c.warm > 4 ? 1.0f : 0.0f, step = 1.0f / N;

    const int wantRange = range.load();
    const float fadeStep = (float) (1.0 / (0.005 * sr)), monoGoal = mono ? 1.0f : 0.0f, monoStep = (float) (1.0 / (0.02 * sr));
    for (size_t i = 0; i < (size_t) N; ++i)
    {
        c.blend = goal > c.blend ? juce::jmin (goal, c.blend + step) : juce::jmax (goal, c.blend - step);
        float l = c.d2[0][i], r = c.d2[1][i];
        if (c.blend > 0.0f) { l += (c.coded[0][i] - l) * c.blend; r += (c.coded[1][i] - r) * c.blend; }

        // Rango: baja en 5 ms, cambia el filtro y vuelve a subir. Sin clicks.
        if (c.range != wantRange)
        {
            c.fade -= fadeStep;
            if (c.fade <= 0.0f) { c.fade = 0.0f; c.range = wantRange; c.filter.set (sr, c.range); }
        }
        else if (c.fade < 1.0f) c.fade = juce::jmin (1.0f, c.fade + fadeStep);
        if (c.filter.active()) { l = c.filter.run (0, l); r = c.filter.run (1, r); }
        if (c.fade < 1.0f) { l *= c.fade; r *= c.fade; }

        c.mono = monoGoal > c.mono ? juce::jmin (monoGoal, c.mono + monoStep) : juce::jmax (monoGoal, c.mono - monoStep);
        const float mid = 0.5f * (l + r);
        c.out[i * 2] = l + (mid - l) * c.mono; c.out[i * 2 + 1] = r + (mid - r) * c.mono;
    }
    c.d2 = c.d1; c.d1 = c.in;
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
        s << (n.done ? "[x] " : "[ ] ") << clock (n.time) << "  " << n.text << (n.onRef ? " (en la referencia)" : "") << "\n";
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
    o->setProperty ("mood", vw.mood);
    o->setProperty ("says", vw.says);
    o->setProperty ("detail", vw.detail);
    o->setProperty ("who", who.load());
    o->setProperty ("plat", platform.load());
    o->setProperty ("platInfo", platformInfo());
    // La cadena de escucha atrasa dos bloques: el minuto que ve el celu ya lo descuenta.
    const double t = hostTime.load();
    o->setProperty ("time", t >= 0.0 && hostPlaying ? juce::jmax (0.0, t - CodecSim::delay / streamRate.load()) : t);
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
    x.setAttribute ("who", who.load());
    // MIX/REF, la plataforma, el rango y el mute no se guardan: una sesión siempre abre sonando normal.
    copyXmlToBinary (x, mb);
}

void PocketRefProcessor::setStateInformation (const void* d, int n)
{
    auto x = getXmlFromBinary (d, n);
    if (x == nullptr || ! x->hasTagName ("PocketRef")) return;
    refStart = juce::jlimit (0.0f, 1.0f, (float) x->getDoubleAttribute ("start"));
    mono = x->getBoolAttribute ("mono");
    tint = juce::jlimit (0, 4, x->getIntAttribute ("tint"));
    who = juce::jlimit (0, 4, x->getIntAttribute ("who"));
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

void PocketRefProcessor::analyse()
{
    const double sr = streamRate.load();
    if (std::abs (sr - anRate) > 0.5) { anRate = sr; fastAvg.clear(); slowAvg.clear(); difAvg.clear(); slowSeconds = 0; anNew = 0; }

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
        if (fastAvg.empty()) { fastAvg = now; slowAvg = now; difAvg = now; }
        const double dt = hop / sr, a = 1.0 - std::exp (-dt / 0.7), b = 1.0 - std::exp (-dt / 8.0);
        for (size_t k = 0; k < now.size(); ++k) fastAvg[k] += (now[k] - fastAvg[k]) * a;
        if (tot > 1.0e-6)                                           // las pausas no cambian el humor
        {
            // Al principio promedia parejo, después olvida de a poco.
            const double g = juce::jmax (b, dt / (slowSeconds + dt));
            const double q = juce::jmax (1.0 - std::exp (-dt / 3.0), dt / (slowSeconds + dt));
            for (size_t k = 0; k < now.size(); ++k) { slowAvg[k] += (now[k] - slowAvg[k]) * g; difAvg[k] += (now[k] - difAvg[k]) * q; }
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

    // Diferencia tonal: se descuenta el promedio, para comparar color y no volumen.
    auto compare = [sr, this] (const SpectrumCalc::Power& p, std::array<float, SpectrumCalc::bars>& out)
    {
        float mean = 0; int n = 0;
        for (int i = 0; i < SpectrumCalc::bars; ++i)
        {
            const double lo = SpectrumCalc::barHz (i), hi = SpectrumCalc::barHz (i + 1);
            const float a = SpectrumCalc::db (SpectrumCalc::band (p, sr, lo, hi)), b = SpectrumCalc::db (SpectrumCalc::band (refPower, sr, lo, hi));
            out[(size_t) i] = a < -90.0f && b < -90.0f ? 0.0f : a - b;
            if (lo > 100 && hi < 10000) { mean += out[(size_t) i]; ++n; }
        }
        mean /= (float) n;
        auto raw = out;
        for (int i = 0; i < SpectrumCalc::bars; ++i)
        {
            auto at = [&] (int k) { return raw[(size_t) juce::jlimit (0, SpectrumCalc::bars - 1, k)] - mean; };
            out[(size_t) i] = juce::jlimit (-18.0f, 18.0f, 0.25f * at (i - 1) + 0.5f * at (i) + 0.25f * at (i + 1));
        }
    };
    if (v.hasMix && v.hasRef) compare (difAvg, v.dif); else v.dif.fill (0);

    if (streamOnRef.load()) { v.mood = 2; v.says = u8 ("Así tiene que llegar"); v.detail = u8 ("Es tu tema de referencia"); lastJudge = 0; }
    else if (! v.hasRef)    { v.mood = 1; v.says = u8 ("Cargá una referencia"); v.detail = u8 ("Y te digo qué le sobra o le falta"); lastJudge = 0; }
    else if (! v.hasMix)    { v.mood = 1; v.says = u8 ("Dale play a tu mezcla"); v.detail = u8 ("Necesito escuchar unos segundos"); lastJudge = 0; }
    else if (const auto t = juce::Time::getMillisecondCounter(); lastJudge == 0 || t - lastJudge > 1500)
    {
        lastJudge = t;
        std::array<float, SpectrumCalc::bars> d {};
        compare (slowAvg, d);
        int top = -1; float best = 0;
        for (int i = 0; i < SpectrumCalc::bars; ++i)
        {
            const double hz = SpectrumCalc::barHz (i);
            if (hz < 45 || hz > 14000) continue;
            const float e = std::abs (d[(size_t) i]) * (hz < 60 ? 0.8f : 1.0f) + (std::abs (i - worstBar) <= 2 ? 0.8f : 0.0f);      // no salta entre dos problemas parejos
            if (e > best) { best = e; top = i; }
        }
        worstBar = top;
        const float x = top >= 0 ? d[(size_t) top] : 0.0f, e = std::abs (x);
        v.mood = e > (v.mood == 0 ? 4.5f : 5.0f) ? 0 : e < (v.mood == 2 ? 3.3f : 3.0f) ? 2 : 1;
        if (v.mood == 2) { v.says = u8 ("Suena muy pareja"); v.detail = u8 ("A menos de 3 dB de la referencia en todo el rango"); }
        else
        {
            static const char* const zone[6][2] = { { "Le falta sub", "Tiene mucho sub" }, { "Le faltan graves", "Tiene muchos graves" }, { "Le faltan medios bajos", "Tiene muchos medios bajos" },
                                                    { "Le faltan medios", "Tiene muchos medios" }, { "Le falta presencia", "Tiene mucha presencia" }, { "Le falta brillo", "Tiene mucho brillo" } };
            const double hz = SpectrumCalc::barHz (top) * 1.0817;
            const int z = hz < 60 ? 0 : hz < 250 ? 1 : hz < 500 ? 2 : hz < 2000 ? 3 : hz < 6000 ? 4 : 5;
            const int nice = hz < 100 ? 5 : hz < 1000 ? 10 : 100, f = juce::roundToInt (hz / nice) * nice;
            v.says = u8 (zone[z][x < 0 ? 0 : 1]);
            v.detail = juce::String (juce::roundToInt (e)) + u8 (x < 0 ? " dB menos que la referencia, cerca de " : " dB más que la referencia, cerca de ")
                     + (f < 1000 ? juce::String (f) + " Hz" : juce::String (f / 1000.0, 1).replaceCharacter ('.', ',') + " kHz");
        }
    }
    view = v;
}

juce::String PocketRefProcessor::platformInfo() const
{
    auto u8 = [] (const char* t) { return juce::String::fromUTF8 (t); };
    const int p = platform.load();
    if (p == 0) return u8 ("Sin cambios: tu mezcla como sale del DAW");
    const float l = lufsTotal.load();
    if (l <= -70.0f) return u8 ("Dale play para medir tu mezcla");
    const float g = platformGainDb (p, l, juce::Decibels::gainToDecibels (peakTotal.load(), -100.0f));
    const juce::String n = juce::String (std::abs (g), 1).replaceCharacter ('.', ',') + " dB";
    juce::String s = g < -0.05f ? "Te baja " + n : g > 0.05f ? "Te sube " + n : l < -14.1f ? u8 ("No te sube, aunque estés bajo") : u8 ("No te cambia el volumen");
    return s + u8 (p == 2 ? ". No comprime el archivo" : p == 4 ? ". Es la que más comprime" : ". Comprime el archivo");
}

PocketRefProcessor::View PocketRefProcessor::getView() const { const juce::ScopedLock sl (dataLock); return view; }

juce::AudioProcessorEditor* PocketRefProcessor::createEditor() { return new PocketRefEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PocketRefProcessor(); }
