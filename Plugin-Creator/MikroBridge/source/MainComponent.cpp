#include "MainComponent.h"

namespace
{
namespace Col
{
const juce::Colour bg (0xff16171a), text (0xffd8d8d8), dim (0xff8a8d93), pad (0xff2e3036), hit (0xfff2f2f2),
                   ok (0xff4cc26b), warn (0xffe0b42a);
// gli stessi colori delle luci dei pad: arancio batteria, rosso 808, blu melodia, verde accordi
const juce::Colour mode[mikro::kNumModes] { juce::Colour (0xffe0782a), juce::Colour (0xffd8404a),
                                            juce::Colour (0xff2a7fe0), juce::Colour (0xff3aa655) };
}

constexpr const char* kModeNames[mikro::kNumModes] { "Batteria", "808", "Melodia", "Accordi" };
constexpr int kMargin = 20, kRowH = 28, kGap = 8, kSection = 18, kLabelW = 110, kTitleH = 20, kLeftW = 320;
constexpr int kSettingsVersion = 2;   // 2 = modi e atmosfere al posto di tonalità e scala
}

// ---------------------------------------------------------------- griglia dei pad

class MainComponent::PadGrid final : public juce::Component
{
public:
    explicit PadGrid (Bridge& b) : bridge (b) {}

    // true se c'è qualcosa di nuovo da disegnare: a riposo la finestra non consuma niente
    bool update()
    {
        std::array<int, 4 + 3 * 16> now {};
        now[0] = bridge.mode();
        now[1] = bridge.settings.mood.load();
        now[2] = bridge.settings.transpose.load();
        now[3] = bridge.settings.base[bridge.mode()].load();
        for (size_t p = 0; p < 16; ++p)
        {
            now[4 + p]  = juce::jlimit (0, 100, bridge.mirror.pressure[p].load() / 32);
            now[20 + p] = bridge.mirror.velocity[p].load();
            now[36 + p] = bridge.mirror.feedback[p].load();
        }
        return std::exchange (shown, now) != now;
    }

    void paint (juce::Graphics& g) override
    {
        const auto colour = Col::mode[bridge.mode()];
        const bool chords = bridge.chordMode(), drums = bridge.mode() == int (mikro::Mode::Drums);
        const float cell = float (getWidth()) / 4.0f, gap = cell * 0.08f;

        for (int p = 0; p < 16; ++p)
        {
            const int col = p % 4, row = 3 - p / 4;   // pad 1 in basso a sinistra
            const auto r = juce::Rectangle<float> (float (col) * cell, float (row) * cell, cell, cell).reduced (gap * 0.5f);
            const int vel = shown[size_t (20 + p)];
            const float press = float (shown[size_t (4 + p)]) / 100.0f;

            g.setColour (Col::pad);
            g.fillRoundedRectangle (r, 5.0f);
            if (press > 0.02f)   // pressione grezza, anche sotto soglia: utile per tarare
            {
                g.setColour (colour.withAlpha (0.35f));
                g.fillRoundedRectangle (r.withTrimmedTop (r.getHeight() * (1.0f - press)), 5.0f);
            }
            if (vel > 0)
            {
                g.setColour (Col::hit.withAlpha (0.25f + 0.6f * float (vel) / 127.0f));
                g.fillRoundedRectangle (r, 5.0f);
            }
            else if (shown[size_t (36 + p)] > 0)
            {
                g.setColour (Col::ok.withAlpha (0.5f));
                g.drawRoundedRectangle (r.reduced (1.5f), 5.0f, 3.0f);
            }

            g.setColour (vel > 0 ? Col::bg : Col::text);
            g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            g.drawText (drums ? juce::String (p + 1) : chords ? bridge.chordLabel (p) : Bridge::noteName (bridge.noteForPad (p)),
                        r, juce::Justification::centred);
        }
    }

private:
    Bridge& bridge;
    std::array<int, 4 + 3 * 16> shown {};
};

