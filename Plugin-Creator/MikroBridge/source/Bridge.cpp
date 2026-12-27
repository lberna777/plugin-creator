#include "Bridge.h"

#include <hidapi.h>
#if JUCE_MAC
 #include <hidapi_darwin.h>
#endif

using namespace mikro;

namespace
{
constexpr double kReopenMs = 1000.0, kLedMs = 10.0, kDisplayMs = 40.0;
constexpr double kSettleMs = 1500.0;          // dopo l'apertura: solo lettura, la Mikro finisce di avviarsi
constexpr double kStableMs = 8000.0;          // aperta da almeno tanto = collegamento sano, pausa azzerata
constexpr double kMaxReopenMs = 10000.0;
constexpr int kReadTimeoutMs = 2;

constexpr int kShiftPadSemiDown = 12, kShiftPadSemiUp = 13, kShiftPadOctDown = 14, kShiftPadOctUp = 15;   // pad 13..16

void setRgb (LedState& l, int led, int r, int g, int b)
{
    l[size_t (led)] = uint8_t (juce::jlimit (0, 127, r));
    l[size_t (led + 1)] = uint8_t (juce::jlimit (0, 127, g));
    l[size_t (led + 2)] = uint8_t (juce::jlimit (0, 127, b));
}
} // namespace

Bridge::Bridge (bool isLive) : juce::Thread ("Mikro USB"), live (isLive)
{
    std::fill (std::begin (sentNote), std::end (sentNote), -1);
    for (auto& c : sentChord)
        std::fill (std::begin (c), std::end (c), -1);
    for (int m = 0; m < kNumModes; ++m)
        for (int i = 0; i < kNumKnobFx; ++i)
            knobValues[m][i] = knobInitial[m][i] = kKnobFx[i].initial;
    if (! live)
        return;

    refreshPorts();
    splashStart = juce::Time::getMillisecondCounterHiRes();
    hid_init();
   #if JUCE_MAC
    // Non esclusivo: se l'agente NI tiene aperta la Mikro, la lettura funziona lo stesso
    hid_darwin_set_open_exclusive (0);
   #endif
    startThread (juce::Thread::Priority::highest);
}

Bridge::~Bridge()
{
    if (! live)
        return;
    stopThread (2000);
    if (midiIn != nullptr)
        midiIn->stop();
    hid_exit();
}

// ---------------------------------------------------------------- porte MIDI

void Bridge::refreshPorts()
{
   #if JUCE_WINDOWS
    // Cerca per nome: esatto, o seguito da altro (Windows a volte aggiunge un numero)
    auto find = [] (const juce::Array<juce::MidiDeviceInfo>& devices, const juce::String& name)
    {
        const juce::String luci (kReturnPortName);
        for (const auto& d : devices)
            if (d.name == name)
                return d.identifier;
        for (const auto& d : devices)
            if (d.name.startsWith (name) && (name == luci || ! d.name.startsWith (luci)))
                return d.identifier;
        return juce::String();
    };

    probePorts();   // una porta morta viene chiusa qui e riaperta subito sotto: se il servizio riparte, si riprende da sola

    const auto outId = find (juce::MidiOutput::getAvailableDevices(), kPortName);
    if (outId != outputId || (outId.isNotEmpty() && ! outputOpen.load()))
    {
        auto port = outId.isNotEmpty() ? juce::MidiOutput::openDevice (outId) : nullptr;
        {
            const juce::ScopedLock sl (outputLock);
            std::swap (midiOut, port);   // la vecchia si chiude fuori dal lock
            outputOpen = midiOut != nullptr;
        }
        outputId = outId;
        outputProbeIn = nullptr;
        outputProbe.reset();
        if (const auto echoId = find (juce::MidiInput::getAvailableDevices(), kPortName); outputOpen.load() && echoId.isNotEmpty())
            if ((outputProbeIn = juce::MidiInput::openDevice (echoId, &outputEcho)) != nullptr)
                outputProbeIn->start();
        modeRequested = outputOpen.load();
    }

    const auto inId = find (juce::MidiInput::getAvailableDevices(), kReturnPortName);
    if (inId != inputId || (inId.isNotEmpty() && midiIn == nullptr))
    {
        midiIn = inId.isNotEmpty() ? juce::MidiInput::openDevice (inId, this) : nullptr;
        inputId = inId;
        if (midiIn != nullptr)
            midiIn->start();
        inputProbe.reset();
        const auto echoId = find (juce::MidiOutput::getAvailableDevices(), kReturnPortName);
        inputProbeOut = midiIn != nullptr && echoId.isNotEmpty() ? juce::MidiOutput::openDevice (echoId) : nullptr;
    }
   #else
    if (midiOut == nullptr)
    {
        auto created = juce::MidiOutput::createNewDevice (kPortName);
        const juce::ScopedLock sl (outputLock);
        midiOut = std::move (created);
        outputOpen = midiOut != nullptr;
        modeRequested = outputOpen.load();
    }
    if (midiIn == nullptr)
    {
        midiIn = juce::MidiInput::createNewDevice (kReturnPortName, this);
        if (midiIn != nullptr)
            midiIn->start();
    }
   #endif
    inputOpen = midiIn != nullptr;
}

