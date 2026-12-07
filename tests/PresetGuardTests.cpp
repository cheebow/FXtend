// LEGACY-007: a user preset is never replaced, renamed or deleted in a version
// other than the one the user has seen. Every FXtend that is running shares
// one preset folder; here two PresetManagers on one folder stand for two
// plugin instances, and for the cases that need it the test program runs
// itself again as a second process.
#include "FileTestSupport.h"
#include "engine/FxTemplates.h"
#include "preset/FactoryPresets.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

using namespace fxtend;
using namespace fxtest;

namespace
{
    using Status = PresetSaveResult::Status;

    /** A manager as a test wants it: deleting really deletes (nothing goes to the Trash). */
    struct TestManager : PresetManager
    {
        explicit TestManager (const juce::File& folder) : PresetManager (folder)
        {
            removeFile = [] (const juce::File& file) { return file.deleteFile(); };
        }
    };

    PresetSaveIntent replacing (const juce::String& revision, bool confirmedByUser = true)
    {
        return { revision, confirmedByUser };
    }

    float macroOf (FXtendAudioProcessor& processor)
    {
        return processor.getCurrentPatch().macros[0];
    }

    void setMacro (FXtendAudioProcessor& processor, float value)
    {
        setParameter (processor, ParamIDs::macro (0), value);
    }
}

//==============================================================================
// The second process. Does one thing to a preset folder and writes down how it went.

TEST_CASE ("Child process: one operation on a preset folder", "[.child]")
{
    const auto env = [] (const char* name) { const char* value = std::getenv (name); return juce::String (value != nullptr ? value : ""); };

    const auto operation = env ("FXTEND_CHILD_OP");
    const juce::File folder (env ("FXTEND_CHILD_FOLDER"));
    const juce::File resultFile (env ("FXTEND_CHILD_RESULT"));
    const auto name = env ("FXTEND_CHILD_NAME");
    const auto say = [&resultFile] (const juce::String& text) { resultFile.appendText (text + "\n"); };

    if (operation == "hold-lock")
    {
        const FolderLock lock (folder, "The preset folder");
        say (lock.held ? "has the lock" : "refused: " + lock.reason);

        // Holds it until told to let go (or until it is killed).
        const juce::File letGo (env ("FXTEND_CHILD_GO"));

        while (! letGo.exists())
            juce::Thread::sleep (1);

        say ("released");
        return;
    }

    // Looks at the folder first, like an instance with its list on screen,
    // then waits for the moment both processes act at.
    TestManager manager (folder);
    const int index = manager.indexOf (name);
    const auto seen = manager.getRevision (index);
    say ("ready");

    // The starting signal: a file that appears once every contestant is ready.
    const juce::File go (env ("FXTEND_CHILD_GO"));

    while (! go.exists())
        juce::Thread::sleep (1);

    if (operation == "save")
    {
        const auto result = manager.saveUser (name, markedPreset (env ("FXTEND_CHILD_MARK").getFloatValue()),
                                              { seen, seen.isNotEmpty() });
        say (result.wasOk() ? "done" : (result.status == Status::needsConfirmation ? "needs confirmation" : "failed: " + result.message));
    }
    else if (operation == "delete")
    {
        const auto result = manager.deleteUser (index);
        say (result.wasOk() ? "done" : "failed: " + result.getErrorMessage());
    }
    else if (operation == "rename")
    {
        const auto result = manager.renameUser (index, env ("FXTEND_CHILD_NEW_NAME"));
        say (result.wasOk() ? "done" : "failed: " + result.getErrorMessage());
    }
    else if (operation == "import")
    {
        const auto result = manager.saveUserAsNew (name, markedPreset (env ("FXTEND_CHILD_MARK").getFloatValue()));
        say (result.wasOk() ? "done: " + result.name : "failed: " + result.message);
    }
}

//==============================================================================

