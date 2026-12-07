#include "PresetManager.h"

#include <cheebow/audio/plugin/PresetRevision.h>
#include "FactoryPresets.h"
#include "../SafeFile.h"
#include "../Storage.h"

#include <juce_cryptography/juce_cryptography.h>

#include <cstdio>

namespace fxtend
{

namespace
{
    constexpr const char* folderName = "The preset folder";

    // The version of a preset ("<SHA-256 of the bytes>:<file name>", "unread:..." for a file that cannot be a
    // preset) and the rules that decide by it - what may be replaced, whether it is still the version the user
    // saw - are CheebowAudioKit's (cheebow/audio/plugin/PresetRevision.h, Kit stage 6F-8). The procedure (lock,
    // read again, write), the names and the messages are FXtend's.
    namespace revisions = cheebow::audio::presets;
    using revisions::revisionOf;

    /** The version of whatever file has this name, readable as a preset or not. */
    juce::String revisionOfFile (const juce::File& file)
    {
        return revisions::revisionOfFile (file, PresetSerializer::maxFileBytes);
    }

    /** Reads a preset file: its bytes (never more than a preset can be) and what they say. */
    juce::Result readPresetFile (const juce::File& file, PresetData& preset, juce::MemoryBlock& bytes)
    {
        if (file.getSize() > PresetSerializer::maxFileBytes)
            return juce::Result::fail ("The preset file is too large to be a preset: " + file.getFullPathName());

        // Opened first, then checked: only a regular file (or a link to one) of
        // at most that size is read, so a FIFO or a device in the folder cannot
        // stop the list (the Kit's readLimited; independent review 1, K-1).
        if (! revisions::readLimited (file, PresetSerializer::maxFileBytes, bytes))
            return juce::Result::fail ("The preset file could not be read: " + file.getFullPathName());

        return PresetSerializer::fromJson (juce::String::createStringFromData (bytes.getData(), (int) bytes.getSize()), preset);
    }

