#include "SampleManager.h"
#include "../SafeFile.h"
#include "../Storage.h"

#include <cheebow/audio/SafeFile.h>

#include <juce_cryptography/juce_cryptography.h>

namespace fxtend
{

SampleManager::SampleManager() : SampleManager (getDefaultDirectory()) {}

SampleManager::SampleManager (const juce::File& directoryToUse) : directory (directoryToUse)
{
    formats.registerFormat (new juce::WavAudioFormat(), true);
    formats.registerFormat (new juce::AiffAudioFormat(), false);
}

juce::File SampleManager::getDefaultDirectory()
{
    return getAppDataDirectory().getChildFile ("Samples");
}

bool SampleManager::hasSupportedExtension (const juce::File& file)
{
    return file.hasFileExtension ("wav;aif;aiff");
}

namespace
{
    // The sample rate comes from the file header. Outside this range it is
    // either damaged or made to make "60 seconds" mean gigabytes of memory.
    bool isReadable (const juce::AudioFormatReader* reader) noexcept
    {
        return reader != nullptr && reader->lengthInSamples > 0
               && reader->sampleRate >= 4000.0 && reader->sampleRate <= 768000.0;
    }
}

juce::String SampleManager::hashFile (const juce::File& file)
{
    return juce::SHA256 (file).toHexString();
}

namespace
{
    namespace kitfiles = cheebow::audio::files;

    // A file outside the managed folder (the place a sample came from: a path
    // out of a project or a preset, or a file the user picked). It is opened
    // first and then checked, so what is read is what was checked: a regular
    // file of at most maxBytes. A FIFO, a device or a folder is refused without
    // reading (no waiting, no endless read), and no more than maxBytes is read.
    // A link to a regular file is followed, as before.
    class OutsideFileStream final : public juce::InputStream
    {
    public:
        OutsideFileStream (const juce::File& file, juce::int64 maxBytes)
            : reader (file.getFullPathName().toStdString(), maxBytes, kitfiles::LinkPolicy::follow) {}

        kitfiles::ReadStatus status() const noexcept   { return reader.status(); }
        bool readWholeUnchanged()                      { return reader.finish() == kitfiles::ReadStatus::ok; }

        juce::int64 getTotalLength() override          { return reader.size(); }
        bool isExhausted() override                    { return ended || reader.status() != kitfiles::ReadStatus::ok; }
        juce::int64 getPosition() override             { return position; }
        bool setPosition (juce::int64) override        { return false; }

        int read (void* destination, int maxBytesToRead) override
        {
            const auto count = reader.read (destination, maxBytesToRead);

            if (count <= 0)
            {
                ended = true;
                return 0;
            }

            position += count;
            return (int) count;
        }

    private:
        kitfiles::RegularFileReader reader;
        juce::int64 position = 0;
        bool ended = false;
    };

    // The SHA-256 of such a file, or empty when it is not a regular file of at
    // most maxBytes, cannot be read, or changed while it was read.
    juce::String hashOutsideFile (const juce::File& file, juce::int64 maxBytes)
    {
        OutsideFileStream stream (file, maxBytes);

        if (stream.status() != kitfiles::ReadStatus::ok)
            return {};

        const auto hash = juce::SHA256 (stream).toHexString();
        return stream.readWholeUnchanged() ? hash : juce::String();
    }
}

juce::Result SampleManager::importFile (const juce::File& source, SampleRef& ref) const
{
    if (! source.existsAsFile())
        return juce::Result::fail ("The file does not exist: " + source.getFullPathName());

    if (! hasSupportedExtension (source))
        return juce::Result::fail ("Only WAV and AIFF files can be loaded.");

    // Before anything opens it by name: a FIFO or a device named like a sample
    // would stop here for ever, and nothing larger than maxFileBytes is stored.
    {
        const OutsideFileStream probe (source, maxFileBytes);

        if (probe.status() == kitfiles::ReadStatus::tooLarge)
            return juce::Result::fail ("The sample \"" + source.getFileName() + "\" is too large.");

        if (probe.status() != kitfiles::ReadStatus::ok)
            return juce::Result::fail ("\"" + source.getFileName() + "\" could not be read.");
    }

    {
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));

        if (! isReadable (reader.get()))
            return juce::Result::fail ("\"" + source.getFileName() + "\" could not be read as an audio file.");

        const double seconds = (double) reader->lengthInSamples / reader->sampleRate;

        if (seconds > maxSeconds)
            return juce::Result::fail ("\"" + source.getFileName() + "\" is " + juce::String (seconds, 1)
                                       + " s long. Samples can be at most " + juce::String ((int) maxSeconds) + " s.");
    }

    SampleRef imported;
    imported.id = hashOutsideFile (source, maxFileBytes);

    if (imported.id.isEmpty())
        return juce::Result::fail ("\"" + source.getFileName() + "\" could not be read.");

    imported.fileName = imported.id + source.getFileExtension().toLowerCase();
    imported.name = source.getFileName();
    imported.originalPath = source.getFullPathName();

    const auto managed = getManagedFile (imported);

    if (managed.existsAsFile())
    {
        if (const auto checked = checkManagedFile (imported); checked.failed())
            return checked;
    }
    else
    {
        OutsideFileStream stream (source, maxFileBytes);

        if (stream.status() != kitfiles::ReadStatus::ok)
            return juce::Result::fail ("\"" + source.getFileName() + "\" could not be read.");

        if (const auto stored = storeVerified (stream, imported, maxFileBytes); stored.failed())
            return stored;
    }

    ref = imported;
    return juce::Result::ok();
}

