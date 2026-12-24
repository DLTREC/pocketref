#include "Editor.h"
#include "Server.h"
#include "Sprites.h"
#include "BinaryData.h"

namespace
{
    constexpr int W = 960, H = 660;
    const juce::Colour lcd { 0xffb9c99c }, ink { 0xff20301e }, midInk { 0xff6d8058 }, zoneTint { 0xffa9ba8c }, pale { 0xffd6e2bd }, shade { 0xff86996c }, field { 0xffcbd9b1 },
                       hint { 0xff4c5f43 }, yellow { 0xffffd035 }, dark { 0xff171c20 };
    juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }
    juce::String num (float v, int d = 1) { return juce::String (v, d).replaceCharacter ('.', ','); }
    const juce::Rectangle<int> bigLcd { 55, 95, 522, 504 }, noteLcd { 617, 399, 292, 154 };
    constexpr int X0 = 74, chartTop = 328, chartH = 126, base = chartTop + chartH;

    void drawCharacter (juce::Graphics& g, int who, int mood, int x, int y, int px)
    {
        const auto& d = characterSprites[who][mood];
        for (int pass = 0; pass < 2; ++pass)               // primero la sombrita sobre el vidrio
            for (int r = 0; r < spriteSize; ++r)
                for (int c = 0; c < spriteSize;)
                {
                    auto at = [&] (int k) { return (d[r * 9 + k / 4] >> (6 - 2 * (k % 4))) & 3; };
                    const int v = at (c); int n = 1;
                    while (c + n < spriteSize && at (c + n) == v) ++n;
                    if (v != 0)
                    {
                        g.setColour (pass == 0 ? ink.withAlpha (0.16f) : v == 1 ? pale : v == 2 ? shade : ink);
                        g.fillRect (x + c * px + (pass == 0 ? 3 : 0), y + r * px + (pass == 0 ? 3 : 0), n * px, px);
                    }
                    c += n;
                }
    }
    // Borde hundido: sombra interna que se va apagando.
    void sunken (juce::Graphics& g, juce::Rectangle<float> r, float corner, float strength)
    {
        juce::Path clip; clip.addRoundedRectangle (r, corner);
        const juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (clip);
        for (int i = 0; i < 9; ++i)
        {
            g.setColour (juce::Colours::black.withAlpha (strength * (float) (9 - i) / 40.0f));
            g.drawRoundedRectangle (r.translated (0, 1.5f).expanded (0.5f - (float) i * 0.7f), corner, 1.6f);
        }
    }
}

const PocketRefEditor::Theme PocketRefEditor::themes[5] = {
    { "Petróleo", juce::Colour (0xff2fa396), juce::Colour (0xff26877c), juce::Colour (0xff0c2b28), juce::Colour (0xff08302c), juce::Colour (0xff9bdad2) },
    { "Chicle",   juce::Colour (0xffec8fb3), juce::Colour (0xffcc7396), juce::Colour (0xff3a1529), juce::Colour (0xff3a1026), juce::Colour (0xfffbd3e1) },
    { "Uva",      juce::Colour (0xff9d8ce6), juce::Colour (0xff8171c9), juce::Colour (0xff211a45), juce::Colour (0xff1f1547), juce::Colour (0xffd8d0fa) },
    { "Lima",     juce::Colour (0xffa3c957), juce::Colour (0xff88ad40), juce::Colour (0xff22300f), juce::Colour (0xff202f0c), juce::Colour (0xffdaeeb0) },
    { "Grafito",  juce::Colour (0xff4a5259), juce::Colour (0xff3a4147), juce::Colour (0xff15191c), juce::Colours::white,      juce::Colour (0xffc6ced4) } };

juce::Font PocketRefEditor::pixel (float h) const { return juce::Font (juce::FontOptions (pix).withPointHeight (h)); }
juce::Font PocketRefEditor::rubik (float h, bool black) const { return juce::Font (juce::FontOptions (black ? rubB : rub).withPointHeight (h)); }

DrawnButton& PocketRefEditor::make (const juce::String& name, std::function<void()> click)
{
    auto* b = buttons.add (new DrawnButton (name));
    b->setTitle (name);
    b->onClick = [this, click] { click(); refresh(); };
    body.addAndMakeVisible (b);
    return *b;
}

