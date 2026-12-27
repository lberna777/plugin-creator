// Test del ponte intero senza hardware: entrano i report USB della Mikro, si controlla il MIDI che esce.
#include "Bridge.h"

#include <cstdio>

using namespace mikro;

static int failures = 0;
#define CHECK(cond) do { if (! (cond)) { std::printf ("FALLITO %s:%d  %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

struct Rig
{
    Bridge bridge { false };
    std::vector<juce::MidiMessage> sent;
    uint32_t bits = 0;
    uint8_t encoder = 0;

    Rig()
    {
        bridge.onSend = [this] (const juce::MidiMessage& m) { sent.push_back (m); };
        sendButtons();   // il primo report fissa solo il punto di partenza
        sent.clear();
    }
    void sendButtons()
    {
        bridge.testReport ({ kReportButtons, uint8_t (bits), uint8_t (bits >> 8), uint8_t (bits >> 16), uint8_t (bits >> 24), encoder });
        bridge.testTick (0.0);
    }
    void press (ButtonId b, bool down) { bits = down ? bits | (1u << b) : bits & ~(1u << b); sendButtons(); }
    void click (ButtonId b)            { press (b, true); press (b, false); }
    void turn (int steps)              { encoder = uint8_t ((encoder + steps) & 15); sendButtons(); }
    // Pressioni per pad fisico (0 = pad 1), ripetute finché il pad reagisce
    void pads (std::initializer_list<int> held)
    {
        std::vector<uint8_t> r (65, 0);
        r[0] = kReportPads;
        for (int i = 0; i < kNumPads; ++i)
        {
            const bool on = std::find (held.begin(), held.end(), physicalPad (i)) != held.end();
            const int p = on ? 2000 : 0;
            r[size_t (1 + 2 * i)] = uint8_t (p & 0xFF);
            r[size_t (2 + 2 * i)] = uint8_t (i << 4 | p >> 8);
        }
        for (int k = 0; k < 4; ++k)
            bridge.testReport (r);
    }
    int count (bool on) const
    {
        int n = 0;
        for (const auto& m : sent)
            n += (on ? m.isNoteOn() : m.isNoteOff()) ? 1 : 0;
        return n;
    }
    // Ogni nota accesa è stata spenta
    bool allReleased() const
    {
        std::array<bool, 128> on {};
        for (const auto& m : sent)
            if (m.isNoteOnOrOff())
                on[size_t (m.getNoteNumber())] = m.isNoteOn();
        return std::find (on.begin(), on.end(), true) == on.end();
    }
};

// Ogni effetto, scelto con GROUP e girato con la manopola: al DAW arriva il messaggio giusto, sul canale 1
static void testKnobEffects()
{
    Rig r;
    r.bridge.settings.knobFx[0] = 0;
    r.bridge.settings.arp[0] = true;   // così il giro comprende anche la velocità dell'arpeggiatore
    r.turn (1);
    CHECK (r.sent.back().isController() && r.sent.back().getChannel() == 16 && r.sent.back().getControllerNumber() == 14
           && r.sent.back().getControllerValue() == 65);

    for (int fx = 1; fx < kNumKnobFx; ++fx)
    {
        r.click (Group);
        CHECK (r.bridge.knobFx() == fx);
        const auto& k = kKnobFx[fx];
        const int direction = k.initial > 64 ? -1 : 1;
        r.sent.clear();
        r.turn (direction);

        if (k.cc == kKnobFxArpRate)
        {
            CHECK (r.sent.empty() && r.bridge.settings.arpRate.load() == k.initial + 1);
            r.click (EncoderPush);
            CHECK (r.bridge.settings.arpRate.load() == k.initial);
            continue;
        }
        CHECK (r.sent.size() == 1 && r.sent[0].getChannel() == 1);
        const int want = k.initial + 3 * direction;
        if (k.cc == kKnobFxPitchBend)
            CHECK (r.sent[0].isPitchWheel() && r.sent[0].getPitchWheelValue() > 8192);
        else
            CHECK (r.sent[0].isController() && r.sent[0].getControllerNumber() == k.cc && r.sent[0].getControllerValue() == want);

        r.press (Shift, true);   // SHIFT: regolazione fine, uno alla volta
        r.sent.clear();
        r.turn (direction);
        r.press (Shift, false);
        if (k.cc >= 0)
            CHECK (r.sent.size() == 1 && r.sent[0].getControllerValue() == want + direction);

        r.sent.clear();
        r.click (EncoderPush);   // premuta: torna al valore iniziale
        CHECK (r.sent.size() == 1);
        if (k.cc == kKnobFxPitchBend)
            CHECK (r.sent[0].getPitchWheelValue() == 8192);
        else
            CHECK (r.sent[0].getControllerValue() == k.initial);
    }
}