void Bridge::probePorts()
{
    outputProbe.check();
    inputProbe.check();
    if (outputProbe.waiting && outputProbe.dead())   // solo dopo una prova fallita: appena riaperta va prima riprovata
    {
        outputProbeIn = nullptr;
        std::unique_ptr<juce::MidiOutput> old;
        {
            const juce::ScopedLock sl (outputLock);
            std::swap (midiOut, old);
            outputOpen = false;
        }
        outputProbe.reset();
    }
    if (inputProbe.waiting && inputProbe.dead())   // solo dopo una prova fallita: appena riaperta va prima riprovata
    {
        inputProbeOut = nullptr;
        midiIn = nullptr;
        inputProbe.reset();
    }

    const auto message = juce::MidiMessage::controllerEvent (kKnobInfoChannel, kProbeCc, 0);
    if (outputProbeIn != nullptr && outputOpen.load())
    {
        outputProbe.waiting = true;
        const juce::ScopedLock sl (outputLock);
        midiOut->sendMessageNow (message);
    }
    if (inputProbeOut != nullptr && midiIn != nullptr)
    {
        inputProbe.waiting = true;
        inputProbeOut->sendMessageNow (message);
    }
}

int Bridge::ccForButton (int buttonIndex, bool shift) noexcept
{
    const auto id = kButtons[size_t (buttonIndex)].id;
    for (const auto local : { PadMode, Shift, Group, NoteRepeat, Nav, NavLeft, NavRight, StepLeft, StepRight, Control })
        if (id == local)
            return -1;
    return (shift ? kFirstShiftButtonCc : kFirstButtonCc) + buttonIndex;
}

int Bridge::noteForPad (int physicalPad) const noexcept
{
    const int m = settings.mood.load(), t = settings.transpose.load();
    const int base = settings.base[mode()].load();
    switch (Mode (mode()))
    {
        case Mode::Bass:   return bassNote (m, t, base, physicalPad);
        case Mode::Melody: return melodicNote (m, t, base, physicalPad);
        case Mode::Chords: return padChord (m, t, base, physicalPad).notes[0];
        case Mode::Drums:  break;
    }
    return base + physicalPad;
}

juce::String Bridge::chordLabel (int physicalPad) const
{
    return juce::String (padChordName (settings.mood.load(), settings.transpose.load(), physicalPad));
}

int Bridge::octaveStep() const noexcept
{
    return mode() == int (Mode::Drums) ? 16 : 12;
}

juce::String Bridge::noteName (int note)
{
    if (note < 0 || note > 127)
        return "--";
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[note % 12]) + juce::String (note / 12 - 2);   // nota 60 = C3 (Logic, Ableton)
}

// ---------------------------------------------------------------- thread USB

bool Bridge::openDevice()
{
    dev = hid_open (kVendorId, kProductId, nullptr);
    if (dev == nullptr)
    {
        // Collegata ma non apribile = la tiene un altro programma (agente NI) o mancano i permessi
        auto* found = hid_enumerate (kVendorId, kProductId);
        mirror.status = int (found != nullptr ? Status::Busy : Status::Searching);
        hid_free_enumeration (found);
        return false;
    }
    haveButtons = false;
    displayValid = false;
    settled = false;
    openedAt = juce::Time::getMillisecondCounterHiRes();
    splashStart = openedAt + kSettleMs;   // l'animazione parte quando si può scrivere
    for (auto& p : pads)
        p.reset();
    mirror.status = int (Status::Connected);
    return true;   // niente scritture qui: le fa run() dopo kSettleMs
}

