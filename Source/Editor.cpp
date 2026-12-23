#include "Editor.h"
#include "Server.h"
#include "Sprites.h"
#include "BinaryData.h"

namespace
{
    constexpr int W = 920, H = 620;
    const juce::Colour lcd { 0xffb9c99c }, ink { 0xff20301e }, midInk { 0xff6d8058 }, pale { 0xff9fb083 }, field { 0xffcbd9b1 },
                       yellow { 0xffffd035 }, coral { 0xffff6f55 }, dark { 0xff171c20 };
    juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }
    juce::String num (float v, int d = 1, bool sign = false)
    { return (sign && v > 0 ? "+" : "") + juce::String (v, d).replaceCharacter ('.', ','); }
    const juce::Rectangle<int> bigLcd { 52, 94, 516, 468 }, noteLcd { 604, 245, 266, 261 };

    void drawSprite (juce::Graphics& g, const unsigned int (&rows)[23], int x, int y, int px)
    {
        for (int r = 0; r < 23; ++r) for (int c = 0; c < 18; ++c)
            if (rows[r] >> (17 - c) & 1u) g.fillRect (x + c * px, y + r * px, px, px);
    }
}

const PocketRefEditor::Theme PocketRefEditor::themes[5] = {
    { "Turquesa", juce::Colour (0xff20b3a4), juce::Colour (0xff0b2f2e), juce::Colour (0xff0b2f2e), juce::Colour (0xff8fdcd3) },
    { "Chicle",   juce::Colour (0xffff94bd), juce::Colour (0xff3d1230), juce::Colour (0xff3d1230), juce::Colour (0xffffd0e2) },
    { "Uva",      juce::Colour (0xffa994ff), juce::Colour (0xff231650), juce::Colour (0xff231650), juce::Colour (0xffd6ccff) },
    { "Lima",     juce::Colour (0xffa9d64a), juce::Colour (0xff22330c), juce::Colour (0xff22330c), juce::Colour (0xffd9f0a3) },
    { "Grafito",  juce::Colour (0xff4b555e), juce::Colours::white,      juce::Colour (0xff171c20), juce::Colour (0xffc3ccd3) } };