PocketRefEditor::PocketRefEditor (PocketRefProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    pix  = juce::Typeface::createSystemTypefaceFor (BinaryData::Pixel_ttf, (size_t) BinaryData::Pixel_ttfSize);
    rub  = juce::Typeface::createSystemTypefaceFor (BinaryData::Rubik_ttf, (size_t) BinaryData::Rubik_ttfSize);
    rubB = juce::Typeface::createSystemTypefaceFor (BinaryData::RubikBlack_ttf, (size_t) BinaryData::RubikBlack_ttfSize);

    proc.editorOpen = true;
    showQr = proc.listeners == 0;
    lastListeners = proc.listeners;
    shown = proc.getView();
    addAndMakeVisible (body);

    auto big = [this] (juce::Colour top, juce::Colour low, bool isRef)
    {
        return [this, top, low, isRef] (juce::Graphics& g, juce::Rectangle<float> r, bool down)
        {
            const bool on = proc.listenRef == isRef || down;
            auto k = r.withTrimmedBottom (7.0f);
            g.setColour (juce::Colours::black.withAlpha (0.36f)); g.fillRoundedRectangle (k.translated (0, 7.0f), 20.0f);
            if (on) k.translate (0, 6.0f);
            g.setGradientFill ({ top, 0, k.getY(), low, 0, k.getBottom(), false }); g.fillRoundedRectangle (k, 20.0f);
            if (on) { sunken (g, k, 20.0f, 0.9f); g.setColour (dark.withAlpha (0.88f)); g.drawRoundedRectangle (k.reduced (1.5f), 18.5f, 3.0f); }
            else    { g.setGradientFill ({ juce::Colours::white.withAlpha (0.65f), 0, k.getY(), juce::Colours::white.withAlpha (0.0f), 0, k.getY() + 14, false }); g.drawRoundedRectangle (k.reduced (1.0f), 19.0f, 1.8f); }
            g.setColour (dark); g.setFont (rubik (19.0f));
            g.drawText (isRef ? "Referencia" : "Tu mezcla", k, juce::Justification::centred);
        };
    };
    mix = &make ("Tu mezcla", [this] { proc.listenRef = false; });
    mix->draw = big (juce::Colour (0xffffd94f), juce::Colour (0xfff9c526), false);
    ref = &make ("Referencia", [this] { if (proc.refLufs > -100.0f) proc.listenRef = true; else chooseReference(); });
    ref->draw = big (juce::Colour (0xffff8569), juce::Colour (0xfff4674b), true);

    auto key = [this] (juce::Button* b, bool on, juce::Graphics& g, juce::Rectangle<float> r, bool down)
    {
        auto k = r.withTrimmedBottom (2.0f);
        const float c = 11.0f;
        if (on || down)
        {
            g.setColour (yellow); g.fillRoundedRectangle (k, c); sunken (g, k, c, 0.55f);
        }
        else
        {
            g.setColour (juce::Colours::black.withAlpha (0.3f)); g.fillRoundedRectangle (k.translated (0, 2.0f), c);
            g.setColour (theme().key); g.fillRoundedRectangle (k, c);
            g.setGradientFill ({ juce::Colours::white.withAlpha (0.7f), 0, k.getY(), juce::Colours::white.withAlpha (0.0f), 0, k.getY() + 8, false }); g.drawRoundedRectangle (k.reduced (0.7f), c, 1.3f);
        }
        g.setColour (dark); g.setFont (rubik (14.0f));
        g.drawFittedText (b->getButtonText(), k.toNearestInt().reduced (6, 0), juce::Justification::centred, 1);
    };
    load = &make (u8 ("Cargar referencia"), [this] { chooseReference(); });
    load->setTooltip (u8 ("Tocá para elegir otro tema, o arrastralo acá"));
    load->draw = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool d)
    {
        g.setColour (d ? theme().bezel.brighter (0.2f) : theme().bezel); g.fillRoundedRectangle (r, 12.0f); sunken (g, r, 12.0f, 1.2f);
        g.setColour (juce::Colours::white); g.setFont (rubik (14.0f));
        g.drawFittedText (load->getButtonText(), r.toNearestInt().reduced (14, 0), juce::Justification::centred, 1);
    };
    auto simple = [this, key] (DrawnButton*& slot, const char* name, std::function<void()> click, std::function<bool()> on)
    {
        auto* b = slot = &make (u8 (name), std::move (click));
        b->draw = [key, b, on] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { key (b, on(), g, r, d); };
    };
    simple (qrB, "Ver QR", [this] { showQr = ! showQr; }, [] { return false; });
    simple (monoB, "Mono", [this] { proc.mono = ! proc.mono; }, [this] { return proc.mono.load(); });
    simple (mute, "Mutear monitores", [this] { proc.muteMonitors = ! proc.muteMonitors; }, [this] { return proc.muteMonitors.load(); });
    mute->setTooltip (u8 ("Solo mientras haya un celu escuchando. No afecta el bounce offline."));

    for (int i = 0; i < numPlatforms; ++i)
    {
        auto* b = &make (platforms[i].name, [this, i] { proc.platform = i; });
        b->draw = [this, key, b, i] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { key (b, proc.platform == i, g, r, d); };
        platKeys.add (b);
    }
    for (int i = 0; i < 5; ++i)
    {
        auto& b = make (u8 (themes[i].name), [this, i] { proc.tint = i; });
        b.setTooltip (u8 (themes[i].name));
        b.draw = [this, i] (juce::Graphics& g, juce::Rectangle<float> r, bool)
        {
            const auto c = r.withSizeKeepingCentre (22, 22);
            g.setColour (themes[i].shell); g.fillEllipse (c);
            const bool on = proc.tint == i;
            g.setColour (on ? theme().text : theme().bezel);
            g.drawEllipse (on ? c.expanded (3.5f) : c.expanded (0.8f), on ? 2.0f : 1.6f);
        };
        swatches.add (&b);
    }

    auto lcdKey = [this] (juce::Button* b, bool on, juce::Graphics& g, juce::Rectangle<float> r, bool down)
    {
        g.setColour (ink);
        if (on || down) g.fillRect (r); else g.drawRect (r, 2.0f);
        g.setColour (on || down ? juce::Colour (0xffcfdcb5) : ink); g.setFont (pixel (17.0f));
        g.drawFittedText (b->getButtonText(), r.toNearestInt(), juce::Justification::centred, 1);
    };
    for (int i = 0; i < numRanges; ++i)
    {
        auto* b = &make (u8 (listenRanges[i].name), [this, i] { proc.range = i; });
        b->setTooltip (i == 0 ? u8 ("Escuchar todo el rango en el celu") : u8 ("Escuchar solo ") + u8 (listenRanges[i].hz) + u8 (" en el celu"));
        b->draw = [this, lcdKey, b, i] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { lcdKey (b, proc.range == i, g, r, d); };
        rangeKeys.add (b);
    }
    difB = &make ("Diferencia", [this] { showDif = true; });
    difB->draw = [this, lcdKey] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { lcdKey (difB, showDif, g, r, d); };
    espB = &make ("Espectro", [this] { showDif = false; });
    espB->draw = [this, lcdKey] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { lcdKey (espB, ! showDif, g, r, d); };

    auto arrow = [] (bool left) { return [left] (juce::Graphics& g, juce::Rectangle<float> r, bool down)
    {
        g.setColour (down ? midInk : ink);
        static const int w[9] = { 2, 3, 4, 5, 5, 5, 4, 3, 2 };
        for (int k = 0; k < 9; ++k) g.fillRect (juce::Rectangle<float> (left ? r.getCentreX() + 5 - (float) w[k] * 2 : r.getCentreX() - 5, r.getCentreY() - 9 + (float) k * 2, (float) w[k] * 2, 2)); }; };
    prev = &make ("Personaje anterior", [this] { proc.who = (proc.who + numCharacters - 1) % numCharacters; }); prev->draw = arrow (true);
    next = &make ("Personaje siguiente", [this] { proc.who = (proc.who + 1) % numCharacters; });                next->draw = arrow (false);

    clip = &make ("Clip", [this] { proc.clipped = false; });
    clip->setTooltip (u8 ("Llegó a 0 dBFS. Tocá para resetear"));
    clip->draw = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool) { g.setColour (ink); g.fillRect (r); g.setColour (lcd); g.setFont (pixel (15.0f)); g.drawText ("CLIP", r, juce::Justification::centred); };
    lufsB = &make ("Medir de nuevo", [this] { proc.restartMeasure = true; });
    lufsB->setTooltip (u8 ("Promedio de todo lo que sonó. Tocá para medir de nuevo"));
    lufsB->draw = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool)
    {
        const float l = proc.lufsTotal, v = l <= -70.0f ? l : l + platformGainDb (proc.platform, l, juce::Decibels::gainToDecibels (proc.peakTotal.load(), -100.0f));
        g.setColour (ink); g.setFont (pixel (30.0f)); g.drawText (v <= -70.0f ? u8 ("–") : num (v), r.removeFromTop (28), juce::Justification::left);
        g.setFont (pixel (18.0f)); g.drawText ("LUFS", r.removeFromTop (20), juce::Justification::left);
    };

    copy = &make ("Copiar link", [this] { juce::SystemClipboard::copyTextToClipboard (url); });
    net  = &make ("Otra red", [this] { proc.getServer().nextAddress(); });
    copyNotes = &make ("Copiar", [this] { juce::SystemClipboard::copyTextToClipboard (proc.notesAsText()); });
    clear = &make ("Borrar hechas", [this] { proc.removeDoneNotes(); });
    for (auto* b : { copy, net, copyNotes, clear })
        b->draw = [lcdKey, b] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { lcdKey (b, false, g, r, d); };

    body.addAndMakeVisible (input);
    input.setFont (pixel (18.0f));
    input.setInputRestrictions (280);
    input.setIndents (9, 7);
    input.setColour (juce::TextEditor::backgroundColourId, field);
    input.setColour (juce::TextEditor::textColourId, ink);
    input.setColour (juce::TextEditor::highlightColourId, midInk.withAlpha (0.4f));
    input.setColour (juce::TextEditor::highlightedTextColourId, ink);
    input.setColour (juce::TextEditor::outlineColourId, ink);
    input.setColour (juce::TextEditor::focusedOutlineColourId, ink);
    input.setColour (juce::CaretComponent::caretColourId, ink);
    input.onTextChange = [this]
    {
        // El minuto se fija con la primera letra.
        if (input.isEmpty()) typing = false;
        else if (! typing) { typing = true; typedTime = proc.hostTime; typedOnRef = proc.isRefHeard(); }
    };
    input.onReturnKey = [this] { addTyped(); };
    input.onEscapeKey = [this] { input.clear(); typing = false; };

    body.addAndMakeVisible (view);
    view.setViewedComponent (&list, false);
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (7);
    view.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, ink);

    layout();
    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) W / H);
    setResizeLimits (W * 3 / 4, H * 3 / 4, W * 2, H * 2);
    setSize (W, H);
    refresh();
    timerCallback();
    startTimerHz (24);
}