void Bridge::closeDevice()
{
    // scollegata poco dopo l'apertura = probabile riavvio della Mikro: si aspetta di più a riaprire
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (dev != nullptr && now - openedAt < kStableMs)
        reopenDelayMs = juce::jmin (kMaxReopenMs, reopenDelayMs * 2.0);
    lastOpenAttempt = now;
    releaseAllNotes();
    if (dev != nullptr)
        hid_close (dev);
    dev = nullptr;
    mirror.status = int (Status::Searching);
}

void Bridge::run()
{
    uint8_t buf[512];

    while (! threadShouldExit())
    {
        if (dev == nullptr)
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (now - lastOpenAttempt >= reopenDelayMs)
            {
                lastOpenAttempt = now;
                if (openDevice())
                    continue;
            }
            syncState();
            updateDisplay();   // lo specchio nella finestra vive anche senza Mikro
            wait (20);
            continue;
        }

        // Svuota i report in coda, poi aggiorna LED e display
        for (int n = 0; n < 64; ++n)
        {
            const int len = hid_read_timeout (dev, buf, sizeof (buf), n == 0 ? kReadTimeoutMs : 0);
            if (len < 0)
            {
                closeDevice();
                break;
            }
            if (len == 0)
                break;
            handleReport (buf, len);
        }

        if (dev != nullptr)
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            syncState();
            tickArp (now);
            updateDisplay();
            if (! settled && now - openedAt >= kSettleMs)
            {
                settled = true;
                refreshOutputs (true);   // prima scrittura: la Mikro ha finito di avviarsi
            }
            else if (settled)
                refreshOutputs (false);
            if (settled && now - openedAt >= kStableMs)
                reopenDelayMs = kReopenMs;
        }
    }

    if (dev != nullptr)
    {
        // Spegne tutto all'uscita, così la Mikro non resta con le luci accese
        LedState off {};
        auto r = ledReport (off);
        hid_write (dev, r.data(), r.size());
        Display blank;
        for (int c = 0; c < 4; ++c)
        {
            auto d = displayReport (blank.data(), c);
            hid_write (dev, d.data(), d.size());
        }
        closeDevice();
    }
}

void Bridge::handleReport (const uint8_t* data, int len)
{
    syncState();   // un tasto nel report prima può aver cambiato modo
    if (ButtonState now; parseButtons (data, size_t (len), now))
    {
        handleButtons (now);
        return;
    }

    if (parsePads (data, size_t (len), rawPressure))
    {
        // le due pressioni più alte: a ogni pad serve la più alta tra gli ALTRI (anti-diafonia)
        int top1 = 0, top2 = 0, topIndex = -1;
        for (int i = 0; i < kNumPads; ++i)
        {
            const int p = rawPressure[size_t (i)];
            if (p > top1) { top2 = top1; top1 = p; topIndex = i; }
            else if (p > top2) top2 = p;
        }
        const double now = juce::Time::getMillisecondCounterHiRes();
        const bool flipped = settings.flippedPads.load();
        for (int i = 0; i < kNumPads; ++i)
            handlePad (physicalPad (i, flipped), rawPressure[size_t (i)], i == topIndex ? top2 : top1, now);
    }
}

