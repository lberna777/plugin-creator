// Atmosfere: al posto di tonalità e scala si sceglie "Cupo", "Cattivo", "Triste"... e tutti i modi intonati
// (808, melodia, accordi) la seguono. Senza JUCE, solo interi: si prova in MikroCoreTests.
#pragma once

#include "Scales.h"

namespace mikro
{
enum class Mode { Drums = 0, Bass = 1, Melody = 2, Chords = 3 };   // PAD MODE li gira in quest'ordine
inline constexpr int kNumModes = 4;

inline constexpr int kLoopRows = 4, kLoopSteps = 4;

struct Mood
{
    const char* name;        // sulla finestra
    const char* shortName;   // sul display
    int root;                // tonica 0..11
    int scale;               // indice in scales::kScales
    // Accordi: ogni fila di pad (dal basso) è un giro pronto, da sinistra a destra. Gradi 0 = I.
    // Solo accordi maggiori o minori: diminuiti e aumentati restano fuori (lo controllano i test).
    int loops[kLoopRows][kLoopSteps];
};

// Solo le cinque scale di Synth Palace: Major, Natural minor, Harmonic minor, Dorian, Mixolydian
inline constexpr int kNumMoods = 6;
inline constexpr Mood kMoods[kNumMoods] {
    { "Cupo",      "CUPO",     0, 3,  { { 0, 3, 4, 0 }, { 0, 5, 3, 4 }, { 0, 4, 5, 3 }, { 5, 4, 0, 0 } } },   // minore armonica
    { "Cattivo",   "CATTIVO",  1, 2,  { { 0, 5, 0, 6 }, { 0, 6, 5, 6 }, { 0, 5, 3, 0 }, { 3, 5, 0, 0 } } },   // minore
    { "Triste",    "TRISTE",   9, 2,  { { 0, 5, 2, 6 }, { 0, 3, 5, 4 }, { 5, 6, 0, 2 }, { 3, 0, 5, 6 } } },   // minore
    { "Notturno",  "NOTTURNO", 2, 5,  { { 0, 3, 0, 6 }, { 0, 6, 3, 0 }, { 0, 2, 6, 3 }, { 1, 3, 0, 0 } } },   // dorica
    { "Sognante",  "SOGNANTE", 5, 8,  { { 0, 6, 3, 0 }, { 0, 4, 3, 0 }, { 5, 3, 0, 6 }, { 3, 6, 0, 0 } } },   // misolidia
    { "Allegro",   "ALLEGRO",  0, 1,  { { 0, 4, 5, 3 }, { 5, 3, 0, 4 }, { 0, 5, 3, 4 }, { 3, 4, 0, 0 } } },   // maggiore
};

inline const Mood& mood (int i) noexcept { return kMoods[(i >= 0 && i < kNumMoods) ? i : 0]; }

inline int moodRoot (int m, int transpose) noexcept { return scales::mod (mood (m).root + transpose, 12); }

// Lo spostamento (-5..+6) che porta l'atmosfera sulla tonica scelta: 0 = C ... 11 = B
inline int transposeForRoot (int m, int root) noexcept
{
    const int d = scales::mod (root - mood (m).root, 12);
    return d > 6 ? d - 12 : d;
}

// Nomi inglesi delle scale, gli stessi che si leggono in Synth Palace (Major, Natural minor...)
inline const char* englishScale (int scale) noexcept
{
    switch (scale)
    {
        case 1:  return "MAJOR";
        case 2:  return "NATURAL MINOR";
        case 3:  return "HARM. MINOR";   // intero non sta accanto al pianoforte
        case 5:  return "DORIAN";
        case 8:  return "MIXOLYDIAN";
        default: return scales::get (scale).shortName;
    }
}

// "F# NATURAL MINOR": la tonalità vera, da scegliere uguale in un altro strumento
inline std::string keyName (int m, int transpose)
{
    return std::string (scales::kRootNames[moodRoot (m, transpose)]) + " " + englishScale (mood (m).scale);
}

// "TRISTE F# NATURAL MINOR"
inline std::string moodLabel (int m, int transpose) { return std::string (mood (m).shortName) + " " + keyName (m, transpose); }

// Tonica rispetto alla nota base: -5..+6, così cambiando atmosfera il registro resta quello
inline int rootOffset (int m, int transpose) noexcept
{
    const int r = moodRoot (m, transpose);
    return r > 6 ? r - 12 : r;
}

// Melodia: solo note che stanno bene tutte insieme, dal pad 1 in su
inline int melodicNote (int m, int transpose, int base, int pad) noexcept
{
    return base + rootOffset (m, transpose) + scales::consonantDegreeToSemitones (mood (m).scale, pad);
}

// 808: la tonica sta sempre dalla nota base in su. Sotto il Do a 33 Hz le casse non la fanno sentire
// (gli 808 di FLEX suonano due ottave sotto la nota MIDI: la base 48 esce a 33 Hz)
inline int bassNote (int m, int transpose, int base, int pad) noexcept
{
    return base + moodRoot (m, transpose) + scales::consonantDegreeToSemitones (mood (m).scale, pad);
}

inline bool inMood (int m, int transpose, int note) noexcept
{
    return scales::inConsonant (mood (m).scale, moodRoot (m, transpose), note);
}

inline int chordDegree (int m, int pad) noexcept { return mood (m).loops[(pad / kLoopSteps) % kLoopRows][pad % kLoopSteps]; }

// Le tre note dell'accordo del pad, dalla fondamentale
struct PadChord { int notes[3]; };

inline PadChord padChord (int m, int transpose, int base, int pad) noexcept
{
    const auto c = scales::chordForPad (mood (m).scale, chordDegree (m, pad));
    // i gradi alti scendono di un'ottava: gli accordi del giro restano vicini, senza salti
    const int shift = base + rootOffset (m, transpose) - (c.notes[0] > 6 ? 12 : 0);
    return { { c.notes[0] + shift, c.notes[1] + shift, c.notes[2] + shift } };
}

inline std::string padChordName (int m, int transpose, int pad)
{
    return scales::chordName (mood (m).scale, moodRoot (m, transpose), chordDegree (m, pad));
}
} // namespace mikro