PocketRefEditor::~PocketRefEditor() { stopTimer(); proc.editorOpen = false; }

void PocketRefEditor::resized()
{
    body.setBounds (0, 0, W, H);
    body.setTransform (juce::AffineTransform::scale ((float) getWidth() / (float) W));
}

void PocketRefEditor::layout()
{
    for (int i = 0; i < 5; ++i) swatches[i]->setBounds (353 + i * 35, 33, 35, 35);
    qrB->setBounds (820, 33, 92, 36);
    mix->setBounds (608, 82, 149, 81); ref->setBounds (769, 82, 149, 81);
    load->setBounds (608, 176, 310, 38);
    static const int px[numPlatforms][3] = { { 608, 253, 204 }, { 820, 253, 98 }, { 608, 297, 98 }, { 714, 297, 98 }, { 820, 297, 98 } };
    for (int i = 0; i < numPlatforms; ++i) platKeys[i]->setBounds (px[i][0], px[i][1], px[i][2], 38);
    monoB->setBounds (608, 575, 88, 41); mute->setBounds (706, 575, 196, 41);
    prev->setBounds (342, 170, 38, 40); next->setBounds (524, 170, 38, 40);
    difB->setBounds (X0, 291, 88, 28); espB->setBounds (X0 + 86, 291, 82, 28);
    int total = 0; juce::Array<int> w;
    for (auto* b : rangeKeys) { w.add (juce::GlyphArrangement::getStringWidthInt (pixel (17.0f), b->getButtonText()) + 18); total += w.getLast(); }
    float x = (float) X0; const float gap = (484.0f - (float) total) / (float) (numRanges - 1);
    for (int i = 0; i < numRanges; ++i) { rangeKeys[i]->setBounds (juce::roundToInt (x), 482, w[i], 27); x += (float) w[i] + gap; }
    clip->setBounds (262, 576, 40, 17);
    lufsB->setBounds (316, 533, 96, 50);
    copy->setBounds (344, 500, 104, 32); net->setBounds (456, 500, 92, 32);
    input.setBounds (629, 410, 268, 33);
    view.setBounds (629, 449, 272, 74);
    copyNotes->setBounds (629, 525, 74, 22); clear->setBounds (709, 525, 116, 22);
}