TEST_CASE ("Saving under a name that is taken asks first, and replaces only the version that was asked about", "[presetguard]")
{
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager a (folder), b (folder);

    // A new name: a new file, no question.
    const auto first = a.saveUser ("Boom", markedPreset (0.1f));
    REQUIRE (first.status == Status::saved);
    REQUIRE (first.name == "Boom");
    REQUIRE (first.revision == a.getRevision (a.indexOf ("Boom")));

    SECTION ("The same name again, with nothing said about replacing: nothing is written")
    {
        const auto before = folderContents (folder);
        const auto second = b.saveUser ("Boom", markedPreset (0.2f));
        REQUIRE (second.status == Status::needsConfirmation);
        REQUIRE (second.name == "Boom");
        REQUIRE (second.revision == first.revision);
        REQUIRE (folderContents (folder) == before);

        // Yes, replace that one.
        const auto confirmed = b.saveUser ("Boom", markedPreset (0.2f), replacing (second.revision));
        REQUIRE (confirmed.status == Status::saved);
        REQUIRE (markOf (a, "Boom") == Catch::Approx (0.2f));
        REQUIRE (countTemporaryFiles (folder) == 0);
    }

    SECTION ("The version this instance wrote itself is replaced without a question")
    {
        const auto again = a.saveUser ("Boom", markedPreset (0.3f), replacing (first.revision, false));
        REQUIRE (again.status == Status::saved);
        REQUIRE (again.revision != first.revision);
        REQUIRE (markOf (b, "Boom") == Catch::Approx (0.3f));

        // But not once another instance has saved over it: then it is a question.
        const auto stale = a.saveUser ("Boom", markedPreset (0.4f), replacing (first.revision, false));
        REQUIRE (stale.status == Status::needsConfirmation);
        REQUIRE (stale.revision == again.revision);
        REQUIRE (markOf (b, "Boom") == Catch::Approx (0.3f));
    }

    SECTION ("While the question is on screen, another instance saves the preset: the answer no longer counts")
    {
        const auto asked = a.saveUser ("Boom", markedPreset (0.5f));
        REQUIRE (asked.status == Status::needsConfirmation);

        REQUIRE (b.saveUser ("Boom", markedPreset (0.6f), replacing (asked.revision)).status == Status::saved);
        const auto before = folderContents (folder);

        const auto late = a.saveUser ("Boom", markedPreset (0.5f), replacing (asked.revision));
        REQUIRE (late.status == Status::failed);
        REQUIRE (late.message.contains ("changed in another FXtend"));
        REQUIRE (folderContents (folder) == before);
        REQUIRE (markOf (a, "Boom") == Catch::Approx (0.6f));
    }

    SECTION ("While the question is on screen, another instance deletes the preset: it is not made again")
    {
        const auto asked = a.saveUser ("Boom", markedPreset (0.5f));
        REQUIRE (asked.status == Status::needsConfirmation);
        b.refresh();
        REQUIRE (b.deleteUser (b.indexOf ("Boom")).wasOk());

        const auto late = a.saveUser ("Boom", markedPreset (0.5f), replacing (asked.revision));
        REQUIRE (late.status == Status::failed);
        REQUIRE (late.targetIsGone);
        REQUIRE (folder.getNumberOfChildFiles (juce::File::findFiles, "*.fxpreset") == 0);

        // Saving again is a plain new preset.
        REQUIRE (a.saveUser ("Boom", markedPreset (0.5f)).status == Status::saved);
    }

    SECTION ("Two instances that saw the same version: the first to replace it wins, the second is refused")
    {
        const auto seen = first.revision;
        REQUIRE (a.saveUser ("Boom", markedPreset (0.7f), replacing (seen)).status == Status::saved);
        const auto before = folderContents (folder);

        REQUIRE (b.saveUser ("Boom", markedPreset (0.8f), replacing (seen)).status == Status::failed);
        REQUIRE (folderContents (folder) == before);
        REQUIRE (markOf (b, "Boom") == Catch::Approx (0.7f));
    }

    SECTION ("A name that differs only in upper and lower case is the same preset")
    {
        const auto before = folderContents (folder);

        const auto asked = b.saveUser ("BOOM", markedPreset (0.9f));
        REQUIRE (asked.status == Status::needsConfirmation);
        REQUIRE (asked.name == "Boom");                 // what is in the way, as it is spelt on disk
        REQUIRE (folderContents (folder) == before);

        // Agreed: the preset keeps its file and its spelling.
        const auto confirmed = b.saveUser ("BOOM", markedPreset (0.9f), replacing (asked.revision));
        REQUIRE (confirmed.status == Status::saved);
        REQUIRE (confirmed.name == "Boom");
        REQUIRE (folder.getNumberOfChildFiles (juce::File::findFiles, "*.fxpreset") == 1);
        REQUIRE (folder.findChildFiles (juce::File::findFiles, false, "*.fxpreset")[0].getFileName() == "Boom.fxpreset");
        REQUIRE (markOf (a, "Boom") == Catch::Approx (0.9f));
    }

    SECTION ("A file of that name that is not a readable preset is not silently replaced either")
    {
        const auto junk = folder.getChildFile ("Notes.fxpreset");
        REQUIRE (junk.replaceWithText ("something the user keeps here"));
        a.refresh();
        REQUIRE (a.indexOf ("Notes") == -1);            // not listed: it is not a preset

        const auto asked = a.saveUser ("Notes", markedPreset (0.1f));
        REQUIRE (asked.status == Status::needsConfirmation);
        REQUIRE (asked.existingIsUnreadable);
        REQUIRE (junk.loadFileAsString() == "something the user keeps here");

        REQUIRE (a.saveUser ("Notes", markedPreset (0.1f), replacing (asked.revision)).status == Status::saved);
        REQUIRE (a.indexOf ("Notes") >= 0);
    }
}