juce::Font PocketRefEditor::pixel (float h) const { return juce::Font (juce::FontOptions (pix).withPointHeight (h * 1.15f)); }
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
    addAndMakeVisible (body);

    // Teclas grandes
    auto big = [this] (juce::Colour c, bool isRef)
    {
        return [this, c, isRef] (juce::Graphics& g, juce::Rectangle<float> r, bool down)
        {
            const bool on = proc.listenRef == isRef || down;
            auto top = r.withTrimmedBottom (7.0f);
            g.setColour (theme().bezel.withAlpha (0.55f)); g.fillRoundedRectangle (r.withTrimmedTop (7.0f), 24.0f);
            if (on) top.translate (0, 6.0f);
            g.setColour (c); g.fillRoundedRectangle (top, 24.0f);
            if (on) { g.setColour (juce::Colour (0xff0b2f2e)); g.drawRoundedRectangle (top.reduced (2.0f), 22.0f, 4.0f); }
            g.setColour (juce::Colour (0xff0b2f2e)); g.setFont (rubik (25.0f, true));
            g.drawText (isRef ? "REF" : "MIX", top, juce::Justification::centred);
        };
    };
    mix = &make ("MIX", [this] { proc.listenRef = false; });
    mix->draw = big (yellow, false);
    ref = &make ("REF", [this] { if (proc.refLufs > -100.0f) proc.listenRef = true; else chooseReference(); });
    ref->draw = big (coral, true);

    auto pill = [this] (juce::Button* b, juce::Colour back, juce::Colour fore, juce::Graphics& g, juce::Rectangle<float> r, bool down)
    {
        g.setColour (down ? back.brighter (0.15f) : back); g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (fore); g.setFont (rubik (14.0f));
        g.drawFittedText (b->getButtonText(), r.toNearestInt().reduced (12, 0), juce::Justification::centred, 1);
    };
    load = &make (u8 ("Cargar referencia"), [this] { chooseReference(); });
    load->draw = [this, pill] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { pill (load, theme().bezel, juce::Colours::white, g, r, d); };
    qrB = &make ("Ver QR", [this] { showQr = ! showQr; });
    qrB->draw = [this, pill] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { pill (qrB, theme().bezel, juce::Colours::white, g, r, d); };
    monoB = &make ("Mono", [this] { proc.mono = ! proc.mono; });
    monoB->draw = [this, pill] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { pill (monoB, proc.mono ? theme().bezel : theme().key, proc.mono ? yellow : dark, g, r, d); };
    mute = &make ("Mutear monitores", [this] { proc.muteMonitors = ! proc.muteMonitors; });
    mute->setTooltip (u8 ("Solo mientras haya un celu escuchando. No afecta el bounce offline."));
    mute->draw = [this, pill] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { pill (mute, proc.muteMonitors ? theme().bezel : theme().key, proc.muteMonitors ? yellow : dark, g, r, d); };

    for (int i = 0; i < 5; ++i)
    {
        auto& b = make (themes[i].name, [this, i] { proc.tint = i; });
        b.setTooltip (themes[i].name);
        b.draw = [this, i] (juce::Graphics& g, juce::Rectangle<float> r, bool)
        {
            const bool on = proc.tint == i;
            const auto c = r.withSizeKeepingCentre (24, 24);
            g.setColour (themes[i].shell); g.fillEllipse (c);
            g.setColour (on ? theme().text : theme().bezel);
            if (on) g.drawEllipse (c.expanded (4.5f), 3.0f); else g.drawEllipse (c.expanded (1.0f), 2.0f);
        };
        swatches.add (&b);
    }

    auto lcdKey = [this] (juce::Button* b, bool on, juce::Graphics& g, juce::Rectangle<float> r, bool down)
    {
        g.setColour (ink);
        if (on || down) g.fillRect (r); else g.drawRect (r, 2.0f);
        g.setColour (on || down ? lcd : ink); g.setFont (pixel (15.0f));
        g.drawFittedText (b->getButtonText(), r.toNearestInt(), juce::Justification::centred, 1);
    };
    for (int i = 0; i < numRanges; ++i)
    {
        auto* b = &make (u8 (listenRanges[i].shortName), [this, i] { proc.range = i; });
        if (i > 0) b->setTooltip (u8 (listenRanges[i].hz) + u8 (", solo en el celu"));
        b->draw = [this, lcdKey, b, i] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { lcdKey (b, proc.range == i, g, r, d); };
        rangeKeys.add (b);
    }

    static const char* const tags[3] = { "Bajo", "Voz", "Brillo" };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = make (tags[i], [this, i] { proc.addNote (tags[i], proc.hostTime, proc.isRefHeard()); flash = juce::String ("Anotado: ") + juce::String (tags[i]).toLowerCase(); flashUntil = juce::Time::getMillisecondCounter() + 1200; });
        b.setTooltip (u8 ("Tocá para anotar en este minuto"));
        b.draw = [this, i] (juce::Graphics& g, juce::Rectangle<float> r, bool down)
        {
            if (down) { g.setColour (ink); g.fillRect (r); }
            g.setColour (down ? lcd : ink);
            const int mood = shown.mood[(size_t) i];
            static const int beat[3] = { 1800, 1100, 600 };
            const bool play = proc.hostPlaying && shown.hasMix;
            const int hop = play && (int) (juce::Time::getMillisecondCounter() % (juce::uint32) beat[mood]) * 2 >= beat[mood] ? 0 : 6;
            drawSprite (g, bandSprites[i][mood], (int) (r.getWidth() - 90) / 2, 4 + hop, 5);
            g.setFont (pixel (17.0f));
            g.drawText (tags[i], r.removeFromBottom (24), juce::Justification::centred);
        };
        band.add (&b);
    }
    clip = &make (u8 ("Clip"), [this] { proc.clipped = false; });
    clip->setTooltip (u8 ("Llegó a 0 dBFS. Tocá para resetear"));
    clip->draw = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool) { g.setColour (ink); g.fillRect (r); g.setColour (lcd); g.setFont (pixel (14.0f)); g.drawText ("CLIP", r, juce::Justification::centred); };

    copy = &make ("Copiar link", [this] { juce::SystemClipboard::copyTextToClipboard (url); });
    net  = &make ("Otra red", [this] { proc.getServer().nextAddress(); });
    copyNotes = &make ("Copiar", [this] { juce::SystemClipboard::copyTextToClipboard (proc.notesAsText()); });
    clear = &make ("Borrar hechas", [this] { proc.removeDoneNotes(); });
    for (auto* b : { copy, net, copyNotes, clear })
        b->draw = [lcdKey, b] (juce::Graphics& g, juce::Rectangle<float> r, bool d) { lcdKey (b, false, g, r, d); };

    body.addAndMakeVisible (input);
    input.setFont (pixel (17.0f));
    input.setInputRestrictions (280);
    input.setIndents (10, 9);
    input.setColour (juce::TextEditor::backgroundColourId, field);
    input.setColour (juce::TextEditor::textColourId, ink);
    input.setColour (juce::TextEditor::highlightColourId, midInk.withAlpha (0.4f));
    input.setColour (juce::TextEditor::highlightedTextColourId, ink);
    input.setColour (juce::TextEditor::outlineColourId, ink);
    input.setColour (juce::TextEditor::focusedOutlineColourId, ink);
    input.setColour (juce::CaretComponent::caretColourId, ink);
    input.setTextToShowWhenEmpty (u8 ("¿Qué no te gusta?"), juce::Colour (0xff4c5f43));
    input.onTextChange = [this]
    {
        // El minuto se fija con la primera letra.
        if (input.isEmpty()) typing = false;
        else if (! typing) { typing = true; typedTime = proc.hostTime; typedOnRef = proc.isRefHeard(); }
        body.repaint (noteLcd);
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
    startTimerHz (20);
}

