"""Prova device_MikroBridge.py con un FL Studio finto: python3 tests/test_fl_script.py"""
import importlib.util
import pathlib
import sys
import types
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parent.parent / "fl" / "device_MikroBridge.py"
CALLS = []


def module(name, **members):
    m = types.ModuleType(name)
    m.__dict__.update(members)
    sys.modules[name] = m
    return m


def log(name, result=None):
    def call(*args):
        CALLS.append((name,) + args)
        return result
    return call


class Channel:
    def __init__(self, name, plugin, track, params=()):
        self.name, self.plugin, self.track, self.params = name, plugin, track, list(params)


FLEX = ["Attack", "Release", "Filter cutoff", "Filter resonance", "Reverb mix", "Delay mix"]
FL_KEYS = ["Decay", "Release", "Treble", "Pan/Tremolo"]
RACK = [Channel("Batteria", "FPC", 1, ["Pad 1"]), Channel("Melodia", "FLEX", 2, FLEX), Channel("Atmosfera", "FLEX", 0, FLEX),
        Channel("Accordi", "FL Keys", 4, FL_KEYS), Channel("808", "FLEX", 5, FLEX), Channel("Synth", "Analog Lab V", 6, [""] * 4240)]
TRACKS = ["Master", "Batteria", "Melodia", "Atmosfera", "Accordi", "808", "Synth", "Riverbero", "ECO 1/8"]
FPC_A = [49, 55, 51, 53, 48, 47, 45, 43, 40, 38, 46, 44, 37, 36, 42, 54]     # in disordine, come sui pad
FPC_B = [60, 61, 36]
state = {"selected": 0, "tempo": 140000, "device": "Mikro MK2 Bridge"}     # FL 2026 dà i millesimi
values, routes, eq, pitch = {}, {}, {}, {}


def select(i):
    state["selected"] = i


module("midi", MIDI_CONTROLCHANGE=0xB0, MIDI_NOTEON=0x90, MIDI_NOTEOFF=0x80, MIDI_PITCHBEND=0xE0, FPT_Play=10, FPT_Stop=11,
       FPT_Record=12, FPT_Jog=0, FPT_TempoJog=105, FPT_Metronome=110, PL_LoadOk=100, HW_Dirty_LEDs=256, HW_ChannelEvent=65536, HW_Dirty_FocusedWindow=32)
module("device", isAssigned=lambda: True, getName=lambda: state["device"], midiOutMsg=log("out"))
module("general", undoUp=log("undo"), undoDown=log("redo"))
module("mixer", getCurrentTempo=lambda: state["tempo"], trackCount=lambda: len(TRACKS), getTrackName=lambda i: TRACKS[i],
       getRouteSendActive=lambda a, b: (a, b) in routes, getRouteToLevel=lambda a, b: routes[a, b],
       getEqBandCount=lambda: 3, getEqGain=lambda t, b: eq.get((t, b, "gain"), 0.5),
       getEqFrequency=lambda t, b: eq.get((t, b, "freq"), 0.85),
       setEqGain=lambda t, b, v: eq.__setitem__((t, b, "gain"), v), setEqFrequency=lambda t, b, v: eq.__setitem__((t, b, "freq"), v),
       setRouteTo=lambda a, b, on: routes.setdefault((a, b), 0.8), afterRoutingChanged=log("routing"),
       setRouteToLevel=lambda a, b, level: routes.__setitem__((a, b), level) if (a, b) in routes else 1 / 0)
module("transport", globalTransport=log("transport"), start=log("start"), stop=log("stop"), record=log("record"), isPlaying=lambda: 0, isRecording=lambda: 0)
module("ui", isMetronomeEnabled=lambda: 0, setHintMsg=log("hint"))
module("channels", channelCount=lambda: len(RACK), selectedChannel=lambda: state["selected"], selectOneChannel=select,
       getChannelName=lambda i: RACK[i].name, setChannelVolume=log("volume"), setChannelPan=log("pan"),
       getChannelVolume=lambda i: 0.78, getChannelPan=lambda i: 0.0, getChannelPitch=lambda i: pitch.get(i, 0.0),
       setChannelPitch=lambda i, v: pitch.__setitem__(i, v), getTargetFxTrack=lambda i: RACK[i].track)
module("plugins", isValid=lambda i: True, getPluginName=lambda i: RACK[i].plugin, getParamCount=lambda i: len(RACK[i].params),
       getParamName=lambda p, i: RACK[i].params[p], getParamValue=lambda p, i: values.get((i, p), 0.5),
       setParamValue=lambda v, p, i: values.__setitem__((i, p), v),
       getPadInfo=lambda ch, slot, option, pad=-1: len(FPC_A + FPC_B) if option == 0 else (FPC_A + FPC_B)[pad])

spec = importlib.util.spec_from_file_location("device_MikroBridge", SCRIPT)
script = importlib.util.module_from_spec(spec)
spec.loader.exec_module(script)


