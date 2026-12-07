// LEGACY-012: the development tools that write pictures and WAV files never
// destroy a file that is already there, unless they are told to replace it.
#include "DevelopmentFiles.h"
#include "FileTestSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>

using namespace fxtend;
using namespace fxtest;

namespace
{
    juce::Image picture (juce::Colour colour)
    {
        juce::Image image (juce::Image::ARGB, 64, 48, true);
        juce::Graphics g (image);
        g.fillAll (colour);
        return image;
    }

    juce::Colour colourOf (const juce::File& file)
    {
        const auto image = juce::ImageFileFormat::loadFrom (file);
        REQUIRE (image.isValid());
        REQUIRE (image.getWidth() == 64);
        return image.getPixelAt (10, 10);
    }
}

TEST_CASE ("Development pictures and WAVs never replace a file unless told to", "[devfiles]")
{
    const FaultGuard faults;
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("renders");
    const DevelopmentOutput careful (folder, false), replacing (folder, true);

    REQUIRE (careful.checkNames ({ "editor.png", "other.png" }).wasOk());
    REQUIRE (careful.writePng ("editor.png", picture (juce::Colours::red)).wasOk());
    REQUIRE (colourOf (folder.getChildFile ("editor.png")) == juce::Colours::red);

    // Something the user keeps in that folder, with a name the tool also uses.
    REQUIRE (folder.getChildFile ("editor-mixer.png").replaceWithText ("not a picture: the user's own file"));
    const auto before = folderContents (folder);

    SECTION ("A file that is there stops the run before anything is written, and stays")
    {
        const auto check = careful.checkNames ({ "new.png", "editor-mixer.png" });
        REQUIRE (check.failed());
        REQUIRE (check.getErrorMessage().contains ("editor-mixer.png"));
        REQUIRE (check.getErrorMessage().contains ("FXTEND_RENDER_OVERWRITE"));

        REQUIRE (careful.writePng ("editor.png", picture (juce::Colours::blue)).failed());
        REQUIRE (careful.writePng ("editor-mixer.png", picture (juce::Colours::blue)).failed());
        REQUIRE (folderContents (folder) == before);
    }

    SECTION ("Told to replace: the new file takes the old one's place in one step")
    {
        REQUIRE (replacing.checkNames ({ "editor.png", "editor-mixer.png" }).wasOk());
        REQUIRE (replacing.writePng ("editor.png", picture (juce::Colours::blue)).wasOk());
        REQUIRE (colourOf (folder.getChildFile ("editor.png")) == juce::Colours::blue);
        REQUIRE (folder.getChildFile ("editor-mixer.png").loadFileAsString().startsWith ("not a picture"));      // only what was written
        REQUIRE (countTemporaryFiles (folder) == 0);
    }

    SECTION ("A write that fails leaves the old file, also when replacing")
    {
        for (const auto& set : std::vector<std::function<void()>> { [] { fileFaults().failWriteAfterBytes = 10; }, [] { fileFaults().failSync = true; },
                                                                  [] { fileFaults().failClose = true; }, [] { fileFaults().failRename = true; } })
        {
            fileFaults().reset();
            set();
            const auto replaced = replacing.writePng ("editor.png", picture (juce::Colours::blue));
            const auto created = careful.writePng ("brand-new.png", picture (juce::Colours::blue));
            fileFaults().reset();

            REQUIRE (replaced.failed());
            REQUIRE (created.failed());
            REQUIRE (folderContents (folder) == before);
        }

        REQUIRE (replacing.writePng ("editor.png", juce::Image()).failed());       // nothing to write is not a reason to remove a file
        REQUIRE (folderContents (folder) == before);
    }

    SECTION ("Two runs writing the same names at once do not damage each other's files")
    {
        const juce::Colour colours[] = { juce::Colours::green, juce::Colours::yellow, juce::Colours::purple, juce::Colours::orange };

        for (const bool overwrite : { false, true })
        {
            const DevelopmentOutput output (folder, overwrite);
            const juce::String name = overwrite ? "editor.png" : "race.png";
            std::atomic<bool> go { false };
            std::atomic<int> succeeded { 0 };
            std::vector<std::thread> threads;

            for (const auto colour : colours)
            {
                threads.emplace_back ([&, colour]
                {
                    const auto image = picture (colour);

                    while (! go.load())
                        std::this_thread::yield();

                    if (output.writePng (name, image).wasOk())
                        ++succeeded;
                });
            }

            go = true;

            for (auto& thread : threads)
                thread.join();

            // Without overwrite, exactly one of them creates the file. With overwrite, a run that starts
            // only after another has finished replaces that file, as it should (it replaces what is there
            // when it starts): more than one may succeed one after another (seen on a busy CI runner,
            // 2026-12-07). Either way the file is one whole picture and nothing is left behind.
            if (overwrite)
                REQUIRE (succeeded.load() >= 1);
            else
                REQUIRE (succeeded.load() == 1);
            const auto colour = colourOf (folder.getChildFile (name));
            REQUIRE (std::count (std::begin (colours), std::end (colours), colour) == 1);
            REQUIRE (countTemporaryFiles (folder) == 0);
        }

        REQUIRE (folder.getChildFile ("editor-mixer.png").loadFileAsString().startsWith ("not a picture"));
    }

    SECTION ("WAV files go the same way")
    {
        juce::AudioBuffer<float> audio (2, 4800);
        audio.clear();
        audio.setSample (0, 100, 0.5f);

        REQUIRE (careful.writeWav ("Riser.wav", audio, 48000.0).wasOk());
        const auto written = folderContents (folder);
        REQUIRE (careful.writeWav ("Riser.wav", audio, 48000.0).failed());
        REQUIRE (folderContents (folder) == written);

        juce::WavAudioFormat format;
        const std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (folder.getChildFile ("Riser.wav").createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        REQUIRE (reader->lengthInSamples == 4800);

        audio.setSize (2, 9600, true, true, true);
        REQUIRE (replacing.writeWav ("Riser.wav", audio, 48000.0).wasOk());
        const std::unique_ptr<juce::AudioFormatReader> again (format.createReaderFor (folder.getChildFile ("Riser.wav").createInputStream().release(), true));
        REQUIRE (again->lengthInSamples == 9600);
    }

    SECTION ("No folder given: nothing is written anywhere")
    {
        const DevelopmentOutput nowhere (juce::File(), true);
        REQUIRE (nowhere.checkNames ({ "editor.png" }).failed());
        REQUIRE (nowhere.writePng ("editor.png", picture (juce::Colours::red)).failed());
    }
}
