#pragma once

// Chord names for display (the editor's readout and chord boxes, 0.6.0).
// Names classify the interval set the Core resolved; they never change what
// is played. Not real-time code (returns std::string).

#include "ChordPresetSystem.h"

#include <string>

namespace chordengine::core
{
// The quality suffix of a resolved chord: "" (major), "m", "7", "maj7", "m7",
// "m7b5", "dim", "dim7", "9", "maj9", "m9", "7b9", "m11", "sus4" ...
std::string chordSuffix(const ResolvedChord& chord);
// Root name + suffix: "Em7", "Bm7b5", "G9".
std::string chordSymbol(const ResolvedChord& chord);
// The scale degree as a Roman numeral, cased by the degree's own triad in the
// scale: "I", "ii", "vii°", "III+".
std::string romanNumeral(ScaleId scale, int degree);
} // namespace chordengine::core
