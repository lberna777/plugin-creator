# name=Mikro Bridge
# supportedDevices=Mikro MK2 Bridge
# Script controller di FL Studio per Mikro Bridge (Maschine Mikro MK2 senza software NI).
# Lavora solo quando succede qualcosa: niente OnIdle, che FL chiama una cinquantina di volte al secondo.
#
# Cosa fa:
#   PAD MODE       seleziona il canale "Batteria", "808", "Melodia" o "Accordi": lo cerca per nome e, se cambiando
#                  strumento FL lo ha rinominato, dalla traccia del mixer con quel nome
#   PLAY REC RESTART (stop)   GRID (metronomo)   ERASE e SHIFT + pad 1 (annulla)   SHIFT + pad 2 (ripeti)
#   manopola       volume, pan, intonazione, parametri dello strumento (filtro: se manca, equalizzatore della traccia); riverbero ed eco = mandate del mixer verso le tracce
#                  "Riverbero" ed "Eco". Al ponte dice quali effetti ci sono e da che valore partono
#   FPC            i 16 pad seguono le note del kit caricato, anche se non sono consecutive
# I CC che non usa restano liberi: si collegano con "Link to controller".

import channels
import device
import general
import midi
import mixer
import plugins
import transport
import ui

PAD_CHANNEL, CTRL_CHANNEL = 0, 15   # canali 1 e 16, contati da 0 come in FL

# Come in Mikro Bridge (Bridge.h, MikroProtocol.h): CC = 20 + indice del tasto
CC_PLAY, CC_REC, CC_RESTART, CC_ERASE, CC_GRID = 20, 21, 22, 23, 24
CC_UNDO, CC_REDO = 102, 103                    # SHIFT + pad 1 e 2
CC_ENCODER, CC_SHIFT_ENCODER = 14, 15          # relativo, 64 = fermo
CC_MODE, CC_TEMPO_HIGH, CC_TEMPO_LOW = 117, 118, 119

MODE_CHANNELS = ("batteria", "808", "melodia", "accordi")

# Effetti della manopola, nell'ordine di Mikro Bridge (Arp.h, kKnobFx): posizione -> CC mandato
CC_MOD, CC_VOLUME, CC_PAN, CC_EXPRESSION, CC_RESONANCE, CC_RELEASE, CC_ATTACK, CC_FILTER, CC_REVERB, CC_DELAY = \
    1, 7, 10, 11, 71, 72, 73, 74, 91, 93
KNOB_FX = {1: CC_FILTER, 2: CC_RESONANCE, 3: CC_MOD, 4: CC_VOLUME, 5: CC_PAN, 6: CC_EXPRESSION,
           7: CC_REVERB, 8: CC_DELAY, 9: CC_ATTACK, 10: CC_RELEASE}

# Riverbero ed eco sono uguali per tutti: mandate dalla traccia del canale a queste due tracce del mixer
SENDS = {CC_REVERB: "riverbero", CC_DELAY: "eco"}
SEND_MAX = 0.8            # 0 dB
# Chi non ha un filtro suo (FL Keys, FPC) lo riceve dall'equalizzatore della traccia: la banda alta scende e
# si allarga verso il basso. Frequenza a fondo corsa, sulla scala 0..1 di FL
EQ_CLOSED_FREQUENCY, EQ_FLAT = 0.45, 0.5

# Parametri degli strumenti di FL: CC -> (nome, minimo, massimo). Quello che manca non c'è o non si sente.
# Limiti misurati su FLEX: col filtro a 0 l'808 sparisce, con l'attacco a 1 le note corte non si sentono.
PLUGIN_PARAMS = {
    "FLEX": {
        CC_FILTER: ("filter cutoff", 0.2, 1.0),
        CC_RESONANCE: ("filter resonance", 0.0, 1.0),
        CC_ATTACK: ("attack", 0.0, 0.6),
        CC_RELEASE: ("release", 0.0, 1.0),
    },
    "FL Keys": {
        CC_RELEASE: ("release", 0.0, 1.0),
    },
    "FPC": {},
}
# Ai VST si manda il CC vero, che FL espone come parametro 4096 + CC
VST_PARAM_COUNT, VST_FIRST_CC = 4240, 4096
MAX_PARAMS = 512          # oltre non si cerca

# Tutto quello che va al ponte (luci, tempo, effetti) esce sul canale 15, mai sul 16 dei tasti: se in FL l'Output
# è messo sulla porta sbagliata torna indietro, e la luce di REC sembrerebbe un'altra pressione di REC.
# Effetti: CC = posizione dell'effetto + uno di questi. Gli altri CC hanno gli stessi numeri dei tasti
TO_BRIDGE_CHANNEL = 14
CC_PROBE = 98             # prova della porta: la manda il ponte e basta
FX_VALUE, FX_INITIAL, FX_AVAILABLE, FX_DONE, FX_MODE = 0, 32, 64, 96, 97