PocketRefEditor::~PocketRefEditor() { stopTimer(); proc.editorOpen = false; }

void PocketRefEditor::resized()
{
    body.setBounds (0, 0, W, H);
    body.setTransform (juce::AffineTransform::scale ((float) getWidth() / (float) W));
}

void PocketRefEditor::layout()
{
    for (int i = 0; i < 5; ++i) swatches[i]->setBounds (326 + i * 40, 31, 40, 40);
    qrB->setBounds (788, 34, 92, 34);
    mix->setBounds (594, 82, 137, 85); ref->setBounds (743, 82, 137, 85);
    load->setBounds (594, 181, 286, 40);
    monoB->setBounds (594, 530, 92, 44); mute->setBounds (696, 530, 184, 44);
    for (int i = 0; i < 3; ++i) band[i]->setBounds (236 + i * 107, 104, 102, 152);
    static const int widths[numRanges] = { 48, 42, 64, 92, 66, 86, 62 };
    for (int i = 0, x = 68; i < numRanges; ++i) { rangeKeys[i]->setBounds (x, 460, widths[i], 28); x += widths[i] + 4; }
    clip->setBounds (240, 508, 44, 20);
    copy->setBounds (330, 470, 110, 32); net->setBounds (448, 470, 104, 32);
    input.setBounds (616, 257, 242, 36);
    view.setBounds (616, 300, 246, 164);
    copyNotes->setBounds (616, 470, 78, 26); clear->setBounds (700, 470, 128, 26);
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
    if (ears == 0 && lastListeners > 0) body.repaint();
    const bool changed = ears != lastListeners;
    lastListeners = ears;
    shown = proc.getView();
    if (flash.isNotEmpty() && juce::Time::getMillisecondCounter() > flashUntil) flash.clear();
    if (changed || proc.notesRevision != shownRevision || proc.tint != lastTint) refresh();
    else { body.repaint (bigLcd); body.repaint (594, 74, 290, 150); body.repaint (594, 526, 290, 52); }
    if (juce::Time::getMillisecondCounter() / 1000 % 2 == 0 && showQr) refresh();
}

