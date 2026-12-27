// Ponte Mikro MK2 -> porta MIDI "Mikro MK2 Bridge".
// Un thread legge l'USB (hidapi), suona le note, accende LED e display; la porta MIDI in ingresso
// riceve dal DAW le note e i CC che accendono pad e pulsanti.
// macOS e Linux: l'app crea da sé una porta virtuale con quel nome, nei due versi.
// Windows: le porte virtuali non si possono creare, si aprono due porte loopMIDI già esistenti, una per
// verso (una sola rimanderebbe indietro all'app tutto quello che manda).
#pragma once

#include "DisplayRenderer.h"
#include "PadEngine.h"
#include "Arp.h"
#include "Moods.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <functional>

struct hid_device_;

class Bridge final : private juce::Thread, private juce::MidiInputCallback
{
public:
    static constexpr const char* kPortName = "Mikro MK2 Bridge";             // app -> DAW
   #if JUCE_WINDOWS
    static constexpr const char* kReturnPortName = "Mikro MK2 Bridge Luci";  // DAW -> app
   #else
    static constexpr const char* kReturnPortName = kPortName;
   #endif

    using Mode = mikro::Mode;
    static constexpr int kNumModes = mikro::kNumModes;
    enum class Status { Searching, Connected, Busy };

    // Impostazioni: scritte dalla UI, lette dal thread USB
    struct Settings
    {
        std::atomic<int> mode { int (Mode::Drums) };
        // Nota base di ogni modo: C1 batteria (C1 ... D#2, mappa GM), C2 808 e accordi, C3 melodia
        std::atomic<int> base[kNumModes] { { 36 }, { 48 }, { 60 }, { 48 } };
        std::atomic<int> mood { 0 };        // mikro::kMoods: vale per 808, melodia e accordi insieme
        std::atomic<int> transpose { 0 };   // semitoni sopra o sotto la tonalità dell'atmosfera
        std::atomic<int> curve { int (mikro::VelocityCurve::Linear) };
        std::atomic<bool> fixedVelocity { false };   // tutte le note alla stessa forza (tasto CONTROL)
        std::atomic<int> fixedLevel { 100 };
        std::atomic<int> threshold { 250 };
        std::atomic<int> crosstalk { 35 };  // anti-fantasma: % della pressione del pad più premuto (0 = spento)
        // effetto dell'encoder (mikro::kKnobFx), si cambia con GROUP; ogni modo ricorda il suo
        std::atomic<int> knobFx[kNumModes] { { 4 }, { 1 }, { 1 }, { 1 } };
        std::atomic<bool> arp[kNumModes] {};// arpeggiatore, acceso modo per modo (batteria e 808: ripete il pad)
        std::atomic<int> arpPattern { 0 }, arpRate { 3 }, arpOctaves { 1 }, arpGate { 60 };
        std::atomic<bool> arpLatch { false };
        std::atomic<int> arpBpm { 120 };    // se il DAW non dice il tempo
        std::atomic<int> ledLevel { 50 };   // luminosità delle luci in %: meno corrente dall'USB
        std::atomic<bool> flippedPads { false };
    };

    // Specchio per la UI (pad fisici 0..15)
    struct Mirror
    {
        std::atomic<int> pressure[mikro::kNumPads] {};
        std::atomic<int> velocity[mikro::kNumPads] {};   // >0 mentre il pad suona
        std::atomic<int> feedback[mikro::kNumPads] {};   // velocity ricevuta dal DAW
        std::atomic<int> lastNote { -1 }, lastVelocity { 0 };
        std::atomic<int> lastPad { -1 };   // per mostrare l'ultimo accordo
        // effetti che lo strumento del modo ha davvero, detti dallo script di FL (senza script: tutti)
        std::atomic<uint32_t> knobAvailable[kNumModes] { { mikro::kAllKnobFx }, { mikro::kAllKnobFx }, { mikro::kAllKnobFx }, { mikro::kAllKnobFx } };
        std::atomic<int> knobValue { 0 };  // valore dell'effetto della manopola, 0..127
        std::atomic<double> knobTouchedMs { -1.0e9 };   // il display mostra l'effetto per un po'
        std::atomic<double> velocityTouchedMs { -1.0e9 };   // lo stesso per CONTROL
        std::atomic<double> clockBpm { 0.0 };           // tempo dal clock MIDI del DAW (0 = nessuno)
        std::atomic<double> scriptBpm { 0.0 };          // tempo detto dallo script di FL (0 = nessuno)
        std::atomic<int> status { int (Status::Searching) };
    };

    // live = false: niente USB, thread e porte MIDI (per i test)
    explicit Bridge (bool live = true);
    ~Bridge() override;

