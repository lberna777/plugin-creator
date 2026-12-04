#pragma once
#include <JuceHeader.h>
#include "Params.h"

// Preset del C-60: SOLO il suono. Un preset non tocca mai il nastro registrato, i punti di punch,
// il contagiri né i comandi della piastra (REC, MONITOR, AUTO PUNCH, REC MUTE, FADE, PITCH, BYPASS).
//
// - Fabbrica: source/presets/factory_presets.xml in BinaryData (sola lettura).
// - Utente:   un file .c60preset (XML) per preset nella cartella di userFolder().
// - Il nome del preset corrente sta nello stato del plugin (proprietà "preset" dell'APVTS),
//   così il progetto del DAW lo ricorda.
// - Un parametro che manca nel file prende il suo valore di default: i preset restano validi
//   se in futuro si aggiungono parametri.
//
// Tutte le funzioni vanno chiamate dal thread dei messaggi.
class PresetManager
{
public:
    struct Preset
    {
        juce::String name, category;
        bool factory = true;
        juce::File file;                         // solo utente
        std::map<juce::String, float> values;    // id → valore "plain" (dB, %, indice della scelta)
    };

    static constexpr const char* fileExtension = ".c60preset";
    static constexpr const char* stateProperty = "preset";
    static constexpr int formatVersion = 1;

    // Parametri che fanno parte di un preset (ID congelati, vedi Params.h).
    static const juce::StringArray& soundParams()
    {
        static const juce::StringArray ids { ParamID::input, ParamID::tape, ParamID::speed, ParamID::bias,
                                             ParamID::wow, ParamID::flutter, ParamID::hiss, ParamID::age,
                                             ParamID::output, ParamID::autoGain, ParamID::mix, ParamID::nr,
                                             ParamID::dynBias, ParamID::azimuth, ParamID::autoAz };
        return ids;
    }

    PresetManager (juce::AudioProcessorValueTreeState& s, const char* factoryXml, int factoryXmlSize)
        : apvts (s)
    {
        if (auto xml = juce::parseXML (juce::String::fromUTF8 (factoryXml, factoryXmlSize)))
            for (auto* e : xml->getChildWithTagNameIterator ("C60Preset"))
                factory.push_back (fromXml (*e, true, {}));
        rescanUserPresets();
        // istanza nuova: i parametri sono ai default, cioè il primo preset di fabbrica ("Default")
        if (! apvts.state.hasProperty (stateProperty) && ! factory.empty())
            apvts.state.setProperty (stateProperty, factory.front().name, nullptr);
    }

    //==========================================================================
    // Cartella dei preset utente:
    //   macOS   ~/Library/Audio/Presets/<produttore>/C-60
    //   Windows %APPDATA%\<produttore>\C-60\Presets
    //   Linux   ~/.config/<produttore>/C-60/Presets
    static juce::File userFolder()
    {
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        return base.getChildFile ("Audio/Presets").getChildFile (JucePlugin_Manufacturer).getChildFile (JucePlugin_Name);
       #else
        return base.getChildFile (JucePlugin_Manufacturer).getChildFile (JucePlugin_Name).getChildFile ("Presets");
       #endif
    }

