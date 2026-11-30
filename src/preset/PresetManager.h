#pragma once

#include "PresetSerializer.h"

#include <functional>
#include <vector>

namespace fxtend
{

/** What a save came to. */
struct PresetSaveResult
{
    enum class Status
    {
        saved,
        needsConfirmation,  // a preset of that name is there and may only be replaced if the user says so
        failed
    };

    Status status = Status::failed;
    juce::String message;       // failed: what went wrong (nothing was changed)

    /** saved: the name the preset has on disk. needsConfirmation: the name of the preset in the way. */
    juce::String name;

    /** saved: the version just written. needsConfirmation: the version that
        would be replaced - hand it back to say "replace exactly this". */
    juce::String revision;

    bool existingIsUnreadable = false;  // needsConfirmation: the file in the way is not a preset that can be read
    bool targetIsGone = false;          // failed: the preset that was to be replaced no longer exists

    bool wasOk() const noexcept     { return status == Status::saved; }
    bool failed() const noexcept    { return ! wasOk(); }      // nothing was saved, whatever the reason
};

/** Which version of a preset a save may replace. */
struct PresetSaveIntent
{
    /** The version (PresetManager::getRevision or PresetSaveResult::revision)
        the caller knowingly replaces: the one this instance loaded or saved
        itself, or the one the user was asked about. Empty: replace nothing. */
    juce::String replaceRevision;

    /** True when the user has just been asked. A preset that changed or
        vanished since is then an error, not another question. */
    bool confirmedByUser = false;
};

/** Lists factory and user presets and reads/writes the user ones on disk.
    Use from the message thread only.

    The user folder is shared by every FXtend that is running - instances in
    one host, other hosts, the standalone app - and the list held here is only
    a copy from the last look at it. So nothing is ever changed on the strength
    of that list: every change takes the folder's lock, reads the folder again
    and acts on the version of the preset it finds (see FolderLock). A preset
    is never replaced, renamed or deleted in a version other than the one the
    caller has seen, and if the lock cannot be had nothing is changed at all.
    Older versions of FXtend do not take the lock. */
class PresetManager
{
public:
    /** Uses the standard user preset folder. */
    PresetManager();

    /** Uses the given folder for user presets (tests). */
    explicit PresetManager (const juce::File& userDirectory);

    static juce::File getDefaultUserDirectory();

    void refresh();

    int getNumPresets() const noexcept                  { return (int) entries.size(); }
    int getNumFactoryPresets() const noexcept           { return numFactory; }
    juce::String getName (int index) const;
    bool isFactory (int index) const noexcept           { return index >= 0 && index < numFactory; }
    FxType getFxType (int index) const;
    int indexOf (const juce::String& name) const;

    /** Identifies a user preset in the version last seen on disk: which file,
        with which contents. Empty for factory presets. */
    juce::String getRevision (int index) const;

    /** revision: receives the version that was actually read (which can be
        newer than the one in the list). */
    juce::Result load (int index, PresetData& preset, juce::String* revision = nullptr) const;

    /** Saves a user preset under the given name. A new name makes a new file.
        A name that is taken - also one that differs only in upper and lower
        case, or that the disk treats as the same file name - replaces that
        preset only in the version the intent names; otherwise nothing is
        written and the result says what is in the way. */
    PresetSaveResult saveUser (const juce::String& name, const PresetData& preset, const PresetSaveIntent& intent = {});

    /** Saves under the given name or, if that is taken by any preset, under
        "<name> (imported)", "<name> (imported 2)"... Never replaces anything. */
    PresetSaveResult saveUserAsNew (const juce::String& name, const PresetData& preset);

    /** Both act on the preset in the version this manager last listed. If it
        has been changed or removed since, nothing happens, the list is brought
        up to date and the result says so. Renaming never replaces a preset. */
    juce::Result renameUser (int index, const juce::String& newName, juce::String* newRevision = nullptr);
    juce::Result deleteUser (int index);

    const juce::File& getUserDirectory() const noexcept { return userDirectory; }

    /** How a deleted preset leaves the folder. The default moves it to the
        Trash; tests remove it instead, so that they leave nothing in the
        Trash of whoever runs them. */
    std::function<bool (const juce::File&)> removeFile = [] (const juce::File& file) { return file.moveToTrash(); };

private:
    struct Entry
    {
        juce::String name;
        FxType fxType = FxType::riser;
        juce::File file;        // empty for factory presets
        juce::String revision;
    };

    /** What is in the way of a name in the user folder. */
    struct Collision
    {
        bool exists = false;
        bool unreadable = false;
        juce::String name, revision;
        juce::File file;
    };

    juce::File fileFor (const juce::String& name) const;
    juce::Result checkName (const juce::String& name) const;
    Collision findCollision (const juce::String& name) const;
    const Entry* findUserEntry (const juce::File& file) const;
    PresetSaveResult write (const juce::File& file, const juce::MemoryBlock& bytes, bool replacing);

    juce::File userDirectory;
    std::vector<Entry> entries;
    int numFactory = 0;
};

} // namespace fxtend
