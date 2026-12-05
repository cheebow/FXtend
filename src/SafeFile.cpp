#include "SafeFile.h"

#include <cstring>
#include <sys/stat.h>

namespace fxtend
{

namespace kit = cheebow::audio::files;

namespace
{
    constexpr size_t bufferSize = 64 * 1024;
    constexpr int lockWaitMilliseconds = 3000;
    constexpr const char* lockFileName = ".lock";
    constexpr const char* temporaryPrefix = ".fxtend-";

    std::string pathOf (const juce::File& file)     { return file.getFullPathName().toStdString(); }

    PublishResult cannotSave (const juce::File& target)
    {
        return { PublishResult::Status::failed, "The file could not be saved to " + target.getFullPathName() };
    }

    /** A new name for a file, given by `publish` (the Kit's publishAsNew or moveFileAsNew, asked for the cooperative
        method). The Kit reserves the name (disks without a one-step "create if absent": exFAT, some network shares)
        only when this thread holds the FolderLock of a folder that contains the target (K-3). A caller that holds
        none (an export, a managed sample) gets that lock here - on the target's own folder, and only on such a disk -
        and tries once more: as in 0.1.4 the file is written there, and other FXtends writing into that folder are
        kept out. If the lock cannot be had, nothing is written. */
    template <typename Publish>
    kit::Result publishNewName (const juce::File& target, Publish&& publish, juce::String& lockReason)
    {
        auto r = publish();

        if (r.status != kit::Status::unsupported || kit::thisThreadHoldsFolderLockOver (pathOf (target)))
            return r;

        const FolderLock lock (target.getParentDirectory(), "The folder " + target.getParentDirectory().getFullPathName(), lockWaitMilliseconds);

        if (! lock.held)
        {
            lockReason = lock.reason;
            return r;
        }

        return publish();
    }

    /** A new name (publishAsNew, moveFileAsNew), told as 0.1.4 told it. */
    PublishResult toldAsNew (const kit::Result& r, const juce::File& target, const juce::String& lockReason = {})
    {
        using Status = PublishResult::Status;

        if (lockReason.isNotEmpty())
            return { Status::failed, lockReason };

        switch (r.status)
        {
            case kit::Status::ok:
                return { Status::ok, {} };

            case kit::Status::targetExists:
                return { Status::targetExists, "A file with this name already exists: " + target.getFullPathName() };

            case kit::Status::unsupported:
                // A disk without a one-step "create if absent", and no FolderLock over the file (Export): nothing is written
                return { Status::unsupported, target.getFileName() + " was not created: this disk cannot create a new file without the risk "
                                                                     "of replacing another one. Nothing was written." };

            case kit::Status::targetChanged:
            case kit::Status::lockTimeout:
            case kit::Status::lockUnsupported:
            case kit::Status::lockUnavailable:
            case kit::Status::lockRecursive:
            case kit::Status::ioError:
                break;
        }

        return cannotSave (target);
    }
}

bool needsExplicitReplaceQuestion (const juce::File& chosenInDialog, const juce::File& target, juce::Time now)
{
    struct stat info;

    if (::lstat (target.getFullPathName().toRawUTF8(), &info) != 0)
        return false;               // nothing there: nothing to ask about

    if (target != chosenInDialog)
        return true;                // the dialog asked about another name

    // Changed or created so recently that the dialog may not have seen it.
    constexpr juce::int64 recentMilliseconds = 5000;
   #if JUCE_MAC || JUCE_IOS || JUCE_BSD
    const auto changed = juce::jmax ((juce::int64) info.st_mtimespec.tv_sec, (juce::int64) info.st_ctimespec.tv_sec,
                                     (juce::int64) info.st_birthtimespec.tv_sec) * 1000;
   #else
    const auto changed = juce::jmax ((juce::int64) info.st_mtim.tv_sec, (juce::int64) info.st_ctim.tv_sec) * 1000;
   #endif
    return now.toMilliseconds() - changed < recentMilliseconds;
}

FileStamp FileStamp::of (const juce::File& file)
{
    FileStamp stamp;
    static_cast<kit::FileStamp&> (stamp) = kit::FileStamp::of (pathOf (file));
    return stamp;
}

ReadBackFault& readBackFault()
{
    static ReadBackFault fault;
    return fault;
}

//==============================================================================

class SafeFileWriter::Stream final : public juce::OutputStream
{
public:
    explicit Stream (SafeFileWriter& ownerToUse) : owner (ownerToUse) {}