FIRST_DRUM_NOTE = 36      # il ponte manda C1 e seguenti, consecutive

lastLeds = {}
lastTempo = [0]
effects = {}              # CC -> Effect del canale selezionato
currentMode = [0]         # ultimo modo detto dal ponte
effectsOwner = [None]     # canale e plugin a cui appartengono
initials = {}             # (canale, CC) -> valore trovato la prima volta: ci torna la manopola premuta
eqOpen = {}               # traccia -> frequenza della banda alta prima di toccarla
padNotes = {}             # canale -> note dei pad di FPC, dalla più bassa


# ------------------------------------------------------------------ verso il ponte

def sendCC(cc, value):
    if device.isAssigned():
        device.midiOutMsg(midi.MIDI_CONTROLCHANGE + TO_BRIDGE_CHANNEL + (cc << 8) + (value << 16))


def sendLed(cc, on):
    on = bool(on)
    if lastLeds.get(cc) != on:
        lastLeds[cc] = on
        sendCC(cc, 127 if on else 0)


def refreshLeds():
    sendLed(CC_PLAY, transport.isPlaying())
    sendLed(CC_REC, transport.isRecording())
    sendLed(CC_GRID, ui.isMetronomeEnabled())


def refreshTempo():
    """Il tempo del progetto, in decimi di BPM: l'arpeggiatore va a tempo senza impostare il clock MIDI."""
    tempo = mixer.getCurrentTempo()
    if tempo > 1000:      # secondo la versione, FL lo dà in BPM o in millesimi di BPM
        tempo /= 1000.0
    tempo = int(round(tempo * 10))
    if tempo != lastTempo[0]:
        lastTempo[0] = tempo
        sendCC(CC_TEMPO_HIGH, (tempo >> 7) & 127)
        sendCC(CC_TEMPO_LOW, tempo & 127)


def sync():
    """Stato completo, poi si chiede al ponte in che modo è."""
    lastLeds.clear()
    lastTempo[0] = 0
    initials.clear()
    eqOpen.clear()
    effectsOwner[0] = None
    padNotes.clear()
    refreshLeds()
    refreshTempo()
    refreshEffects(True, False)    # al ponte si raccontano quando risponde col modo
    sendCC(CC_MODE, 127)


# ------------------------------------------------------------------ canali e plugin

def selectedChannel():
    return channels.selectedChannel() if channels.channelCount() > 0 else -1


def findChannel(name):
    """Il canale di nome name. Cambiando strumento FL rinomina il canale ("Surge XT") ma non la sua traccia del
    mixer: se il nome non c'è più vale la traccia. Prima i nomi esatti: "808 Kick" non deve passare per 808."""
    count = channels.channelCount()
    names = [channels.getChannelName(i).strip().lower() for i in range(count)]
    tracks = [mixer.getTrackName(channels.getTargetFxTrack(i)).strip().lower() for i in range(count)]
    for matches in (name.__eq__, lambda n: n.startswith(name)):
        for labels in (names, tracks):
            for i, label in enumerate(labels):
                if matches(label):
                    return i
    return -1


def selectMode(mode):
    if not 0 <= mode < len(MODE_CHANNELS):
        return
    currentMode[0] = mode
    wanted = MODE_CHANNELS[mode]
    channel = findChannel(wanted)
    if channel >= 0:
        channels.selectOneChannel(channel)
        refreshEffects(True)
    else:
        ui.setHintMsg("Mikro Bridge: manca un canale, o una traccia del mixer, di nome " + wanted.capitalize())


def pluginName(channel):
    return plugins.getPluginName(channel) if plugins.isValid(channel) else ""


def fpcNotes(channel):
    """Note dei pad di FPC, in ordine. Vuota se il canale non è un FPC."""
    if channel not in padNotes:
        notes = []
        if pluginName(channel) == "FPC":
            count = plugins.getPadInfo(channel, -1, 0)
            pads = [plugins.getPadInfo(channel, -1, 1, pad) for pad in range(count)]
            bankA = sorted(set(pads[:16]))
            notes = bankA + sorted(set(pads[16:]) - set(bankA))     # STEP > passa al secondo banco
        padNotes[channel] = notes
    return padNotes[channel]


