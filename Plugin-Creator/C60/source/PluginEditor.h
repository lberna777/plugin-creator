#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "Layout.h"
#include "PresetBar.h"

// UI fotorealistica: piastra inerte (bg_plate) + asset mobili Gemini + tutto ciò che cambia stato
// disegnato in codice (display VFD, spie, nastro, etichette). Posizioni da layout.json.

//==============================================================================
// Knob e selettori: l'asset ha l'indicatore a ore 12, qui ruota col valore.
class ImageKnob : public juce::Slider
{
public:
    ImageKnob (juce::Image image, int numSteps = 0);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isSelector() const { return steps > 1; }
private:
    juce::Image img;
    int steps;
};

// Tasti (trasporto, larghi, quadrati), disegnati in codice dentro il foro della piastra:
// il componente coincide col foro; il tasto ci sta dentro con una luce uniforme, ha una
// faccia superiore satinata e un bordo frontale che si accorcia quando è premuto.
class DeckKey : public juce::Button
{
public:
    DeckKey (juce::Colour ledColour, juce::Rectangle<float> ledArea) : juce::Button ({}), led (ledColour), ledRel (ledArea) {}
    void paintButton (juce::Graphics&, bool over, bool down) override;
    std::function<float()> ledLevel;   // 0 spenta .. 1 accesa
    float gap = 0.04f;                 // luce tra tasto e foro, frazione del lato corto
private:
    juce::Colour led;
    juce::Rectangle<float> ledRel;
};

// Levetta a bilanciere che esce dalla fessura della piastra: su = ON. Disegnata in codice;
// la leva nasce dall'estremità opposta della fessura e la oltrepassa, come sulle piastre vere.
class DeckToggle : public juce::Button
{
public:
    DeckToggle() : juce::Button ({}) { setClickingTogglesState (true); }
    void paintButton (juce::Graphics&, bool, bool) override;
    juce::Rectangle<float> slot;   // fessura in coordinate locali (il componente è più grande)
    float reach = 0.42f;           // quanto la leva supera la fessura, frazione della sua altezza
};

// Vano cassetta: perni che girano, nastro avvolto che passa da una bobina all'altra, vetro fumé.
class CassetteView : public juce::Component
{
public:
    explicit CassetteView (C60AudioProcessor& p);
    void paint (juce::Graphics&) override;
    void tick (double dt);
    juce::Rectangle<float> bodyInWindow;   // dove sta la cassetta, in coordinate locali
private:
    C60AudioProcessor& proc;
    juce::Image shells[3], hubImg;
    double angleL = 0, angleR = 0;
};

// Display fluorescente: meter con picco, contagiri a 7 segmenti, linea del collage, indicatori.
class VfdDisplay : public juce::Component
{
public:
    explicit VfdDisplay (C60AudioProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void tick (double dt);
    bool calBusy = false;
private:
    void drawMeter (juce::Graphics&, juce::Rectangle<float>, float db, float peakDb, const juce::String& ch);
    void drawCounter (juce::Graphics&, juce::Rectangle<float>, int64_t samples, double sr);
    void drawTimeline (juce::Graphics&, juce::Rectangle<float>);
    void drawIndicators (juce::Graphics&, juce::Rectangle<float>);
    C60AudioProcessor& proc;
    float levelDb[2] { -90.f, -90.f }, peakDb[2] { -90.f, -90.f }, peakHold[2] { 0.f, 0.f };
};

// Aspetto dei pop-up (valore del knob mentre lo giri): stile display fluorescente.
// popupFontH è in pixel logici, aggiornato da resized() perché segua il ridimensionamento.
class C60LookAndFeel : public juce::LookAndFeel_V4
{
public:
    C60LookAndFeel();
    void drawBubble (juce::Graphics&, juce::BubbleComponent&, const juce::Point<float>& tip, const juce::Rectangle<float>& body) override;
    juce::Font getSliderPopupFont (juce::Slider&) override;
    int getSliderPopupPlacement (juce::Slider&) override { return juce::BubbleComponent::above; }
    float popupFontH = 14.f;
};

// Pannello About: si apre cliccando sul marchio in alto a sinistra, si chiude con un clic o Esc.
// Il marchio è un segnaposto (COMPANY_NAME di CMake) finché non c'è il logo definitivo.
class AboutPanel : public juce::Component
{
public:
    explicit AboutPanel (const Layout& l);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override  { setVisible (false); }
    bool keyPressed (const juce::KeyPress&) override;
    void show();
private:
    const Layout& layout;
};

//==============================================================================
class C60AudioProcessorEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit C60AudioProcessorEditor (C60AudioProcessor&);
    ~C60AudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;     // clic sul marchio = About
    void mouseMove (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    ImageKnob& addKnob (const char* paramId, juce::Image img, int steps = 0);
    DeckKey& addKey (juce::Colour led, juce::Rectangle<float> ledArea);
    void drawLabel (juce::Graphics&, const juce::String&, juce::Rectangle<int> under, float gap, juce::Justification = juce::Justification::centredTop);

    C60AudioProcessor& proc;
    Layout layout;
    C60LookAndFeel lnf;
    juce::Image plate;

    juce::OwnedArray<ImageKnob> knobs;
    juce::OwnedArray<juce::AudioProcessorValueTreeState::SliderAttachment> sliderAtt;
    juce::OwnedArray<DeckKey> keys;
    juce::OwnedArray<DeckToggle> toggles;
    juce::OwnedArray<juce::AudioProcessorValueTreeState::ButtonAttachment> buttonAtt;

    // riferimenti per nome
    std::map<juce::String, juce::Component*> byName;
    DeckKey *recKey = nullptr, *punchInKey = nullptr, *punchOutKey = nullptr, *autoPunchKey = nullptr, *recMuteKey = nullptr,
            *undoKey = nullptr, *eraseKey = nullptr, *exportKey = nullptr, *calKey = nullptr, *autoAzKey = nullptr, *memoKey = nullptr;

    CassetteView cassette;
    VfdDisplay display;
    PresetBar presetBar;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 600 };
    AboutPanel about { layout };

    double calTimer = 0, blink = 0;
    std::map<DeckKey*, double> flash;   // spie dei tasti momentanei
    juce::uint32 lastTick = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (C60AudioProcessorEditor)
};