// Lo script FL dice cosa ha lo strumento: GROUP salta il resto, la manopola parte dal valore del suono
static void testKnobInfo()
{
    Rig r;
    auto info = [&r] (int cc, int value) { r.bridge.testIncoming (juce::MidiMessage::controllerEvent (15, cc, value)); };
    r.bridge.settings.mode = int (Mode::Melody);
    r.bridge.testTick (0.0);
    info (Bridge::kKnobInfoMode, int (Mode::Melody));
    for (int fx = 1; fx <= 10; ++fx)
        info (64 + fx, fx == 2 || fx == 4 || fx == 7 ? 127 : 0);   // risonanza, volume, riverbero
    info (32 + 2, 64);
    info (2, 80);
    info (Bridge::kKnobInfoDone, 127);
    CHECK (r.bridge.knobFx() == 2);           // il filtro non c'è: primo effetto disponibile
    r.sent.clear();
    r.turn (1);
    CHECK (r.sent.size() == 1 && r.sent[0].getControllerNumber() == 71 && r.sent[0].getControllerValue() == 83);
    r.click (EncoderPush);
    CHECK (r.sent.back().getControllerValue() == 64);
    std::vector<int> visited;
    for (int i = 0; i < 5; ++i)
    {
        r.click (Group);
        visited.push_back (r.bridge.knobFx());
    }
    CHECK ((visited == std::vector<int> { 4, 7, 11, 0, 2 }));
    r.click (PadMode);                        // gli altri modi non ne risentono, neanche se la risposta arriva tardi
    info (Bridge::kKnobInfoMode, int (Mode::Melody));
    info (64 + 1, 0);
    info (Bridge::kKnobInfoDone, 127);
    CHECK (r.bridge.knobFx() == 1 && r.bridge.mirror.knobAvailable[3].load() == kAllKnobFx);
}

static void testModes()
{
    Rig r;
    static const int wantNotes[kNumModes] { 1, 1, 1, 3 };
    for (int mode = 0; mode < kNumModes; ++mode)
    {
        CHECK (r.bridge.mode() == mode);
        r.sent.clear();
        r.pads ({ 0 });
        CHECK (r.count (true) == wantNotes[mode]);
        r.click (PadMode);   // si cambia modo tenendo il pad: niente note appese, e lo script lo sa
        CHECK (r.count (false) >= wantNotes[mode]);
        const int next = (mode + 1) % kNumModes;
        CHECK (std::any_of (r.sent.begin(), r.sent.end(), [&] (const auto& m)
               { return m.isController() && m.getChannel() == 16 && m.getControllerNumber() == Bridge::kModeCc && m.getControllerValue() == next; }));
        r.pads ({});
        CHECK (r.allReleased());
        juce::Thread::sleep (40);   // oltre il blocco contro i doppi colpi
    }
    r.press (Shift, true); r.click (PadMode); r.press (Shift, false);
    CHECK (r.bridge.chordMode());

    r.sent.clear();   // lo script FL chiede il modo
    r.bridge.testIncoming (juce::MidiMessage::controllerEvent (16, Bridge::kModeCc, 127));
    r.bridge.testTick (0.0);
    CHECK (r.sent.size() == 1 && r.sent[0].getControllerValue() == int (Mode::Chords));

    r.click (NavRight);
    CHECK (r.bridge.settings.mood.load() == 1);
    r.click (NavLeft); r.click (NavLeft);
    CHECK (r.bridge.settings.mood.load() == kNumMoods - 1);
    const int before = r.bridge.noteForPad (0);
    r.click (StepRight);
    CHECK (r.bridge.noteForPad (0) == before + 12);
}

// NAV tenuto: i pad 1-12 scelgono la tonica senza suonare, 13-16 non fanno niente, NAV non manda CC
static void testKeyPads()
{
    Rig r;
    r.bridge.settings.mode = int (Mode::Melody);
    r.bridge.settings.mood = 2;   // Triste: A minore
    r.bridge.testTick (0.0);
    auto root = [&r] { return moodRoot (r.bridge.settings.mood.load(), r.bridge.settings.transpose.load()); };

    r.pads ({ 0 });               // un pad già suonato prima di NAV si chiude con la sua nota
    r.press (Nav, true);
    r.pads ({});
    CHECK (r.count (true) == 1 && r.allReleased());
    juce::Thread::sleep (40);

    r.sent.clear();
    for (int pad = 0; pad < kNumPads; ++pad)
    {
        const int before = root();
        r.pads ({ pad });
        r.pads ({});
        CHECK (root() == (pad < 12 ? pad : before));
    }
    r.press (Nav, false);
    CHECK (r.sent.empty());
    juce::Thread::sleep (40);

    r.press (Nav, true);
    r.pads ({ 6 });               // F#, e NAV lasciato prima del pad: niente note
    r.press (Nav, false);
    r.pads ({});
    CHECK (root() == 6 && r.sent.empty());
    juce::Thread::sleep (40);
    r.pads ({ 0 });               // poi si suona nella tonalità nuova
    CHECK (r.count (true) == 1 && scales::mod (r.sent.back().getNoteNumber(), 12) == 6);
    r.pads ({});
    CHECK (r.allReleased());
    r.click (NavRight);           // un'altra atmosfera riparte dalla sua tonalità, come prima
    CHECK (r.bridge.settings.transpose.load() == 0);
}