TEST_CASE ("Renaming and deleting act on the version on screen, and renaming never replaces a preset", "[presetguard]")
{
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager a (folder);
    REQUIRE (a.saveUser ("One", markedPreset (0.1f)).wasOk());
    REQUIRE (a.saveUser ("Two", markedPreset (0.2f)).wasOk());
    TestManager b (folder);     // sees both, as a does

    SECTION ("A preset changed elsewhere since the list was made is neither deleted nor renamed")
    {
        REQUIRE (a.saveUser ("One", markedPreset (0.9f), replacing (a.getRevision (a.indexOf ("One")))).wasOk());
        const auto before = folderContents (folder);

        // b still shows the old "One". Its list is brought up to date by the refusal.
        const auto deleted = b.deleteUser (b.indexOf ("One"));
        REQUIRE (deleted.failed());
        REQUIRE (deleted.getErrorMessage().contains ("changed in another FXtend"));
        REQUIRE (folderContents (folder) == before);

        // Now b has seen the new version, and the user may decide again.
        REQUIRE (b.renameUser (b.indexOf ("One"), "Uno").wasOk());
        REQUIRE (markOf (a, "Uno") == Catch::Approx (0.9f));
    }

    SECTION ("An update and a delete of the same version: whichever comes second is refused")
    {
        const auto seen = a.getRevision (a.indexOf ("One"));

        SECTION ("delete first")
        {
            REQUIRE (b.deleteUser (b.indexOf ("One")).wasOk());
            const auto save = a.saveUser ("One", markedPreset (0.5f), replacing (seen));
            REQUIRE (save.status == Status::failed);
            REQUIRE (save.targetIsGone);
            REQUIRE_FALSE (folder.getChildFile ("One.fxpreset").exists());
        }

        SECTION ("update first")
        {
            REQUIRE (a.saveUser ("One", markedPreset (0.5f), replacing (seen)).wasOk());
            REQUIRE (b.deleteUser (b.indexOf ("One")).failed());
            REQUIRE (markOf (a, "One") == Catch::Approx (0.5f));
        }
    }

    SECTION ("Two renames of the same preset: the second finds it gone")
    {
        REQUIRE (a.renameUser (a.indexOf ("One"), "First").wasOk());
        const auto before = folderContents (folder);

        const auto second = b.renameUser (b.indexOf ("One"), "Premier");
        REQUIRE (second.failed());
        REQUIRE (folderContents (folder) == before);
        REQUIRE (b.indexOf ("First") >= 0);             // the list is up to date again
    }

    SECTION ("Renaming onto a name that is taken - in any spelling - is refused")
    {
        const auto before = folderContents (folder);
        REQUIRE (a.renameUser (a.indexOf ("One"), "Two").failed());
        REQUIRE (a.renameUser (a.indexOf ("One"), "TWO").failed());
        REQUIRE (folderContents (folder) == before);

        // A name that appeared since this instance last looked counts too.
        REQUIRE (b.saveUser ("Three", markedPreset (0.3f)).wasOk());
        REQUIRE (a.indexOf ("Three") == -1);
        REQUIRE (a.renameUser (a.indexOf ("One"), "Three").failed());
        REQUIRE (markOf (a, "Three") == Catch::Approx (0.3f));
        REQUIRE (markOf (a, "One") == Catch::Approx (0.1f));
    }

    SECTION ("Changing only the spelling of a preset's own name is a rename like any other")
    {
        juce::String revision;
        REQUIRE (a.renameUser (a.indexOf ("One"), "ONE", &revision).wasOk());
        REQUIRE (a.indexOf ("ONE") >= 0);
        REQUIRE (a.indexOf ("One") == -1);
        REQUIRE (revision == a.getRevision (a.indexOf ("ONE")));
        REQUIRE (folder.getNumberOfChildFiles (juce::File::findFiles, "*.fxpreset") == 2);
        REQUIRE (markOf (a, "ONE") == Catch::Approx (0.1f));
    }
}

TEST_CASE ("An import never replaces a preset: a name that is taken gets a new one", "[presetguard]")
{
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager a (folder), b (folder);

    REQUIRE (a.saveUserAsNew ("Gift", markedPreset (0.1f)).name == "Gift");
    const auto original = folderContents (folder);

    // b has not looked at the folder since, and still gets a free name.
    REQUIRE (b.saveUserAsNew ("Gift", markedPreset (0.2f)).name == "Gift (imported)");
    REQUIRE (a.saveUserAsNew ("gift", markedPreset (0.3f)).name == "gift (imported 2)");      // case does not make it another preset
    REQUIRE (a.saveUserAsNew ("Gift", markedPreset (0.4f)).name == "Gift (imported 3)");

    // Factory names are taken as well.
    const auto factoryName = getFactoryPresets()[0].name;
    REQUIRE (a.saveUserAsNew (factoryName, markedPreset (0.5f)).name == factoryName + " (imported)");

    // The first one is untouched by all of this.
    REQUIRE (folderContents (folder)["Gift.fxpreset"] == original.at ("Gift.fxpreset"));
    REQUIRE (markOf (a, "Gift") == Catch::Approx (0.1f));
    REQUIRE (markOf (a, "Gift (imported)") == Catch::Approx (0.2f));
    REQUIRE (countTemporaryFiles (folder) == 0);
}