// ---------------------------------------------------------------- specchio del display

class MainComponent::DisplayMirror final : public juce::Component
{
public:
    explicit DisplayMirror (Bridge& b) : bridge (b) {}

    // true se il frame è cambiato
    bool update()
    {
        mikro::Display d;
        bridge.copyDisplay (d);
        if (! (d != shown))
            return false;
        shown = d;
        return true;
    }

    void paint (juce::Graphics& g) override
    {
        mikro::DisplayRenderer::paintPreview (g, getLocalBounds().toFloat(), shown);
    }

private:
    Bridge& bridge;
    mikro::Display shown;
};

// ---------------------------------------------------------------- finestra

MainComponent::MainComponent (Bridge& b, juce::PropertiesFile& p) : bridge (b), props (p)
{
    auto& s = bridge.settings;
    load();

    grid = std::make_unique<PadGrid> (bridge);
    addAndMakeVisible (*grid);
    display = std::make_unique<DisplayMirror> (bridge);
    addAndMakeVisible (*display);

    for (auto* l : { &usbStatus, &midiStatus })
    {
        l->setFont (juce::FontOptions (15.0f, juce::Font::bold));
        l->setMinimumHorizontalScale (0.8f);
        addAndMakeVisible (l);
    }
    hint.setFont (juce::FontOptions (13.0f));
    hint.setColour (juce::Label::textColourId, Col::dim);
    hint.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (hint);

    auto title = [this] (juce::Label& l, const char* t)
    {
        l.setText (t, juce::dontSendNotification);
        l.setFont (juce::FontOptions (13.0f));
        l.setColour (juce::Label::textColourId, Col::dim);
        l.setBorderSize ({ 0, 0, 0, 0 });
        addAndMakeVisible (l);
    };
    title (modeTitle, "Cosa suoni (PAD MODE)");
    title (moodTitle, "Atmosfera (NAV < >)");
    title (arpTitle, "Arpeggiatore (NOTE REPEAT)");
    title (knobTitle, "Manopola (GROUP)");

    auto addButton = [this] (juce::OwnedArray<juce::TextButton>& list, const char* name, std::function<void()> onClick)
    {
        auto* button = list.add (new juce::TextButton (name));
        button->setColour (juce::TextButton::buttonColourId, Col::pad);
        button->setColour (juce::TextButton::textColourOffId, Col::text);
        button->setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        button->onClick = std::move (onClick);
        addAndMakeVisible (button);
    };
    for (int i = 0; i < mikro::kNumModes; ++i)
        addButton (modes, kModeNames[i], [this, i] { bridge.settings.mode = i; });
    for (int i = 0; i < mikro::kNumMoods; ++i)
        addButton (moods, mikro::kMoods[i].name, [this, i] { bridge.settings.mood = i; bridge.settings.transpose = 0; });

    for (int i = 0; i < mikro::kNumArpPatterns; ++i)
        arpPattern.addItem (mikro::kArpPatternNames[i], i + 1);
    for (int i = 0; i < mikro::kNumArpRates; ++i)
        arpRate.addItem (mikro::kArpRateNames[i], i + 1);
    for (int i = 0; i < mikro::kNumKnobFx; ++i)
        knob.addItem (mikro::kKnobFx[i].name, i + 1);
    addAndMakeVisible (arpOn);
    addAndMakeVisible (arpLatch);
    arpLatch.setButtonText ("Continua anche se stacco le dita");
    addRow (arpPatternL, arpPattern, "Ordine");
    addRow (arpRateL, arpRate, "Velocita'");
    addAndMakeVisible (knob);

    arpOn.onClick       = [this] { bridge.settings.arp[bridge.mode()] = arpOn.getToggleState(); };
    arpLatch.onClick    = [&s, this] { s.arpLatch = arpLatch.getToggleState(); };
    arpPattern.onChange = [&s, this] { s.arpPattern = arpPattern.getSelectedId() - 1; };
    arpRate.onChange    = [&s, this] { s.arpRate = arpRate.getSelectedId() - 1; };
    knob.onChange       = [&s, this] { s.knobFx[bridge.mode()] = knob.getSelectedId() - 1; };

    // ---- regolazioni
    tuning.setColour (juce::TextButton::buttonColourId, Col::pad);
    tuning.onClick = [this] { showTuning (! tuningShown); };
    addAndMakeVisible (tuning);
    for (const char* n : { "Morbida", "Lineare", "Dura" })
        curve.addItem (n, curve.getNumItems() + 1);
    curve.onChange = [&s, this] { s.curve = curve.getSelectedId() - 1; };
    fixedVelocity.onClick = [&s, this] { s.fixedVelocity = fixedVelocity.getToggleState(); };
    addAndMakeVisible (fixedVelocity);
    addSlider (fixedLevel, 1.0, 127.0, 1.0, {}, s.fixedLevel);
    addSlider (threshold, 60.0, 1200.0, 10.0, {}, s.threshold);
    addSlider (crosstalk, 0.0, 80.0, 1.0, " %", s.crosstalk);
    addSlider (ledLevel, 5.0, 100.0, 5.0, " %", s.ledLevel);
    addSlider (arpOct, 1.0, 3.0, 1.0, {}, s.arpOctaves);
    addSlider (arpGate, 5.0, 98.0, 1.0, " %", s.arpGate);
    addSlider (arpBpm, 40.0, 240.0, 1.0, " BPM", s.arpBpm);
    addRow (thresholdL, threshold, "Soglia colpo");
    addRow (crosstalkL, crosstalk, "Anti-fantasma");
    addRow (curveL, curve, "Tocco");
    addRow (fixedLevelL, fixedLevel, "Forza fissa");
    addRow (ledLevelL, ledLevel, "Luci");
    addRow (arpOctL, arpOct, "Ottave arp");
    addRow (arpGateL, arpGate, "Durata arp");
    addRow (arpBpmL, arpBpm, "Tempo senza FL");
    crosstalk.setTooltip ("Colpi fantasma: un pad parte solo se ha almeno questa % della pressione del pad piu' premuto. 0 = spento");
    ledLevel.setTooltip ("Luci piu' basse = meno corrente. Se la Mikro si spegne e riparte, abbassale o collegala direttamente al computer");
    arpBpm.setTooltip ("Usato solo se FL Studio non dice il suo tempo");
    flipped.onClick = [&s, this] { s.flippedPads = flipped.getToggleState(); };
    addAndMakeVisible (flipped);

    showTuning (false);
    showState();
    showStatus();
    shown = stateNow();
    setSize (820, 600);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    save();
}