void Bridge::handleButtons (const ButtonState& now)
{
    const bool shift = now.pressed (Shift);
    const int ch = kCtrlChannel;

    if (haveButtons)
    {
        for (size_t i = 0; i < kButtons.size(); ++i)
        {
            const auto id = kButtons[i].id;
            const bool was = buttons.pressed (id), is = now.pressed (id);
            if (was == is)
                continue;

            if (id == Group)   // GROUP: effetto dopo; SHIFT + GROUP: effetto prima
            {
                if (is)
                {
                    settings.knobFx[mode()] = nextKnobFx (knobFx(), shift ? -1 : 1, arpOn(), mirror.knobAvailable[mode()].load());
                    mirror.knobTouchedMs = juce::Time::getMillisecondCounterHiRes();
                }
                continue;
            }
            if (id == NoteRepeat)   // arpeggiatore del modo attuale (in batteria: ripete il pad tenuto)
            {
                if (is)
                    settings.arp[mode()] = ! arpOn();
                continue;
            }
            if (id == Control)   // forza fissa: accesa o spenta mentre si suona
            {
                if (is)
                {
                    settings.fixedVelocity = ! settings.fixedVelocity.load();
                    mirror.velocityTouchedMs = juce::Time::getMillisecondCounterHiRes();
                }
                continue;
            }
            if (id == EncoderPush && knobFx() != 0)   // manopola premuta: valore iniziale
            {
                if (is)
                    resetKnob();
                continue;
            }
            if (id == PadMode)   // batteria > 808 > melodia > accordi; con SHIFT all'indietro
            {
                if (is)
                    settings.mode = (mode() + (shift ? kNumModes - 1 : 1)) % kNumModes;
                continue;
            }
            if (id == NavLeft || id == NavRight)   // atmosfera
            {
                if (is)
                {
                    settings.mood = scales::mod (settings.mood.load() + (id == NavRight ? 1 : -1), kNumMoods);
                    settings.transpose = 0;
                }
                continue;
            }
            if (id == StepLeft || id == StepRight)   // ottava (batteria: 16 suoni più in là)
            {
                if (is)
                    shiftBase (id == StepRight ? octaveStep() : -octaveStep());
                continue;
            }

            if (const int cc = ccForButton (int (i), shift); cc >= 0)
                send (juce::MidiMessage::controllerEvent (ch, cc, is ? 127 : 0));
        }

        if (const int d = encoderDelta (buttons.encoder, now.encoder); d != 0)
        {
            if (knobFx() != 0)
                turnKnob (d, shift);   // SHIFT = regolazione fine
            else
                send (juce::MidiMessage::controllerEvent (ch, shift ? kShiftEncoderCc : kEncoderCc, juce::jlimit (1, 127, 64 + d)));
        }
    }

    buttons = now;
    haveButtons = true;
}

void Bridge::handlePad (int pad, int pressure, int othersMax, double nowMs)
{
    mirror.pressure[pad] = pressure;

    PadSettings ps;
    ps.onThreshold = juce::jlimit (60, 2000, settings.threshold.load());
    ps.curve = settings.fixedVelocity.load() ? VelocityCurve::Fixed : VelocityCurve (juce::jlimit (0, 2, settings.curve.load()));
    ps.fixedVelocity = settings.fixedLevel.load();
    ps.crosstalk = float (juce::jlimit (0, 80, settings.crosstalk.load())) / 100.0f;

    const auto events = pads[pad].process (pressure, ps, nowMs, othersMax);

    for (int k = 0; k < events.count; ++k)
    {
        const auto& e = events.e[k];

        if (e.type == PadEvent::NoteOn)
        {
            // Con SHIFT i pad fanno le funzioni stampate sotto (semitono/ottava) o mandano un CC
            if (buttons.pressed (Shift))
            {
                shiftPadDown[pad] = true;
                localPadFunction (pad);
                continue;
            }
            if (buttons.pressed (Nav))   // NAV tenuto: il pad sceglie la tonica e non suona
            {
                if (pad < kNumKeyPads)
                    settings.transpose = transposeForRoot (settings.mood.load(), pad);
                continue;
            }
            const int note = noteForPad (pad);
            if (note < 0 || note > 127)
                continue;
            sentNote[pad] = note;
            noteOn (note, e.value);
            if (chordMode())   // le altre note dell'accordo, stessa velocity
            {
                const auto chord = padChord (settings.mood.load(), settings.transpose.load(), note, pad);
                for (int c = 0; c < 2; ++c)
                {
                    const int n = note + chord.notes[c + 1] - chord.notes[0];
                    sentChord[pad][c] = n <= 127 ? n : -1;
                    if (sentChord[pad][c] >= 0)
                        noteOn (n, e.value);
                }
            }
            mirror.lastPad = pad;
            mirror.velocity[pad] = e.value;
            mirror.lastNote = note;
            mirror.lastVelocity = e.value;
        }
        else if (e.type == PadEvent::NoteOff)
        {
            if (shiftPadDown[pad])
            {
                shiftPadDown[pad] = false;
                if (pad < kShiftPadSemiDown)
                    send (juce::MidiMessage::controllerEvent (kCtrlChannel, kFirstShiftPadCc + pad, 0));
                continue;
            }
            if (sentNote[pad] >= 0)
                noteOff (sentNote[pad]);
            sentNote[pad] = -1;
            for (auto& n : sentChord[pad])
                if (const int old = std::exchange (n, -1); old >= 0)
                    noteOff (old);
            mirror.velocity[pad] = 0;
        }
    }
}

void Bridge::shiftBase (int delta)
{
    auto& base = settings.base[mode()];
    const int next = base.load() + delta;
    if (next >= 0 && next <= 127 - (kNumPads - 1))   // al limite resta dov'è: un'ottava a metà stonerebbe
        base = next;
}

