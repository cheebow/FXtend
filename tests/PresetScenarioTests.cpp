// The compatibility baseline of preset management (0.1.5): a fixed sequence of
// operations on a preset folder, with everything a user or another FXtend can
// observe written down - results, messages, the list, and every file with its
// contents - and compared with tests/fixtures/preset-scenario-0.1.5.txt, which
// was written by the 0.1.5 implementation. A change to preset management must
// not change one line of it.
//   FXTEND_WRITE_PRESET_SCENARIO=<file>  writes the transcript there (to make a baseline, or to look at a difference)
// Nothing in it is random: FXtend's presets carry no ids, and the temporary
// folder is written as <root>.
#include "FileTestSupport.h"
#include "preset/FactoryPresets.h"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>

using namespace fxtend;
using namespace fxtest;

namespace
{
    struct Transcript
    {
        explicit Transcript (const juce::File& rootToHide) : root (rootToHide.getFullPathName()) {}

        void line (const juce::String& text)        { lines.add (text.replace (root, "<root>")); }

        void save (const juce::String& what, const PresetSaveResult& r)
        {
            const char* status = r.status == PresetSaveResult::Status::saved ? "saved"
                               : r.status == PresetSaveResult::Status::needsConfirmation ? "needsConfirmation" : "failed";
            line (what + " -> " + status + " name=[" + r.name + "] revision=[" + r.revision + "] unreadable=" + juce::String ((int) r.existingIsUnreadable)
                  + " gone=" + juce::String ((int) r.targetIsGone) + " message=[" + r.message + "]");
        }

        void result (const juce::String& what, const juce::Result& r, const juce::String& more = {})
        {
            line (what + " -> " + (r.wasOk() ? juce::String ("ok") : "failed [" + r.getErrorMessage() + "]") + more);
        }

        /** The user presets as a manager lists them, and every file below the folder (name, size, hash). */
        void state (const juce::String& who, PresetManager& manager, const juce::File& folder)
        {
            for (int i = manager.getNumFactoryPresets(); i < manager.getNumPresets(); ++i)
                line ("  " + who + " lists [" + manager.getName (i) + "] type=" + juce::String ((int) manager.getFxType (i)) + " revision=[" + manager.getRevision (i) + "]");

            auto files = folder.findChildFiles (juce::File::findFilesAndDirectories, true);
            juce::StringArray names;

            for (const auto& file : files)
                names.add (file.getRelativePathFrom (folder));

            names.sort (false);

            for (const auto& name : names)
            {
                const auto file = folder.getChildFile (name);
                line ("  file [" + name + "] " + (file.isDirectory() ? juce::String ("directory")
                                                                    : juce::String (file.getSize()) + " bytes sha256=" + juce::SHA256 (file).toHexString()));
            }
        }

        juce::String root;
        juce::StringArray lines;
    };

    struct ScenarioManager : PresetManager
    {
        explicit ScenarioManager (const juce::File& folder) : PresetManager (folder)
        {
            removeFile = [] (const juce::File& file) { return file.deleteFile(); };     // nothing goes to the Trash
        }
    };
}