TEST_CASE ("A preset that is too large to be read back is not written", "[presetguard]")
{
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager manager (folder);

    // The only free text in a preset: where a sample came from.
    auto preset = markedPreset (0.1f);
    preset.sampleRefs[0].id = juce::String::repeatedString ("a", 64);
    preset.sampleRefs[0].fileName = preset.sampleRefs[0].id + ".wav";
    preset.sampleRefs[0].name = "x.wav";

    preset.sampleRefs[0].originalPath = juce::String::repeatedString ("p", (int) PresetSerializer::maxFileBytes);
    const auto refused = manager.saveUser ("Huge", preset);
    REQUIRE (refused.status == Status::failed);
    REQUIRE (refused.message.contains ("too large"));
    REQUIRE (folder.getNumberOfChildFiles (juce::File::findFiles, "*.fxpreset") == 0);

    // A file over the limit that got into the folder some other way is not
    // listed, not loaded - and not silently replaced.
    const auto big = folder.getChildFile ("Big.fxpreset");
    folder.createDirectory();

    {
        juce::FileOutputStream stream (big);
        REQUIRE (stream.openedOk());
        REQUIRE (stream.setPosition (PresetSerializer::maxFileBytes));
        REQUIRE (stream.writeByte ('x'));
    }

    manager.refresh();
    REQUIRE (manager.indexOf ("Big") == -1);
    REQUIRE (manager.saveUser ("Big", markedPreset (0.2f)).status == Status::needsConfirmation);
    REQUIRE (big.getSize() == PresetSerializer::maxFileBytes + 1);

    // Just under the limit is fine, and comes back.
    preset.sampleRefs[0].originalPath = juce::String::repeatedString ("p", (int) PresetSerializer::maxFileBytes - 20000);
    REQUIRE (manager.saveUser ("Large", preset).status == Status::saved);
    PresetData loaded;
    REQUIRE (manager.load (manager.indexOf ("Large"), loaded).wasOk());
    REQUIRE (loaded.sampleRefs[0].originalPath.length() == (int) PresetSerializer::maxFileBytes - 20000);
}

// Independent review 1, K-1 (the Kit's readLimited): a FIFO or a link to an
// endless device with a preset's name used to stop the list (open waits for a
// writer; /dev/zero has no end). The alarm ends the test process if it does.
TEST_CASE ("A FIFO or a device in the preset folder does not stop the list", "[presetguard][review1]")
{
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager manager (folder);
    REQUIRE (manager.saveUser ("Real", markedPreset (0.3f)).wasOk());
    const auto real = folder.getChildFile ("Real.fxpreset");
    REQUIRE (real.existsAsFile());
    ::alarm (30);

    const auto pipe = folder.getChildFile ("Pipe.fxpreset");
    REQUIRE (::mkfifo (pipe.getFullPathName().toRawUTF8(), 0600) == 0);
    const auto zero = folder.getChildFile ("Zero.fxpreset");
    REQUIRE (juce::File ("/dev/zero").createSymbolicLink (zero, true));

    manager.refresh();
    REQUIRE (manager.indexOf ("Real") >= 0);
    REQUIRE (manager.indexOf ("Pipe") == -1);
    REQUIRE (manager.indexOf ("Zero") == -1);

    // saving still works with those in the folder, and they are left alone
    REQUIRE (manager.saveUser ("Another", markedPreset (0.4f)).wasOk());
    REQUIRE (pipe.exists());
    REQUIRE (zero.isSymbolicLink());

    // the real preset is still read
    PresetData loaded;
    REQUIRE (manager.load (manager.indexOf ("Real"), loaded).wasOk());
    ::alarm (0);
}

TEST_CASE ("A preset save that fails at any point leaves the preset folder exactly as it was", "[presetguard]")
{
    const FaultGuard faults;
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager manager (folder);
    const auto first = manager.saveUser ("Keep", markedPreset (0.1f));
    REQUIRE (first.wasOk());

    // Another instance's temporary file, and one with the name this one would try first.
    REQUIRE (folder.getChildFile (".fxtend-0011223344556677.tmp").replaceWithText ("another instance, half way"));
    REQUIRE (folder.getChildFile (FileFaults::collisionName).replaceWithText ("in the way"));
    const auto before = folderContents (folder);

    const std::vector<std::pair<const char*, std::function<void()>>> everyFault {
        { "the write stops at once",            [] { fileFaults().failWriteAfterBytes = 0; } },
        { "the write stops after 1 byte",       [] { fileFaults().failWriteAfterBytes = 1; } },
        { "the write stops after 3000 bytes",   [] { fileFaults().failWriteAfterBytes = 3000; } },
        { "the flush to disk fails",            [] { fileFaults().failSync = true; } },
        { "the close fails",                    [] { fileFaults().failClose = true; } },
        { "the file cannot be given its name",  [] { fileFaults().failRename = true; } },
        { "no temporary name is free",          [] { fileFaults().temporaryNameCollisions = 1000; } } };

    for (const auto& [name, set] : everyFault)
    {
        INFO (name);

        fileFaults().reset();
        set();
        const auto replaced = manager.saveUser ("Keep", markedPreset (0.9f), replacing (first.revision));
        const auto created = manager.saveUser ("Brand New", markedPreset (0.9f));
        const auto imported = manager.saveUserAsNew ("Keep", markedPreset (0.9f));
        fileFaults().reset();

        REQUIRE (replaced.status == Status::failed);
        REQUIRE (created.status == Status::failed);
        REQUIRE (imported.status == Status::failed);
        REQUIRE (replaced.message.isNotEmpty());
        REQUIRE (folderContents (folder) == before);
        REQUIRE (markOf (manager, "Keep") == Catch::Approx (0.1f));
    }

    // With the temporary name taken a few times over, the save still works
    // and the file in the way is not touched.
    fileFaults().temporaryNameCollisions = 3;
    REQUIRE (manager.saveUser ("Keep", markedPreset (0.9f), replacing (first.revision)).status == Status::saved);
    REQUIRE (folder.getChildFile (FileFaults::collisionName).loadFileAsString() == "in the way");
    REQUIRE (folder.getChildFile (".fxtend-0011223344556677.tmp").loadFileAsString() == "another instance, half way");
}