    Settings settings;
    Mirror mirror;

    // Apre le porte che mancano e chiude quelle sparite. Dal thread della finestra, ogni paio di secondi.
    void refreshPorts();
    bool hasOutput() const noexcept { return outputOpen.load(); }   // app -> DAW
    bool hasInput() const noexcept  { return inputOpen.load(); }    // DAW -> app: luci e tempo

    // Windows: la porta c'è e si apre, ma quello che si manda non arriva (servizio MIDI di Windows bloccato)
    bool outputDead() const noexcept { return outputProbe.dead(); }
    bool inputDead() const noexcept  { return inputProbe.dead(); }

    // In FL l'Output è sulla porta dei tasti: luci e tempo tornano a FL invece di arrivare qui
    bool lightsMisrouted() const noexcept { return misrouted.load(); }

    int mode() const noexcept { return juce::jlimit (0, kNumModes - 1, settings.mode.load()); }
    bool arpOn() const noexcept { return settings.arp[mode()].load(); }
    int knobFx() const noexcept { return juce::jlimit (0, mikro::kNumKnobFx - 1, settings.knobFx[mode()].load()); }
    int noteForPad (int physicalPad) const noexcept;               // in Accordi: la fondamentale
    bool chordMode() const noexcept   { return mode() == int (Mode::Chords); }
    juce::String chordLabel (int physicalPad) const;               // "Am"
    static juce::String noteName (int note);

    // Tasti che il ponte usa da sé (non mandati al DAW): elenco per la legenda
    static constexpr int kFirstButtonCc = 20, kFirstShiftButtonCc = 70, kFirstShiftPadCc = 102;
    static constexpr int kEncoderCc = 14, kShiftEncoderCc = 15;
    static constexpr int kPadChannel = 1, kCtrlChannel = 16;
    // Dialogo con lo script FL: modo attuale (dallo script: "dimmelo"), tempo in decimi di BPM su due CC
    static constexpr int kModeCc = 117, kTempoHighCc = 118, kTempoLowCc = 119;
    // Lo script FL parla solo sul canale 15 (luci e tempo con gli stessi CC): così non si confonde mai coi tasti.
    // Sul 16 le luci si accettano lo stesso, da altri DAW. Effetti del canale attivo: CC = effetto + valore / valore iniziale / c'è o no
    static constexpr int kKnobInfoChannel = 15, kKnobInfoInitial = 32, kKnobInfoAvailable = 64, kKnobInfoDone = 96,
                         kKnobInfoMode = 97;   // di quale modo si parla: apre il racconto
    static int ccForButton (int buttonIndex, bool shift) noexcept;   // -1 = tasto locale

    static constexpr int kNumKeyPads = 12;   // NAV tenuto: pad 1..12 = tonica da C a B

    // Per i test: tutto quello che verrebbe mandato al DAW, e report USB finti in ingresso
    std::function<void (const juce::MidiMessage&)> onSend;
    void testReport (const std::vector<uint8_t>& r) { handleReport (r.data(), int (r.size())); }
    void testIncoming (const juce::MidiMessage& m)  { handleIncomingMidiMessage (nullptr, m); }
    void testOutputEcho (const juce::MidiMessage& m) { outputEcho.handleIncomingMidiMessage (nullptr, m); }
    void testTick (double nowMs)                    { syncState(); tickArp (nowMs); updateDisplay(); }

    // Ultimo frame del display (anche senza Mikro collegata): per lo specchio nella finestra
    void copyDisplay (mikro::Display& out) const;

private:
    void run() override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;

    bool openDevice();
    void closeDevice();
    void handleReport (const uint8_t* data, int len);
    void handleButtons (const mikro::ButtonState& now);
    void handlePad (int pad, int pressure, int othersMax, double nowMs);
    void noteOn (int note, int velocity);   // passa dall'arpeggiatore se acceso
    void noteOff (int note);
    void turnKnob (int delta, bool fine);
    void resetKnob();
    void sendKnob (int fx);
    void tickArp (double nowMs);
    double currentBpm (double nowMs) const noexcept;
    void syncState();
    int currentKnobValue (int fx) const noexcept;
    void localPadFunction (int pad);
    void shiftBase (int delta);
    void releaseAllNotes();
    void send (const juce::MidiMessage& m);
    void refreshOutputs (bool force);
    mikro::LedState computeLeds();
    mikro::DisplayState displayState() const noexcept;
    void updateDisplay();
    int octaveStep() const noexcept;

