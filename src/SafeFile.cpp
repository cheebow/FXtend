#include "SafeFile.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fxtend
{

namespace
{
    constexpr size_t bufferSize = 64 * 1024;
    constexpr int lockWaitMilliseconds = 3000;

    const char* pathOf (const juce::File& file)     { return file.getFullPathName().toRawUTF8(); }

    bool sameFile (const struct stat& a, const struct stat& b) noexcept
    {
        return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
    }

    FileStamp stampOf (const struct stat& info) noexcept
    {
        FileStamp stamp;
        stamp.exists = true;
        stamp.device = (juce::uint64) info.st_dev;
        stamp.inode = (juce::uint64) info.st_ino;
        stamp.size = (juce::int64) info.st_size;
       #if JUCE_MAC || JUCE_IOS || JUCE_BSD
        stamp.modifiedSeconds = (juce::int64) info.st_mtimespec.tv_sec;
        stamp.modifiedNanoseconds = (juce::int64) info.st_mtimespec.tv_nsec;
       #else
        stamp.modifiedSeconds = (juce::int64) info.st_mtim.tv_sec;
        stamp.modifiedNanoseconds = (juce::int64) info.st_mtim.tv_nsec;
       #endif
        return stamp;
    }

    /** Takes an exclusive flock without waiting for ever. Returns 0, or the errno
        that stopped it (EWOULDBLOCK: someone else kept it for the whole wait). */
    int lockExclusively (int handle, int waitMilliseconds)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmax (0, waitMilliseconds);

        for (;;)
        {
            int error = fileFaults().lockError.load();

            if (error == 0)
            {
                if (::flock (handle, LOCK_EX | LOCK_NB) == 0)
                    return 0;

                error = errno;
            }

            if (error == EINTR)
                continue;

            if (error != EWOULDBLOCK || juce::Time::getMillisecondCounter() >= deadline)
                return error;

            juce::Thread::sleep (5);
        }
    }

    bool lockIsUnsupported (int error) noexcept
    {
        return error == ENOTSUP || error == EOPNOTSUPP;
    }
}

FileFaults& fileFaults()
{
    static FileFaults faults;
    return faults;
}

void FileFaults::reset()
{
    failWriteAfterBytes = -1;
    failSync = false;
    failClose = false;
    failRename = false;
    temporaryNameCollisions = 0;
    lockError = 0;
    noExclusiveRename = false;
    noHardLinks = false;
    failReadBack = false;
    failUnlinkAfterLink = false;
    beforeFinalRename = nullptr;
}