def message(kind, channel, data1, data2):
    event = types.SimpleNamespace(midiId=kind, midiChan=channel, data1=data1, data2=data2, pmeFlags=0, handled=False)
    script.OnMidiMsg(event)
    return event


class ScriptTest(unittest.TestCase):
    def setUp(self):
        state.update(selected=0, tempo=140000, device="Mikro MK2 Bridge")
        values.clear()
        routes.clear()
        eq.clear()
        pitch.clear()
        script.OnInit()
        CALLS.clear()

    def test_idle_costs_nothing(self):
        self.assertFalse(hasattr(script, "OnIdle"))
        script.OnRefresh(256)
        script.OnRefresh(1 | 32 | 4096)
        self.assertEqual(CALLS, [])          # niente è cambiato: niente MIDI

    def test_init_sends_tempo_and_asks_mode(self):
        script.OnInit()
        sent = [(m[1] >> 8 & 127, m[1] >> 16) for m in CALLS]
        self.assertIn((118, 1400 >> 7), sent)
        self.assertIn((119, 1400 & 127), sent)
        self.assertEqual(sent[-1], (117, 127))
        state["tempo"] = 90.5                # altre versioni: BPM
        CALLS.clear()
        script.OnRefresh(256)
        self.assertEqual([m[1] >> 16 for m in CALLS], [905 >> 7, 905 & 127])

    def test_mode_selects_channel_by_name(self):
        for mode, channel in enumerate((0, 4, 1, 3)):
            self.assertTrue(message(0xB0, 15, 117, mode).handled)
            self.assertEqual(state["selected"], channel)

    def test_renamed_channel_is_found_by_mixer_track(self):
        """Cambiando strumento FL rinomina il canale, non la traccia del mixer."""
        saved = [c.name for c in RACK]
        try:
            RACK[1].name, RACK[3].name, RACK[4].name = "Surge XT #2", "Surge XT", "FLEX"
            RACK[5].name = "808 Kick"          # nome simile, ma è un altro suono
            for mode, channel in enumerate((0, 4, 1, 3)):
                message(0xB0, 15, 117, mode)
                self.assertEqual(state["selected"], channel)
            RACK[2].name = "Melodia"           # il nome del canale vince sulla traccia
            message(0xB0, 15, 117, 2)
            self.assertEqual(state["selected"], 2)
        finally:
            for c, name in zip(RACK, saved):
                c.name = name

    def test_missing_channel_is_said(self):
        TRACKS[2], name, RACK[1].name = "Altro", RACK[1].name, "Surge XT"
        try:
            message(0xB0, 15, 117, 2)
        finally:
            TRACKS[2], RACK[1].name = "Melodia", name
        self.assertEqual(state["selected"], 0)
        self.assertIn("Melodia", CALLS[-1][1])

    def test_fpc_notes_follow_the_kit(self):
        played = [message(0x90, 0, 36 + pad, 100).data1 for pad in range(16)]
        self.assertEqual(played, [36, 37, 38, 40, 42, 43, 44, 45, 46, 47, 48, 49, 51, 53, 54, 55])
        self.assertEqual(message(0x80, 0, 36 + 3, 0).data1, 40)
        self.assertEqual(message(0x90, 0, 52, 100).data1, 60)      # secondo banco
        self.assertFalse(message(0x90, 0, 40, 100).handled)
        state["selected"] = 1
        self.assertEqual(message(0x90, 0, 39, 100).data1, 39)      # sugli altri strumenti non tocca niente

    def info(self, mode):
        """Cosa sa il ponte dopo PAD MODE: {effetto: (valore, iniziale)}; iniziale None = c'è ma non si sa."""
        CALLS.clear()
        message(0xB0, 15, 117, mode)
        sent = {c[1] >> 8 & 127: c[1] >> 16 for c in CALLS if c[0] == "out" and c[1] & 15 == 14}
        self.assertIn(96, sent)
        return {fx: (sent.get(fx), sent.get(32 + fx)) for fx in range(1, 11) if sent[64 + fx]}

    def test_only_effects_the_channel_has(self):
        self.assertEqual(sorted(self.info(0)), [1, 4, 5, 7, 8])                 # FPC: filtro (mixer), volume, pan, riverbero, eco
        self.assertEqual(sorted(self.info(1)), [1, 2, 4, 5, 7, 8, 9, 10])       # FLEX
        self.assertEqual(sorted(self.info(3)), [1, 4, 5, 7, 8, 10])             # FL Keys: filtro dal mixer
        TRACKS[7], saved = "Altro", TRACKS[7]
        self.assertNotIn(7, self.info(0))                                       # senza la traccia Riverbero
        TRACKS[7] = saved

    def test_knob_starts_from_the_sound(self):
        info = self.info(2)
        self.assertEqual(info[4], (99, 99))
        self.assertEqual(info[5], (64, 64))
        self.assertEqual(info[1], (48, 48))                                     # 0,5 tra 0,2 e 1
        self.assertEqual(info[7], (0, 0))
        message(0xB0, 0, 74, 0)
        self.assertAlmostEqual(values[1, 2], 0.2)                               # il fondo non è silenzio
        message(0xB0, 0, 73, 127)
        self.assertAlmostEqual(values[1, 0], 0.6)
        self.assertEqual(self.info(2)[1], (0, 48))                              # si ricorda da dove era partito
        message(0xB0, 0, 74, 48)
        self.assertEqual(values[1, 2], 0.5)                                     # premuta: valore esatto

    def test_sends(self):
        self.info(2)
        message(0xB0, 0, 91, 127)
        message(0xB0, 0, 93, 0)
        self.assertEqual(routes, {(2, 7): 0.8, (2, 8): 0.0})
        self.assertEqual(self.info(2)[7], (127, 0))

    def test_volume_and_pan(self):
        for cc, value in ((7, 127), (10, 0), (10, 65), (10, 127), (10, 64)):
            self.assertTrue(message(0xB0, 0, cc, value).handled)
        done = [c for c in CALLS if c[0] in ("volume", "pan")]
        self.assertEqual([c[2] for c in done], [1.0, -1.0, 1 / 63.0, 1.0, 0.0])

    def test_channel_picked_by_hand(self):
        state["selected"] = 5                # VST: il CC vero, da un valore che FL non sa dire
        CALLS.clear()
        script.OnRefresh(32)
        self.assertTrue(CALLS)
        for cc in (1, 11, 71, 72, 73, 74):
            self.assertTrue(message(0xB0, 0, cc, 127).handled)
            self.assertEqual(values[5, 4096 + cc], 1.0)
        CALLS.clear()
        script.OnRefresh(32)
        self.assertEqual(CALLS, [])          # stesso canale: niente da fare
        state["selected"] = 0
        self.assertFalse(message(0xB0, 0, 73, 64).handled)         # FPC non ha l'attacco: passa a FL

    def test_own_messages_coming_back_do_nothing(self):
        """Output di FL sulla porta dei tasti: tutto quello che lo script manda gli torna in ingresso."""
        script.transport.isRecording = lambda: 1
        try:
            script.OnInit()
            script.selectMode(2)
        finally:
            script.transport.isRecording = lambda: 0
        sent = [c[1] for c in CALLS if c[0] == "out"]
        self.assertIn(0xB0 + 14 + (21 << 8) + (127 << 16), sent)       # c'è anche la luce di REC
        CALLS.clear()
        for m in sent:
            self.assertTrue(message(0xB0, m & 15, m >> 8 & 127, m >> 16).handled)
        self.assertEqual({c[0] for c in CALLS}, {"hint"})

    def test_lights_port_never_plays(self):
        state["device"] = "Mikro MK2 Bridge Luci"
        self.assertTrue(message(0xB0, 15, 21, 127).handled)        # la luce di REC non è una pressione
        script.OnInit()
        script.OnRefresh(0xFFFFF)
        self.assertEqual(CALLS, [])

    def test_mixer_filter(self):
        self.assertEqual(self.info(3)[1], (127, 127))              # tutto aperto
        message(0xB0, 0, 74, 0)
        self.assertEqual(eq[4, 2, "gain"], 0.0)
        self.assertAlmostEqual(eq[4, 2, "freq"], 0.45)
        self.assertEqual(self.info(3)[1], (0, 127))                # cambiare modo non perde il punto di partenza
        message(0xB0, 0, 74, 127)
        self.assertEqual((eq[4, 2, "gain"], eq[4, 2, "freq"]), (0.5, 0.85))

    def test_pitch(self):
        pitch[0] = 0.25                      # canale già accordato: il centro è lì
        self.assertTrue(message(0xE0, 0, 0, 96).handled)
        self.assertEqual(pitch[0], 0.75)
        message(0xE0, 0, 0, 0)
        self.assertEqual(pitch[0], -0.75)
        message(0xE0, 0, 0, 64)
        self.assertEqual(pitch[0], 0.25)

    def test_buttons(self):
        for cc in (20, 21, 22, 23, 24):      # una pressione = un comando solo, il rilascio non fa niente
            message(0xB0, 15, cc, 127)
            self.assertTrue(message(0xB0, 15, cc, 0).handled)
        self.assertEqual([c for c in CALLS if c[0] != "hint"], [("start",), ("record",), ("stop",), ("undo",), ("transport", 110, 1)])
        self.assertTrue(message(0xB0, 14, 98, 0).handled)          # prova della porta: si ferma qui
        self.assertFalse(message(0xB0, 15, 36, 127).handled)       # F1: libero


if __name__ == "__main__":
    unittest.main()