class Effect:
    """Un comando di FL girato dalla manopola: 0..127 sul ponte, minimo..massimo in FL."""

    def __init__(self, read, write, low, high):
        self.read, self.write, self.low, self.high = read, write, low, high
        self.initial = None                      # valore esatto in FL; None = non si sa (VST)

    def toKnob(self, value):
        return max(0, min(127, int(round((value - self.low) / (self.high - self.low) * 127))))

    def turn(self, knob):
        if self.initial is not None and knob == self.toKnob(self.initial):
            self.write(self.initial)             # al valore del suono si torna esatti, non arrotondati
        elif self.low == -self.high:
            self.write((knob - 64) / 63.0 * self.high if knob > 0 else self.low)    # pan: 64 = centro
        else:
            self.write(self.low + (self.high - self.low) * knob / 127.0)


class PanEffect(Effect):
    def toKnob(self, value):
        return max(0, min(127, int(round(64 + value * (64 if value < 0 else 63)))))


def paramEffect(channel, param, low, high):
    return Effect(lambda: plugins.getParamValue(param, channel),
                  lambda value: plugins.setParamValue(value, param, channel), low, high)


def sendEffect(track, target):
    def read():
        return mixer.getRouteToLevel(track, target) if mixer.getRouteSendActive(track, target) else 0.0

    def write(level):
        if not mixer.getRouteSendActive(track, target):
            mixer.setRouteTo(track, target, True)
            mixer.afterRoutingChanged()
        mixer.setRouteToLevel(track, target, level)

    return Effect(read, write, 0.0, SEND_MAX)


def eqFilter(track):
    band = mixer.getEqBandCount() - 1
    openGain = max(EQ_FLAT, mixer.getEqGain(track, band))
    openFrequency = eqOpen.setdefault(track, mixer.getEqFrequency(track, band))

    def write(gain):
        closed = 1.0 - gain / openGain
        mixer.setEqGain(track, band, gain)
        mixer.setEqFrequency(track, band, openFrequency + (min(openFrequency, EQ_CLOSED_FREQUENCY) - openFrequency) * closed)

    return Effect(lambda: mixer.getEqGain(track, band), write, 0.0, openGain)


def turnPitch(data1, data2):
    """Il pitch bend muove l'intonazione del canale: vale per ogni strumento. Al centro torna quella di partenza."""
    channel = selectedChannel()
    if channel < 0:
        return False
    refreshEffects()
    start = initials.setdefault((effectsOwner[0], "pitch"), channels.getChannelPitch(channel))
    bend = ((data1 | data2 << 7) - 8192) / 8192.0
    channels.setChannelPitch(channel, max(-1.0, min(1.0, start + bend)))
    return True


def findTrack(name):
    for i in range(1, mixer.trackCount()):
        if mixer.getTrackName(i).strip().lower().startswith(name):
            return i
    return -1


def buildEffects(channel):
    """Solo gli effetti che su questo canale fanno qualcosa."""
    found = {
        CC_VOLUME: Effect(lambda: channels.getChannelVolume(channel), lambda v: channels.setChannelVolume(channel, v), 0.0, 1.0),
        CC_PAN: PanEffect(lambda: channels.getChannelPan(channel), lambda v: channels.setChannelPan(channel, v), -1.0, 1.0),
    }
    track = channels.getTargetFxTrack(channel)
    for cc, name in SENDS.items():
        target = findTrack(name)
        if track > 0 and target > 0 and track != target:     # 0 = Master: da lì non si può mandare
            found[cc] = sendEffect(track, target)

    if not plugins.isValid(channel):
        if track > 0:
            found[CC_FILTER] = eqFilter(track)
        return found
    count = plugins.getParamCount(channel)
    if count >= VST_PARAM_COUNT:
        for cc in KNOB_FX.values():
            if cc not in found and cc not in SENDS:
                found[cc] = paramEffect(channel, VST_FIRST_CC + cc, 0.0, 1.0)
                found[cc].read = None
        return found
    wanted = PLUGIN_PARAMS.get(pluginName(channel), {})
    if wanted:
        names = [plugins.getParamName(i, channel).strip().lower() for i in range(min(count, MAX_PARAMS))]
        for cc, (name, low, high) in wanted.items():
            match = [i for i, n in enumerate(names) if n == name] or [i for i, n in enumerate(names) if n.startswith(name)]
            if match:
                found[cc] = paramEffect(channel, match[0], low, high)
    if CC_FILTER not in found and track > 0:
        found[CC_FILTER] = eqFilter(track)
    return found


