#include "MainComponent.h"

#include <juce_gui_extra/juce_gui_extra.h>

class MikroBridgeApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override           { return false; }   // la Mikro è una sola

    void initialise (const juce::String& args) override
    {
        // --dump-display <cartella>: salva le schermate del display come PNG (per controllarle senza Mikro)
        if (args.contains ("--dump-display"))
        {
            dumpDisplay (juce::File (args.fromFirstOccurrenceOf ("--dump-display", false, false).trim().unquoted()));
            quit();
            return;
        }

        // --shot <file.png>: fotografa la finestra e chiude, --shot-tuning le regolazioni (per controllarla
        // senza Mikro). Con impostazioni a parte: quelle vere non si toccano
        const bool shotTuning = args.contains ("--shot-tuning"), shot = args.contains ("--shot");
        juce::PropertiesFile::Options o;
        o.applicationName = shot ? "Mikro Bridge shot" : "Mikro Bridge";
        o.filenameSuffix = ".settings";
        o.folderName = "Mikro Bridge";
        o.osxLibrarySubFolder = "Application Support";
        props = std::make_unique<juce::PropertiesFile> (o);

        bridge = std::make_unique<Bridge> (! shot);
        if (shot)
            props->setValue ("version", 2), props->setValue ("mode", int (mikro::Mode::Chords));
        window = std::make_unique<Window> (getApplicationName() + " " + getApplicationVersion(),
                                           new MainComponent (*bridge, *props));
        if (shot)
        {
            bridge->testTick (0.0);
            auto* main = dynamic_cast<MainComponent*> (window->getContentComponent());
            main->showTuning (shotTuning);
            main->timerCallback();
            const juce::File out (args.fromFirstOccurrenceOf (shotTuning ? "--shot-tuning" : "--shot", false, false).trim().unquoted());
            out.deleteFile();
            juce::FileOutputStream stream (out);
            juce::PNGImageFormat().writeImageToStream (main->createComponentSnapshot (main->getLocalBounds(), true, 2.0f), stream);
            quit();
        }
    }

    void shutdown() override
    {
        window = nullptr;   // salva le impostazioni
        bridge = nullptr;   // spegne LED e display, chiude le porte MIDI
        props = nullptr;
    }

    void systemRequestedQuit() override { quit(); }

private:
    static void dumpDisplay (const juce::File& dir)
    {
        dir.createDirectory();
        mikro::DisplayRenderer r;
        mikro::Display d;
        auto save = [&] (const juce::String& name)
        {
            juce::Image img (juce::Image::ARGB, 4 * mikro::kDisplayW + 24, 4 * mikro::kDisplayH + 24, true);
            {
                juce::Graphics g (img);
                g.fillAll (juce::Colour (0xff16171a));
                mikro::DisplayRenderer::paintPreview (g, img.getBounds().toFloat(), d);
            }
            juce::FileOutputStream out (dir.getChildFile (name + ".png"));
            out.setPosition (0);
            out.truncate();
            juce::PNGImageFormat().writeImageToStream (img, out);
        };

        mikro::DisplayState s;
        s.lowNote = 36; s.highNote = 51; s.lastNote = 38; s.lastVelocity = 104; s.lastPad = 2; s.held = 1u << 2;
        r.render (s, d); save ("1-batteria");

        s = {};
        s.mode = 1; s.lowNote = 36; s.highNote = 72; s.lastNote = 43; s.lastVelocity = 110; s.lastPad = 3;
        r.render (s, d); save ("2-808");

        s = {};
        s.mode = 2; s.mood = 2; s.lowNote = 57; s.highNote = 93; s.lastNote = 64; s.lastVelocity = 88; s.lastPad = 3;
        r.render (s, d); save ("3-melodia");

        s = {};
        s.mode = 3; s.lowNote = 48; s.highNote = 48; s.lastPad = 6; s.lastNote = 53; s.lastVelocity = 90; s.held = 1u << 6;
        r.render (s, d); save ("4-accordi");

        for (int k = 0; k < 4; ++k)
        {
            r.renderSplash (mikro::DisplayRenderer::kSplashMs * (0.2 + 0.2 * k), d);
            save ("0-splash-" + juce::String (k));
        }
    }

    struct Window final : juce::DocumentWindow
    {
        Window (const juce::String& name, juce::Component* content)
            : DocumentWindow (name, juce::Colour (0xff16171a), DocumentWindow::closeButton | DocumentWindow::minimiseButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    std::unique_ptr<juce::PropertiesFile> props;
    std::unique_ptr<Bridge> bridge;
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (MikroBridgeApp)