TEST_CASE ("Without the folder's lock nothing in the preset folder is changed", "[presetguard]")
{
    const FaultGuard faults;
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager manager (folder);
    const auto first = manager.saveUser ("Keep", markedPreset (0.1f));
    REQUIRE (manager.saveUser ("Other", markedPreset (0.2f)).wasOk());
    const auto before = folderContents (folder);
    const auto lockFile = FileStamp::of (folder.getChildFile (".lock"));
    REQUIRE (lockFile.exists);

    for (const int error : { ENOTSUP, EOPNOTSUPP, ENOLCK, EIO, EWOULDBLOCK })
    {
        INFO ("errno " << error);
        fileFaults().lockError = error;

        const auto replaced = manager.saveUser ("Keep", markedPreset (0.9f), replacing (first.revision));
        const auto created = manager.saveUser ("Brand New", markedPreset (0.9f));
        const auto imported = manager.saveUserAsNew ("Keep", markedPreset (0.9f));
        const auto renamed = manager.renameUser (manager.indexOf ("Keep"), "Kept");
        const auto deleted = manager.deleteUser (manager.indexOf ("Other"));

        fileFaults().lockError = 0;

        REQUIRE (replaced.status == Status::failed);
        REQUIRE (created.status == Status::failed);
        REQUIRE (imported.status == Status::failed);
        REQUIRE (renamed.failed());
        REQUIRE (deleted.failed());

        // Every refusal says why, and that nothing happened.
        for (const auto& message : { replaced.message, created.message, imported.message, renamed.getErrorMessage(), deleted.getErrorMessage() })
            REQUIRE (message.contains ("nothing was changed"));

        REQUIRE (folderContents (folder) == before);

        // The lock file is never removed or swapped: there is only ever one.
        REQUIRE (FileStamp::of (folder.getChildFile (".lock")).inode == lockFile.inode);

        // Reading needs no lock.
        REQUIRE (markOf (manager, "Keep") == Catch::Approx (0.1f));
    }

    REQUIRE (manager.saveUser ("Keep", markedPreset (0.9f), replacing (first.revision)).status == Status::saved);
}

TEST_CASE ("Another process holding the lock keeps this one out; when it ends - or dies - the lock is free", "[presetguard][process]")
{
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    TestManager manager (folder);
    REQUIRE (manager.saveUser ("Keep", markedPreset (0.1f)).wasOk());
    const auto before = folderContents (folder);
    const auto lockFile = FileStamp::of (folder.getChildFile (".lock"));

    for (const bool killed : { false, true })
    {
        INFO ((killed ? "the other process is killed" : "the other process finishes"));

        const auto letGo = storage.root.getChildFile (killed ? "let-go-never" : "let-go");
        juce::StringPairArray settings;
        settings.set ("GO", letGo.getFullPathName());
        ChildProcess other ("hold-lock", folder, settings);
        REQUIRE (other.waitForText ("has the lock"));

        // Held elsewhere for as long as this one is prepared to wait (3 s): refused, nothing changed.
        const auto started = juce::Time::getMillisecondCounter();
        const auto refused = manager.saveUser ("While Locked", markedPreset (0.5f));
        REQUIRE (refused.status == Status::failed);
        REQUIRE (refused.message.contains ("in use by another FXtend"));
        REQUIRE (juce::Time::getMillisecondCounter() - started >= 2900u);       // it did wait
        REQUIRE (folderContents (folder) == before);

        if (killed)
        {
            other.kill();                   // SIGKILL: no chance to clean up
        }
        else
        {
            REQUIRE (letGo.create().wasOk());
            REQUIRE (other.waitForText ("released"));
        }

        REQUIRE (other.waitForExit (30000));

        // The same lock file, free again.
        const auto name = killed ? "After Kill" : "After Exit";
        REQUIRE (manager.saveUser (name, markedPreset (0.6f)).status == Status::saved);
        REQUIRE (FileStamp::of (folder.getChildFile (".lock")).inode == lockFile.inode);
        REQUIRE (manager.deleteUser (manager.indexOf (name)).wasOk());
    }
}

