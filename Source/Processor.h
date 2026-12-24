#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Loudness.h"
#include "Ranges.h"
#include "Platforms.h"
#include "CodecSim.h"
#include "Spectrum.h"
#include <array>

class PocketServer;

struct Note { int id = 0; double time = -1.0; juce::String text; bool onRef = false, done = false; };

class PocketRefProcessor : public juce::AudioProcessor
{
public:
    PocketRefProcessor();
    ~PocketRefProcessor() override;

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "PocketRef"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Se pueden llamar desde cualquier hilo menos el de audio.
    void loadReference (const juce::File&);
    void addNote (const juce::String& text, double time, bool onRef);
    void setNoteDone (int id, bool);
    void removeNote (int id);
    void removeDoneNotes();
    std::vector<Note> getNotes() const;
    juce::String notesJson() const;
    juce::String notesAsText() const;
    static juce::String clock (double seconds);
    std::atomic<int> notesRevision { 1 };
    bool isRefHeard() const { return streamOnRef; }
    juce::String getRefName() const;
    juce::String getRefError() const;
    juce::String stateJson() const;
    int pullStream (float* interleaved, int maxFrames, bool& onRef);

    std::atomic<bool> listenRef { false }, mono { false }, muteMonitors { false };
    std::atomic<float> refStart { 0.0f };          // 0..1 dentro del tema
    std::atomic<int> listeners { 0 };
    std::atomic<float> mixLufs { -100.0f }, refLufs { -100.0f }, refGainDb { 0.0f };
    std::atomic<bool> gainLimited { false }, hostPlaying { false }, refLoading { false };
    std::atomic<double> hostTime { -1.0 }, streamRate { 48000.0 }, refSeconds { 0.0 };

    std::atomic<int> range { 0 }, tint { 0 }, platform { 0 }, who { 0 };
    std::atomic<float> lufsTotal { -100.0f }, peakTotal { 0 }, holdL { 0 }, holdR { 0 };
    std::atomic<bool> restartMeasure { false };
    std::atomic<float> peakL { 0 }, peakR { 0 }, lufsShort { -100.0f }, correlation { 0 }, monoLoss { 0 };
    std::atomic<bool> clipped { false }, editorOpen { false };

    // Lo que muestran la pantallita del plugin y la del celu.
    struct View
    {
        std::array<float, SpectrumCalc::bars> mix {}, ref {};   // 0..1
        std::array<float, SpectrumCalc::bars> dif {};           // dB: positivo = te sobra
        int mood = 1;                                           // 0 preocupado, 1 tranqui, 2 contento
        juce::String says, detail;
        bool hasMix = false, hasRef = false;
    };
    View getView() const;
    juce::String platformInfo() const;

    PocketServer& getServer() { return *server; }

private:
    struct Reference { juce::AudioBuffer<float> audio; double rate = 0; float peak = 0, lufs = -100; };
    void startLoad();

    std::unique_ptr<Reference> reference;          // protegido por refLock
    juce::SpinLock refLock;
    juce::int64 refPos = 0;
    bool wasRef = false;
    float lastStart = -1.0f;

    struct Analysis : juce::Thread
    {
        explicit Analysis (PocketRefProcessor& p) : Thread ("PocketRef analysis"), o (p) {}
        void run() override { while (! threadShouldExit()) { o.analyse(); wait (30); } }
        PocketRefProcessor& o;
    };
    void analyse();
    void judge (View&, double sr);

    juce::AbstractFifo anFifo { 1 << 15 };
    std::vector<float> anData;
    std::vector<float> anRing;                     // solo lo toca el hilo de análisis
    int anPos = 0, anNew = 0;
    double slowSeconds = 0, anRate = 0;
    SpectrumCalc calc;
    SpectrumCalc::Power now, fastAvg, slowAvg, difAvg;
    int worstBar = -1;
    juce::uint32 lastJudge = 0;
    SpectrumCalc::Power refPower;                  // protegido por dataLock
    View view;                                     // protegido por dataLock
    Analysis analysis { *this };

    // Todo esto vive en el hilo que manda al celu, después de la cola de audio.
    struct Chain
    {
        CodecSim codec;
        std::array<std::array<float, CodecSim::N>, 2> in {}, d1 {}, d2 {}, coded {};
        int fill = 0, loaded = 0, warm = 0; bool f0 = false, f1 = false, f2 = false;
        float blend = 0;
        RangeFilter filter; int range = 0; float fade = 1.0f, mono = 0;
        double sr = 0;
        std::vector<float> out; size_t outPos = 0; bool outRef = false;
    } chain;
    void runChain();
    int holdCountL = 0, holdCountR = 0;
    double sLL = 0, sRR = 0, sLR = 0, mLL = 0, mMid = 0;

    LoudnessMeter mixMeter;
    juce::SmoothedValue<float> xfade, refGain, mixGain, muteGain;
    juce::AudioBuffer<float> scratch;

    juce::AbstractFifo fifo { 1 << 16 };
    std::vector<float> fifoData;
    std::atomic<bool> streamOnRef { false };

    mutable juce::CriticalSection dataLock;        // notas, nombre y ruta
    std::vector<Note> notes;                       // ordenadas por minuto
    int nextNoteId = 1;
    juce::File refFile;
    juce::String refName, refError;

    std::unique_ptr<PocketServer> server;
    juce::ThreadPool loader { 1 };
    std::atomic<int> loadId { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PocketRefProcessor)
};