void PocketRefEditor::chooseReference()
{
    chooser = std::make_unique<juce::FileChooser> (u8 ("Elegí el tema de referencia"), juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.aif;*.aiff;*.mp3;*.m4a;*.flac;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& c) { if (c.getResult().existsAsFile()) proc.loadReference (c.getResult()); });
}

void PocketRefEditor::addTyped()
{
    proc.addNote (input.getText(), typedTime, typedOnRef);
    input.clear();
    typing = false;
    refresh();
}

void PocketRefEditor::timerCallback()
{
    const int ears = proc.listeners;
    if (ears > 0 && lastListeners == 0) showQr = false;             // se conectó: a los medidores
    const bool changed = ears != lastListeners;
    lastListeners = ears;
    shown = proc.getView();
    if (changed || proc.notesRevision != shownRevision || proc.tint != lastTint) refresh();
    else { body.repaint (bigLcd); body.repaint (604, 78, 318, 300); body.repaint (604, 571, 306, 48); }
    if (! typing) { const auto h = u8 ("Anotá algo en ") + PocketRefProcessor::clock (proc.hostTime); if (input.getTextToShowWhenEmpty() != h) { input.setTextToShowWhenEmpty (h, hint); input.repaint(); } }
    if (showQr && proc.getServer().getUrl() != url) refresh();
}

