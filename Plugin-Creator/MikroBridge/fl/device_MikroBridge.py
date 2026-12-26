# name=Mikro Bridge
# supportedDevices=Mikro MK2 Bridge
# Script controller di FL Studio per Mikro Bridge (Maschine Mikro MK2 senza software NI).
# Lavora solo quando succede qualcosa: niente OnIdle, che FL chiama una cinquantina di volte al secondo.
#
# Cosa fa:
#   PAD MODE       seleziona il canale "Batteria", "808", "Melodia" o "Accordi" (lo cerca per nome)
#   PLAY REC RESTART (stop)   GRID (metronomo)   ERASE e SHIFT + pad 1 (annulla)   SHIFT + pad 2 (ripeti)
#   manopola       volume e pan del canale, filtro e altri effetti sul plugin; effetto "FL" = scorri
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

CC_VOLUME, CC_PAN = 7, 10
# Effetti della manopola sui plugin di FL (FLEX...): si cerca un parametro che contenga una di queste parole.
# Sui VST si manda invece il CC vero, che FL espone come parametro 4096 + CC.
KNOB_PARAMS = {
    74: ("cutoff", "filter freq"),
    71: ("resonance", "filter res"),
    91: ("reverb mix", "reverb level", "reverb wet", "reverb"),
    93: ("delay mix", "delay level", "delay wet", "delay", "chorus"),
    73: ("attack",),
    72: ("release",),
    1: ("mod wheel", "modulation"),
    11: ("expression",),
}
VST_PARAM_COUNT, VST_FIRST_CC = 4240, 4096
MAX_PARAMS = 512          # oltre non si cerca: nessun plugin di FL ne ha tanti

FIRST_DRUM_NOTE = 36      # il ponte manda C1 e seguenti, consecutive

lastLeds = {}
lastTempo = [0]
paramCache = {}           # (canale, plugin, CC) -> indice del parametro, o None
padNotes = {}             # canale -> note dei pad di FPC, dalla più bassa


# ------------------------------------------------------------------ verso il ponte

def sendCC(cc, value):
    if device.isAssigned():
        device.midiOutMsg(midi.MIDI_CONTROLCHANGE + CTRL_CHANNEL + (cc << 8) + (value << 16))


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
    paramCache.clear()
    padNotes.clear()
    refreshLeds()
    refreshTempo()
    sendCC(CC_MODE, 127)


# ------------------------------------------------------------------ canali e plugin

def selectedChannel():
    return channels.selectedChannel() if channels.channelCount() > 0 else -1


def selectMode(mode):
    if not 0 <= mode < len(MODE_CHANNELS):
        return
    wanted = MODE_CHANNELS[mode]
    names = [channels.getChannelName(i).strip().lower() for i in range(channels.channelCount())]
    match = [i for i, n in enumerate(names) if n == wanted] or [i for i, n in enumerate(names) if n.startswith(wanted)]
    if match:
        channels.selectOneChannel(match[0])
    else:
        ui.setHintMsg("Mikro Bridge: manca un canale di nome " + wanted.capitalize())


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


def findParam(channel, name, cc):
    key = (channel, name, cc)
    if key not in paramCache:
        count = plugins.getParamCount(channel)
        found = None
        if count >= VST_PARAM_COUNT:
            found = VST_FIRST_CC + cc
        else:
            names = [plugins.getParamName(i, channel).lower() for i in range(min(count, MAX_PARAMS))]
            for word in KNOB_PARAMS[cc]:
                match = [i for i, n in enumerate(names) if word in n]
                if match:
                    found = match[0]
                    break
        paramCache[key] = found
    return paramCache[key]


def turnEffect(cc, value):
    """True se l'effetto è arrivato al canale. Se no il CC prosegue in FL come un CC qualunque."""
    channel = selectedChannel()
    if channel < 0:
        return False
    if cc == CC_VOLUME:
        channels.setChannelVolume(channel, value / 127.0)
        return True
    if cc == CC_PAN:
        channels.setChannelPan(channel, max(-1.0, min(1.0, (value - 64) / 63.0)))
        return True
    if cc not in KNOB_PARAMS or not plugins.isValid(channel):
        return False
    param = findParam(channel, pluginName(channel), cc)
    if param is None:
        return False
    plugins.setParamValue(value / 127.0, param, channel)
    return True


# ------------------------------------------------------------------ messaggi dal ponte

def onNote(event):
    notes = fpcNotes(selectedChannel())
    pad = event.data1 - FIRST_DRUM_NOTE
    if 0 <= pad < len(notes):
        event.data1 = notes[pad]     # la nota prosegue verso FL, cambiata


def transportButton(command):
    """Comandi di FL che vogliono premuto e rilasciato (2 = premuto, 0 = rilasciato)."""
    return lambda pressed, flags: transport.globalTransport(command, 2 if pressed else 0, flags)


def onPress(action):
    return lambda pressed, flags: action() if pressed else None


BUTTONS = {
    CC_PLAY: transportButton(midi.FPT_Play),
    CC_REC: transportButton(midi.FPT_Record),
    CC_RESTART: transportButton(midi.FPT_Stop),
    CC_GRID: transportButton(midi.FPT_Metronome),
    CC_ERASE: onPress(general.undoUp),
    CC_UNDO: onPress(general.undoUp),
    CC_REDO: onPress(general.undoDown),
}


def OnMidiMsg(event):
    if event.midiChan == PAD_CHANNEL:
        if event.midiId in (midi.MIDI_NOTEON, midi.MIDI_NOTEOFF):
            onNote(event)
        elif event.midiId == midi.MIDI_CONTROLCHANGE and turnEffect(event.data1, event.data2):
            event.handled = True
        return   # note, pitch bend e il resto: a FL come sempre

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
        BUTTONS[cc](value > 0, event.pmeFlags)
    else:
        return
    event.handled = True


# ------------------------------------------------------------------ avvisi da FL

def OnInit():
    sync()


def OnDeInit():
    for cc in list(lastLeds):
        sendLed(cc, False)


def OnProjectLoad(status):
    if status == midi.PL_LoadOk:
        sync()


def OnRefresh(flags):
    if flags & midi.HW_Dirty_LEDs:
        refreshLeds()
        refreshTempo()
    if flags & midi.HW_ChannelEvent:    # canali o plugin cambiati: le ricerche fatte non valgono più
        paramCache.clear()
        padNotes.clear()