def refreshEffects(force=False, tell=True):
    """Trova gli effetti del canale selezionato e dice al ponte quali sono e da che valore partono."""
    channel = selectedChannel()
    owner = (channel, channels.getChannelName(channel), pluginName(channel)) if channel >= 0 else None
    if owner == effectsOwner[0] and not force:
        return
    effectsOwner[0] = owner
    effects.clear()
    if channel >= 0:
        effects.update(buildEffects(channel))
    for cc, effect in effects.items():
        if effect.read:
            effect.initial = initials.setdefault((owner, cc), effect.read())
    if not tell:
        return
    sendCC(FX_MODE, currentMode[0])
    for position, cc in KNOB_FX.items():
        effect = effects.get(cc)
        sendCC(FX_AVAILABLE + position, 127 if effect else 0)
        if effect and effect.read:
            sendCC(FX_INITIAL + position, effect.toKnob(effect.initial))
            sendCC(FX_VALUE + position, effect.toKnob(effect.read()))
    sendCC(FX_DONE, 127)


def turnEffect(cc, value):
    """True se l'effetto è arrivato al canale. Se no il CC prosegue in FL come un CC qualunque."""
    refreshEffects()
    if cc not in effects:
        return False
    effects[cc].turn(value)
    return True


# ------------------------------------------------------------------ messaggi dal ponte

def onNote(event):
    notes = fpcNotes(selectedChannel())
    pad = event.data1 - FIRST_DRUM_NOTE
    if 0 <= pad < len(notes):
        event.data1 = notes[pad]     # la nota prosegue verso FL, cambiata


def record():
    # Se è acceso FL non lo dice agli script: si ricorda e basta, senza cambiarlo
    if not transport.isRecording():
        ui.setHintMsg("Mikro Bridge: se registrando spariscono le note di prima, accendi Recording Blend")
    transport.record()


# Una volta sola, alla pressione. Rec e metronomo sono interruttori: mandare a FL anche il rilascio li può rispegnere
BUTTONS = {
    CC_PLAY: transport.start,             # play / pausa
    CC_REC: record,
    CC_RESTART: transport.stop,
    CC_GRID: lambda: transport.globalTransport(midi.FPT_Metronome, 1),
    CC_ERASE: general.undoUp,
    CC_UNDO: general.undoUp,
    CC_REDO: general.undoDown,
}


def onReturnPort():
    """Script assegnato per sbaglio alla porta delle luci: lì tornano le luci mandate da noi, e la luce di REC
    sembrerebbe un'altra pressione di REC."""
    return "luci" in device.getName().lower()


def OnMidiMsg(event):
    if onReturnPort():
        event.handled = True
        return

    if event.midiChan == PAD_CHANNEL:
        if event.midiId in (midi.MIDI_NOTEON, midi.MIDI_NOTEOFF):
            onNote(event)
        elif event.midiId == midi.MIDI_CONTROLCHANGE:
            event.handled = turnEffect(event.data1, event.data2)
        elif event.midiId == midi.MIDI_PITCHBEND:
            event.handled = turnPitch(event.data1, event.data2)
        return   # le note e il resto: a FL come sempre

    if event.midiChan == TO_BRIDGE_CHANNEL:      # niente per FL: la prova della porta, o i nostri messaggi che tornano
        event.handled = True
        if event.midiId == midi.MIDI_CONTROLCHANGE and event.data1 != CC_PROBE:
            ui.setHintMsg("Mikro Bridge: in MIDI settings l'Output giusto e' \"Mikro MK2 Bridge Luci\"")
        return

    if event.midiChan != CTRL_CHANNEL or event.midiId != midi.MIDI_CONTROLCHANGE:
        return

    cc, value = event.data1, event.data2
    if cc == CC_MODE:
        selectMode(value)
    elif cc == CC_ENCODER:
        transport.globalTransport(midi.FPT_Jog, value - 64, event.pmeFlags)               # posizione / selezione
    elif cc == CC_SHIFT_ENCODER:
        transport.globalTransport(midi.FPT_TempoJog, (value - 64) * 10, event.pmeFlags)   # tempo, 1 BPM a scatto
    elif cc in BUTTONS:
        if value > 0:
            BUTTONS[cc]()
    else:
        return
    event.handled = True


# ------------------------------------------------------------------ avvisi da FL

def OnInit():
    if not onReturnPort():
        sync()


def OnDeInit():
    for cc in list(lastLeds):
        sendLed(cc, False)


def OnProjectLoad(status):
    if status == midi.PL_LoadOk and not onReturnPort():
        sync()


def OnRefresh(flags):
    if onReturnPort():
        return
    if flags & midi.HW_Dirty_LEDs:
        refreshLeds()
        refreshTempo()
    if flags & midi.HW_ChannelEvent:          # canali o plugin cambiati
        padNotes.clear()
    if flags & (midi.HW_ChannelEvent | midi.HW_Dirty_FocusedWindow):
        refreshEffects()                      # lavora solo se il canale selezionato è un altro
