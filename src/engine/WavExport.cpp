#include "WavExport.h"
#include "../dsp/TimeStretchProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace fxtend
{

bool prepareStretchedSamples (RenderRequest& request, const std::function<bool()>& shouldAbort)
{
    const double bodySeconds = getBodyLengthInSeconds (request);

    for (size_t slot = 0; slot < request.samples.size(); ++slot)
    {
        const auto job = makeStretchJob (request.samples[slot], request.patch.samples[slot], bodySeconds);

        if (! job.isValid())
        {
            request.stretched[slot] = nullptr;
            continue;
        }

        request.stretched[slot] = stretchSample (job, shouldAbort);

        if (shouldAbort && shouldAbort())
            return false;
    }

    return true;
}

juce::Result exportWav (RenderRequest request, const juce::File& target, const WavExportOptions& options,
                        const std::function<bool()>& shouldAbort, const OverwriteConfirmation& confirmation)
{
    request.sampleRate = options.sampleRate;
    request.velocity = (float) juce::jlimit (1, 127, options.velocity) / 127.0f;

    if (! prepareStretchedSamples (request, shouldAbort))
        return juce::Result::fail ("The export was cancelled.");

    const auto rendered = renderOffline (request, shouldAbort);

    if (! rendered.completed)
        return juce::Result::fail ("The export was cancelled.");

    if (rendered.audio.getNumSamples() <= 0)
        return juce::Result::fail ("There is nothing to export.");

    // Written next to the target under a name of its own, so a failed export
    // never leaves a broken file in the target's place - or touches it at all.
    SafeFileWriter file (target);

    if (! file.openedOk())
        return juce::Result::fail ("The file could not be created: " + target.getFullPathName());

    const int bitsPerSample = options.floatingPoint ? 32 : 24;

    {
        std::unique_ptr<juce::OutputStream> stream = file.createStream();

        juce::WavAudioFormat format;
        auto writerOptions = juce::AudioFormatWriterOptions().withSampleRate (options.sampleRate)
                                                             .withNumChannels (2)
                                                             .withBitsPerSample (bitsPerSample);

        if (options.floatingPoint)
            writerOptions = writerOptions.withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);

        auto writer = format.createWriterFor (stream, writerOptions);

        if (writer == nullptr)
            return juce::Result::fail ("This WAV format is not supported.");

        if (! writer->writeFromAudioSampleBuffer (rendered.audio, 0, rendered.audio.getNumSamples()))
            return juce::Result::fail ("The audio could not be written (is the disk full?).");

        // The writer finishes the header as it goes out of scope here, and
        // tells nobody if that fails: finish() below is what knows.
    }

    if (file.finish().failed())
        return juce::Result::fail ("The audio could not be written (is the disk full?).");

    if (shouldAbort && shouldAbort())
        return juce::Result::fail ("The export was cancelled.");

    {
        // Read back what is on the disk before it is given its name.
        // (The WAV reader takes the stream on trust: one that could not be
        // opened must never reach it.)
        auto input = readBackFault().failReadBack.load() ? nullptr : file.getTemporaryFile().createInputStream();

        if (input == nullptr)
            return juce::Result::fail ("The audio could not be written (the file could not be read back).");

        juce::WavAudioFormat format;
        const std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (input.release(), true));

        if (reader == nullptr || reader->lengthInSamples != (juce::int64) rendered.audio.getNumSamples()
            || reader->numChannels != 2 || (int) reader->bitsPerSample != bitsPerSample
            || ! juce::approximatelyEqual (reader->sampleRate, options.sampleRate))
            return juce::Result::fail ("The audio could not be written (is the disk full?).");
    }

    return describePublish (file.publish (confirmation), target);
}

juce::Result describePublish (const PublishResult& result, const juce::File& target)
{
    switch (result.status)
    {
        case PublishResult::Status::ok:
            return juce::Result::ok();

        case PublishResult::Status::targetExists:
            return juce::Result::fail (target.getFileName() + " already exists and was not replaced. Choose another name, or choose the file again to replace it.");

        case PublishResult::Status::targetChanged:
        case PublishResult::Status::unsupported:
        case PublishResult::Status::failed:
            break;
    }

    return juce::Result::fail (result.message);
}

} // namespace fxtend