TEST_CASE ("Two processes acting on the same version at the same moment: exactly one of them succeeds", "[presetguard][process]")
{
    struct Contest { const char* first; const char* second; };

    const Contest contests[] = { { "save", "save" }, { "save", "delete" }, { "rename", "rename" }, { "rename", "delete" }, { "save", "rename" } };

    for (const auto& contest : contests)
    {
        for (int round = 0; round < 4; ++round)
        {
            INFO (contest.first << " against " << contest.second << ", round " << round);

            TempStorage storage;
            const auto folder = storage.root.getChildFile ("Presets");

            {
                TestManager setup (folder);
                REQUIRE (setup.saveUser ("Shared", markedPreset (0.1f)).wasOk());
            }

            const auto go = storage.root.getChildFile ("go");

            const auto settingsFor = [&] (const char* mark, const char* newName)
            {
                juce::StringPairArray settings;
                settings.set ("NAME", "Shared");
                settings.set ("MARK", mark);
                settings.set ("NEW_NAME", newName);
                settings.set ("GO", go.getFullPathName());
                return settings;
            };

            ChildProcess first (contest.first, folder, settingsFor ("0.25", "Renamed A"));
            ChildProcess second (contest.second, folder, settingsFor ("0.75", "Renamed B"));

            // Both have looked at the folder and seen the same version. Go.
            REQUIRE (first.waitForText ("ready"));
            REQUIRE (second.waitForText ("ready"));
            REQUIRE (go.create().wasOk());

            const auto firstResult = first.waitForResult();
            const auto secondResult = second.waitForResult();
            INFO ("first: " << firstResult << " | second: " << secondResult);

            REQUIRE (firstResult.startsWith ("ready"));
            REQUIRE (secondResult.startsWith ("ready"));

            const bool firstWon = firstResult.endsWith ("done");
            const bool secondWon = secondResult.endsWith ("done");
            REQUIRE (firstWon != secondWon);

            // The folder holds what the winner did and nothing of the loser.
            const auto presets = folder.findChildFiles (juce::File::findFiles, false, "*.fxpreset");
            const juce::String winner = firstWon ? contest.first : contest.second;
            const float winnerMark = firstWon ? 0.25f : 0.75f;
            TestManager check (folder);

            if (winner == "delete")
            {
                REQUIRE (presets.isEmpty());
            }
            else
            {
                REQUIRE (presets.size() == 1);
                const auto expectedName = winner == "save" ? juce::String ("Shared") : juce::String (firstWon ? "Renamed A" : "Renamed B");
                REQUIRE (presets[0].getFileNameWithoutExtension() == expectedName);
                REQUIRE (markOf (check, expectedName) == Catch::Approx (winner == "save" ? winnerMark : 0.1f));
            }

            REQUIRE (countTemporaryFiles (folder) == 0);
        }
    }
}

TEST_CASE ("Two processes saving a new preset, or importing one, under the same name at the same moment", "[presetguard][process]")
{
    for (const char* operation : { "save", "import" })
    {
        for (int round = 0; round < 4; ++round)
        {
            INFO (operation << ", round " << round);

            TempStorage storage;
            const auto folder = storage.root.getChildFile ("Presets");
            const auto go = storage.root.getChildFile ("go");

            const auto settingsFor = [&] (const char* mark)
            {
                juce::StringPairArray settings;
                settings.set ("NAME", "Fresh");
                settings.set ("MARK", mark);
                settings.set ("GO", go.getFullPathName());
                return settings;
            };

            ChildProcess first (operation, folder, settingsFor ("0.25"));
            ChildProcess second (operation, folder, settingsFor ("0.75"));
            REQUIRE (first.waitForText ("ready"));
            REQUIRE (second.waitForText ("ready"));
            REQUIRE (go.create().wasOk());
            const auto firstResult = first.waitForResult();
            const auto secondResult = second.waitForResult();
            INFO ("first: " << firstResult << " | second: " << secondResult);

            TestManager check (folder);
            const auto presets = folder.findChildFiles (juce::File::findFiles, false, "*.fxpreset");

            if (juce::String (operation) == "save")
            {
                // One made the preset; the other is told there is one now and must ask.
                const bool firstWon = firstResult.endsWith ("done");
                const bool secondWon = secondResult.endsWith ("done");
                REQUIRE (firstWon != secondWon);
                REQUIRE ((firstWon ? secondResult : firstResult).endsWith ("needs confirmation"));
                REQUIRE (presets.size() == 1);
                REQUIRE (markOf (check, "Fresh") == Catch::Approx (firstWon ? 0.25f : 0.75f));
            }
            else
            {
                // Both are kept, under two names; neither has replaced the other.
                REQUIRE (firstResult.contains ("done: "));
                REQUIRE (secondResult.contains ("done: "));
                REQUIRE (presets.size() == 2);
                const float marks[] = { markOf (check, "Fresh"), markOf (check, "Fresh (imported)") };
                REQUIRE (std::min (marks[0], marks[1]) == Catch::Approx (0.25f));
                REQUIRE (std::max (marks[0], marks[1]) == Catch::Approx (0.75f));
            }

            REQUIRE (countTemporaryFiles (folder) == 0);
        }
    }
}

//==============================================================================
// The plugin itself: which presets it may replace without asking.

