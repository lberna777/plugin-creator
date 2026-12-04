#pragma once
#include <JuceHeader.h>
#include "PresetManager.h"

// Barra dei preset: finestrella fluorescente sopra il display, nello stesso stile.
//   ‹  nome del preset (clic = menu)  ›   SAVE
// Il menu elenca i preset di fabbrica per categoria e quelli dell'utente, più Save As, Delete,
// Open Preset Folder. Posizione da layout.json ("presetbar"); proporzioni interne relative all'altezza.
class PresetBar : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit PresetBar (PresetManager& pm) : presets (pm)
    {
        setTooltip ("Presets: click the name for the list, arrows for previous/next.");
        startTimerHz (10);   // il preset può cambiare dal DAW (programmi, stato, automazione)
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        const float h = b.getHeight(), rad = h * 0.18f;

        // vetro scuro incassato nella piastra
        g.setColour (juce::Colour (0xff050607));
        g.fillRoundedRectangle (b, rad);
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.drawRoundedRectangle (b.reduced (0.5f), rad, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawLine (b.getX() + rad, b.getBottom() - 0.5f, b.getRight() - rad, b.getBottom() - 0.5f, 1.0f);

        const auto parts = layoutParts();
        const auto dim = cyan.withAlpha (0.55f);
        glow (g, juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xb9")), parts.prev, hover == Part::prev ? cyan : dim, h * 0.75f);
        glow (g, juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xba")), parts.next, hover == Part::next ? cyan : dim, h * 0.75f);

        const int idx = presets.currentIndex();
        juce::String text = idx >= 0 ? presets.get (idx).name : juce::String ("No Preset");
        if (idx >= 0 && modified) text << " *";
        auto nameArea = parts.name;
        if (idx >= 0)
            glow (g, presets.get (idx).category.toUpperCase(), nameArea.removeFromLeft (h * 2.4f), amber.withAlpha (0.8f), h * 0.36f);
        glow (g, text, nameArea, idx >= 0 ? cyan : dim, h * 0.5f, juce::Justification::centredLeft);
        glow (g, juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xbe")), parts.arrow, hover == Part::name ? cyan : dim, h * 0.5f);

        g.setColour (cyan.withAlpha (0.18f));
        g.fillRect (parts.save.getX() - h * 0.25f, parts.save.getY() + h * 0.2f, 1.0f, parts.save.getHeight() - h * 0.4f);
        glow (g, "SAVE", parts.save, hover == Part::save ? amber : amber.withAlpha (0.6f), h * 0.4f);
    }

    void mouseMove (const juce::MouseEvent& e) override { setHover (partAt (e.position)); }
    void mouseExit (const juce::MouseEvent&) override   { setHover (Part::none); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        switch (partAt (e.position))
        {
            case Part::prev: presets.step (-1); break;
            case Part::next: presets.step (1);  break;
            case Part::name: showMenu();        break;
            case Part::save: askSave();         break;
            case Part::none: break;
        }
        refresh();
    }

    void refresh() { modified = presets.isModified(); repaint(); }

private:
    enum class Part { none, prev, name, next, save };
    struct Parts { juce::Rectangle<float> prev, name, arrow, next, save; };

    Parts layoutParts() const
    {
        auto b = getLocalBounds().toFloat();
        const float h = b.getHeight();
        Parts p;
        p.save = b.removeFromRight (h * 2.2f);
        b.removeFromRight (h * 0.3f);
        p.next = b.removeFromRight (h * 1.1f);
        p.prev = b.removeFromLeft (h * 1.1f);
        p.arrow = b.removeFromRight (h * 0.9f);
        p.name = b;
        return p;
    }

    Part partAt (juce::Point<float> pt) const
    {
        const auto p = layoutParts();
        if (p.prev.contains (pt)) return Part::prev;
        if (p.next.contains (pt)) return Part::next;
        if (p.save.contains (pt)) return Part::save;
        if (p.name.contains (pt) || p.arrow.contains (pt)) return Part::name;
        return Part::none;
    }

    void setHover (Part p) { if (p != hover) { hover = p; repaint(); } }

    void timerCallback() override
    {
        const bool m = presets.isModified();
        const int i = presets.currentIndex();
        if (m != modified || i != shownIndex) { modified = m; shownIndex = i; repaint(); }
    }

    void showMenu()
    {
        presets.rescanUserPresets();   // file aggiunti o tolti a mano nella cartella
        const int current = presets.currentIndex();
        juce::PopupMenu menu;
        juce::String lastCategory;
        for (int i = 0; i < presets.numFactory(); ++i)
        {
            const auto& p = presets.get (i);
            if (p.category != lastCategory) { menu.addSectionHeader (p.category.toUpperCase()); lastCategory = p.category; }
            menu.addItem (i + 1, p.name, true, i == current);
        }
        menu.addSectionHeader ("USER");
        if (presets.size() == presets.numFactory())
            menu.addItem (-1, "(no user presets yet)", false);
        for (int i = presets.numFactory(); i < presets.size(); ++i)
            menu.addItem (i + 1, presets.get (i).name, true, i == current);

        menu.addSeparator();
        menu.addItem (saveId, "Save As...");
        const bool userCurrent = current >= presets.numFactory();
        menu.addItem (deleteId, userCurrent ? "Delete \"" + presets.get (current).name + "\"" : juce::String ("Delete"), userCurrent);
        menu.addItem (folderId, "Open Preset Folder");

        juce::Component::SafePointer<PresetBar> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth() / 2),
                            [safe] (int r) { if (safe != nullptr) safe->menuChosen (r); });
    }

    void menuChosen (int r)
    {
        if (r == saveId)        askSave();
        else if (r == deleteId) askDelete();
        else if (r == folderId)
        {
            const auto dir = PresetManager::userFolder();
            dir.createDirectory();
            dir.startAsProcess();
        }
        else if (r > 0) presets.load (r - 1);
        refresh();
    }

    void askSave()
    {
        const int idx = presets.currentIndex();
        const auto suggested = idx >= presets.numFactory() ? presets.get (idx).name
                             : idx >= 0 ? presets.get (idx).name + " (copy)" : juce::String ("My Preset");
        auto* w = new juce::AlertWindow ("Save Preset", "Name of the new preset:", juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", suggested);
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<PresetBar> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            const auto name = w->getTextEditorContents ("name").trim();   // la finestra si cancella dopo il callback
            if (safe != nullptr && r == 1 && name.isNotEmpty()) safe->save (name);
        }), true);
    }

    void save (const juce::String& name)
    {
        auto write = [this, name]
        {
            juce::String err;
            if (! presets.saveUser (name, err))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save Preset", err, "OK", this);
            refresh();
        };
        if (! presets.userPresetExists (name)) { write(); return; }
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Save Preset",
                                            "A preset called \"" + name + "\" already exists. Replace it?",
                                            "Replace", "Cancel", this,
                                            juce::ModalCallbackFunction::create ([write] (int r) { if (r == 1) write(); }));
    }

    void askDelete()
    {
        const int idx = presets.currentIndex();
        if (idx < presets.numFactory()) return;
        juce::Component::SafePointer<PresetBar> safe (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Delete Preset",
                                            "Delete \"" + presets.get (idx).name + "\"? This cannot be undone.",
                                            "Delete", "Cancel", this,
                                            juce::ModalCallbackFunction::create ([safe, idx] (int r)
                                            {
                                                if (safe == nullptr || r != 1) return;
                                                safe->presets.deleteUser (idx);
                                                safe->refresh();
                                            }));
    }

    static void glow (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> r, juce::Colour c, float size,
                      juce::Justification j = juce::Justification::centred)
    {
        g.setFont (juce::FontOptions (size, juce::Font::bold));
        g.setColour (c.withAlpha (c.getFloatAlpha() * 0.25f));
        for (auto d : { juce::Point<float> (-0.6f, 0), juce::Point<float> (0.6f, 0), juce::Point<float> (0, -0.6f), juce::Point<float> (0, 0.6f) })
            g.drawText (t, r.translated (d.x, d.y), j, true);
        g.setColour (c);
        g.drawText (t, r, j, true);
    }

    static constexpr int saveId = 100001, deleteId = 100002, folderId = 100003;
    const juce::Colour cyan { 0xff5ff2e6 }, amber { 0xffffb347 };   // come il display

    PresetManager& presets;
    Part hover = Part::none;
    bool modified = false;
    int shownIndex = -2;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBar)
};
