#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>

namespace fxtend
{

/** Writing files without ever damaging one that is already there.

    Everything FXtend writes - presets, WAV exports, preset packages, managed
    samples - goes through SafeFileWriter:

      1. the bytes go into a temporary file of this writer's own, created in
         the target's folder with O_EXCL, so a file that already has that name
         (another instance's, or anything else) is never opened or removed;
      2. every write, the final flush (fsync) and the close are checked;
      3. only then does the file get its real name, in one step: either as a
         new file (which replaces nothing - how firmly depends on the disk,
         see moveFileAsNew) or in place of a file the caller has identified;
      4. whatever goes wrong, the only file removed is this writer's own
         temporary one, and the target is as it was.

    There is no fallback to copying: a copy that fails half-way leaves a broken
    file where a good one was. */

/** Which file a name stood for at one moment. Taken when the user agrees to
    replace a file, and checked again at the moment of replacing it. */
struct FileStamp
{
    bool exists = false;
    juce::uint64 device = 0, inode = 0;
    juce::int64 size = 0, modifiedSeconds = 0, modifiedNanoseconds = 0;

    static FileStamp of (const juce::File& file);

    bool operator== (const FileStamp& other) const noexcept
    {
        return exists == other.exists && device == other.device && inode == other.inode && size == other.size
               && modifiedSeconds == other.modifiedSeconds && modifiedNanoseconds == other.modifiedNanoseconds;
    }

    bool operator!= (const FileStamp& other) const noexcept    { return ! (*this == other); }
};

/** What the user has agreed to for a file they chose in a save dialog.
    Without it a write only ever creates a new file. */
struct OverwriteConfirmation
{
    bool confirmed = false;
    FileStamp stamp;        // the file that was there when the user agreed

    /** For a file dialog that has asked "replace?" about exactly this file. */
    static OverwriteConfirmation forFileTheUserChose (const juce::File& file)
    {
        const auto stamp = FileStamp::of (file);
        return { stamp.exists, stamp };
    }
};

/** A save dialog asks "replace?" about the file that was there when the user
    pressed Save. This says whether the file about to be written is one the
    dialog cannot be taken to have asked about, so that the user has to be
    asked again, explicitly, about the file as it is now:

      - the name is not the one the dialog returned (an extension was added), or
      - the file was created or changed within the last few seconds - possibly
        after the dialog looked.

    A file that does not exist needs no question. */
bool needsExplicitReplaceQuestion (const juce::File& chosenInDialog, const juce::File& target, juce::Time now = juce::Time::getCurrentTime());

struct PublishResult
{
    enum class Status
    {
        ok,
        targetExists,       // asked to create a new file, and there is one of that name
        targetChanged,      // asked to replace a file, and it is no longer the file that was agreed on
        failed
    };

    Status status = Status::failed;
    juce::String message;

    bool wasOk() const noexcept                 { return status == Status::ok; }
    juce::Result toResult() const               { return wasOk() ? juce::Result::ok() : juce::Result::fail (message); }
};

class SafeFileWriter
{
public:
    /** Creates the temporary file next to `target` (whose folder must exist). */
    explicit SafeFileWriter (const juce::File& target);

    /** Removes the temporary file unless it was published. */
    ~SafeFileWriter();

    bool openedOk() const noexcept              { return handle >= 0 || finished; }

    /** Appends to the temporary file. A failure is remembered: finish() reports it. */
    bool write (const void* data, size_t numBytes);

    /** A stream onto the temporary file, for code that writes to a
        juce::OutputStream (it may seek back, as the WAV writer does to fill in
        its header). It must not outlive this writer. What it returns is not
        the whole truth - JUCE's writers ignore failures in their destructors -
        so the outcome is always taken from finish(). */
    std::unique_ptr<juce::OutputStream> createStream();

    /** Flushes to the disk and closes. Fails if anything failed since the start. */
    juce::Result finish();

    /** After finish(): the complete file, still under its temporary name, for
        reading back before it is published. */
    const juce::File& getTemporaryFile() const noexcept     { return temporary; }

    /** Gives the file its name if, and only if, nothing has that name. */
    PublishResult publishAsNew();

