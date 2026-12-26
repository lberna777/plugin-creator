#pragma once

#include "Bridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

// Finestra del ponte: collegamento, modo, atmosfera, arpeggiatore, effetto della manopola.
// Le tarature (soglia, luci, durata dell'arpeggio...) stanno dietro "Regolazioni".
class MainComponent final : public juce::Component, private juce::Timer
{
public:
    MainComponent (Bridge& b, juce::PropertiesFile& props);
    ~MainComponent() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void timerCallback() override;
    void showTuning (bool show);   // scambia arpeggiatore e manopola con le tarature

private:
    class PadGrid;
    class DisplayMirror;

    void load();
    void save();
    void showState();      // porta sui controlli lo stato del ponte (lo cambia anche la Mikro)
    void showStatus();
    juce::Array<int> stateNow() const;
    void addRow (juce::Label& label, juce::Component& c, const juce::String& text);
    void addSlider (juce::Slider& s, double lo, double hi, double step, const juce::String& suffix, std::atomic<int>& target);

    Bridge& bridge;
    juce::PropertiesFile& props;
    juce::TooltipWindow tooltips { this };

    std::unique_ptr<PadGrid> grid;
    std::unique_ptr<DisplayMirror> display;
    juce::Label usbStatus, midiStatus, hint;

    juce::Label modeTitle, moodTitle, arpTitle, knobTitle;
    juce::OwnedArray<juce::TextButton> modes, moods;
    juce::ToggleButton arpOn, arpLatch;
    juce::Label arpPatternL, arpRateL;
    juce::ComboBox arpPattern, arpRate, knob;
    juce::Rectangle<int> knobBar;

    juce::TextButton tuning { "Regolazioni" };
    juce::Label thresholdL, crosstalkL, curveL, ledLevelL, arpOctL, arpGateL, arpBpmL;
    juce::Slider threshold, crosstalk, ledLevel, arpOct, arpGate, arpBpm;
    juce::ComboBox curve;
    juce::Label fixedLevelL;
    juce::Slider fixedLevel;
    juce::ToggleButton fixedVelocity { "Tutte le note alla stessa forza (CONTROL)" };
    juce::ToggleButton flipped { "Pad numerati al contrario" };
    bool tuningShown = false;

    juce::Array<int> shown;       // ultimo stato mostrato e salvato
    int ticks = 0, saveAt = 0;   // si salva un secondo dopo l'ultimo cambio, non a ogni scatto

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
