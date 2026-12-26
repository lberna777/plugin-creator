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
    def __init__(self, name, plugin, params=()):
        self.name, self.plugin, self.params = name, plugin, list(params)


RACK = [Channel("Batteria", "FPC"), Channel("Melodia", "FLEX", ["Volume", "Filter cutoff", "Filter resonance", "Reverb on", "Reverb mix"]),
        Channel("Atmosfera", "FLEX"), Channel("Accordi", "Analog Lab V", [""] * 4240), Channel("808", "FLEX")]
FPC_A = [49, 55, 51, 53, 48, 47, 45, 43, 40, 38, 46, 44, 37, 36, 42, 54]     # in disordine, come sui pad
FPC_B = [60, 61, 36]
state = {"selected": 0, "tempo": 140.0}


def select(i):
    state["selected"] = i


module("midi", MIDI_CONTROLCHANGE=0xB0, MIDI_NOTEON=0x90, MIDI_NOTEOFF=0x80, MIDI_PITCHBEND=0xE0, FPT_Play=10, FPT_Stop=11,
       FPT_Record=12, FPT_Jog=0, FPT_TempoJog=105, FPT_Metronome=110, PL_LoadOk=100, HW_Dirty_LEDs=256, HW_ChannelEvent=65536)
module("device", isAssigned=lambda: True, midiOutMsg=log("out"))
module("general", undoUp=log("undo"), undoDown=log("redo"))
module("mixer", getCurrentTempo=lambda: state["tempo"])
module("transport", globalTransport=log("transport"), isPlaying=lambda: 0, isRecording=lambda: 0)
module("ui", isMetronomeEnabled=lambda: 0, setHintMsg=log("hint"))
module("channels", channelCount=lambda: len(RACK), selectedChannel=lambda: state["selected"], selectOneChannel=select,
       getChannelName=lambda i: RACK[i].name, setChannelVolume=log("volume"), setChannelPan=log("pan"))
module("plugins", isValid=lambda i: True, getPluginName=lambda i: RACK[i].plugin, getParamCount=lambda i: len(RACK[i].params),
       getParamName=lambda p, i: RACK[i].params[p], setParamValue=log("param"),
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
        state.update(selected=0, tempo=140.0)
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
        state["tempo"] = 90500               # in millesimi
        CALLS.clear()
        script.OnRefresh(256)
        self.assertEqual([m[1] >> 16 for m in CALLS], [905 >> 7, 905 & 127])

    def test_mode_selects_channel_by_name(self):
        for mode, channel in enumerate((0, 4, 1, 3)):
            self.assertTrue(message(0xB0, 15, 117, mode).handled)
            self.assertEqual(state["selected"], channel)

    def test_fpc_notes_follow_the_kit(self):
        played = [message(0x90, 0, 36 + pad, 100).data1 for pad in range(16)]
        self.assertEqual(played, [36, 37, 38, 40, 42, 43, 44, 45, 46, 47, 48, 49, 51, 53, 54, 55])
        self.assertEqual(message(0x80, 0, 36 + 3, 0).data1, 40)
        self.assertEqual(message(0x90, 0, 52, 100).data1, 60)      # secondo banco
        self.assertFalse(message(0x90, 0, 40, 100).handled)
        state["selected"] = 1
        self.assertEqual(message(0x90, 0, 39, 100).data1, 39)      # sugli altri strumenti non tocca niente

    def test_knob(self):
        self.assertTrue(message(0xB0, 0, 7, 127).handled)
        message(0xB0, 0, 10, 0)
        message(0xB0, 0, 10, 64)
        message(0xB0, 0, 10, 127)
        self.assertEqual(CALLS, [("volume", 0, 1.0), ("pan", 0, -1.0), ("pan", 0, 0.0), ("pan", 0, 1.0)])
        CALLS.clear()
        state["selected"] = 1                # plugin di FL: per nome
        message(0xB0, 0, 74, 127)
        message(0xB0, 0, 91, 0)
        self.assertEqual(CALLS, [("param", 1.0, 1, 1), ("param", 0.0, 4, 1)])
        self.assertFalse(message(0xB0, 0, 73, 64).handled)         # non ce l'ha: passa a FL
        CALLS.clear()
        state["selected"] = 3                # VST: il CC vero
        for cc in (1, 11, 71, 72, 73, 74, 91, 93):
            self.assertTrue(message(0xB0, 0, cc, 127).handled)
            self.assertEqual(CALLS.pop(), ("param", 1.0, 4096 + cc, 3))
        self.assertFalse(message(0xE0, 0, 0, 64).handled)          # pitch bend: lo fa FL

    def test_buttons(self):
        message(0xB0, 15, 20, 127)
        message(0xB0, 15, 20, 0)
        message(0xB0, 15, 23, 127)
        message(0xB0, 15, 23, 0)
        self.assertEqual(CALLS, [("transport", 10, 2, 0), ("transport", 10, 0, 0), ("undo",)])
        self.assertFalse(message(0xB0, 15, 36, 127).handled)       # F1: libero


if __name__ == "__main__":
    unittest.main()