void PocketRefEditor::refresh()
{
    const auto now = proc.getServer().getUrl();
    if (now != url)
    {
        url = now;
        qr = url.isEmpty() ? nullptr : std::make_unique<qrcodegen::QrCode> (qrcodegen::QrCode::encodeText (url.toRawUTF8(), qrcodegen::QrCode::Ecc::MEDIUM));
    }
    lastTint = proc.tint;
    const auto name = proc.getRefName();
    load->setButtonText (proc.refLoading ? u8 ("Cargando…") : proc.getRefError().isNotEmpty() ? proc.getRefError() : name.isEmpty() ? u8 ("Cargar referencia") : name);
    qrB->setButtonText (showQr ? "Medidores" : "Ver QR");
    for (auto* b : rangeKeys) b->setVisible (! showQr);
    for (auto* b : band) b->setVisible (! showQr);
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

void PocketRefEditor::paintBody (juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll (t.bezel);
    const juce::Rectangle<float> shell (14, 14, 892, 584);
    g.setColour (t.bezel.interpolatedWith (t.shell, 0.6f)); g.fillRoundedRectangle (shell.translated (0, 8), 46);
    g.setColour (t.shell); g.fillRoundedRectangle (shell, 46);
    g.setColour (t.text); g.setFont (rubik (26.0f, true));
    g.drawText ("PocketRef", 40, 34, 220, 34, juce::Justification::centredLeft);
    const int ears = proc.listeners;
    g.setFont (rubik (14.0f));
    g.drawText (ears == 0 ? u8 ("Ningún celu conectado") : ears == 1 ? juce::String ("1 celu conectado") : juce::String (ears) + " celus conectados",
                560, 34, 214, 34, juce::Justification::centredRight);

    g.setColour (t.bezel);
    g.fillRoundedRectangle (40, 82, 540, 492, 26);
    g.fillRoundedRectangle (594, 235, 286, 281, 24);
    g.setColour (lcd);
    g.fillRoundedRectangle (bigLcd.toFloat(), 14);
    g.fillRoundedRectangle (noteLcd.toFloat(), 14);
    if (showQr) paintQr (g); else paintScreen (g);

    g.setColour (ink);
    if (proc.getNotes().empty())
    {
        g.setFont (pixel (17.0f));
        g.drawFittedText (u8 ("Anotá acá o desde el celu. Cada nota queda con su minuto."), 616, 306, 242, 64, juce::Justification::topLeft, 3);
    }
}

void PocketRefEditor::paintQr (juce::Graphics& g)
{
    const juce::Rectangle<int> box (72, 176, 326 - 88, 326 - 88);
    g.setColour (ink); g.setFont (pixel (40.0f));
    g.drawText (u8 ("Conectá tu celu"), 72, 108, 480, 44, juce::Justification::centredLeft);
    g.setFont (pixel (20.0f));
    if (qr == nullptr) { g.drawFittedText (u8 ("No encuentro ninguna red. Conectá la compu al Wi-Fi."), 72, 176, 470, 60, juce::Justification::topLeft, 2); return; }
    g.setColour (juce::Colour (0xffeef4e0)); g.fillRect (box);
    const int n = qr->getSize(), s = 210 / n, o = (box.getWidth() - s * n) / 2;
    g.setColour (juce::Colour (0xff101a0f));
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
        if (qr->getModule (x, y)) g.fillRect (box.getX() + o + x * s, box.getY() + o + y * s, s, s);
    g.setColour (ink);
    g.drawFittedText (u8 ("1. Poné el celu en el mismo Wi-Fi que la compu."), 330, 180, 224, 72, juce::Justification::topLeft, 3);
    g.drawFittedText (u8 ("2. Escaneá el código con la cámara."), 330, 266, 224, 50, juce::Justification::topLeft, 2);
    g.drawFittedText (u8 ("3. Tocá Escuchar y dale play a tu mezcla."), 330, 330, 224, 72, juce::Justification::topLeft, 3);
}

void PocketRefEditor::paintScreen (juce::Graphics& g)
{
    const int rng = proc.range;
    const bool onRef = proc.isRefHeard();
    g.setColour (ink);
    g.setFont (pixel (56.0f));
    g.drawText (onRef ? "REF" : "MIX", 68, 104, 164, 52, juce::Justification::centredLeft);
    int y = 166;
    if (rng > 0) { g.setFont (pixel (17.0f)); g.drawText (u8 (listenRanges[rng].hz), 68, y, 164, 20, juce::Justification::left); y += 24; }
    g.setFont (pixel (22.0f));
    g.drawFittedText (flash.isNotEmpty() ? flash : shown.says, 68, y, 162, 80, juce::Justification::topLeft, 3, 0.85f);

    // Espectro: MIX en bloques, REF en rayitas, los dos relativos a su loudness.
    const int x0 = 68, base = 430, step = 11, cells = 24, ch = 6;
    const int zone = (int) std::round (484.0 * std::log (200.0 / 20.0) / std::log (1000.0));
    g.setColour (pale);
    for (int yy = base - cells * ch; yy < base; yy += 8) for (int xx = 0; xx < zone; xx += 8)
    { g.fillRect (x0 + xx, yy, 4, 4); if (xx + 4 < zone) g.fillRect (x0 + xx + 4, yy + 4, 4, 4); }
    const auto& r = listenRanges[rng];
    for (int i = 0; i < SpectrumCalc::bars; ++i)
    {
        const double hz = SpectrumCalc::barHz (i) * 1.0817;
        const float a = rng == 0 || (hz >= r.lo && hz < r.hi) ? 1.0f : 0.25f;
        g.setColour (midInk.withAlpha (a));
        const int h = (int) std::lround (shown.mix[(size_t) i] * cells);
        for (int k = 0; k < h; ++k) g.fillRect (x0 + i * step, base - 5 - k * ch, 9, 4);
        if (shown.hasRef)
        {
            g.setColour (ink.withAlpha (a));
            const int rh = (int) std::lround (shown.ref[(size_t) i] * cells);
            if (rh > 0) g.fillRect (x0 + i * step, base - rh * ch, 9, 3);
        }
    }
    g.setColour (ink);
    g.fillRect (x0, base, 484, 3);
    g.setFont (pixel (15.0f));
    for (auto [hz, label] : { std::pair { 20.0, "20" }, { 100.0, "100" }, { 1000.0, "1k" }, { 10000.0, "10k" } })
        g.drawText (label, x0 + (int) (484 * std::log (hz / 20.0) / std::log (1000.0)), base + 5, 40, 18, juce::Justification::left);
    // Leyenda, sobre fondo limpio
    g.setFont (pixel (14.0f));
    int lx = 552;
    auto key = [&] (const char* s, int w, juce::Colour c, int hh) { lx -= w; g.setColour (c); g.fillRect (lx, 274 + (9 - hh) / 2, 9, hh); g.setColour (ink); g.drawText (u8 (s), lx + 14, 269, w - 14, 18, juce::Justification::left); };
    if (shown.hasRef) key ("REF", 46, ink, 3);
    key ("MIX", 52, midInk, 9);
    key ("Casi no suena en el celu", 190, pale, 9);

    // Medidores de tu mezcla
    g.setColour (ink); g.fillRect (68, 497, 484, 3);
    g.setFont (pixel (17.0f));
    for (int c = 0; c < 2; ++c)
    {
        const int yy = 510 + c * 23;
        g.drawText (c == 0 ? "L" : "R", 68, yy - 3, 14, 18, juce::Justification::left);
        const float db = juce::Decibels::gainToDecibels (c == 0 ? proc.peakL.load() : proc.peakR.load(), -100.0f);
        const int n = juce::roundToInt (juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f) * 20.0f);
        for (int k = 0; k < 20; ++k) { g.setColour (k < n ? ink : pale); g.fillRect (86 + k * 7, yy, 5, 11); }
        g.setColour (ink);
    }
    const float lu = proc.lufsShort;
    g.setFont (pixel (25.0f)); g.drawText (lu <= -70.0f ? u8 ("–") : num (lu), 296, 504, 90, 26, juce::Justification::left);
    g.setFont (pixel (15.0f));       g.drawText ("LUFS S", 296, 530, 90, 18, juce::Justification::left);
    g.setFont (pixel (17.0f));       g.drawText ("Corr. " + num (proc.correlation, 2, true), 396, 506, 156, 20, juce::Justification::left);
    g.setFont (pixel (15.0f));       g.drawText ("En mono: " + num (juce::jmin (0.0f, proc.monoLoss.load())) + " dB", 396, 530, 156, 18, juce::Justification::left);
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
        a.append (n.text + (n.onRef ? " (en la REF)" : ""), ed.pixel (17.0f), n.done ? juce::Colour (0xff4c5f43) : ink);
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
        g.drawRect (0, y + 5, 20, 20, 3);
        if (r.note.done) g.fillRect (5, y + 10, 10, 10);
        g.setFont (ed.pixel (17.0f));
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