void Bridge::localPadFunction (int pad)
{
    // Il semitono sposta la tonalità di tutta l'atmosfera: 808, melodia e accordi restano insieme
    auto semitone = [this] (int delta)
    {
        if (mode() == int (Mode::Drums))
            shiftBase (delta);
        else
            settings.transpose = juce::jlimit (-6, 6, settings.transpose.load() + delta);
    };

    switch (pad)
    {
        case kShiftPadSemiDown: semitone (-1); break;
        case kShiftPadSemiUp:   semitone (+1); break;
        case kShiftPadOctDown:  shiftBase (-octaveStep()); break;
        case kShiftPadOctUp:    shiftBase (+octaveStep()); break;
        default:   // SHIFT + pad 1..12 (UNDO, REDO, QUANTIZE...): CC da assegnare nel DAW
            send (juce::MidiMessage::controllerEvent (kCtrlChannel, kFirstShiftPadCc + pad, 127));
            break;
    }
}

void Bridge::releaseAllNotes()
{
    if (const int n = arp.soundingNote(); n >= 0)
        send (juce::MidiMessage::noteOff (kPadChannel, n));
    arp.clear();
    std::fill (std::begin (noteRefs), std::end (noteRefs), uint8_t (0));   // i noteOff qui sono diretti
    for (int p = 0; p < kNumPads; ++p)
    {
        if (sentNote[p] >= 0)
            send (juce::MidiMessage::noteOff (kPadChannel, sentNote[p]));
        sentNote[p] = -1;
        for (auto& n : sentChord[p])
        {
            if (n >= 0)
                send (juce::MidiMessage::noteOff (kPadChannel, n));
            n = -1;
        }
        mirror.velocity[p] = 0;
        mirror.pressure[p] = 0;
        pads[p].reset();
    }
}

// ---------------------------------------------------------------- note, arpeggiatore, manopola

void Bridge::noteOn (int note, int velocity)
{
    if (activeArp)
    {
        arp.press (note, velocity);
        return;
    }
    auto& refs = noteRefs[note & 127];
    if (refs > 0)   // già suonata da un altro pad: si ripete il colpo senza staccare la nota
        send (juce::MidiMessage::noteOff (kPadChannel, note));
    refs = uint8_t (juce::jmin (255, refs + 1));
    send (juce::MidiMessage::noteOn (kPadChannel, note, (juce::uint8) velocity));
}

void Bridge::noteOff (int note)
{
    if (activeArp)
    {
        arp.release (note, settings.arpLatch.load() && activeMode != int (Mode::Drums));
        return;
    }
    auto& refs = noteRefs[note & 127];
    if (refs > 1)   // un altro pad la tiene ancora: resta accesa
    {
        --refs;
        return;
    }
    refs = 0;
    send (juce::MidiMessage::noteOff (kPadChannel, note));
}

// Modo o arpeggiatore cambiati (da un tasto o dalla finestra): si staccano le note del vecchio stato,
// poi lo script FL seleziona il canale del modo nuovo
void Bridge::syncState()
{
    const int m = mode();
    const bool a = arpOn();
    if (m != activeMode || a != activeArp)
    {
        releaseAllNotes();
        if (m != activeMode)
            modeRequested = true;
        activeMode = m;
        activeArp = a;
    }
    if (modeRequested.exchange (false))
        send (juce::MidiMessage::controllerEvent (kCtrlChannel, kModeCc, m));
    mirror.knobValue = currentKnobValue (knobFx());
}

double Bridge::currentBpm (double nowMs) const noexcept
{
    if (nowMs - clockSeenMs.load() < 500.0 && mirror.clockBpm.load() > 0.0)
        return mirror.clockBpm.load();
    if (mirror.scriptBpm.load() > 0.0)
        return mirror.scriptBpm.load();
    return double (juce::jlimit (20, 400, settings.arpBpm.load()));
}