void PocketRefEditor::refresh()
{
    const auto now = proc.getServer().getUrl();
    if (now != url)
    {
        url = now;
        qr = url.isEmpty() ? nullptr : std::make_unique<qrcodegen::QrCode> (qrcodegen::QrCode::encodeText (url.toRawUTF8(), qrcodegen::QrCode::Ecc::MEDIUM));
    }
    if (lastTint != proc.tint || background.isNull()) { lastTint = proc.tint; background = makeBackground(); }
    const auto name = proc.getRefName();
    load->setButtonText (proc.refLoading ? u8 ("Cargando…") : proc.getRefError().isNotEmpty() ? proc.getRefError() : name.isEmpty() ? u8 ("Cargar referencia") : name);
    qrB->setButtonText (showQr ? "Medidores" : "Ver QR");
    for (auto* b : rangeKeys) b->setVisible (! showQr);
    for (auto* b : { prev, next, difB, espB, lufsB }) b->setVisible (! showQr);
    copy->setVisible (showQr && url.isNotEmpty()); net->setVisible (showQr && url.isNotEmpty());
    if (const int rev = proc.notesRevision; rev != shownRevision)
    {
        shownRevision = rev;
        list.refresh (view.getWidth() - 10);
        const auto all = proc.getNotes();
        copyNotes->setVisible (! all.empty());
        clear->setVisible (std::any_of (all.begin(), all.end(), [] (const Note& n) { return n.done; }));
    }
    clip->setVisible (! showQr && proc.clipped);
    body.repaint();
}

// Todo lo que no se mueve se dibuja una sola vez, al doble de resolución.
juce::Image PocketRefEditor::makeBackground() const
{
    const auto& t = theme();
    juce::Image im (juce::Image::ARGB, W * 2, H * 2, true);
    juce::Graphics g (im);
    g.addTransform (juce::AffineTransform::scale (2.0f));
    g.fillAll (juce::Colour (0xff17191b));
    const juce::Rectangle<float> shell (14, 14, 932, 622);
    g.setColour (juce::Colours::black.withAlpha (0.4f)); g.fillRoundedRectangle (shell.translated (0, 10), 44);
    g.setColour (t.side); g.fillRoundedRectangle (shell.translated (0, 9), 44);
    g.setColour (t.shell); g.fillRoundedRectangle (shell, 44);
    {
        juce::Path clipPath; clipPath.addRoundedRectangle (shell, 44);
        const juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (clipPath);
        g.setGradientFill ({ juce::Colours::white.withAlpha (0.13f), 0, 14, juce::Colours::white.withAlpha (0.0f), 0, 214, false }); g.fillRect (shell);
        g.setGradientFill ({ juce::Colours::black.withAlpha (0.0f), 0, 214, juce::Colours::black.withAlpha (0.1f), 0, 636, false }); g.fillRect (shell);
        // Textura del plástico
        juce::Image grain (juce::Image::ARGB, 512, 512, true);
        {
            juce::Image::BitmapData d (grain, juce::Image::BitmapData::writeOnly); juce::Random r (4);
            for (int y = 0; y < 512; ++y) for (int x = 0; x < 512; ++x)
            { const float n = (r.nextFloat() + r.nextFloat() - 1.0f) * 0.075f; d.setPixelColour (x, y, (n > 0 ? juce::Colours::white : juce::Colours::black).withAlpha (std::abs (n))); }
        }
        g.setFillType (juce::FillType (grain, juce::AffineTransform::scale (0.5f))); g.fillRect (shell);
    }
    g.setGradientFill ({ juce::Colours::white.withAlpha (0.5f), 0, 14, juce::Colours::white.withAlpha (0.0f), 0, 60, false }); g.drawRoundedRectangle (shell.reduced (1.0f), 43, 1.8f);
    g.setGradientFill ({ juce::Colours::black.withAlpha (0.0f), 0, 590, juce::Colours::black.withAlpha (0.25f), 0, 636, false }); g.drawRoundedRectangle (shell.reduced (1.0f), 43, 2.0f);

    for (auto c : { juce::Point<float> (38.5f, 38.5f), { 921.5f, 38.5f }, { 38.5f, 613.5f }, { 921.5f, 613.5f } })
    {
        const auto e = juce::Rectangle<float> (12, 12).withCentre (c);
        g.setColour (t.side); g.fillEllipse (e); g.setColour (juce::Colours::black.withAlpha (0.38f)); g.drawEllipse (e, 1.1f);
        g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillRect (juce::Rectangle<float> (6, 1.5f).withCentre (c)); g.fillRect (juce::Rectangle<float> (1.5f, 6).withCentre (c));
        g.setColour (juce::Colours::white.withAlpha (0.2f)); g.drawEllipse (e.translated (0, 0.9f), 0.5f);
    }
    auto well = [&] (juce::Rectangle<float> outer, float oc, juce::Rectangle<float> glass, float gc)
    {
        g.setColour (juce::Colours::white.withAlpha (0.28f)); g.fillRoundedRectangle (outer.translated (0, 1.2f), oc);
        g.setColour (t.bezel); g.fillRoundedRectangle (outer, oc); sunken (g, outer, oc, 2.0f);
        g.setColour (lcd); g.fillRoundedRectangle (glass, gc); sunken (g, glass, gc, 1.4f);
    };
    well ({ 42, 82, 548, 530 }, 24, bigLcd.toFloat(), 12);
    well ({ 608, 390, 310, 172 }, 18, noteLcd.toFloat(), 10);

    g.setFont (rubik (25.0f, true));
    g.setColour (juce::Colours::white.withAlpha (0.25f)); g.drawText ("PocketRef", 58, 34, 220, 34, juce::Justification::centredLeft);
    g.setColour (t.text); g.drawText ("PocketRef", 58, 33, 220, 34, juce::Justification::centredLeft);
    g.setFont (rubik (15.0f)); g.drawText (u8 ("Cómo suena en"), 608, 226, 300, 22, juce::Justification::left);
    return im;
}

