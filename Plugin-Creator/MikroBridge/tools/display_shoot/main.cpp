// Render del display della Mikro in tutte le schermate, casi peggiori compresi, in un'unica PNG.
// Uso: ./MikroDisplayShoot foglio.png   (serve per vedere sovrapposizioni senza la Mikro in mano)
#include "DisplayRenderer.h"

#include <juce_gui_basics/juce_gui_basics.h>

using namespace mikro;

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File out (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
                                   : juce::File::getCurrentWorkingDirectory().getChildFile ("display_sheet.png"));

    struct Case { const char* title; DisplayState s; };
    std::vector<Case> cases;
    auto add = [&] (const char* t, std::function<void (DisplayState&)> f) { DisplayState s; f (s); cases.push_back ({ t, s }); };

    add ("BATTERIA a riposo", [] (DisplayState& s) { s.mode = 0; s.lowNote = 36; s.highNote = 51; });
    add ("BATTERIA + ARP, colpo forte", [] (DisplayState& s) { s.mode = 0; s.lastNote = 99; s.lastVelocity = 127; s.lastPad = 15;
         s.lowNote = 84; s.highNote = 99; s.arp = true; s.held = 0xA5A5; });
    add ("808 Cattivo", [] (DisplayState& s) { s.mode = 1; s.mood = 1; s.lastNote = 37; s.lastVelocity = 90; s.lowNote = 37; s.highNote = 73; });
    add ("MELODIA Notturno -6 + ARP", [] (DisplayState& s) { s.mode = 2; s.mood = 3; s.transpose = -6; s.lastNote = 104; s.lastVelocity = 127;
         s.arp = true; s.lowNote = 56; s.highNote = 92; });
    add ("ACCORDI nessun accordo ancora", [] (DisplayState& s) { s.mode = 3; });
    add ("ACCORDI Cattivo pad 16 + ARP", [] (DisplayState& s) { s.mode = 3; s.mood = 1; s.transpose = 5; s.lastPad = 15; s.held = 0x8000; s.arp = true; });
    add ("MANOPOLA Filtro 127", [] (DisplayState& s) { s.mode = 2; s.knobShown = true; s.knobFx = 1; s.knobValue = 127; });
    add ("NAV tonalita'", [] (DisplayState& s) { s.mode = 2; s.keyShown = true; s.mood = 0; s.transpose = 6; });
    add ("CONTROL forza fissa", [] (DisplayState& s) { s.mode = 2; s.velocityShown = true; s.fixedVelocity = 100; });
    add ("CONTROL forza libera", [] (DisplayState& s) { s.mode = 2; s.velocityShown = true; });
    add ("MANOPOLA Pitch -64", [] (DisplayState& s) { s.mode = 3; s.knobShown = true; s.knobFx = 11; s.knobValue = 0; s.arp = true; });
    add ("MANOPOLA ARP velocita' 1/16T", [] (DisplayState& s) { s.mode = 2; s.arp = true; s.knobShown = true; s.knobFx = 12; s.knobValue = 4; });

    constexpr int scale = 5, pad = 16, cols = 3;
    const int cellW = kDisplayW * scale + pad * 2, cellH = kDisplayH * scale + pad * 2 + 22;
    const int rows = (int (cases.size()) + cols - 1) / cols;
    juce::Image sheet (juce::Image::RGB, cellW * cols, cellH * rows, true);
    juce::Graphics g (sheet);
    g.fillAll (juce::Colour (0xff202428));

    DisplayRenderer r;
    for (size_t i = 0; i < cases.size(); ++i)
    {
        Display d;
        r.render (cases[i].s, d);
        const int x = int (i % cols) * cellW, y = int (i / cols) * cellH;
        g.setColour (juce::Colours::white);
        g.setFont (15.0f);
        g.drawText (cases[i].title, x + pad, y + 2, cellW - pad * 2, 20, juce::Justification::centredLeft);
        DisplayRenderer::paintPreview (g, juce::Rectangle<float> (float (x + pad), float (y + 24), float (kDisplayW * scale), float (kDisplayH * scale)), d);
    }
    out.deleteFile();
    juce::FileOutputStream os (out);
    juce::PNGImageFormat().writeImageToStream (sheet, os);
    std::printf ("foglio: %s\n", out.getFullPathName().toRawUTF8());
    return 0;
}