    void rescanUserPresets()
    {
        user.clear();
        for (const auto& f : userFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileExtension))
            if (auto xml = juce::parseXML (f))
                if (xml->hasTagName ("C60Preset"))
                    user.push_back (fromXml (*xml, false, f));
        std::sort (user.begin(), user.end(), [] (const Preset& a, const Preset& b)
                   { return a.name.compareNatural (b.name, false) < 0; });
        needsResolve = true;   // gli indici sono cambiati
    }

    //==========================================================================
    // Elenco unico: prima i preset di fabbrica (nell'ordine del file), poi quelli dell'utente.
    int size() const               { return (int) (factory.size() + user.size()); }
    int numFactory() const         { return (int) factory.size(); }
    const Preset& get (int i) const { return i < numFactory() ? factory[(size_t) i] : user[(size_t) (i - numFactory())]; }

    // Indice del preset corrente, -1 se nessuno (stato iniziale o preset non più presente).
    int currentIndex()
    {
        const auto name = currentName();
        if (needsResolve || name != resolved)
        {
            needsResolve = false;
            resolved = name;
            resolvedIndex = -1;
            for (int i = size(); --i >= 0;)              // a parità di nome vince il preset utente
                if (get (i).name == name) { resolvedIndex = i; break; }
        }
        return resolvedIndex;
    }

    juce::String currentName() const { return apvts.state.getProperty (stateProperty).toString(); }

    // true se i parametri del suono non coincidono più con il preset caricato.
    bool isModified()
    {
        const int i = currentIndex();
        if (i < 0) return false;
        const auto& p = get (i);
        for (const auto& id : soundParams())
            if (auto* prm = apvts.getParameter (id))
            {
                const float now = prm->convertFrom0to1 (prm->getValue());
                if (std::abs (now - valueOf (p, id)) > tolerance (*prm)) return true;
            }
        return false;
    }

    //==========================================================================
    bool load (int index)
    {
        if (index < 0 || index >= size()) return false;
        const auto& p = get (index);
        for (const auto& id : soundParams())
            if (auto* prm = apvts.getParameter (id))
            {
                const float v = prm->convertTo0to1 (valueOf (p, id));
                if (std::abs (v - prm->getValue()) < 1.0e-6f) continue;
                prm->beginChangeGesture();
                prm->setValueNotifyingHost (v);
                prm->endChangeGesture();
            }
        apvts.state.setProperty (stateProperty, p.name, nullptr);
        return true;
    }

    // Avanti/indietro nell'elenco, con giro dall'ultimo al primo.
    bool step (int delta)
    {
        if (size() == 0) return false;
        const int i = currentIndex();
        const int from = i < 0 ? (delta > 0 ? -1 : 0) : i;
        return load (((from + delta) % size() + size()) % size());
    }

    // Salva i parametri attuali come preset utente (sovrascrive se il nome esiste già).
    bool saveUser (const juce::String& rawName, juce::String& error)
    {
        const auto name = rawName.trim();
        if (name.isEmpty()) { error = "Enter a name for the preset."; return false; }
        const auto dir = userFolder();
        if (! dir.createDirectory()) { error = "Cannot create the preset folder:\n" + dir.getFullPathName(); return false; }

        juce::XmlElement xml ("C60Preset");
        xml.setAttribute ("version", formatVersion);
        xml.setAttribute ("name", name);
        xml.setAttribute ("category", "User");
        xml.setAttribute ("plugin", juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString);
        for (const auto& id : soundParams())
            if (auto* prm = apvts.getParameter (id))
            {
                auto* e = xml.createNewChildElement ("Param");
                e->setAttribute ("id", id);
                e->setAttribute ("value", (double) prm->convertFrom0to1 (prm->getValue()));
            }

        const auto file = fileFor (name);
        if (! xml.writeTo (file)) { error = "Cannot write " + file.getFullPathName(); return false; }
        apvts.state.setProperty (stateProperty, name, nullptr);
        rescanUserPresets();
        return true;
    }

    bool userPresetExists (const juce::String& name) const { return fileFor (name.trim()).existsAsFile(); }

    bool deleteUser (int index)
    {
        if (index < numFactory() || index >= size()) return false;
        if (! get (index).file.deleteFile()) return false;
        if (currentIndex() == index) apvts.state.removeProperty (stateProperty, nullptr);
        rescanUserPresets();
        return true;
    }

private:
    static Preset fromXml (const juce::XmlElement& e, bool isFactory, const juce::File& f)
    {
        Preset p;
        p.name = e.getStringAttribute ("name", f.getFileNameWithoutExtension());
        p.category = e.getStringAttribute ("category", isFactory ? "Factory" : "User");
        p.factory = isFactory;
        p.file = f;
        for (auto* c : e.getChildWithTagNameIterator ("Param"))
            p.values[c->getStringAttribute ("id")] = (float) c->getDoubleAttribute ("value");
        return p;
    }

    float valueOf (const Preset& p, const juce::String& id) const
    {
        auto* prm = apvts.getParameter (id);
        if (auto it = p.values.find (id); it != p.values.end())
            return prm->convertFrom0to1 (prm->convertTo0to1 (it->second));   // limitato al range e al passo
        return prm->convertFrom0to1 (prm->getDefaultValue());
    }

    static float tolerance (const juce::RangedAudioParameter& prm)
    {
        const auto& r = prm.getNormalisableRange();
        return juce::jmax (1.0e-4f, r.interval * 0.5f);
    }

    static juce::File fileFor (const juce::String& name)
    {
        return userFolder().getChildFile (juce::File::createLegalFileName (name) + fileExtension);
    }

    juce::AudioProcessorValueTreeState& apvts;
    std::vector<Preset> factory, user;
    juce::String resolved;
    bool needsResolve = true;
    int resolvedIndex = -1;
};