void PocketRefEditor::paintBody (juce::Graphics& g)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (background, juce::Rectangle<float> (0, 0, W, H));
    const auto& t = theme();
    const int ears = proc.listeners;
    g.setFont (rubik (14.0f)); g.setColour (t.text);
    const auto s = ears == 0 ? u8 ("Sin celu") : ears == 1 ? juce::String ("Celu conectado") : juce::String (ears) + " celus conectados";
    const int w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), s) + 2;
    g.drawText (s, 806 - w, 34, w, 34, juce::Justification::centredRight);
    const juce::Rectangle<float> led (806.0f - (float) w - 17.0f, 46.5f, 9, 9);
    if (ears > 0) { g.setGradientFill ({ juce::Colour (0x998dff9a), led.getCentreX(), led.getCentreY(), juce::Colour (0x008dff9a), led.getCentreX() + 10, led.getCentreY(), true }); g.fillEllipse (led.expanded (6)); }
    g.setColour (juce::Colours::black.withAlpha (0.4f)); g.fillEllipse (led.expanded (1.8f));
    g.setColour (ears > 0 ? juce::Colour (0xff8dff9a) : t.side.darker (0.3f)); g.fillEllipse (led);

    g.setColour (t.text); g.setFont (rubik (14.0f));
    g.drawFittedText (proc.platformInfo(), 608, 341, 310, 40, juce::Justification::topLeft, 2, 1.0f);

    if (showQr) paintQr (g); else paintScreen (g);
    if (proc.getNotes().empty())
    {
        g.setColour (ink); g.setFont (pixel (18.0f));
        g.drawFittedText (u8 ("Anotá acá o desde el celu. Cada nota queda con su minuto."), 629, 454, 262, 44, juce::Justification::topLeft, 2, 1.0f);
    }
}

// La trama de pixeles del vidrio va por encima de todo lo que muestra la pantalla.
void PocketRefEditor::paintGlass (juce::Graphics& g)
{
    const juce::Graphics::ScopedSaveState ss (g);
    if (showQr) g.excludeClipRegion ({ 80, 196, 240, 240 });      // la trama no tapa el QR
    g.setColour (ink.withAlpha (0.05f));
    for (auto r : { bigLcd, noteLcd })
    {
        for (int y = r.getY() + 1; y < r.getBottom() - 1; y += 3) g.fillRect (r.getX() + 1, y, r.getWidth() - 2, 1);
        for (int x = r.getX() + 1; x < r.getRight() - 1; x += 3) g.fillRect (x, r.getY() + 1, 1, r.getHeight() - 2);
    }
}

void PocketRefEditor::paintQr (juce::Graphics& g)
{
    const juce::Rectangle<int> box (80, 196, 240, 240);
    g.setColour (ink); g.setFont (pixel (42.0f));
    g.drawText (u8 ("Conectá tu celu"), 80, 122, 470, 48, juce::Justification::centredLeft);
    g.setFont (pixel (22.0f));
    if (qr == nullptr) { g.drawFittedText (u8 ("No encuentro ninguna red. Conectá la compu al Wi-Fi."), 80, 196, 460, 60, juce::Justification::topLeft, 2, 1.0f); return; }
    g.setColour (juce::Colour (0xffeef4e0)); g.fillRect (box);
    const int n = qr->getSize(), s = 212 / n, o = (box.getWidth() - s * n) / 2;
    g.setColour (juce::Colour (0xff101a0f));
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
        if (qr->getModule (x, y)) g.fillRect (box.getX() + o + x * s, box.getY() + o + y * s, s, s);
    g.setColour (ink);
    g.drawFittedText (u8 ("1. Poné el celu en el mismo Wi-Fi que la compu."), 344, 200, 214, 74, juce::Justification::topLeft, 3, 1.0f);
    g.drawFittedText (u8 ("2. Escaneá el código con la cámara."), 344, 286, 214, 52, juce::Justification::topLeft, 2, 1.0f);
    g.drawFittedText (u8 ("3. Tocá Escuchar y dale play a tu mezcla."), 344, 350, 214, 74, juce::Justification::topLeft, 3, 1.0f);
}