void MainComponent::addRow (juce::Label& label, juce::Component& c, const juce::String& text)
{
    label.setText (text, juce::dontSendNotification);
    label.setColour (juce::Label::textColourId, Col::dim);
    label.setBorderSize ({ 0, 0, 0, 0 });
    addAndMakeVisible (label);
    addAndMakeVisible (c);
}

void MainComponent::addSlider (juce::Slider& s, double lo, double hi, double step, const juce::String& suffix, std::atomic<int>& target)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
    s.setRange (lo, hi, step);
    s.setTextValueSuffix (suffix);
    s.onValueChange = [&s, &target] { target = juce::roundToInt (s.getValue()); };
}

// Arpeggiatore e manopola lasciano il posto alle tarature, e viceversa
void MainComponent::showTuning (bool show)
{
    tuningShown = show;
    tuning.setButtonText (show ? "Fatto" : "Regolazioni");
    for (juce::Component* c : { (juce::Component*) &thresholdL, (juce::Component*) &crosstalkL, (juce::Component*) &curveL,
                                (juce::Component*) &ledLevelL, (juce::Component*) &arpOctL, (juce::Component*) &arpGateL,
                                (juce::Component*) &arpBpmL, (juce::Component*) &threshold, (juce::Component*) &crosstalk,
                                (juce::Component*) &curve, (juce::Component*) &ledLevel, (juce::Component*) &arpOct,
                                (juce::Component*) &arpGate, (juce::Component*) &arpBpm, (juce::Component*) &flipped,
                                (juce::Component*) &fixedLevelL, (juce::Component*) &fixedLevel })
        c->setVisible (show);
    for (juce::Component* c : { (juce::Component*) &arpTitle, (juce::Component*) &arpOn, (juce::Component*) &arpLatch,
                                (juce::Component*) &arpPatternL, (juce::Component*) &arpRateL, (juce::Component*) &arpPattern,
                                (juce::Component*) &arpRate, (juce::Component*) &knobTitle, (juce::Component*) &knob })
        c->setVisible (! show);
    repaint();
}