void Bridge::tickArp (double nowMs)
{
    if (! activeArp)
        return;
    if (arpRestart.exchange (false))
        arp.restart();

    ArpSettings s;
    s.pattern = ArpPattern (juce::jlimit (0, kNumArpPatterns - 1, settings.arpPattern.load()));
    s.rate = juce::jlimit (0, kNumArpRates - 1, settings.arpRate.load());
    const bool drums = activeMode == int (Mode::Drums);   // batteria: salire di ottava cambierebbe suono
    s.octaves = drums ? 1 : juce::jlimit (1, 3, settings.arpOctaves.load());
    s.gate = float (juce::jlimit (5, 98, settings.arpGate.load())) / 100.0f;
    s.latch = settings.arpLatch.load() && ! drums;
    s.bpm = currentBpm (nowMs);
    s.beatMs = nowMs - clockSeenMs.load() < 500.0 ? beatMs.load() : -1.0;

    std::array<ArpEvent, 2> ev;
    const int n = arp.tick (nowMs, s, ev);
    for (int i = 0; i < n; ++i)
    {
        if (ev[size_t (i)].type == ArpEvent::NoteOn)
        {
            send (juce::MidiMessage::noteOn (kPadChannel, ev[size_t (i)].note, ev[size_t (i)].velocity));
            mirror.lastNote = ev[size_t (i)].note;
        }
        else
            send (juce::MidiMessage::noteOff (kPadChannel, ev[size_t (i)].note));
    }
}

void Bridge::turnKnob (int delta, bool fine)
{
    const int fx = knobFx();
    if (kKnobFx[fx].cc == kKnobFxArpRate)   // velocità dell'arpeggiatore: uno scatto = una suddivisione
        settings.arpRate = juce::jlimit (0, kNumArpRates - 1, settings.arpRate.load() + (delta > 0 ? 1 : -1));
    else
        knobValues[mode()][fx] = turnedKnob (fx, knobValues[mode()][fx].load(), delta * (fine ? 1 : 3));
    sendKnob (fx);
}

void Bridge::resetKnob()
{
    const int fx = knobFx();
    if (kKnobFx[fx].cc == kKnobFxArpRate)
        settings.arpRate = kKnobFx[fx].initial;
    else
        knobValues[mode()][fx] = knobInitial[mode()][fx].load();
    sendKnob (fx);
}

int Bridge::currentKnobValue (int fx) const noexcept
{
    fx = juce::jlimit (0, kNumKnobFx - 1, fx);
    return kKnobFx[fx].cc == kKnobFxArpRate ? settings.arpRate.load() : knobValues[mode()][fx].load();
}

// Manda allo strumento (canale dei pad) il valore dell'effetto e lo mostra sul display
void Bridge::sendKnob (int fx)
{
    if (const auto m = knobMessage (fx, currentKnobValue (fx)); m.status != 0)
        send (juce::MidiMessage (m.status | (kPadChannel - 1), m.data1, m.data2));
    mirror.knobTouchedMs = juce::Time::getMillisecondCounterHiRes();
}

void Bridge::send (const juce::MidiMessage& m)
{
    if (onSend != nullptr)
        onSend (m);
    const juce::ScopedLock sl (outputLock);
    if (midiOut != nullptr)
        midiOut->sendMessageNow (m);
}

// ---------------------------------------------------------------- LED e display

// Una scrittura che fallisce = la Mikro non risponde (si sta riavviando): si chiude e si riprova
// più tardi, invece di insistere e tenerla in crash
bool Bridge::write (const std::vector<uint8_t>& report)
{
    if (dev == nullptr)
        return false;
    if (hid_write (dev, report.data(), report.size()) < 0)
    {
        closeDevice();
        return false;
    }
    return true;
}

void Bridge::refreshOutputs (bool force)
{
    if (dev == nullptr)
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();

    if (force || now - lastLedWrite >= kLedMs)
    {
        const auto leds = computeLeds();
        if (force || leds != lastLeds)
        {
            // Luminosità: le luci accese consumano corrente; su un hub carico la Mikro si spegne e riparte
            auto dimmed = leds;
            const int level = juce::jlimit (5, 100, settings.ledLevel.load());
            for (auto& v : dimmed)
                v = uint8_t ((int (v) * level + 50) / 100);
            if (! write (ledReport (dimmed)))
                return;
            lastLeds = leds;
        }
        lastLedWrite = now;
    }

    if (frameValid && (force || ! displayValid || frame != lastDisplay))
    {
        for (int c = 0; c < 4; ++c)
            if (! write (displayReport (frame.data(), c)))
                return;
        lastDisplay = frame;
        displayValid = true;
    }
}