TEST_CASE ("Preset scenario: results, messages, the list and the files are those of 0.1.5", "[presetscenario]")
{
    const FaultGuard faults;
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    Transcript t (storage.root);
    ScenarioManager a (folder), b (folder);
    const auto factoryName = getFactoryPresets()[0].name;

    t.line ("factory presets: " + juce::String (a.getNumFactoryPresets()) + ", first [" + factoryName + "]");
    t.line ("folder exists before the first save: " + juce::String ((int) folder.exists()));

    // New presets, names
    const auto boom = a.saveUser ("Boom", markedPreset (0.1f));
    t.save ("a.saveUser Boom", boom);
    t.save ("a.saveUser '  Padded  '", a.saveUser ("  Padded  ", markedPreset (0.15f)));
    t.save ("a.saveUser ''", a.saveUser ("", markedPreset (0.2f)));
    t.save ("a.saveUser '   '", a.saveUser ("   ", markedPreset (0.2f)));
    t.save ("a.saveUser a/b", a.saveUser ("a/b", markedPreset (0.2f)));
    t.save ("a.saveUser a:b", a.saveUser ("a:b", markedPreset (0.2f)));
    t.save ("a.saveUser <factory>", a.saveUser (factoryName, markedPreset (0.2f)));
    t.state ("a", a, folder);

    // A name that is taken: asked, confirmed, stale, another spelling
    const auto asked = b.saveUser ("Boom", markedPreset (0.2f));
    t.save ("b.saveUser Boom", asked);
    const auto confirmed = b.saveUser ("Boom", markedPreset (0.2f), { asked.revision, true });
    t.save ("b.saveUser Boom confirmed", confirmed);
    t.save ("a.saveUser Boom own stale", a.saveUser ("Boom", markedPreset (0.3f), { boom.revision, false }));
    t.save ("a.saveUser Boom confirmed stale", a.saveUser ("Boom", markedPreset (0.3f), { boom.revision, true }));
    t.save ("b.saveUser Boom own", b.saveUser ("Boom", markedPreset (0.35f), { confirmed.revision, false }));
    const auto other = a.saveUser ("boom", markedPreset (0.4f));
    t.save ("a.saveUser boom", other);
    t.save ("a.saveUser boom confirmed", a.saveUser ("boom", markedPreset (0.4f), { other.revision, true }));
    t.state ("a", a, folder);
    t.state ("b (not refreshed)", b, folder);

    // A file in the way that is not a preset
    REQUIRE (folder.getChildFile ("Junk.fxpreset").replaceWithText ("not a preset"));
    REQUIRE (folder.getChildFile ("Notes.txt").replaceWithText ("the user's notes"));
    const auto junk = a.saveUser ("Junk", markedPreset (0.5f));
    t.save ("a.saveUser Junk (unreadable there)", junk);
    REQUIRE (folder.getChildFile ("Junk.fxpreset").replaceWithText ("not a preset, changed"));
    t.save ("a.saveUser Junk confirmed, changed since", a.saveUser ("Junk", markedPreset (0.5f), { junk.revision, true }));
    const auto junkAgain = a.saveUser ("Junk", markedPreset (0.5f));
    t.save ("a.saveUser Junk again", junkAgain);
    t.save ("a.saveUser Junk confirmed", a.saveUser ("Junk", markedPreset (0.5f), { junkAgain.revision, true }));
    t.state ("a", a, folder);

    // Imports
    t.save ("a.saveUserAsNew Gift", a.saveUserAsNew ("Gift", markedPreset (0.6f)));
    t.save ("b.saveUserAsNew Gift", b.saveUserAsNew ("Gift", markedPreset (0.61f)));
    t.save ("a.saveUserAsNew gift", a.saveUserAsNew ("gift", markedPreset (0.62f)));
    t.save ("a.saveUserAsNew <factory>", a.saveUserAsNew (factoryName, markedPreset (0.63f)));
    t.save ("a.saveUserAsNew a/b", a.saveUserAsNew ("a/b", markedPreset (0.64f)));
    REQUIRE (folder.getChildFile ("Blocked.fxpreset").replaceWithText ("in the way"));
    t.save ("a.saveUserAsNew Blocked", a.saveUserAsNew ("Blocked", markedPreset (0.65f)));
    t.state ("a", a, folder);

    // Loading
    {
        PresetData preset;
        juce::String revision ("untouched");
        t.result ("a.load Boom", a.load (a.indexOf ("Boom"), preset, &revision), " name=[" + preset.name + "] mark=" + juce::String (preset.patch.macros[0], 3) + " revision=[" + revision + "]");
        t.result ("a.load -1", a.load (-1, preset, &revision), " revision=[" + revision + "]");
        t.result ("a.load factory 0", a.load (0, preset, &revision), " name=[" + preset.name + "] revision=[" + revision + "]");
        b.refresh();
        const int gift = b.indexOf ("Gift");
        REQUIRE (folder.getChildFile ("Gift.fxpreset").replaceWithText ("{ broken"));
        t.result ("b.load Gift (broken since)", b.load (gift, preset, &revision), " revision=[" + revision + "]");
        REQUIRE (folder.getChildFile ("Gift.fxpreset").deleteFile());
        t.result ("b.load Gift (gone since)", b.load (gift, preset, &revision), " revision=[" + revision + "]");
    }

    // Renaming
    a.refresh();
    b.refresh();
    {
        juce::String revision ("untouched");
        t.result ("a.rename Boom -> Bang", a.renameUser (a.indexOf ("Boom"), "Bang", &revision), " revision=[" + revision + "]");
        t.result ("b.rename Boom -> Other (gone for b)", b.renameUser (b.indexOf ("Boom"), "Other", &revision), " revision=[" + revision + "]");
        t.result ("a.rename Bang -> BANG", a.renameUser (a.indexOf ("Bang"), "BANG", &revision), " revision=[" + revision + "]");
        t.result ("a.rename BANG -> Junk (taken)", a.renameUser (a.indexOf ("BANG"), "Junk"));
        t.result ("a.rename BANG -> junk (taken, case)", a.renameUser (a.indexOf ("BANG"), "junk"));
        t.result ("a.rename BANG -> Blocked (unreadable there)", a.renameUser (a.indexOf ("BANG"), "Blocked"));
        t.result ("a.rename BANG -> <factory>", a.renameUser (a.indexOf ("BANG"), factoryName));
        t.result ("a.rename BANG -> ''", a.renameUser (a.indexOf ("BANG"), ""));
        t.result ("a.rename BANG -> a/b", a.renameUser (a.indexOf ("BANG"), "a/b"));
        t.result ("a.rename BANG -> BANG", a.renameUser (a.indexOf ("BANG"), "BANG", &revision), " revision=[" + revision + "]");
        t.result ("a.rename factory 0", a.renameUser (0, "Mine"));
        t.result ("a.rename 9999", a.renameUser (9999, "Mine"));
        b.refresh();
        t.save ("a.saveUser Junk own", a.saveUser ("Junk", markedPreset (0.7f), { a.getRevision (a.indexOf ("Junk")), false }));
        t.result ("b.rename Junk -> Treasure (changed for b)", b.renameUser (b.indexOf ("Junk"), "Treasure"));
    }
    t.state ("a", a, folder);
    t.state ("b", b, folder);

    // Deleting
    {
        const auto padded = a.saveUser ("Padded", markedPreset (0.8f), { a.getRevision (a.indexOf ("Padded")), false });
        t.save ("a.saveUser Padded own", padded);
        t.result ("b.delete Padded (changed for b)", b.deleteUser (b.indexOf ("Padded")));
        t.result ("b.delete Padded", b.deleteUser (b.indexOf ("Padded")));
        t.result ("a.delete Padded (gone for a)", a.deleteUser (a.indexOf ("Padded")));
        t.result ("a.delete factory 0", a.deleteUser (0));
        t.result ("a.delete -1", a.deleteUser (-1));
        t.save ("a.saveUser Padded own, deleted", a.saveUser ("Padded", markedPreset (0.81f), { padded.revision, false }));
        t.save ("a.saveUser Padded confirmed, deleted", a.saveUser ("Padded", markedPreset (0.81f), { padded.revision, true }));
        a.removeFile = [] (const juce::File&) { return false; };
        t.result ("a.delete Junk (cannot be removed)", a.deleteUser (a.indexOf ("Junk")));
        a.removeFile = [] (const juce::File& file) { return file.deleteFile(); };
    }
    t.state ("a", a, folder);

    // Without the lock
    for (const int error : { ENOTSUP, ENOLCK, EIO, EWOULDBLOCK })
    {
        const auto before = folderContents (folder);
        a.refresh();
        fileFaults().lockError = error;
        const auto e = "errno " + juce::String (error == ENOTSUP ? "ENOTSUP" : error == ENOLCK ? "ENOLCK" : error == EIO ? "EIO" : "EWOULDBLOCK") + ": ";
        const auto s1 = a.saveUser ("Junk", markedPreset (0.9f), { a.getRevision (a.indexOf ("Junk")), true });
        const auto s2 = a.saveUser ("Brand New", markedPreset (0.9f));
        const auto s3 = a.saveUserAsNew ("Junk", markedPreset (0.9f));
        const auto r1 = a.renameUser (a.indexOf ("Junk"), "Kept");
        const auto r2 = a.deleteUser (a.indexOf ("Junk"));
        fileFaults().lockError = 0;
        t.save (e + "save over", s1);
        t.save (e + "save new", s2);
        t.save (e + "import", s3);
        t.result (e + "rename", r1);
        t.result (e + "delete", r2);
        REQUIRE (folderContents (folder) == before);
    }

    // A write that fails
    {
        const auto before = folderContents (folder);
        fileFaults().failWriteAfterBytes = 1;
        const auto w1 = a.saveUser ("Fails", markedPreset (0.9f));
        const auto w2 = a.saveUser ("Junk", markedPreset (0.9f), { a.getRevision (a.indexOf ("Junk")), false });
        fileFaults().reset();
        fileFaults().failRename = true;
        const auto w3 = a.saveUser ("Fails", markedPreset (0.9f));
        const auto w4 = a.saveUserAsNew ("Fails", markedPreset (0.9f));
        fileFaults().reset();
        t.save ("write fails: new", w1);
        t.save ("write fails: over", w2);
        t.save ("name fails: new", w3);
        t.save ("name fails: import", w4);
        REQUIRE (folderContents (folder) == before);
    }

    // A folder that cannot be made
    {
        const auto blocked = storage.root.getChildFile ("NotAFolder");
        REQUIRE (blocked.replaceWithText ("a file where the folder would be"));
        ScenarioManager c (blocked.getChildFile ("Presets"));
        t.save ("c.saveUser (no folder)", c.saveUser ("Lost", markedPreset (0.1f)));
        t.save ("c.saveUserAsNew (no folder)", c.saveUserAsNew ("Lost", markedPreset (0.1f)));
    }

    a.refresh();
    t.state ("a at the end", a, folder);
    REQUIRE (countTemporaryFiles (folder) == 0);

    const auto transcript = t.lines.joinIntoString ("\n") + "\n";

    if (const char* out = std::getenv ("FXTEND_WRITE_PRESET_SCENARIO"); out != nullptr && *out != 0)
        REQUIRE (juce::File (out).replaceWithText (transcript, false, false, "\n"));

    const auto fixture = juce::File (FXTEND_TEST_FIXTURES_DIR).getChildFile ("preset-scenario-0.1.5.txt");
    REQUIRE (fixture.existsAsFile());
    const auto expected = juce::StringArray::fromLines (fixture.loadFileAsString());
    const auto actual = juce::StringArray::fromLines (transcript);

    for (int i = 0; i < juce::jmax (expected.size(), actual.size()); ++i)
    {
        INFO ("line " << (i + 1));
        REQUIRE (actual[i].toStdString() == expected[i].toStdString());
    }
}