void MainComponent::load()
{
    auto& s = bridge.settings;
    if (props.getIntValue ("version", 1) < kSettingsVersion)
    {
        // Dalla 0.1: tastiera (1) e accordi (2) diventano melodia e accordi. Tonalità, scala, canali e
        // settime non ci sono più: si parte dall'atmosfera "Cupo". Le tarature restano quelle di prima.
        const int old = props.getIntValue ("mode", 0);
        s.mode = old == 1 ? int (mikro::Mode::Melody) : old == 2 ? int (mikro::Mode::Chords) : 0;
    }
    else
    {
        s.mode = juce::jlimit (0, mikro::kNumModes - 1, props.getIntValue ("mode", s.mode));
        for (int m = 0; m < mikro::kNumModes; ++m)
        {
            s.base[m] = juce::jlimit (0, 112, props.getIntValue ("base" + juce::String (m), s.base[m]));
            s.knobFx[m] = juce::jlimit (0, mikro::kNumKnobFx - 1, props.getIntValue ("knobFx" + juce::String (m), s.knobFx[m]));
            s.arp[m] = props.getBoolValue ("arp" + juce::String (m), s.arp[m]);
        }
    }
    s.mood        = juce::jlimit (0, mikro::kNumMoods - 1, props.getIntValue ("mood", s.mood));
    s.transpose   = juce::jlimit (-6, 6, props.getIntValue ("transpose", s.transpose));
    const int curveSaved = props.getIntValue ("curve", s.curve);
    s.fixedVelocity = props.getBoolValue ("fixedVelocity", curveSaved == 3);   // fino alla 0.3.2 "Fissa" era la curva 3
    s.fixedLevel  = juce::jlimit (1, 127, props.getIntValue ("fixedLevel", s.fixedLevel));
    s.curve       = curveSaved == 3 ? int (mikro::VelocityCurve::Linear) : juce::jlimit (0, 2, curveSaved);
    s.threshold   = juce::jlimit (60, 1200, props.getIntValue ("threshold", s.threshold));
    s.crosstalk   = juce::jlimit (0, 80, props.getIntValue ("crosstalk", s.crosstalk));
    s.ledLevel    = juce::jlimit (5, 100, props.getIntValue ("ledLevel", s.ledLevel));
    s.arpPattern  = juce::jlimit (0, mikro::kNumArpPatterns - 1, props.getIntValue ("arpPattern", s.arpPattern));
    s.arpRate     = juce::jlimit (0, mikro::kNumArpRates - 1, props.getIntValue ("arpRate", s.arpRate));
    s.arpOctaves  = juce::jlimit (1, 3, props.getIntValue ("arpOctaves", s.arpOctaves));
    s.arpGate     = juce::jlimit (5, 98, props.getIntValue ("arpGate", s.arpGate));
    s.arpBpm      = juce::jlimit (40, 240, props.getIntValue ("arpBpm", s.arpBpm));
    s.arpLatch    = props.getBoolValue ("arpLatch", s.arpLatch);
    s.flippedPads = props.getBoolValue ("flippedPads", s.flippedPads);
}