// Ridisegna solo se lo stato è cambiato (o durante l'animazione d'avvio), al massimo ogni kDisplayMs
void Bridge::updateDisplay()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (frameValid && now - lastDisplayRender < kDisplayMs)
        return;
    lastDisplayRender = now;

    const double splash = juce::jmax (0.0, now - splashStart);   // prima di kSettleMs resta al primo fotogramma
    if (splash < DisplayRenderer::kSplashMs)
    {
        renderer.renderSplash (splash, frame);
        frameIsSplash = true;
    }
    else if (const auto st = displayState(); ! frameValid || frameIsSplash || st != shownState)
    {
        renderer.render (st, frame);
        shownState = st;
        frameIsSplash = false;
    }
    else
        return;

    frameValid = true;
    const juce::SpinLock::ScopedLockType sl (previewLock);
    preview = frame;
}

void Bridge::copyDisplay (Display& out) const
{
    const juce::SpinLock::ScopedLockType sl (previewLock);
    out = preview;
}

LedState Bridge::computeLeds()
{
    LedState l {};
    const auto m = Mode (mode());
    // Un colore per modo: arancio batteria, rosso 808, blu melodia, verde accordi
    static constexpr int kModeRgb[kNumModes][3] { { 127, 40, 0 }, { 127, 0, 6 }, { 0, 40, 127 }, { 20, 127, 40 } };
    const auto& rgb = kModeRgb[int (m)];
    auto shade = [&] (int led, int percent) { setRgb (l, led, rgb[0] * percent / 100, rgb[1] * percent / 100, rgb[2] * percent / 100); };
    const bool shift = buttons.pressed (Shift);

    for (size_t i = 0; i < kButtons.size(); ++i)
    {
        const auto& b = kButtons[i];
        if (b.led < 0 || b.led == kLedGroup)
            continue;
        const int cc = ccForButton (int (i), false);
        const bool lit = buttons.pressed (b.id) || (cc >= 0 && buttonFeedback[cc].load())
                         || (b.id == PadMode && m != Mode::Drums)
                         || (b.id == NoteRepeat && arpOn())
                         || (b.id == Control && settings.fixedVelocity.load());
        l[size_t (b.led)] = lit ? 0xFF : 0x00;
    }

    if (buttons.pressed (Group))
        setRgb (l, kLedGroup, 127, 127, 127);
    else
        shade (kLedGroup, 100);

    for (int p = 0; p < kNumPads; ++p)
    {
        const int led = kPadLed[size_t (p)];

        if (shift)
        {
            // Con SHIFT si vedono le funzioni: 1-2 annulla e ripeti, 13-16 tonalità e ottava
            if (p >= kShiftPadSemiDown)
                setRgb (l, led, 0, 90, 30);
            else if (p < 2)
                setRgb (l, led, 60, 60, 60);
            else
                setRgb (l, led, 4, 4, 4);
            continue;
        }

        if (buttons.pressed (Nav))   // le dodici toniche, accesa quella in uso
        {
            if (p >= kNumKeyPads)
                setRgb (l, led, 0, 0, 0);
            else if (p == moodRoot (settings.mood.load(), settings.transpose.load()))
                setRgb (l, led, 127, 127, 127);
            else
                setRgb (l, led, 10, 10, 10);
            continue;
        }

        const int note = noteForPad (p);
        const int vel = mirror.velocity[p].load();
        const int fb = (note >= 0 && note < 128) ? noteFeedback[note].load() : 0;
        mirror.feedback[p] = fb;

        if (vel > 0)
        {
            const int k = 30 + vel * 97 / 127;
            setRgb (l, led, k, k, k);
        }
        else if (fb > 0)
        {
            shade (led, 20 + fb * 80 / 127);
        }
        else if (m == Mode::Drums)
            shade (led, 24);
        else if (m == Mode::Chords)
            shade (led, p % kLoopSteps == 0 ? 40 : 14);   // primo passo di ogni giro
        else
            shade (led, scales::mod (note - moodRoot (settings.mood.load(), settings.transpose.load()), 12) == 0 ? 40 : 10);   // nota di casa
    }
    return l;
}