void PocketRefEditor::paintChart (juce::Graphics& g)
{
    // Frecuencia a x: escala logarítmica de 20 Hz a 20 kHz.
    auto xOf = [] (double hz) { return X0 + (int) std::round (484.0 * std::log (hz / 20.0) / std::log (1000.0)); };
    const auto& r = listenRanges[proc.range];
    const int zone = xOf (200) - X0;
    g.setColour (zoneTint); g.fillRect (X0, chartTop, zone, chartH);
    const int step = 11, mid = chartTop + chartH / 2;
    for (int i = 0; i < SpectrumCalc::bars; ++i)
    {
        const double hz = SpectrumCalc::barHz (i) * 1.0817;
        const float a = proc.range == 0 || (hz >= r.lo && hz < r.hi) ? 1.0f : 0.2f;
        const int x = X0 + i * step;
        if (showDif)
        {
            const float d = shown.dif[(size_t) i];
            const int n = juce::jmin (8, (int) std::lround (std::abs (d) / 1.5f));      // cada bloque son 1,5 dB
            g.setColour ((d > 0 ? ink : midInk).withAlpha (a));
            for (int k = 0; k < n; ++k) g.fillRect (x, d > 0 ? mid - 7 - k * 6 : mid + 3 + k * 6, 9, 5);
        }
        else
        {
            const int cells = 17, h = (int) std::lround (shown.mix[(size_t) i] * cells), rh = (int) std::lround (shown.ref[(size_t) i] * cells);
            g.setColour (midInk.withAlpha (a));
            for (int k = 0; k < h; ++k) g.fillRect (x, base - 6 - k * 6, 9, 5);
            if (shown.hasRef && rh > 0) { g.setColour (ink.withAlpha (a)); g.fillRect (x, base - rh * 6 - 1, 9, 3); }
        }
    }
    g.setColour (ink);
    if (showDif) g.fillRect (X0, mid - 1, 484, 2);
    g.fillRect (X0, base, 484, 2);
    g.setFont (pixel (15.0f));
    g.drawText (u8 ("El parlante del celu no llega"), X0 + 6, chartTop + 2, 190, 16, juce::Justification::left);
    if (showDif)
    {
        g.drawText (u8 ("Tenés de más"), 458, chartTop + 2, 100, 16, juce::Justification::right);
        g.drawText ("Te falta", 458, base - 18, 100, 16, juce::Justification::right);
    }
    for (auto& [hz, label] : { std::pair<double, const char*> { 20.0, "20 Hz" }, std::pair<double, const char*> { 100.0, "100" }, std::pair<double, const char*> { 1000.0, "1k" }, std::pair<double, const char*> { 10000.0, "10k" } })
        g.drawText (label, xOf (hz), base + 5, 50, 16, juce::Justification::left);
}