// Lo script parla sul canale 15: luci e tempo valgono, e se finiscono sulla porta dei tasti l'app lo dice
static void testScriptChannel()
{
    Rig r;
    auto cc = [] (int number, int value) { return juce::MidiMessage::controllerEvent (15, number, value); };
    r.bridge.testIncoming (cc (Bridge::kTempoHighCc, 1500 >> 7));
    r.bridge.testIncoming (cc (Bridge::kTempoLowCc, 1500 & 127));
    CHECK (std::abs (r.bridge.mirror.scriptBpm.load() - 150.0) < 0.01);
    r.bridge.testTick (0.0);
    r.sent.clear();
    r.bridge.testIncoming (cc (Bridge::kModeCc, 127));
    r.bridge.testTick (0.0);
    CHECK (r.sent.size() == 1);

    r.bridge.testOutputEcho (cc (98, 0));      // la prova della porta, nostra
    CHECK (! r.bridge.lightsMisrouted());
    r.bridge.testOutputEcho (juce::MidiMessage::controllerEvent (16, 21, 127));   // un tasto, nostro
    CHECK (! r.bridge.lightsMisrouted());
    r.bridge.testOutputEcho (cc (21, 127));    // la luce di REC sulla porta dei tasti
    CHECK (r.bridge.lightsMisrouted());
    r.bridge.testIncoming (cc (21, 127));      // Output corretto
    CHECK (! r.bridge.lightsMisrouted());
}

// CONTROL: tutte le note alla stessa forza, anche quelle degli accordi, e di nuovo libera
static void testFixedVelocity()
{
    Rig r;
    r.bridge.settings.mode = int (Mode::Chords);
    r.bridge.settings.fixedLevel = 90;
    r.bridge.testTick (0.0);
    auto velocities = [&r] (int pad)
    {
        r.sent.clear();
        r.pads ({ pad });
        r.pads ({});
        std::vector<int> v;
        for (const auto& m : r.sent)
            if (m.isNoteOn())
                v.push_back (m.getVelocity());
        return v;
    };
    const auto freeHit = velocities (0);
    CHECK (freeHit.size() == 3 && freeHit[0] != 90);
    r.sent.clear();
    r.click (Control);
    CHECK (r.bridge.settings.fixedVelocity.load());
    CHECK (r.sent.empty());                     // tasto del ponte: a FL non arriva niente
    CHECK (velocities (1) == std::vector<int> (3, 90));
    r.click (Control);
    CHECK (velocities (2) == freeHit);
}

static void testArp()
{
    for (int mode = 0; mode < kNumModes; ++mode)
    {
        Rig r;
        r.bridge.settings.mode = mode;
        r.bridge.testTick (0.0);
        r.click (NoteRepeat);
        CHECK (r.bridge.arpOn());
        r.bridge.testIncoming (juce::MidiMessage::controllerEvent (16, Bridge::kTempoHighCc, 1500 >> 7));   // 150 BPM dallo script
        r.bridge.testIncoming (juce::MidiMessage::controllerEvent (16, Bridge::kTempoLowCc, 1500 & 127));
        r.pads ({ 0 });
        r.sent.clear();
        for (int t = 1000; t < 2000; ++t)
            r.bridge.testTick (t);
        CHECK (r.count (true) == 10);   // 1/16 a 150 BPM = 100 ms
        r.pads ({});
        for (int t = 2000; t < 2300; ++t)
            r.bridge.testTick (t);
        CHECK (r.allReleased());

        // spento dalla finestra mentre si suona: la nota si chiude
        juce::Thread::sleep (40);
        r.pads ({ 2 });
        for (int t = 3000; t < 3030; ++t)
            r.bridge.testTick (t);
        r.bridge.settings.arp[mode] = false;
        r.bridge.testTick (3030);
        r.pads ({});
        CHECK (r.allReleased());
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    testKnobEffects();
    testKnobInfo();
    testScriptChannel();
    testFixedVelocity();
    testModes();
    testKeyPads();
    testArp();
    if (failures == 0)
        std::printf ("MikroBridgeTests: tutti i test passati\n");
    return failures == 0 ? 0 : 1;
}