TEST_CASE ("The plugin replaces without asking only the preset version it loaded or saved itself", "[presetguard][plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor a (storage.root), b (storage.root);
    a.getPresetManager().removeFile = b.getPresetManager().removeFile = [] (const juce::File& file) { return file.deleteFile(); };
    const auto folder = storage.root.getChildFile ("Presets");

    setMacro (a, 0.1f);
    REQUIRE (a.trySaveUserPreset ("Mine").status == Status::saved);
    REQUIRE (a.getCurrentPresetName() == "Mine");

    SECTION ("Saving one's own preset again is one click, as it always was")
    {
        setMacro (a, 0.2f);
        REQUIRE (a.trySaveUserPreset ("Mine").status == Status::saved);
        setMacro (a, 0.3f);
        REQUIRE (a.saveUserPreset ("Mine").wasOk());

        b.getPresetManager().refresh();
        REQUIRE (b.loadPreset (b.getPresetManager().indexOf ("Mine")).wasOk());
        REQUIRE (macroOf (b) == Catch::Approx (0.3f));

        // b loaded it, so b may save it too.
        setMacro (b, 0.4f);
        REQUIRE (b.trySaveUserPreset ("Mine").status == Status::saved);

        // And now a's copy is no longer the version on disk: a is asked.
        setMacro (a, 0.5f);
        const auto asked = a.trySaveUserPreset ("Mine");
        REQUIRE (asked.status == Status::needsConfirmation);
        REQUIRE (asked.message.contains ("changed in another FXtend"));
        REQUIRE (a.saveUserPreset ("Mine").failed());            // nobody to ask: nothing is saved
        REQUIRE (markOf (b.getPresetManager(), "Mine") == Catch::Approx (0.4f));

        REQUIRE (a.trySaveUserPreset ("Mine", asked.revision).status == Status::saved);
        REQUIRE (markOf (b.getPresetManager(), "Mine") == Catch::Approx (0.5f));
        setMacro (a, 0.6f);
        REQUIRE (a.trySaveUserPreset ("Mine").status == Status::saved);     // its own again
    }

    SECTION ("Another preset's name, in any spelling, is a question")
    {
        REQUIRE (b.loadPreset (b.getPresetManager().indexOf ("Impact 01 Deep")).wasOk());
        setMacro (b, 0.9f);
        const auto before = folderContents (folder);

        for (const char* name : { "Mine", "MINE", " mine " })
        {
            const auto asked = b.trySaveUserPreset (name);
            REQUIRE (asked.status == Status::needsConfirmation);
            REQUIRE (asked.name == "Mine");
            REQUIRE (asked.message.contains ("already exists"));
        }

        REQUIRE (folderContents (folder) == before);
        REQUIRE (b.getCurrentPresetName() == "Impact 01 Deep");

        const auto asked = b.trySaveUserPreset ("MINE");
        REQUIRE (b.trySaveUserPreset ("MINE", asked.revision).status == Status::saved);
        REQUIRE (b.getCurrentPresetName() == "Mine");
    }

    SECTION ("The question is answered after another instance has changed or deleted the preset: nothing is saved")
    {
        REQUIRE (b.loadPreset (b.getPresetManager().indexOf ("Impact 01 Deep")).wasOk());
        const auto asked = b.trySaveUserPreset ("Mine");
        REQUIRE (asked.status == Status::needsConfirmation);

        // The dialog is open in b. Meanwhile, a saves.
        setMacro (a, 0.7f);
        REQUIRE (a.trySaveUserPreset ("Mine").status == Status::saved);
        const auto before = folderContents (folder);

        const auto late = b.trySaveUserPreset ("Mine", asked.revision);
        REQUIRE (late.status == Status::failed);
        REQUIRE (folderContents (folder) == before);
        REQUIRE (b.getCurrentPresetName() == "Impact 01 Deep");

        // Asked again about the new version; meanwhile a deletes the preset.
        const auto askedAgain = b.trySaveUserPreset ("Mine");
        REQUIRE (askedAgain.status == Status::needsConfirmation);
        REQUIRE (a.deleteCurrentPreset().wasOk());

        const auto gone = b.trySaveUserPreset ("Mine", askedAgain.revision);
        REQUIRE (gone.status == Status::failed);
        REQUIRE (gone.targetIsGone);
        REQUIRE (folder.getNumberOfChildFiles (juce::File::findFiles, "*.fxpreset") == 0);
    }

    SECTION ("One's own preset, deleted elsewhere, is not quietly made again")
    {
        b.getPresetManager().refresh();
        REQUIRE (b.loadPreset (b.getPresetManager().indexOf ("Mine")).wasOk());
        REQUIRE (b.deleteCurrentPreset().wasOk());

        const auto refused = a.trySaveUserPreset ("Mine");
        REQUIRE (refused.status == Status::failed);
        REQUIRE (refused.message.contains ("deleted or renamed in another FXtend"));
        REQUIRE (folder.getNumberOfChildFiles (juce::File::findFiles, "*.fxpreset") == 0);

        // The user has been told; saving again makes a new preset.
        REQUIRE (a.trySaveUserPreset ("Mine").status == Status::saved);
    }

    SECTION ("Renaming keeps the preset one's own; a stale list renames nothing")
    {
        REQUIRE (a.renameCurrentPreset ("Mine Too").wasOk());
        setMacro (a, 0.8f);
        REQUIRE (a.trySaveUserPreset ("Mine Too").status == Status::saved);

        // b still lists "Mine", which is gone.
        REQUIRE (b.loadPreset (b.getPresetManager().indexOf ("Mine")).failed());
    }
}