bool needsExplicitReplaceQuestion (const juce::File& chosenInDialog, const juce::File& target, juce::Time now)
{
    struct stat info;

    if (::lstat (pathOf (target), &info) != 0)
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
    struct stat info;

    if (::lstat (pathOf (file), &info) != 0)
        return {};

    return stampOf (info);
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

SafeFileWriter::SafeFileWriter (const juce::File& targetToUse) : target (targetToUse)
{
    const auto folder = target.getParentDirectory();
    auto& faults = fileFaults();

    // O_EXCL: a name that is taken - by another writer or by anything else -
    // is never opened, truncated or removed; another name is tried instead.
    for (int attempt = 0; attempt < 16 && handle < 0; ++attempt)
    {
        const auto name = attempt < faults.temporaryNameCollisions.load()
                              ? juce::String (".fxtend-collision.tmp")
                              : ".fxtend-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + ".tmp";

        temporary = folder.getChildFile (name);
        handle = ::open (pathOf (temporary), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);

        if (handle < 0 && errno != EEXIST)
            break;
    }

    if (handle < 0)
        temporary = juce::File();
    else
        buffer.setSize (bufferSize);
}

SafeFileWriter::~SafeFileWriter()
{
    if (handle >= 0)
        ::close (handle);

    // Only ever this writer's own file. Once published it has another name.
    if (temporary != juce::File() && ! published)
        ::unlink (pathOf (temporary));
}

std::unique_ptr<juce::OutputStream> SafeFileWriter::createStream()
{
    return std::make_unique<Stream> (*this);
}

bool SafeFileWriter::writeAll (const void* data, size_t numBytes)
{
    if (failed || handle < 0)
        return false;

    const auto* bytes = static_cast<const char*> (data);
    size_t done = 0;

    while (done < numBytes)
    {
        size_t chunk = numBytes - done;

        if (const auto limit = fileFaults().failWriteAfterBytes.load(); limit >= 0)
        {
            if (bytesWritten >= limit)
            {
                failed = true;
                return false;
            }

            chunk = (size_t) juce::jmin<juce::int64> ((juce::int64) chunk, limit - bytesWritten);
        }

        const auto written = ::write (handle, bytes + done, chunk);

        if (written < 0 && errno == EINTR)
            continue;

        if (written <= 0)
        {
            failed = true;
            return false;
        }

        done += (size_t) written;
        bytesWritten += (juce::int64) written;
    }

    return true;
}

bool SafeFileWriter::flushBuffer()
{
    if (buffered == 0)
        return ! failed;

    const size_t toWrite = buffered;
    buffered = 0;
    return writeAll (buffer.getData(), toWrite);
}

bool SafeFileWriter::write (const void* data, size_t numBytes)
{
    if (failed || handle < 0)
        return false;

    position += (juce::int64) numBytes;

    if (numBytes >= bufferSize)
        return flushBuffer() && writeAll (data, numBytes);

    if (buffered + numBytes > bufferSize && ! flushBuffer())
        return false;

    std::memcpy (juce::addBytesToPointer (buffer.getData(), buffered), data, numBytes);
    buffered += numBytes;
    return true;
}

bool SafeFileWriter::seek (juce::int64 newPosition)
{
    if (! flushBuffer() || handle < 0)
        return false;

    if (::lseek (handle, (off_t) newPosition, SEEK_SET) != (off_t) newPosition)
    {
        failed = true;
        return false;
    }

    position = newPosition;
    return true;
}

juce::Result SafeFileWriter::finish()
{
    if (finished)
        return failed ? juce::Result::fail ("The file could not be written.") : juce::Result::ok();

    if (handle < 0)
        return juce::Result::fail ("The file could not be created in " + target.getParentDirectory().getFullPathName());

    flushBuffer();

    // fsync is asked for the errors it reports (a full disk can show up only
    // here), not as a promise about power cuts.
    if (! failed && (fileFaults().failSync.load() || ::fsync (handle) != 0))
        failed = true;

    const int closed = ::close (handle);
    handle = -1;
    finished = true;

    if (closed != 0 || fileFaults().failClose.load())
        failed = true;

    return failed ? juce::Result::fail ("The file could not be written (is the disk full?).") : juce::Result::ok();
}

PublishResult SafeFileWriter::notReady() const
{
    return { PublishResult::Status::failed, "The file could not be written." };
}

PublishResult moveFileAsNew (const juce::File& from, const juce::File& to)
{
    using Status = PublishResult::Status;
    auto& faults = fileFaults();
    const auto exists = [&to] { return PublishResult { Status::targetExists, "A file with this name already exists: " + to.getFullPathName() }; };
    const auto cannot = [&to] { return PublishResult { Status::failed, "The file could not be saved to " + to.getFullPathName() }; };

    if (faults.failRename.load())
        return cannot();

    const auto fromPath = from.getFullPathName();
    const auto toPath = to.getFullPathName();

    // 1. A rename that refuses to replace: one step, nothing is ever overwritten.
   #if JUCE_MAC
    if (! faults.noExclusiveRename.load())
    {
        if (::renamex_np (fromPath.toRawUTF8(), toPath.toRawUTF8(), RENAME_EXCL) == 0)
            return { Status::ok, {} };

        if (errno == EEXIST)
            return exists();

        if (errno != ENOTSUP && errno != EINVAL)
            return cannot();
    }
   #endif

    // 2. A second name for the file, which also fails if the name is taken.
    if (! faults.noHardLinks.load())
    {
        if (::link (fromPath.toRawUTF8(), toPath.toRawUTF8()) == 0)
        {
            if (! faults.failUnlinkAfterLink.load() && ::unlink (fromPath.toRawUTF8()) == 0)
                return { Status::ok, {} };

            // The file now has both names. Take the new one away again so
            // that what is reported - nothing was moved - is what is there.
            if (::unlink (toPath.toRawUTF8()) == 0)
                return cannot();

            // Neither name can be removed: the file is under the new name
            // (and still under the old one), and that is the truth to report.
            return { Status::ok, {} };
        }

        if (errno == EEXIST)
            return exists();

        if (errno != ENOTSUP && errno != EOPNOTSUPP && errno != EPERM)
            return cannot();
    }

    // 3. Disks with neither (exFAT, some network shares): take the name with
    //    an empty file of our own - which fails if the name is taken - and
    //    move the file onto that.
    const int placeholder = ::open (toPath.toRawUTF8(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);

    if (placeholder < 0)
        return errno == EEXIST ? exists() : cannot();

    // Is the name still our empty file? (Compared by the file itself, not by
    // its name; and "empty" guards disks that number all empty files alike.)
    const auto stillOurs = [placeholder, &toPath]
    {
        struct stat ours, named;
        return ::fstat (placeholder, &ours) == 0 && ::lstat (toPath.toRawUTF8(), &named) == 0
               && sameFile (ours, named) && named.st_size == 0 && ours.st_size == 0;
    };

    // Locked while it stands in for the real file: another FXtend that was
    // told to replace "the file of this name" waits, and then finds another file.
    // Where the disk has no locks, the check below is all there is.
    const int lockError = ::flock (placeholder, LOCK_EX | LOCK_NB) == 0 ? 0 : errno;
    bool moved = false;

    if (lockError == 0 || lockIsUnsupported (lockError))
    {
        if (faults.beforeFinalRename)
            faults.beforeFinalRename();

        // Checked as late as possible. If something else has the name now, it
        // is not ours to replace: stop, and leave it alone.
        if (stillOurs())
            moved = ::rename (fromPath.toRawUTF8(), toPath.toRawUTF8()) == 0;
    }

    // Nothing was moved: take the reserved name away again - but only if it
    // still is our empty file. Whatever else is there stays.
    if (! moved && stillOurs())
        ::unlink (toPath.toRawUTF8());

    ::close (placeholder);
    return moved ? PublishResult { Status::ok, {} } : cannot();
}

PublishResult SafeFileWriter::publishAsNew()
{
    if (! finished || failed || published)
        return notReady();

    auto result = moveFileAsNew (temporary, target);
    published = result.wasOk();
    return result;
}

PublishResult SafeFileWriter::publishReplacing (const FileStamp& agreed)
{
    if (! finished || failed || published)
        return notReady();

    using Status = PublishResult::Status;
    const auto targetPath = target.getFullPathName();
    const auto changed = [this]
    {
        return PublishResult { Status::targetChanged, target.getFileName() + " was changed or removed by something else in the meantime, so it was "
                                                                             "not replaced. Nothing was written." };
    };

    if (! agreed.exists)
        return changed();

    // The lock is on the file being replaced: another FXtend about to replace
    // the same file waits here, and then finds the name stands for a different
    // file than the one it agreed to replace.
    const int existing = ::open (targetPath.toRawUTF8(), O_RDONLY | O_CLOEXEC);

    if (existing < 0)
        return errno == ENOENT ? changed()
                               : PublishResult { Status::failed, target.getFileName() + " could not be opened, so it was not replaced." };

    PublishResult result;

    if (const int error = lockExclusively (existing, lockWaitMilliseconds); error != 0)
    {
        result = { Status::failed, target.getFileName() + (lockIsUnsupported (error) ? " is on a disk without file locks, so it cannot be replaced safely. "
                                                                                       "Nothing was changed; save under a new name instead."
                                                                                     : " is in use, so it was not replaced. Nothing was changed.") };
    }
    else
    {
        struct stat locked, named;

        if (::fstat (existing, &locked) != 0 || ::lstat (targetPath.toRawUTF8(), &named) != 0
            || ! sameFile (locked, named) || stampOf (named) != agreed)
        {
            result = changed();
        }
        else if (fileFaults().failRename.load() || ::rename (temporary.getFullPathName().toRawUTF8(), targetPath.toRawUTF8()) != 0)
        {
            result = { Status::failed, "The file could not be saved to " + targetPath };
        }
        else
        {
            published = true;
            result = { Status::ok, {} };
        }
    }

    ::close (existing);     // releases the lock
    return result;
}

PublishResult SafeFileWriter::publishOver()
{
    if (! finished || failed || published)
        return notReady();

    // rename(2) puts the new file in place in one step or leaves the old one.
    if (fileFaults().failRename.load() || ::rename (pathOf (temporary), pathOf (target)) != 0)
        return { PublishResult::Status::failed, "The file could not be saved to " + target.getFullPathName() };

    published = true;
    return { PublishResult::Status::ok, {} };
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

    handle = ::open (pathOf (folder.getChildFile (".lock")), O_RDWR | O_CREAT | O_CLOEXEC, 0644);

    if (handle < 0)
    {
        reason = what + " cannot be written to" + nothingChanged;
        return;
    }

    const int error = lockExclusively (handle, waitMilliseconds);

    if (error == 0)
    {
        held = true;
        return;
    }

    if (error == EWOULDBLOCK)
        reason = what + " is in use by another FXtend" + nothingChanged + " Please try again.";
    else if (lockIsUnsupported (error))
        reason = what + " is on a disk without file locks, so it cannot be changed safely" + nothingChanged;
    else if (error == ENOLCK)
        reason = "The system has no file lock to spare at the moment" + nothingChanged + " Please try again.";
    else
        reason = what + " could not be locked (error " + juce::String (error) + ")" + nothingChanged;
}

FolderLock::~FolderLock()
{
    if (handle >= 0)
        ::close (handle);       // releases the lock; the file itself stays
}

} // namespace fxtend