    bool write (const void* data, size_t numBytes) override    { return owner.write (data, numBytes); }
    void flush() override                                      { owner.flushBuffer(); }
    juce::int64 getPosition() override                         { return owner.position; }
    bool setPosition (juce::int64 newPosition) override        { return owner.seek (newPosition); }

private:
    SafeFileWriter& owner;
};

SafeFileWriter::SafeFileWriter (const juce::File& targetToUse)
    : target (targetToUse), writer (pathOf (targetToUse), kit::WriterOptions { temporaryPrefix })
{
    if (writer.isOpen())
        buffer.setSize (bufferSize);
}

SafeFileWriter::~SafeFileWriter() = default;    // the Kit removes its temporary file unless it was published

bool SafeFileWriter::openedOk() const noexcept
{
    return writer.isOpen() || finishedOnce;
}

std::unique_ptr<juce::OutputStream> SafeFileWriter::createStream()
{
    return std::make_unique<Stream> (*this);
}

bool SafeFileWriter::flushBuffer()
{
    if (buffered == 0)
        return true;

    const size_t toWrite = buffered;
    buffered = 0;
    return writer.write (buffer.getData(), toWrite);
}

bool SafeFileWriter::write (const void* data, size_t numBytes)
{
    if (! writer.isOpen())
        return false;

    position += (juce::int64) numBytes;

    if (numBytes >= bufferSize)
        return flushBuffer() && writer.write (data, numBytes);

    if (buffered + numBytes > bufferSize && ! flushBuffer())
        return false;

    std::memcpy (juce::addBytesToPointer (buffer.getData(), buffered), data, numBytes);
    buffered += numBytes;
    return true;
}

bool SafeFileWriter::seek (juce::int64 newPosition)
{
    if (! flushBuffer() || ! writer.seek (newPosition))
        return false;

    position = newPosition;
    return true;
}

juce::Result SafeFileWriter::finish()
{
    // As in 0.1.4: once finished, the reason is not repeated
    const bool again = finishedOnce;

    if (! again)
        flushBuffer();

    const auto done = writer.finish();
    finishedOnce = true;
    finishFailed = ! done.ok();

    if (done.ok())
        return juce::Result::ok();

    if (again)
        return juce::Result::fail ("The file could not be written.");

    if (done.stage == kit::Stage::createTemporary)
        return juce::Result::fail ("The file could not be created in " + target.getParentDirectory().getFullPathName());

    return juce::Result::fail ("The file could not be written (is the disk full?).");
}

juce::File SafeFileWriter::getTemporaryFile() const
{
    return writer.temporaryPath().empty() ? juce::File() : juce::File (juce::String::fromUTF8 (writer.temporaryPath().c_str()));
}

PublishResult SafeFileWriter::publishAsNew()
{
    if (! finishedOnce || finishFailed || published)
        return { PublishResult::Status::failed, "The file could not be written." };

    juce::String lockReason;
    const auto r = publishNewName (target, [this] { return writer.publishAsNew (kit::NewFileGuarantee::cooperative); }, lockReason);
    const auto result = toldAsNew (r, target, lockReason);
    published = result.wasOk();
    return result;
}

PublishResult SafeFileWriter::publishReplacing (const FileStamp& agreed)
{
    if (! finishedOnce || finishFailed || published)
        return { PublishResult::Status::failed, "The file could not be written." };

    // The lock is on the file being replaced: another FXtend about to replace the same file waits here, and
    // then finds the name stands for a different file than the one it agreed to replace.
    const auto r = writer.publishReplacing (agreed, lockWaitMilliseconds);
    const auto name = target.getFileName();
    using Status = PublishResult::Status;

    switch (r.status)
    {
        case kit::Status::ok:
            published = true;
            return { Status::ok, {} };

        case kit::Status::targetChanged:
            return { Status::targetChanged, name + " was changed or removed by something else in the meantime, so it was not replaced. Nothing was written." };

        case kit::Status::lockUnsupported:
            return { Status::failed, name + " is on a disk without file locks, so it cannot be replaced safely. Nothing was changed; save under a new name instead." };

        case kit::Status::targetExists:
        case kit::Status::lockTimeout:
        case kit::Status::lockUnavailable:
        case kit::Status::lockRecursive:
        case kit::Status::unsupported:
        case kit::Status::ioError:
            break;
    }

    if (r.stage == kit::Stage::check)
        return { Status::failed, name + " could not be opened, so it was not replaced." };

    if (r.stage == kit::Stage::lock)
        return { Status::failed, name + " is in use, so it was not replaced. Nothing was changed." };

    return cannotSave (target);
}

PublishResult SafeFileWriter::publishOver()
{
    if (! finishedOnce || finishFailed || published)
        return { PublishResult::Status::failed, "The file could not be written." };

    // rename(2) puts the new file in place in one step or leaves the old one.
    if (! writer.publishOver().ok())
        return cannotSave (target);

    published = true;
    return { PublishResult::Status::ok, {} };
}

PublishResult moveFileAsNew (const juce::File& from, const juce::File& to)
{
    juce::String lockReason;
    const auto r = publishNewName (to, [&] { return kit::moveFileAsNew (pathOf (from), pathOf (to), kit::NewFileGuarantee::cooperative); }, lockReason);
    return toldAsNew (r, to, lockReason);
}

//==============================================================================

FolderLock::FolderLock (const juce::File& folder, const juce::String& what, int waitMilliseconds)
{
    const auto nothingChanged = juce::String ("; nothing was changed.");

    // (Two instances creating the folder at the same moment: one is told it
    // failed, and the folder is there.)
    if (! folder.isDirectory() && folder.createDirectory().failed() && ! folder.isDirectory())
    {
        reason = what + " could not be created" + nothingChanged;
        return;
    }

    lock = std::make_unique<kit::FolderLock> (pathOf (folder), lockFileName, juce::jmax (0, waitMilliseconds));

    if (lock->held())
    {
        held = true;
        return;
    }

    const auto& r = lock->outcome();

    switch (r.status)
    {
        case kit::Status::lockTimeout:
        case kit::Status::lockRecursive:    // 0.1.4 said this too, after waiting the whole wait (now at once)
            reason = what + " is in use by another FXtend" + nothingChanged + " Please try again.";
            break;

        case kit::Status::lockUnsupported:
            reason = what + " is on a disk without file locks, so it cannot be changed safely" + nothingChanged;
            break;

        case kit::Status::lockUnavailable:
            reason = "The system has no file lock to spare at the moment" + nothingChanged + " Please try again.";
            break;

        case kit::Status::ok:
        case kit::Status::targetExists:
        case kit::Status::targetChanged:
        case kit::Status::unsupported:
        case kit::Status::ioError:
            // As in 0.1.4: the lock file cannot be opened (also when the folder is gone by then) - "cannot be written
            // to"; anything else - "could not be locked", with the error (the Kit tells them apart by stage, K-2)
            if (r.status == kit::Status::ioError && (r.stage == kit::Stage::lockFile || r.stage == kit::Stage::lockFolder))
                reason = what + " cannot be written to" + nothingChanged;
            else
                reason = what + " could not be locked (error " + juce::String (r.systemError) + ")" + nothingChanged;
            break;
    }

    lock.reset();
}

FolderLock::~FolderLock() = default;    // the Kit's lock releases the flock; ".lock" stays

} // namespace fxtend