TEST_CASE ("A sound that came with the project is not taken for the preset of the same name on disk", "[presetguard][plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    juce::MemoryBlock project;

    {
        // The project is saved while "Pad" is the user's preset...
        FXtendAudioProcessor processor (storage.root);
        setMacro (processor, 0.2f);
        REQUIRE (processor.trySaveUserPreset ("Pad").status == Status::saved);
        processor.getStateInformation (project);

        // ...and afterwards "Pad" is worked on and saved again.
        setMacro (processor, 0.8f);
        REQUIRE (processor.trySaveUserPreset ("Pad").status == Status::saved);
    }

    const auto newer = folderContents (folder);

    // The old project is opened.
    FXtendAudioProcessor processor (storage.root);
    processor.setStateInformation (project.getData(), (int) project.getSize());
    REQUIRE (processor.getCurrentPresetName() == "Pad");
    REQUIRE (macroOf (processor) == Catch::Approx (0.2f));

    const auto mustAsk = [&]
    {
        const auto asked = processor.trySaveUserPreset ("Pad");
        REQUIRE (asked.status == Status::needsConfirmation);
        REQUIRE (asked.message.contains ("came with the project"));
        REQUIRE (processor.saveUserPreset ("Pad").failed());
        REQUIRE (folderContents (folder) == newer);         // the newer "Pad" is still there, untouched
        return asked.revision;
    };

    SECTION ("Saving it as \"Pad\" asks first")
    {
        const auto revision = mustAsk();

        // Agreed: saved, and from then on it is this instance's own.
        REQUIRE (processor.trySaveUserPreset ("Pad", revision).status == Status::saved);
        setMacro (processor, 0.3f);
        REQUIRE (processor.trySaveUserPreset ("Pad").status == Status::saved);
    }

    SECTION ("Undo does not turn it into a loaded preset (the FX type change that can be undone)")
    {
        // The sound needs a sample for an FX type change to be undoable.
        const auto file = storage.root.getChildFile ("source/tone.wav");
        writeSineFile (file, 0.5, 440.0);
        REQUIRE (processor.loadSample (0, file).wasOk());

        processor.selectFxType (FxType::impact);
        REQUIRE (processor.getCurrentPresetName() != "Pad");
        REQUIRE (processor.canUndoRandomise());
        processor.undoRandomise();
        REQUIRE (processor.getCurrentPresetName() == "Pad");
        mustAsk();

        // Random and its undo keep the sound's origin too.
        processor.randomise();
        processor.undoRandomise();
        mustAsk();
    }

    SECTION ("Undo gives a preset the instance loaded itself back as its own - in the version it loaded")
    {
        // Loaded from the folder here: this instance's own from now on.
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Pad")).wasOk());
        REQUIRE (macroOf (processor) == Catch::Approx (0.8f));

        const auto file = storage.root.getChildFile ("source/tone.wav");
        writeSineFile (file, 0.5, 440.0);
        REQUIRE (processor.loadSample (0, file).wasOk());
        REQUIRE (processor.trySaveUserPreset ("Pad").status == Status::saved);

        processor.selectFxType (FxType::impact);
        processor.undoRandomise();
        REQUIRE (processor.getCurrentPresetName() == "Pad");
        setMacro (processor, 0.35f);
        REQUIRE (processor.trySaveUserPreset ("Pad").status == Status::saved);         // no question

        // Another instance saves "Pad" while this one is on another FX type:
        // undoing does not adopt what is on disk now.
        processor.selectFxType (FxType::impact);

        {
            FXtendAudioProcessor other (storage.root);
            REQUIRE (other.loadPreset (other.getPresetManager().indexOf ("Pad")).wasOk());
            setMacro (other, 0.99f);
            REQUIRE (other.trySaveUserPreset ("Pad").status == Status::saved);
        }

        processor.undoRandomise();
        const auto asked = processor.trySaveUserPreset ("Pad");
        REQUIRE (asked.status == Status::needsConfirmation);
        REQUIRE (asked.message.contains ("changed in another FXtend"));
    }

    SECTION ("The host restoring the state again resets what was this instance's own")
    {
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Pad")).wasOk());
        REQUIRE (processor.trySaveUserPreset ("Pad").status == Status::saved);
        const auto current = folderContents (folder);

        processor.setStateInformation (project.getData(), (int) project.getSize());
        const auto asked = processor.trySaveUserPreset ("Pad");
        REQUIRE (asked.status == Status::needsConfirmation);
        REQUIRE (folderContents (folder) == current);
    }
}

TEST_CASE ("Importing a package twice, or onto a name that is taken, keeps every preset", "[presetguard][plugin][package]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage studio, laptop, transfer;
    const auto package = transfer.root.getChildFile ("Gift.fxtendpack");

    {
        FXtendAudioProcessor processor (studio.root);
        setMacro (processor, 0.15f);
        REQUIRE (processor.trySaveUserPreset ("Gift").status == Status::saved);
        REQUIRE (processor.exportPresetPackage (package).wasOk());
    }

    FXtendAudioProcessor processor (laptop.root);
    setMacro (processor, 0.95f);
    REQUIRE (processor.trySaveUserPreset ("gift").status == Status::saved);         // the user's own, spelt differently
    const auto own = folderContents (laptop.root.getChildFile ("Presets"));

    REQUIRE (processor.importPresetPackage (package).wasOk());
    REQUIRE (processor.getCurrentPresetName() == "Gift (imported)");
    REQUIRE (processor.importPresetPackage (package).wasOk());
    REQUIRE (processor.getCurrentPresetName() == "Gift (imported 2)");

    // The imported preset is the instance's own: saving it again asks nothing.
    setMacro (processor, 0.5f);
    REQUIRE (processor.trySaveUserPreset ("Gift (imported 2)").status == Status::saved);

    // The user's "gift" has not changed by a byte.
    const auto now = folderContents (laptop.root.getChildFile ("Presets"));
    REQUIRE (now.size() == 3);
    REQUIRE (now.at ("gift.fxpreset") == own.at ("gift.fxpreset"));
}
