#pragma once

#include "PluginTestSupport.h"
#include "SafeFile.h"
#include "SafeFileFaults.h"
#include "preset/PresetManager.h"

#include <juce_cryptography/juce_cryptography.h>

#include <cstdlib>
#include <fcntl.h>
#include <map>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace fxtest
{

/** Switches every injected fault off again when a test ends, however it ends. */
struct FaultGuard
{
    FaultGuard()    { fxtend::fileFaults().reset(); }
    ~FaultGuard()   { fxtend::fileFaults().reset(); }
};

/** Every file below a folder with the hash of its contents: to show that a
    failed operation changed nothing, byte for byte, and left nothing behind.
    The lock file is left out (it may be created by a failed attempt, and is
    meant to stay). */
inline std::map<juce::String, juce::String> folderContents (const juce::File& folder)
{
    std::map<juce::String, juce::String> contents;

    for (const auto& file : folder.findChildFiles (juce::File::findFiles, true))
        if (file.getFileName() != ".lock")
            contents[file.getRelativePathFrom (folder)] = juce::SHA256 (file).toHexString();

    return contents;
}

inline int countTemporaryFiles (const juce::File& folder)
{
    return folder.findChildFiles (juce::File::findFiles, true, ".fxtend-*.tmp").size();
}

/** A preset that can be told from others by one number. */
inline fxtend::PresetData markedPreset (float mark)
{
    fxtend::PresetData preset;
    preset.patch.macros = { mark, 0.5f, 0.5f, 0.5f };
    return preset;
}

inline float markOf (fxtend::PresetManager& manager, const juce::String& name)
{
    fxtend::PresetData preset;
    manager.refresh();
    REQUIRE (manager.load (manager.indexOf (name), preset).wasOk());
    return preset.patch.macros[0];
}

/** Runs this test program again as another process, to do one thing to a
    folder (see "[.child]" in PresetGuardTests.cpp). What it is to do goes in
    environment variables.

    Started with posix_spawn rather than fork: a forked copy of a program with
    several threads can hang before it gets as far as running anything, and
    these tests are about what the child does, not whether it starts. */
struct ChildProcess
{
    ChildProcess (const juce::String& operation, const juce::File& folder, const juce::StringPairArray& settings = {})
    {
        result = folder.getSiblingFile ("child-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + ".txt");

        // The child's environment: this one's, plus what it is asked to do.
        juce::StringArray environment;

        for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry)
            if (! juce::String (*entry).startsWith ("FXTEND_CHILD_"))
                environment.add (juce::String::fromUTF8 (*entry));

        environment.add ("FXTEND_CHILD_OP=" + operation);
        environment.add ("FXTEND_CHILD_FOLDER=" + folder.getFullPathName());
        environment.add ("FXTEND_CHILD_RESULT=" + result.getFullPathName());

        for (const auto& key : settings.getAllKeys())
            environment.add ("FXTEND_CHILD_" + key + "=" + settings[key]);

        std::vector<char*> environmentPointers;

        for (auto& entry : environment)
            environmentPointers.push_back (const_cast<char*> (entry.toRawUTF8()));

        environmentPointers.push_back (nullptr);

        const auto program = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
        const juce::String filter ("[.child]");
        char* const arguments[] = { const_cast<char*> (program.toRawUTF8()), const_cast<char*> (filter.toRawUTF8()), nullptr };

        // Nothing of the child's output is wanted here.
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init (&actions);
        posix_spawn_file_actions_addopen (&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen (&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

        const int error = posix_spawn (&pid, program.toRawUTF8(), &actions, nullptr, arguments, environmentPointers.data());
        posix_spawn_file_actions_destroy (&actions);
        REQUIRE (error == 0);
    }

    ~ChildProcess()
    {
        kill();
        result.deleteFile();
    }

    /** Ends the child at once (SIGKILL): it gets no chance to tidy up. */
    void kill()
    {
        if (pid > 0)
        {
            ::kill (pid, SIGKILL);
            waitForExit (10000);
        }
    }

    bool waitForExit (int timeoutMilliseconds)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMilliseconds;

        while (pid > 0)
        {
            int status = 0;

            if (::waitpid (pid, &status, WNOHANG) == pid)
                pid = -1;
            else if (juce::Time::getMillisecondCounter() >= deadline)
                return false;
            else
                juce::Thread::sleep (5);
        }

        return true;
    }

    /** What the child wrote when it had done its work ("done", "failed: ..."). */
    juce::String waitForResult (int timeoutMilliseconds = 120000)
    {
        waitForExit (timeoutMilliseconds);
        return result.loadFileAsString().trim();
    }

    /** Waits until the child says it has got as far as `text`. */
    bool waitForText (const juce::String& text, int timeoutMilliseconds = 120000)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMilliseconds;

        while (juce::Time::getMillisecondCounter() < deadline)
        {
            if (result.loadFileAsString().contains (text))
                return true;

            juce::Thread::sleep (10);
        }

        return false;
    }

    pid_t pid = -1;
    juce::File result;
};

} // namespace fxtest
