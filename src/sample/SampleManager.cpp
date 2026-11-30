#include "SampleManager.h"
#include "../SafeFile.h"
#include "../Storage.h"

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

juce::Result SampleManager::importFile (const juce::File& source, SampleRef& ref) const
{
    if (! source.existsAsFile())
        return juce::Result::fail ("The file does not exist: " + source.getFullPathName());

    if (! hasSupportedExtension (source))
        return juce::Result::fail ("Only WAV and AIFF files can be loaded.");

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
    imported.id = hashFile (source);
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
        juce::FileInputStream stream (source);

        if (! stream.openedOk())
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
    const juce::File original (ref.originalPath);

    if (ref.originalPath.isNotEmpty() && juce::File::isAbsolutePath (ref.originalPath)
        && original.existsAsFile() && hashFile (original) == ref.id)
    {
        juce::FileInputStream stream (original);
        return stream.openedOk() && storeVerified (stream, ref, maxFileBytes).wasOk();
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
