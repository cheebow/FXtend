#pragma once

/** Makes file writing go wrong on purpose. For the test program only: it is
    compiled with the CheebowAudioKit SDK's SafeFile source and its injection
    points (CHEEBOW_AUDIO_FILE_FAULTS=1, CMakeLists.txt), which the plug-in
    does not have (CTest fxtend_no_test_hooks checks the plug-in's binaries).
    At their defaults they do nothing.

    The names are 0.1.4's. All but failReadBack are the Kit's switches
    (cheebow/testing/FileFaults.h); failReadBack is FXtend's own (WavExport). */
#if ! CHEEBOW_AUDIO_FILE_FAULTS
 #error "tests/SafeFileFaults.h is for the test program (CHEEBOW_AUDIO_FILE_FAULTS=1) only"
#endif

#include "SafeFile.h"

#include <cheebow/testing/FileFaults.h>

#include <atomic>
#include <cstdint>
#include <functional>

namespace fxtend
{

struct FileFaults
{
    cheebow::audio::files::testing::FileFaults& kit = cheebow::audio::files::testing::fileFaults();

    std::atomic<std::int64_t>& failWriteAfterBytes = kit.failWriteAfterBytes;   // a write fails once this many bytes are in the file
    std::atomic<bool>& failSync = kit.failSync;
    std::atomic<bool>& failClose = kit.failClose;
    std::atomic<bool>& failRename = kit.failPublish;                   // the step that gives the file its name
    std::atomic<int>& temporaryNameCollisions = kit.temporaryNameCollisions;    // this many attempts use collisionName
    std::atomic<int>& lockError = kit.lockError;                       // errno reported instead of trying to lock
    std::atomic<bool>& noExclusiveRename = kit.noExclusiveRename;      // behave like a disk without it...
    std::atomic<bool>& noHardLinks = kit.noHardLinks;                  // ...and without hard links
    std::atomic<bool>& failReadBack = readBackFault().failReadBack;    // a finished file cannot be opened again to check it
    std::atomic<bool>& failUnlinkAfterLink = kit.failUnlinkAfterLink;  // the old name cannot be removed after the new one was made
    std::function<void()>& beforeFinalRename = kit.beforeReservedMove; // runs between reserving a name and moving the file onto it

    static constexpr const char* collisionName = cheebow::audio::files::testing::FileFaults::collisionName;

    void reset()
    {
        kit.reset();
        readBackFault().failReadBack = false;
    }
};

inline FileFaults& fileFaults()
{
    static FileFaults faults;
    return faults;
}

} // namespace fxtend