    /** Replaces the target if it is still the file the user agreed to
        replace. Writers in other instances and processes are kept out by a
        lock on that file while this is checked and done. */
    PublishResult publishReplacing (const FileStamp& agreed);

    /** Replaces whatever has the name. Only for callers that hold a FolderLock
        and have checked, under it, what they are replacing. */
    PublishResult publishOver();

    /** publishAsNew or publishReplacing, as the confirmation says. */
    PublishResult publish (const OverwriteConfirmation& confirmation)
    {
        return confirmation.confirmed ? publishReplacing (confirmation.stamp) : publishAsNew();
    }

private:
    class Stream;

    bool flushBuffer();
    bool writeAll (const void* data, size_t numBytes);
    bool seek (juce::int64 position);
    PublishResult notReady() const;

    juce::File target, temporary;
    int handle = -1;
    bool failed = false, finished = false, published = false;
    juce::int64 position = 0, bytesWritten = 0;
    juce::MemoryBlock buffer;
    size_t buffered = 0;

    JUCE_DECLARE_NON_COPYABLE (SafeFileWriter)
};

/** Gives a file another name (in the same folder or on the same disk) if, and
    only if, nothing has that name. How strong "only if" is depends on the disk:

      - APFS, HFS+, FAT32: the system renames and refuses in one step
        (renamex_np with RENAME_EXCL). Nothing is replaced, whoever else is
        writing there.
      - Disks without that but with hard links: link(2), which fails if the
        name is taken. The same guarantee.
      - Disks with neither (exFAT; some network shares): the name is reserved
        with an empty file created with O_EXCL, that file is locked, and just
        before the move it is checked that the name still stands for it and
        that it is still empty. Other FXtends are kept out for certain. A
        program that takes no locks and swaps the reserved file for one of
        its own between that check and the move - a window of one system
        call - would have its file replaced. That window cannot be closed on
        such disks.

    The same limit applies wherever a file is replaced on purpose (see
    publishReplacing): the check and the rename are two steps, and only
    programs that take the lock are held off in between. */
PublishResult moveFileAsNew (const juce::File& from, const juce::File& to);

/** Every instance and process shares one preset folder. A change to it is made
    like this: take the folder's lock (the others wait), read the folder again,
    decide from what is there now, write, release. The lock is an advisory
    lock (flock) on the file ".lock" in the folder. It belongs to the open
    file, so two instances inside one host exclude each other just as two
    programs do, and the system releases it if the program dies.

    Without the lock nothing may be changed: `held` is false and `reason` says
    why (reading needs no lock). The file ".lock" stays in the folder for good:
    were it removed while in use, two writers could each hold "the" lock. */
class FolderLock
{
public:
    /** what: how the folder is called in messages ("the preset folder"). */
    FolderLock (const juce::File& folder, const juce::String& what, int waitMilliseconds = 3000);
    ~FolderLock();

    bool held = false;
    juce::String reason;

private:
    int handle = -1;

    JUCE_DECLARE_NON_COPYABLE (FolderLock)
};

/** Makes things go wrong on purpose. For the tests only: nothing in the plugin
    sets these, and at their defaults they do nothing. */
struct FileFaults
{
    std::atomic<juce::int64> failWriteAfterBytes { -1 };    // a write fails once this many bytes are in the file
    std::atomic<bool> failSync { false };
    std::atomic<bool> failClose { false };
    std::atomic<bool> failRename { false };                 // the step that gives the file its name
    std::atomic<int> temporaryNameCollisions { 0 };         // this many attempts use the name ".fxtend-collision.tmp"
    std::atomic<int> lockError { 0 };                       // errno reported instead of trying to lock
    std::atomic<bool> noExclusiveRename { false };          // behave like a disk without it...
    std::atomic<bool> noHardLinks { false };                // ...and without hard links
    std::atomic<bool> failReadBack { false };               // a finished file cannot be opened again to check it
    std::atomic<bool> failUnlinkAfterLink { false };        // the old name cannot be removed after the new one was made
    std::function<void()> beforeFinalRename;                // runs between reserving a name and moving the file onto it

    void reset();
};

FileFaults& fileFaults();

} // namespace fxtend