void MainComponent::save()
{
    auto& s = bridge.settings;
    props.setValue ("version", kSettingsVersion);
    props.setValue ("mode", s.mode.load());
    for (int m = 0; m < mikro::kNumModes; ++m)
    {
        props.setValue ("base" + juce::String (m), s.base[m].load());
        props.setValue ("knobFx" + juce::String (m), s.knobFx[m].load());
        props.setValue ("arp" + juce::String (m), s.arp[m].load());
    }
    props.setValue ("mood", s.mood.load());
    props.setValue ("transpose", s.transpose.load());
    props.setValue ("curve", s.curve.load());
    props.setValue ("fixedVelocity", s.fixedVelocity.load());
    props.setValue ("fixedLevel", s.fixedLevel.load());
    props.setValue ("threshold", s.threshold.load());
    props.setValue ("crosstalk", s.crosstalk.load());
    props.setValue ("ledLevel", s.ledLevel.load());
    props.setValue ("arpPattern", s.arpPattern.load());
    props.setValue ("arpRate", s.arpRate.load());
    props.setValue ("arpOctaves", s.arpOctaves.load());
    props.setValue ("arpGate", s.arpGate.load());
    props.setValue ("arpBpm", s.arpBpm.load());
    props.setValue ("arpLatch", s.arpLatch.load());
    props.setValue ("flippedPads", s.flippedPads.load());
    props.saveIfNeeded();
}

juce::Array<int> MainComponent::stateNow() const
{
    const auto& s = bridge.settings;
    juce::Array<int> a { s.mode, s.mood, s.transpose, s.curve, int (s.fixedVelocity.load()), s.fixedLevel, s.threshold, s.crosstalk, s.ledLevel, bridge.knobFx(),
                         s.arpPattern, s.arpRate, s.arpOctaves, s.arpGate, s.arpBpm, int (s.arpLatch.load()),
                         int (s.flippedPads.load()), bridge.mirror.knobValue, int (bridge.mirror.knobAvailable[bridge.mode()].load()) };
    for (int m = 0; m < mikro::kNumModes; ++m)
        a.addArray ({ s.base[m].load(), int (s.arp[m].load()) });
    return a;
}

void MainComponent::showState()
{
    const auto& s = bridge.settings;
    const int mode = bridge.mode();
    const auto colour = Col::mode[mode];
    const bool drums = mode == int (mikro::Mode::Drums);
    constexpr auto quiet = juce::dontSendNotification;

    for (int i = 0; i < modes.size(); ++i)
    {
        modes[i]->setColour (juce::TextButton::buttonOnColourId, Col::mode[i]);
        modes[i]->setToggleState (i == mode, quiet);
    }
    for (int i = 0; i < moods.size(); ++i)
    {
        moods[i]->setColour (juce::TextButton::buttonOnColourId, colour);
        moods[i]->setToggleState (i == s.mood.load() && ! drums, quiet);
        moods[i]->setEnabled (! drums);   // la batteria non ha note da intonare
    }
    arpOn.setButtonText (drums ? "Ripete il pad che tieni premuto" : "Suona una alla volta le note che tieni");
    arpOn.setToggleState (bridge.arpOn(), quiet);
    arpLatch.setToggleState (s.arpLatch.load(), quiet);
    arpLatch.setEnabled (! drums);
    arpPattern.setSelectedId (s.arpPattern + 1, quiet);
    arpRate.setSelectedId (s.arpRate + 1, quiet);
    for (int i = 0; i < mikro::kNumKnobFx; ++i)   // spenti gli effetti che lo strumento non ha
        knob.setItemEnabled (i + 1, mikro::kKnobFx[i].cc == mikro::kKnobFxArpRate ? bridge.arpOn()
                                                                                 : ((bridge.mirror.knobAvailable[mode].load() >> i) & 1u) != 0);
    knob.setSelectedId (bridge.knobFx() + 1, quiet);

    fixedVelocity.setToggleState (s.fixedVelocity.load(), quiet);
    fixedLevel.setValue (s.fixedLevel, quiet);
    curve.setSelectedId (s.curve + 1, quiet);
    threshold.setValue (s.threshold, quiet);
    crosstalk.setValue (s.crosstalk, quiet);
    ledLevel.setValue (s.ledLevel, quiet);
    arpOct.setValue (s.arpOctaves, quiet);
    arpGate.setValue (s.arpGate, quiet);
    arpBpm.setValue (s.arpBpm, quiet);
    flipped.setToggleState (s.flippedPads.load(), quiet);

    static const char* hints[mikro::kNumModes] {
        "Un suono per ogni pad.",
        "Il basso: ogni pad sta bene con melodia e accordi.",
        "Ogni pad sta bene con gli altri: premili come vuoi.",
        "Ogni fila e' un giro pronto: suonala da sinistra a destra."
    };
    hint.setText (juce::String (hints[mode]) + (drums ? "\nSTEP < > altri 16 suoni.  ERASE annulla." : "\nSTEP < > cambia ottava.  ERASE annulla."), quiet);
    repaint();
}