DisplayState Bridge::displayState() const noexcept
{
    DisplayState s;
    s.mode = mode();
    s.lastNote = mirror.lastNote.load();
    s.lastVelocity = mirror.lastVelocity.load();
    s.lastPad = mirror.lastPad.load();
    s.mood = settings.mood.load();
    s.transpose = settings.transpose.load();
    s.keyShown = buttons.pressed (Nav) && ! buttons.pressed (Shift);
    s.arp = arpOn();
    s.knobFx = knobFx();
    s.knobValue = mirror.knobValue.load();
    const double now = juce::Time::getMillisecondCounterHiRes(), knobAt = mirror.knobTouchedMs.load(), velocityAt = mirror.velocityTouchedMs.load();
    s.knobShown = now - knobAt < 1500.0 && knobAt >= velocityAt;
    s.velocityShown = now - velocityAt < 1500.0 && velocityAt > knobAt;
    s.fixedVelocity = settings.fixedVelocity.load() ? settings.fixedLevel.load() : 0;
    s.lowNote = noteForPad (0);
    s.highNote = noteForPad (kNumPads - 1);
    for (int p = 0; p < kNumPads; ++p)
        if (mirror.velocity[p].load() > 0)
            s.held = uint16_t (s.held | (1u << p));
    return s;
}

// ---------------------------------------------------------------- feedback dal DAW

void Bridge::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    // Clock MIDI di FL (24 impulsi a nota da 1/4): l'arpeggiatore va a tempo col progetto
    if (m.isMidiClock())
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (lastClockMs > 0.0 && now - lastClockMs < 250.0)
        {
            const double dt = now - lastClockMs;
            clockInterval = clockInterval > 0.0 ? clockInterval * 0.9 + dt * 0.1 : dt;
            mirror.clockBpm = 60000.0 / (clockInterval * 24.0);
        }
        else
            clockInterval = 0.0;   // il clock riparte dopo una pausa
        if (clockCount++ % 24 == 0)
            beatMs = now;
        lastClockMs = now;
        clockSeenMs = now;
        return;
    }
    if (m.isMidiStart())
    {
        arpRestart = true;
        clockCount = 0;   // il prossimo impulso è il primo movimento
        return;
    }

    if (m.getChannel() == kPadChannel)
    {
        if (m.isNoteOn())
            noteFeedback[m.getNoteNumber()] = uint8_t (m.getVelocity());
        else if (m.isNoteOff())
            noteFeedback[m.getNoteNumber()] = 0;
        else if (m.isAllNotesOff() || m.isAllSoundOff())
            for (auto& n : noteFeedback)
                n = 0;
    }

    if (isProbe (m))
    {
        inputProbe.echoed = true;
        return;
    }
    const bool fromScript = isFromScript (m);
    if (fromScript)
        misrouted = false;
    if (fromScript || (m.getChannel() == kCtrlChannel && m.isController()))
    {
        const int cc = m.getControllerNumber(), value = m.getControllerValue();
        if (fromScript && cc < kModeCc && ! (cc >= kFirstButtonCc && cc < kKnobInfoInitial))
        {
            handleKnobInfo (cc, value);
            return;
        }
        if (cc == kModeCc)
            modeRequested = true;   // lo script è appena partito: vuole sapere il modo
        else if (cc == kTempoHighCc)
            tempoHigh = value;
        else if (cc == kTempoLowCc)
            mirror.scriptBpm = (tempoHigh * 128 + value) / 10.0;
        buttonFeedback[m.getControllerNumber()] = m.getControllerValue() > 0;
    }
}

// Lo script FL racconta il canale attivo: quali effetti ha e da che valore partono, così il primo scatto
// della manopola non fa saltare il suono e GROUP passa solo su effetti che si sentono
void Bridge::handleKnobInfo (int cc, int value)
{
    if (cc == kKnobInfoMode)
        knobInfoMode = juce::jlimit (0, kNumModes - 1, value);
    const int m = knobInfoMode;   // non mode(): intanto PAD MODE può essere già andato avanti
    if (cc >= kKnobInfoDone)
    {
        if (const int fx = settings.knobFx[m].load(); cc == kKnobInfoDone && fx != 0 && kKnobFx[fx].cc != kKnobFxArpRate && ! ((mirror.knobAvailable[m].load() >> fx) & 1u))
            settings.knobFx[m] = nextKnobFx (0, 1, false, mirror.knobAvailable[m].load());   // sparito: il primo che c'è
        return;
    }
    const int fx = cc & 31;
    if (fx >= kNumKnobFx)
        return;
    if (cc >= kKnobInfoAvailable)
    {
        const auto bit = 1u << fx;
        const auto old = mirror.knobAvailable[m].load();
        mirror.knobAvailable[m] = value > 0 ? old | bit : old & ~bit;
    }
    else if (cc >= kKnobInfoInitial)
        knobInitial[m][fx] = value;
    else
        knobValues[m][fx] = value;
}
