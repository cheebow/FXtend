#pragma once

#include "SafeFile.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_graphics/juce_graphics.h>

#include <cstdlib>
#include <functional>

namespace fxtest
{

/** Where the development tools among the tests - "[.snapshot]", "[.presets]",
    "[.render]" - put their pictures and WAV files (LEGACY-012).

    They used to delete whatever had the name and then write, so a run pointed
    at the wrong folder destroyed what was there, and a run that failed half
    way left neither the old file nor a new one. Now:

      - a file that exists is left alone and the run fails, saying which file;
      - to replace the files of an earlier run, say so: FXTEND_RENDER_OVERWRITE=1;
      - either way a file gets its name only when all of it is written, the old
        one stays until that moment, and two runs writing to one folder cannot
        mix their output or remove each other's (see SafeFileWriter).

    What is written - the picture, the audio - is unchanged. */
class DevelopmentOutput
{
public:
    DevelopmentOutput (const juce::File& folderToUse, bool overwriteExisting)
        : folder (folderToUse), overwrite (overwriteExisting)
    {
    }

    /** The folder named by FXTEND_RENDER_DIR (which must be set), created if
        need be; replacing files only if FXTEND_RENDER_OVERWRITE is 1. */
    static DevelopmentOutput fromEnvironment()
    {
        const char* directory = std::getenv ("FXTEND_RENDER_DIR");
        const char* replace = std::getenv ("FXTEND_RENDER_OVERWRITE");
        return { directory != nullptr ? juce::File (directory) : juce::File(), replace != nullptr && juce::String (replace) == "1" };
    }

    bool isValid() const    { return folder != juce::File() && (folder.isDirectory() || folder.createDirectory().wasOk()); }

    /** Call before the work starts: fails if a file of one of these names is
        in the way, so that a run either writes all of its files or none. */
    juce::Result checkNames (const juce::StringArray& names) const
    {
        if (! isValid())
            return juce::Result::fail ("FXTEND_RENDER_DIR is not set to a folder that can be used.");

        if (! overwrite)
            for (const auto& name : names)
                if (folder.getChildFile (name).exists())
                    return inTheWay (folder.getChildFile (name));

        return juce::Result::ok();
    }

    juce::Result write (const juce::String& name, const std::function<bool (juce::OutputStream&)>& writeContents) const
    {
        if (! isValid())
            return juce::Result::fail ("FXTEND_RENDER_DIR is not set to a folder that can be used.");

        const auto file = folder.getChildFile (name);

        // What is to be replaced is the file that is there now - not one that
        // another run puts there while this one is still writing.
        const auto existing = fxtend::FileStamp::of (file);

        if (existing.exists && ! overwrite)
            return inTheWay (file);

        fxtend::SafeFileWriter writer (file);

        if (! writer.openedOk())
            return juce::Result::fail ("Nothing can be written in " + folder.getFullPathName());

        {
            const auto stream = writer.createStream();

            if (! writeContents (*stream))
                return juce::Result::fail (name + " could not be written.");
        }

        if (writer.finish().failed())
            return juce::Result::fail (name + " could not be written (is the disk full?).");

        const auto published = existing.exists ? writer.publishReplacing (existing) : writer.publishAsNew();

        if (published.status == fxtend::PublishResult::Status::targetExists)
            return inTheWay (file);

        return published.toResult();
    }

    juce::Result writePng (const juce::String& name, const juce::Image& image) const
    {
        if (! image.isValid())
            return juce::Result::fail (name + ": there is no picture to write.");

        return write (name, [&image] (juce::OutputStream& stream) { return juce::PNGImageFormat().writeImageToStream (image, stream); });
    }

    juce::Result writeWav (const juce::String& name, const juce::AudioBuffer<float>& audio, double sampleRate) const
    {
        return write (name, [&] (juce::OutputStream& stream)
        {
            // The writer wants a stream of its own to delete; this one passes everything on.
            struct Forward final : juce::OutputStream
            {
                explicit Forward (juce::OutputStream& t) : target (t) {}
                bool write (const void* data, size_t size) override     { return target.write (data, size); }
                void flush() override                                   { target.flush(); }
                juce::int64 getPosition() override                      { return target.getPosition(); }
                bool setPosition (juce::int64 position) override        { return target.setPosition (position); }
                juce::OutputStream& target;
            };

            std::unique_ptr<juce::OutputStream> forward = std::make_unique<Forward> (stream);
            juce::WavAudioFormat format;
            const auto writer = format.createWriterFor (forward, juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                                                                                 .withNumChannels (audio.getNumChannels())
                                                                                                 .withBitsPerSample (24));

            return writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        });
    }

    const juce::File folder;
    const bool overwrite;

private:
    static juce::Result inTheWay (const juce::File& file)
    {
        return juce::Result::fail (file.getFullPathName() + " already exists and was not replaced. Use an empty folder, or set "
                                   "FXTEND_RENDER_OVERWRITE=1 to replace the files of an earlier run.");
    }
};

} // namespace fxtest