void MainComponent::showStatus()
{
    auto set = [] (juce::Label& l, const juce::String& t, juce::Colour c)
    {
        l.setText (t, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, c);
    };
    switch (Bridge::Status (bridge.mirror.status.load()))
    {
        case Bridge::Status::Connected: set (usbStatus, "Mikro MK2 collegata", Col::ok); break;
        case Bridge::Status::Busy:      set (usbStatus, "Mikro occupata: chiudi Maschine", Col::warn); break;
        case Bridge::Status::Searching: set (usbStatus, "Collega la Mikro MK2 via USB", Col::warn); break;
    }

   #if JUCE_WINDOWS
    const juce::String out (Bridge::kPortName), in (Bridge::kReturnPortName);
    if (bridge.outputDead())
        set (midiStatus, "Non suona: \"" + out + "\" c'e' ma non passa niente", Col::warn);
    else if (bridge.inputDead())
        set (midiStatus, "Suona, ma \"" + in + "\" non passa niente", Col::warn);
    else if (! bridge.hasOutput())
        set (midiStatus, "Non suona: in loopMIDI manca la porta \"" + out + "\"", Col::warn);
    else if (! bridge.hasInput())
        set (midiStatus, "Suona, ma senza luci e tempo: manca la porta \"" + in + "\"", Col::warn);
    else if (bridge.lightsMisrouted())
        set (midiStatus, "In FL sposta l'Output su \"" + in + "\"", Col::warn);
    else
        set (midiStatus, "Porte loopMIDI pronte", Col::ok);
   #else
    if (bridge.hasOutput())
        set (midiStatus, juce::String ("Porta MIDI \"") + Bridge::kPortName + "\" pronta", Col::ok);
    else
        set (midiStatus, "Porta MIDI non disponibile su questo sistema", Col::warn);
   #endif
}