void PocketRefEditor::paintScreen (juce::Graphics& g)
{
    g.setColour (ink);
    g.setFont (pixel (18.0f)); g.drawText (u8 ("Estás escuchando"), X0, 114, 260, 20, juce::Justification::left);
    g.setFont (pixel (42.0f)); g.drawText (proc.isRefHeard() ? "Referencia" : "Tu mezcla", X0, 137, 270, 44, juce::Justification::centredLeft);
    g.setFont (pixel (25.0f)); g.drawFittedText (shown.says, X0, 193, 268, 26, juce::Justification::centredLeft, 1, 0.8f);
    g.setFont (pixel (18.0f)); g.drawFittedText (shown.detail, X0, 224, 264, 42, juce::Justification::topLeft, 2, 1.0f);

    static const int beat[3] = { 1700, 1200, 700 };
    const int m = shown.mood;
    const bool play = (proc.hostPlaying && shown.hasMix) || proc.isRefHeard();
    const int hop = play && (int) (juce::Time::getMillisecondCounter() % (juce::uint32) beat[m]) * 2 >= beat[m] ? 6 : 0;
    drawCharacter (g, proc.who, m, 380, 124 - hop, 4);

    g.setColour (ink); g.fillRect (X0, 280, 484, 2); g.fillRect (X0, 519, 484, 2);
    g.setFont (pixel (18.0f));
    if (showDif) g.drawText ("Tu mezcla contra la referencia", 258, 295, 300, 20, juce::Justification::right);
    else
    {
        g.drawText ("Referencia", 458, 295, 100, 20, juce::Justification::right);
        const int w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "Referencia"), w2 = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "Tu mezcla");
        g.fillRect (558 - w - 17, 304, 11, 4);
        g.drawText ("Tu mezcla", 558 - w - 32 - w2, 295, w2 + 4, 20, juce::Justification::left);
        g.setColour (midInk); g.fillRect (558 - w - 49 - w2, 300, 11, 11);
    }
    paintChart (g);

    // Niveles de tu mezcla, con pico retenido
    const int bx = 92, bw = 206;
    auto pos = [bw] (float gain) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (gain, -100.0f) + 48.0f) / 48.0f) * (float) bw; };
    for (int c = 0; c < 2; ++c)
    {
        const int y = 534 + c * 21;
        g.setColour (ink); g.setFont (pixel (18.0f)); g.drawText (c == 0 ? "L" : "R", X0, y - 4, 14, 20, juce::Justification::left);
        g.setColour (zoneTint); g.fillRect (bx, y, bw, 11);
        g.setColour (ink);
        const float p = pos (c == 0 ? proc.peakL : proc.peakR), h = pos (c == 0 ? proc.holdL : proc.holdR);
        for (int x = 0; (float) x + 5 <= p; x += 7) g.fillRect (bx + x, y, 5, 11);
        if (h > 2) g.fillRect (bx + juce::jmin (bw - 3, (int) h - 3), y, 3, 11);
    }
    g.setFont (pixel (14.0f));
    for (auto& [x, label] : { std::pair<int, const char*> { 0, "-48" }, std::pair<int, const char*> { bw / 2 - 12, "-24" }, std::pair<int, const char*> { bw * 3 / 4 - 12, "-12" } })
        g.drawText (label, bx + x, 575, 30, 15, juce::Justification::left);
    if (! proc.clipped) g.drawText ("0 dB", bx + bw - 34, 575, 34, 15, juce::Justification::right);

    const float loss = proc.monoLoss, corr = proc.correlation;
    const bool any = proc.peakL > 0.001f || proc.peakR > 0.001f;
    g.setFont (pixel (21.0f)); g.drawText (! any ? "Mono" : corr < 0.0f ? "Mono: ojo" : loss < -3.5f ? "Mono: regular" : "Mono: bien", 430, 535, 130, 22, juce::Justification::left);
    g.setFont (pixel (18.0f)); g.drawText (! any ? juce::String() : loss > -0.05f ? juce::String (u8 ("No perdés nivel")) : u8 ("Perdés ") + num (-loss) + " dB", 430, 559, 130, 20, juce::Justification::left);
    if (clip->isVisible() != proc.clipped.load()) clip->setVisible (proc.clipped);
}

void PocketRefEditor::NoteList::refresh (int width)
{
    rows.clear();
    int y = 0;
    for (auto& n : ed.proc.getNotes())
    {
        Row r;
        r.note = n;
        juce::AttributedString a;
        a.setWordWrap (juce::AttributedString::byWord);
        a.append (n.text + (n.onRef ? " (en la referencia)" : ""), ed.pixel (18.0f), n.done ? hint : ink);
        r.layout.createLayout (a, (float) (width - 72 - 22));
        const int h = juce::jmax (30, (int) std::ceil (r.layout.getHeight()) + 10);
        r.area = { 0, y, width, h };
        y += h;
        rows.push_back (std::move (r));
    }
    setSize (width, juce::jmax (1, y));
    repaint();
}

void PocketRefEditor::NoteList::paint (juce::Graphics& g)
{
    for (auto& r : rows)
    {
        const int y = r.area.getY();
        g.setColour (ink);
        g.drawRect (0, y + 6, 18, 18, 2);
        if (r.note.done) g.fillRect (4, y + 10, 10, 10);
        g.setFont (ed.pixel (18.0f));
        g.drawText (PocketRefProcessor::clock (r.note.time), 28, y + 5, 42, 20, juce::Justification::centredLeft);
        r.layout.draw (g, { 72.0f, (float) y + 6.0f, (float) (r.area.getWidth() - 94), r.layout.getHeight() + 2.0f });
        const int cx = r.area.getRight() - 12;
        for (int k = 0; k < 5; ++k) { g.fillRect (cx + k * 2 - 4, y + 11 + k * 2, 2, 2); g.fillRect (cx + k * 2 - 4, y + 19 - k * 2, 2, 2); }
    }
}

void PocketRefEditor::NoteList::mouseUp (const juce::MouseEvent& e)
{
    for (auto& r : rows)
        if (r.area.contains (e.getPosition()))
        {
            const int id = r.note.id; const bool done = r.note.done;
            if (e.x > getWidth() - 22) ed.proc.removeNote (id); else ed.proc.setNoteDone (id, ! done);
            return;
        }
}
