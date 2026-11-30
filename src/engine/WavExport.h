#pragma once

#include "OfflineRenderer.h"
#include "../SafeFile.h"

#include <juce_core/juce_core.h>

namespace fxtend
{

struct WavExportOptions
{
    double sampleRate = 48000.0;        // 44100, 48000, 96000 ...
    bool floatingPoint = false;         // false: 24-bit PCM, true: 32-bit float
    int velocity = 100;                 // 1..127
};

/** Renders, for every sample layer in Stretch mode, audio stretched for
    exactly this request's tempo and length, replacing whatever the request
    carried. Returns false if aborted. Not for the audio thread. */
bool prepareStretchedSamples (RenderRequest& request, const std::function<bool()>& shouldAbort = {});

/** Renders the request's FX - the body plus, in Natural mode, its tail - and
    writes it as a stereo WAV. The request's tempo is used as a fixed tempo.
    Not for the audio thread.

    The file appears under its name only when all of it has been written and
    read back (see SafeFileWriter). Without a confirmation it is only ever a
    new file: a file that already has the name is left alone and the export
    fails. With one, exactly the file the user agreed to replace is replaced. */
juce::Result exportWav (RenderRequest request, const juce::File& target, const WavExportOptions& options,
                        const std::function<bool()>& shouldAbort = {}, const OverwriteConfirmation& confirmation = {});

/** What a failed publish is called in a message to the user. */
juce::Result describePublish (const PublishResult& result, const juce::File& target);

} // namespace fxtend