    // Prova di una porta loopMIDI: un messaggio mandato lì deve tornare indietro. Una prova ogni refreshPorts,
    // morta dopo due prove di fila senza risposta. Lo script FL scarta il messaggio, che non suona niente
    struct Probe
    {
        std::atomic<bool> echoed { false };
        std::atomic<int> missed { 0 };
        bool waiting = false;

        bool dead() const noexcept { return missed.load() >= 2; }
        void check() noexcept      { if (waiting) missed = echoed.exchange (false) ? 0 : missed.load() + 1; }
        void reset() noexcept      { waiting = false; echoed = false; }   // missed resta: finché non torna qualcosa è morta
    };
    struct EchoListener final : juce::MidiInputCallback
    {
        explicit EchoListener (Bridge& b) : bridge (b) {}
        void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override
        {
            if (isProbe (m))
                bridge.outputProbe.echoed = true;
            else if (isFromScript (m))
                bridge.misrouted = true;
        }
        Bridge& bridge;
    };
    static constexpr int kProbeCc = 98;   // canale 15, come il racconto degli effetti
    static bool isFromScript (const juce::MidiMessage& m) noexcept { return m.isController() && m.getChannel() == kKnobInfoChannel; }
    static bool isProbe (const juce::MidiMessage& m) noexcept      { return isFromScript (m) && m.getControllerNumber() == kProbeCc; }
    void probePorts();
    Probe outputProbe, inputProbe;
    EchoListener outputEcho { *this };
    std::atomic<bool> misrouted { false };
    std::unique_ptr<juce::MidiInput> outputProbeIn;    // ascolta la porta su cui l'app suona
    std::unique_ptr<juce::MidiOutput> inputProbeOut;   // scrive sulla porta da cui l'app ascolta

    const bool live;
    juce::CriticalSection outputLock;     // refreshPorts (finestra) contro send (thread USB)
    juce::String outputId, inputId;
    std::atomic<bool> outputOpen { false }, inputOpen { false }, modeRequested { false };
    std::unique_ptr<juce::MidiOutput> midiOut;
    std::unique_ptr<juce::MidiInput> midiIn;

    hid_device_* dev = nullptr;
    mikro::ButtonState buttons;
    bool haveButtons = false;
    mikro::PadEngine pads[mikro::kNumPads];
    int sentNote[mikro::kNumPads];        // nota mandata da ogni pad (per il NoteOff giusto)
    int sentChord[mikro::kNumPads][2];    // modo Accordi: le altre note dell'accordo (-1 = nessuna)
    mikro::Arpeggiator arp;
    // Quanti pad tengono ogni nota: due accordi con note in comune non si spengono a vicenda
    uint8_t noteRefs[128] {};
    void handleKnobInfo (int cc, int value);
    std::atomic<int> knobValues[kNumModes][mikro::kNumKnobFx] {}, knobInitial[kNumModes][mikro::kNumKnobFx] {};   // ogni modo suona uno strumento diverso: valori suoi
    // Modo e arpeggiatore in uso nel thread USB: se la finestra o un tasto li cambiano, syncState stacca
    // prima le note rimaste (altrimenti resterebbero appese)
    int activeMode = 0;
    bool activeArp = false;
    std::atomic<bool> arpRestart { false };
    double lastClockMs = -1.0, clockInterval = 0.0;   // thread MIDI
    int clockCount = 0, tempoHigh = 0, knobInfoMode = 0;
    std::atomic<double> beatMs { -1.0 };              // ultimo movimento (1/4) del clock
    std::atomic<double> clockSeenMs { -1.0e9 };
    bool shiftPadDown[mikro::kNumPads] {};
    std::array<int, mikro::kNumPads> rawPressure {};

    std::atomic<uint8_t> noteFeedback[128] {};   // dal DAW, canale pad
    std::atomic<bool> buttonFeedback[128] {};    // dal DAW, canale controlli, indice = CC

    mikro::LedState lastLeds {};
    mikro::DisplayRenderer renderer;
    mikro::DisplayState shownState;
    mikro::Display frame, lastDisplay, preview;   // frame = disegnato, lastDisplay = inviato alla Mikro
    mutable juce::SpinLock previewLock;
    double lastLedWrite = 0, lastDisplayRender = 0, lastOpenAttempt = -1.0e9;
    // Contro il loop di riavvii: dopo l'apertura la Mikro si sta ancora avviando e una scrittura
    // subito la manda in crash; se si scollega appena aperta, si aspetta sempre di più a riaprirla
    double openedAt = -1.0e9, reopenDelayMs = 1000.0;
    bool settled = false;
    bool write (const std::vector<uint8_t>& report);
    double splashStart = 0;                       // animazione della barca all'avvio e a ogni collegamento
    bool displayValid = false, frameValid = false, frameIsSplash = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Bridge)
};
