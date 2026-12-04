// Render headless dell'editor → PNG del VERO motore JUCE (non un mock).
// Loop di feedback visivo: build → ./shoot ui_shot.png → confronta col riferimento.
//
// Wiring (nel CMakeLists del plugin generato):
//   juce_add_console_app(shoot ...)
//   target_link_libraries(shoot PRIVATE <PluginSharedCode> NemoAssets juce::juce_gui_extra ...)
//   target_compile_definitions(shoot PRIVATE JUCE_STANDALONE_APPLICATION=1)
//
// Opzionale: imposta stati estremi per verificare switch/LED/meter prima del giro in DAW.
//
// Argomenti: ./shoot [out.png] [scala] [--show <componentID>] [--press <componentID>]
//   scala      2 = render HiDPI (Retina): stessa finestra, il doppio dei pixel
//   --show     rende visibile un figlio nascosto dell'editor (es. un pannello About)
//   --press    simula un mouseDown su un figlio (es. un knob, per vedere il pop-up del valore)

#include <JuceHeader.h>
#include "PluginProcessor.h"

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    const juce::String outPath = (argc > 1) ? juce::String(argv[1]) : "ui_shot.png";
    const float scale = (argc > 2 && juce::String(argv[2]).getFloatValue() > 0.0f) ? juce::String(argv[2]).getFloatValue() : 1.0f;
    juce::String showId, pressId;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (juce::String(argv[i]) == "--show")  showId  = argv[i + 1];
        if (juce::String(argv[i]) == "--press") pressId = argv[i + 1];
    }

    // Sostituisci col nome reale della classe processor del plugin generato:
    PLUGIN_PROCESSOR_CLASS proc;

    // (opzionale) forza stati per lo screenshot:
    // proc.apvts.getParameter("phase")->setValueNotifyingHost(1.0f);

    std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
    if (ed == nullptr) { std::cerr << "nessun editor\n"; return 1; }

    const int w = ed->getWidth() > 0 ? ed->getWidth() : 600;
    const int h = ed->getHeight() > 0 ? ed->getHeight() : 400;
    ed->setSize(w, h);

    if (showId.isNotEmpty())
        if (auto* c = ed->findChildWithID(showId)) c->setVisible(true);
    if (pressId.isNotEmpty())
        if (auto* c = ed->findChildWithID(pressId))
        {
            auto src = juce::Desktop::getInstance().getMainMouseSource();
            const auto pos = c->getLocalBounds().getCentre().toFloat();
            juce::MouseEvent e(src, pos, {}, juce::MouseInputSource::defaultPressure, 0, 0, 0, 0,
                               c, c, juce::Time::getCurrentTime(), pos, juce::Time::getCurrentTime(), 1, false);
            c->mouseDown(e);
        }

    const int pw = juce::roundToInt(w * scale), ph = juce::roundToInt(h * scale);
    juce::Image img(juce::Image::ARGB, pw, ph, true);
    {
        juce::Graphics g(img);
        g.addTransform(juce::AffineTransform::scale(scale));
        ed->paintEntireComponent(g, true);
    }

    juce::File outFile(juce::File::getCurrentWorkingDirectory().getChildFile(outPath));
    outFile.deleteFile();
    juce::FileOutputStream os(outFile);
    if (os.openedOk())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(img, os);
        std::cout << "render salvato: " << outFile.getFullPathName() << " (" << pw << "x" << ph << ")\n";
    }
    return 0;
}