juce::Result SampleManager::checkManagedFile (const SampleRef& ref) const
{
    const auto managed = getManagedFile (ref);

    if (managed != juce::File() && hashFile (managed) == ref.id)
        return juce::Result::ok();

    // On disks where a new file has to reserve its name with an empty file
    // first (exFAT; see moveFileAsNew), another instance storing this very
    // sample shows up as an empty file for a moment. Give it that moment
    // before calling the copy damaged. (An empty file left by a crash stays
    // empty, and is reported after the wait.)
    const auto deadline = juce::Time::getMillisecondCounter() + 3000u;

    while (managed != juce::File() && managed.existsAsFile() && managed.getSize() == 0
           && juce::Time::getMillisecondCounter() < deadline)
    {
        juce::Thread::sleep (10);

        if (hashFile (managed) == ref.id)
            return juce::Result::ok();
    }

    if (managed != juce::File() && hashFile (managed) == ref.id)
        return juce::Result::ok();

    // Never replaced automatically, and never played as if it were the sample.
    return juce::Result::fail ("The stored copy of \"" + ref.name + "\" is damaged: " + managed.getFullPathName()
                               + ". Remove that file and load the sample again.");
}

juce::Result SampleManager::storeVerified (juce::InputStream& source, const SampleRef& ref, juce::int64 maxBytes) const
{
    const auto managed = getManagedFile (ref);
    const auto cannotStore = [this] { return juce::Result::fail ("The sample could not be copied to " + directory.getFullPathName()); };

    if (managed == juce::File())
        return cannotStore();

    if (! directory.isDirectory() && directory.createDirectory().failed() && ! directory.isDirectory())
        return juce::Result::fail ("The sample folder could not be created: " + directory.getFullPathName());

    SafeFileWriter file (managed);

    if (! file.openedOk())
        return cannotStore();

    juce::HeapBlock<char> chunk (65536);
    juce::int64 total = 0;

    for (;;)
    {
        const auto count = source.read (chunk, 65536);

        if (count < 0)
            return cannotStore();

        if (count == 0)
            break;

        total += count;

        if (total > maxBytes)
            return juce::Result::fail ("The sample \"" + ref.name + "\" is too large.");

        if (! file.write (chunk, (size_t) count))
            return cannotStore();
    }

    if (file.finish().failed())
        return cannotStore();

    // What is on the disk now, not what was meant to be written.
    if (hashFile (file.getTemporaryFile()) != ref.id)
        return juce::Result::fail ("The sample \"" + ref.name + "\" is damaged or is not the file it is supposed to be.");

    const auto published = file.publishAsNew();

    if (published.status == PublishResult::Status::targetExists)
        return checkManagedFile (ref);      // stored by another instance in the meantime

    return published.wasOk() ? juce::Result::ok() : cannotStore();
}

juce::File SampleManager::getManagedFile (const SampleRef& ref) const
{
    // The file name comes from saved state, so never let it point outside the managed folder.
    const auto safeName = juce::File::createLegalFileName (ref.fileName);
    return safeName.isEmpty() ? juce::File() : directory.getChildFile (safeName);
}

bool SampleManager::locate (const SampleRef& ref) const
{
    if (ref.isEmpty())
        return false;

    const auto managed = getManagedFile (ref);

    if (managed.existsAsFile())
        return true;

    // The managed copy is gone (or this is another computer). Take the
    // original only if it is byte-for-byte the file the project was made with.
    // The path comes from saved state (a project or a preset from anywhere),
    // so it may name anything: it is read only as a regular file of at most
    // maxFileBytes (hashOutsideFile), and storeVerified checks what was copied.
    const juce::File original (ref.originalPath);

    if (ref.originalPath.isNotEmpty() && juce::File::isAbsolutePath (ref.originalPath)
        && hashOutsideFile (original, maxFileBytes) == ref.id)
    {
        OutsideFileStream stream (original, maxFileBytes);
        return stream.status() == kitfiles::ReadStatus::ok && storeVerified (stream, ref, maxFileBytes).wasOk();
    }

    return false;
}

SampleData::Ptr SampleManager::load (const SampleRef& ref, juce::String& error) const
{
    const auto file = getManagedFile (ref);

    if (! file.existsAsFile())
    {
        error = "Missing sample: " + ref.name;
        return {};
    }

    return loadFile (file, error);
}

SampleData::Ptr SampleManager::loadFile (const juce::File& file, juce::String& error) const
{
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (! isReadable (reader.get()))
    {
        error = "\"" + file.getFileName() + "\" could not be read as an audio file.";
        return {};
    }

    const auto frames = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) (maxSeconds * reader->sampleRate));

    SampleData::Ptr data (new SampleData());
    data->sampleRate = reader->sampleRate;
    data->audio.setSize (2, frames);

    // Mono files are copied to both channels; anything beyond stereo keeps its first two.
    if (! reader->read (&data->audio, 0, frames, 0, true, true))
    {
        error = "\"" + file.getFileName() + "\" could not be decoded.";
        return {};
    }

    if (reader->numChannels == 1)
        data->audio.copyFrom (1, 0, data->audio, 0, 0, frames);

    return data;
}

} // namespace fxtend