    PresetSaveResult failure (const juce::String& message)
    {
        PresetSaveResult result;
        result.message = message;
        return result;
    }
}

PresetManager::PresetManager() : PresetManager (getDefaultUserDirectory()) {}

PresetManager::PresetManager (const juce::File& directory) : userDirectory (directory)
{
    refresh();
}

juce::File PresetManager::getDefaultUserDirectory()
{
    return getAppDataDirectory().getChildFile ("Presets");
}

void PresetManager::refresh()
{
    entries.clear();

    for (const auto& preset : getFactoryPresets())
        entries.push_back ({ preset.name, preset.patch.fxType, {}, {} });

    numFactory = (int) entries.size();

    auto files = userDirectory.findChildFiles (juce::File::findFiles, false,
                                               juce::String ("*") + PresetSerializer::fileExtension);
    files.sort();

    for (const auto& file : files)
    {
        PresetData preset;
        juce::MemoryBlock bytes;

        if (readPresetFile (file, preset, bytes).wasOk())
            entries.push_back ({ file.getFileNameWithoutExtension(), preset.patch.fxType, file, revisionOf (file.getFileName(), bytes) });
    }
}

juce::String PresetManager::getName (int index) const
{
    return juce::isPositiveAndBelow (index, getNumPresets()) ? entries[(size_t) index].name : juce::String();
}

FxType PresetManager::getFxType (int index) const
{
    return juce::isPositiveAndBelow (index, getNumPresets()) ? entries[(size_t) index].fxType : FxType::riser;
}

juce::String PresetManager::getRevision (int index) const
{
    return juce::isPositiveAndBelow (index, getNumPresets()) ? entries[(size_t) index].revision : juce::String();
}

int PresetManager::indexOf (const juce::String& name) const
{
    for (int i = 0; i < getNumPresets(); ++i)
        if (entries[(size_t) i].name == name)
            return i;

    return -1;
}

juce::Result PresetManager::load (int index, PresetData& preset, juce::String* revision) const
{
    if (revision != nullptr)
        revision->clear();

    if (! juce::isPositiveAndBelow (index, getNumPresets()))
        return juce::Result::fail ("No such preset.");

    if (isFactory (index))
    {
        preset = getFactoryPresets()[(size_t) index];
        return juce::Result::ok();
    }

    const auto& entry = entries[(size_t) index];

    if (! entry.file.existsAsFile())
        return juce::Result::fail ("The preset file is missing: " + entry.file.getFullPathName());

    juce::MemoryBlock bytes;
    const auto result = readPresetFile (entry.file, preset, bytes);

    if (result.wasOk())
    {
        preset.name = entry.name;       // the file name is the name the user sees

        // The version that was read just now, not the one in the list: another
        // instance may have saved the preset since the list was made.
        if (revision != nullptr)
            *revision = revisionOf (entry.file.getFileName(), bytes);
    }

    return result;
}

juce::File PresetManager::fileFor (const juce::String& name) const
{
    return userDirectory.getChildFile (name + PresetSerializer::fileExtension);
}

juce::Result PresetManager::checkName (const juce::String& name) const
{
    if (name.trim().isEmpty())
        return juce::Result::fail ("Please enter a preset name.");

    if (name != juce::File::createLegalFileName (name))
        return juce::Result::fail ("The name contains characters that cannot be used in a file name.");

    for (int i = 0; i < numFactory; ++i)
        if (entries[(size_t) i].name == name)
            return juce::Result::fail ("A factory preset already has this name.");

    return juce::Result::ok();
}

const PresetManager::Entry* PresetManager::findUserEntry (const juce::File& file) const
{
    for (size_t i = (size_t) numFactory; i < entries.size(); ++i)
        if (entries[i].file.getFileName() == file.getFileName())
            return &entries[i];

    return nullptr;
}

PresetManager::Collision PresetManager::findCollision (const juce::String& name) const
{
    const auto taken = [] (const Entry& entry) { return Collision { true, false, entry.name, entry.revision, entry.file }; };

    // The very name first: on a disk that tells "Boom" from "boom" both can be there.
    for (size_t i = (size_t) numFactory; i < entries.size(); ++i)
        if (entries[i].name == name)
            return taken (entries[i]);

    // Names that differ only in case are the same file on most disks, and the
    // same preset to most people: treated as taken wherever the folder is.
    for (size_t i = (size_t) numFactory; i < entries.size(); ++i)
        if (entries[i].name.equalsIgnoreCase (name))
            return taken (entries[i]);

    // Whatever else the disk regards as this file name (other spellings of
    // accented characters, for one), and files that are not readable presets.
    const auto file = fileFor (name);
    const auto stamp = FileStamp::of (file);

    if (! stamp.exists)
        return {};

    for (size_t i = (size_t) numFactory; i < entries.size(); ++i)
    {
        const auto other = FileStamp::of (entries[i].file);

        if (other.exists && other.device == stamp.device && other.inode == stamp.inode)
            return taken (entries[i]);
    }

    return { true, true, name, revisionOfFile (file), file };
}

PresetSaveResult PresetManager::write (const juce::File& file, const juce::MemoryBlock& bytes, bool replacing)
{
    SafeFileWriter writer (file);
    writer.write (bytes.getData(), bytes.getSize());

    if (writer.finish().failed())
        return failure ("The preset could not be written (is the disk full?). Nothing was changed.");

    // Replacing happens only under the folder's lock, after the version there
    // has been checked; a new preset takes a name nothing else has.
    const auto published = replacing ? writer.publishOver() : writer.publishAsNew();

    PresetSaveResult result;

    if (published.status == PublishResult::Status::targetExists)
    {
        // Something that does not take the lock put a file there this instant.
        result.status = PresetSaveResult::Status::needsConfirmation;
        result.name = file.getFileNameWithoutExtension();
        result.revision = revisionOfFile (file);
        return result;
    }

    if (! published.wasOk())
        return failure ("The preset could not be written. Nothing was changed.");

    result.status = PresetSaveResult::Status::saved;
    result.name = file.getFileNameWithoutExtension();
    result.revision = revisionOf (file.getFileName(), bytes);
    return result;
}

namespace
{
    /** The bytes to write for a preset, or a reason why it cannot be saved. */
    juce::Result prepareBytes (const PresetData& preset, const juce::String& name, juce::MemoryBlock& bytes)
    {
        PresetData toSave = preset;
        toSave.name = name;
        bytes = PresetSerializer::toFileBytes (toSave);

        // Nothing is written that this version would refuse to read back.
        if ((juce::int64) bytes.getSize() > PresetSerializer::maxFileBytes)
            return juce::Result::fail ("The preset is too large to save.");

        PresetData readBack;

        if (PresetSerializer::fromJson (juce::String::createStringFromData (bytes.getData(), (int) bytes.getSize()), readBack).failed())
            return juce::Result::fail ("The preset could not be prepared for saving.");

        return juce::Result::ok();
    }
}

PresetSaveResult PresetManager::saveUser (const juce::String& rawName, const PresetData& preset, const PresetSaveIntent& intent)
{
    const auto name = rawName.trim();

    if (const auto check = checkName (name); check.failed())
        return failure (check.getErrorMessage());

    juce::MemoryBlock bytes;

    if (const auto prepared = prepareBytes (preset, name, bytes); prepared.failed())
        return failure (prepared.getErrorMessage());

    // From here to the end: nobody else changes the folder, and what is
    // decided is decided from the folder as it is now.
    const FolderLock lock (userDirectory, folderName);

    if (! lock.held)
        return failure (lock.reason);

    refresh();
    const auto collision = findCollision (name);

    if (! collision.exists)
    {
        // A preset the caller meant to replace is gone: deleted or renamed
        // elsewhere. It is not quietly made again.
        const bool meantToReplaceThisName = intent.replaceRevision.isNotEmpty()
                                            && revisions::fileNameOfRevision (intent.replaceRevision).equalsIgnoreCase (fileFor (name).getFileName());

        if (meantToReplaceThisName)
        {
            auto result = failure ("\"" + name + "\" was deleted or renamed in another FXtend; nothing was saved. Save again to keep it as a new preset.");
            result.targetIsGone = true;
            return result;
        }

        auto result = write (fileFor (name), bytes, false);
        refresh();
        return result;
    }

    // Not the version the caller has seen? If the user was just asked about
    // another version, the answer no longer applies.
    const auto decision = revisions::decideReplace (collision.revision, intent.replaceRevision, intent.confirmedByUser);

    if (decision == revisions::ReplaceDecision::changedSinceAsked)
        return failure ("\"" + collision.name + "\" was changed in another FXtend a moment ago; nothing was saved. Save again to decide.");

    if (decision == revisions::ReplaceDecision::askUser)
    {
        PresetSaveResult result;
        result.status = PresetSaveResult::Status::needsConfirmation;
        result.name = collision.name;
        result.revision = collision.revision;
        result.existingIsUnreadable = collision.unreadable;
        return result;
    }

    // The preset keeps the file (and so the spelling of the name) it has.
    PresetData renamed = preset;

    if (const auto prepared = prepareBytes (renamed, collision.name, bytes); prepared.failed())
        return failure (prepared.getErrorMessage());

    auto result = write (collision.file, bytes, true);
    refresh();
    return result;
}

PresetSaveResult PresetManager::saveUserAsNew (const juce::String& rawName, const PresetData& preset)
{
    const auto baseName = rawName.trim();

    const FolderLock lock (userDirectory, folderName);

    if (! lock.held)
        return failure (lock.reason);

    refresh();

    for (int number = 0; number < 1000; ++number)
    {
        const auto name = number == 0 ? baseName
                                      : baseName + (number == 1 ? juce::String (" (imported)") : " (imported " + juce::String (number) + ")");

        // Never in place of a preset that is already there, factory or the user's own.
        if (indexOf (name) >= 0 || findCollision (name).exists)
            continue;

        if (const auto check = checkName (name); check.failed())
            return failure (check.getErrorMessage());

        juce::MemoryBlock bytes;

        if (const auto prepared = prepareBytes (preset, name, bytes); prepared.failed())
            return failure (prepared.getErrorMessage());

        auto result = write (fileFor (name), bytes, false);

        if (result.status == PresetSaveResult::Status::needsConfirmation)
            continue;       // the name was taken this instant: the next one

        refresh();
        return result;
    }

    return failure ("No free name was found for the preset.");
}

juce::Result PresetManager::renameUser (int index, const juce::String& rawName, juce::String* newRevision)
{
    const auto newName = rawName.trim();

    if (isFactory (index) || ! juce::isPositiveAndBelow (index, getNumPresets()))
        return juce::Result::fail ("Factory presets cannot be renamed.");

    if (const auto check = checkName (newName); check.failed())
        return check;

    const Entry seen = entries[(size_t) index];        // the version the user is looking at

    const FolderLock lock (userDirectory, folderName);

    if (! lock.held)
        return juce::Result::fail (lock.reason);

    refresh();
    const auto* current = findUserEntry (seen.file);

    const auto version = revisions::compareWithSeen (current != nullptr ? &current->revision : nullptr, seen.revision);

    if (version == revisions::SeenVersion::gone)
        return juce::Result::fail ("\"" + seen.name + "\" was deleted or renamed in another FXtend; nothing was changed.");

    if (version == revisions::SeenVersion::changed)
        return juce::Result::fail ("\"" + seen.name + "\" was changed in another FXtend; it was not renamed. Please try again.");

    const auto source = current->file;
    const auto target = fileFor (newName);
    const auto collision = findCollision (newName);

    if (collision.exists && collision.file.getFileName() != source.getFileName())
        return juce::Result::fail ("A preset with this name already exists.");

    const auto sourceStamp = FileStamp::of (source);
    const auto targetStamp = FileStamp::of (target);

    if (targetStamp.exists && targetStamp.device == sourceStamp.device && targetStamp.inode == sourceStamp.inode)
    {
        // Only the spelling changes ("boom" to "Boom") on a disk where both
        // are one file name: the new name is this preset's own already.
        if (source.getFullPathName() != target.getFullPathName()
            && ::rename (source.getFullPathName().toRawUTF8(), target.getFullPathName().toRawUTF8()) != 0)
            return juce::Result::fail ("The preset could not be renamed.");
    }
    else
    {
        const auto moved = moveFileAsNew (source, target);

        if (moved.status == PublishResult::Status::targetExists)
            return juce::Result::fail ("A preset with this name already exists.");

        if (! moved.wasOk())
            return juce::Result::fail ("The preset could not be renamed.");
    }

    refresh();

    if (newRevision != nullptr)
        *newRevision = getRevision (indexOf (newName));

    return juce::Result::ok();
}

juce::Result PresetManager::deleteUser (int index)
{
    if (isFactory (index) || ! juce::isPositiveAndBelow (index, getNumPresets()))
        return juce::Result::fail ("Factory presets cannot be deleted.");

    const Entry seen = entries[(size_t) index];

    const FolderLock lock (userDirectory, folderName);

    if (! lock.held)
        return juce::Result::fail (lock.reason);

    refresh();
    const auto* current = findUserEntry (seen.file);

    const auto version = revisions::compareWithSeen (current != nullptr ? &current->revision : nullptr, seen.revision);

    if (version == revisions::SeenVersion::gone)
        return juce::Result::fail ("\"" + seen.name + "\" was already deleted or renamed in another FXtend.");

    if (version == revisions::SeenVersion::changed)
        return juce::Result::fail ("\"" + seen.name + "\" was changed in another FXtend; it was not deleted. Please try again.");

    if (! removeFile (current->file))
        return juce::Result::fail ("The preset could not be deleted.");

    refresh();
    return juce::Result::ok();
}

} // namespace fxtend
