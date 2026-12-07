#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <optional>

namespace fxtend
{

/** Where the loudest moment of a sample is, for the One-shot Anchor's Peak
    button: a position from 0 to 1 in the whole file (as Trim and Anchor
    count), inside the part from trimStart to trimEnd.

    The loudest moment is the short window (windowSeconds) with the most
    energy, so that a single stray click does not win over a real peak; the
    position is then the loudest frame inside that window. Returns nothing for
    silence, an empty trim or no audio.

    Reads the whole trim once: for the message thread, on a click (the longest
    sample is a minute). Not for the audio thread. */
std::optional<double> findSamplePeak (const juce::AudioBuffer<float>& audio, double sampleRate,
                                      double trimStart, double trimEnd, double windowSeconds = 0.01);

} // namespace fxtend