void MainComponent::timerCallback()
{
    if (++ticks % 60 == 0)   // ogni 2 s: loopMIDI può partire dopo di noi
        bridge.refreshPorts();
    if (ticks % 10 == 0)
        showStatus();

    // Anche la Mikro cambia modo, atmosfera, manopola...: la finestra insegue e salva
    if (const auto now = stateNow(); now != shown)
    {
        shown = now;
        showState();
        saveAt = ticks + 30;
    }
    if (saveAt > 0 && ticks >= saveAt)
    {
        saveAt = 0;
        save();
    }

    if (grid->update())
        grid->repaint();
    if (display->update())
        display->repaint();
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (Col::bg);
    if (tuningShown)
        return;

    // Valore dell'effetto della manopola
    const auto bar = knobBar.toFloat();
    const int fx = bridge.knobFx();
    const int cc = mikro::kKnobFx[fx].cc;
    if (cc == mikro::kKnobFxDaw)
        return;
    const float range = cc == mikro::kKnobFxArpRate ? float (mikro::kNumArpRates - 1) : 127.0f;
    g.setColour (Col::pad);
    g.fillRoundedRectangle (bar, 3.0f);
    g.setColour (Col::mode[bridge.mode()]);
    g.fillRoundedRectangle (bar.withWidth (juce::jmax (6.0f, bar.getWidth() * float (bridge.mirror.knobValue.load()) / range)), 3.0f);
}

void MainComponent::resized()
{
    auto area = getLocalBounds().reduced (kMargin);
    auto top = area.removeFromTop (kRowH);
    usbStatus.setBounds (top.removeFromLeft (kLeftW + kMargin - 5));
    midiStatus.setBounds (top);
    area.removeFromTop (kGap);

    // Sinistra: specchio del display (2:1, come il 128x64) sopra la griglia dei pad
    auto left = area.removeFromLeft (kLeftW);
    display->setBounds (left.removeFromTop (kLeftW / 2));
    left.removeFromTop (kGap);
    grid->setBounds (left.removeFromTop (kLeftW));
    area.removeFromLeft (kMargin);

    auto row = [&area] (int h = kRowH) { auto r = area.removeFromTop (h); area.removeFromTop (kGap); return r; };
    auto buttons = [&row] (juce::OwnedArray<juce::TextButton>& list, int first, int count, int h)
    {
        auto r = row (h);
        const int w = (r.getWidth() - kGap * (count - 1)) / count;
        for (int i = 0; i < count; ++i)
        {
            list[first + i]->setBounds (r.removeFromLeft (w));
            r.removeFromLeft (kGap);
        }
    };
    modeTitle.setBounds (area.removeFromTop (kTitleH));
    buttons (modes, 0, 4, 40);
    hint.setBounds (row (36));
    moodTitle.setBounds (area.removeFromTop (kTitleH));
    buttons (moods, 0, 3, 32);
    buttons (moods, 3, 3, 32);
    area.removeFromTop (kSection - kGap);

    auto bottom = area.removeFromBottom (kRowH);
    tuning.setBounds (bottom.removeFromRight (120));
    fixedVelocity.setBounds (bottom);

    auto labelled = [] (juce::Rectangle<int> r, juce::Label& l, juce::Component& c)
    {
        l.setBounds (r.removeFromLeft (kLabelW));
        c.setBounds (r);
    };
    const auto lower = area;
    arpTitle.setBounds (area.removeFromTop (kTitleH));
    arpOn.setBounds (row());
    labelled (row(), arpPatternL, arpPattern);
    labelled (row(), arpRateL, arpRate);
    arpLatch.setBounds (row());
    area.removeFromTop (kSection - kGap);
    knobTitle.setBounds (area.removeFromTop (kTitleH));
    auto k = row();
    knob.setBounds (k.removeFromLeft (k.getWidth() * 3 / 5));
    k.removeFromLeft (kGap * 2);
    knobBar = k.withSizeKeepingCentre (k.getWidth(), 10);

    area = lower;
    auto tight = [&area] { auto r = area.removeFromTop (24); area.removeFromTop (4); return r; };
    labelled (tight(), thresholdL, threshold);
    labelled (tight(), crosstalkL, crosstalk);
    labelled (tight(), curveL, curve);
    labelled (tight(), fixedLevelL, fixedLevel);
    labelled (tight(), ledLevelL, ledLevel);
    labelled (tight(), arpOctL, arpOct);
    labelled (tight(), arpGateL, arpGate);
    labelled (tight(), arpBpmL, arpBpm);
    flipped.setBounds (tight());
}
