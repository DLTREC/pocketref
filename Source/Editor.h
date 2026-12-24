#pragma once
#include "Processor.h"
#include "../third_party/qrcodegen.hpp"
#include <functional>

// Botón que se dibuja con una función: así cada tecla tiene su forma.
class DrawnButton : public juce::Button
{
public:
    explicit DrawnButton (const juce::String& name) : juce::Button (name) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    std::function<void (juce::Graphics&, juce::Rectangle<float>, bool down)> draw;
    void paintButton (juce::Graphics& g, bool, bool down) override { if (draw) draw (g, getLocalBounds().toFloat(), down); }
};

class PocketRefEditor : public juce::AudioProcessorEditor,
                        public juce::FileDragAndDropTarget,
                        private juce::Timer
{
public:
    explicit PocketRefEditor (PocketRefProcessor&);
    ~PocketRefEditor() override;
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray& f, int, int) override { if (! f.isEmpty()) proc.loadReference (juce::File (f[0])); }
    void showMeters() { showQr = false; refresh(); }

private:
    class NoteList : public juce::Component
    {
    public:
        explicit NoteList (PocketRefEditor& e) : ed (e) {}
        void refresh (int width);
        void paint (juce::Graphics&) override;
        void mouseUp (const juce::MouseEvent&) override;
    private:
        struct Row { Note note; juce::Rectangle<int> area; juce::TextLayout layout; };
        PocketRefEditor& ed;
        std::vector<Row> rows;
    };
    struct Body : juce::Component
    {
        explicit Body (PocketRefEditor& e) : ed (e) {}
        void paint (juce::Graphics& g) override { ed.paintBody (g); }
        void paintOverChildren (juce::Graphics& g) override { ed.paintGlass (g); }
        PocketRefEditor& ed;
    };
    struct Theme { const char* name; juce::Colour shell, side, bezel, text, key; };
    static const Theme themes[5];
    const Theme& theme() const { return themes[juce::jlimit (0, 4, proc.tint.load())]; }

    void timerCallback() override;
    void refresh();
    void layout();
    void paintBody (juce::Graphics&);
    void paintGlass (juce::Graphics&);
    void paintScreen (juce::Graphics&);
    void paintChart (juce::Graphics&);
    juce::Image makeBackground() const;
    void paintQr (juce::Graphics&);
    void chooseReference();
    void addTyped();
    juce::Font pixel (float h) const, rubik (float h, bool black = false) const;
    DrawnButton& make (const juce::String& name, std::function<void()> click);

    PocketRefProcessor& proc;
    juce::Typeface::Ptr pix, rub, rubB;
    Body body { *this };
    juce::OwnedArray<DrawnButton> buttons;
    DrawnButton *mix = nullptr, *ref = nullptr, *load = nullptr, *monoB = nullptr, *mute = nullptr, *qrB = nullptr,
                *copy = nullptr, *net = nullptr, *copyNotes = nullptr, *clear = nullptr, *clip = nullptr,
                *prev = nullptr, *next = nullptr, *difB = nullptr, *espB = nullptr, *lufsB = nullptr;
    juce::Array<DrawnButton*> swatches, rangeKeys, platKeys;
    juce::Image background;
    juce::TextEditor input;
    juce::Viewport view;
    NoteList list { *this };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tips { this, 600 };

    juce::String url;
    std::unique_ptr<qrcodegen::QrCode> qr;
    PocketRefProcessor::View shown;
    bool showQr = true, showDif = true, typing = false, typedOnRef = false;
    int shownRevision = 0, lastListeners = 0, lastTint = -1;
    double typedTime = -1.0;
};
