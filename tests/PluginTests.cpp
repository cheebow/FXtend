#include "PluginEditor.h"
#include "DevelopmentFiles.h"
#include "PluginTestSupport.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <functional>

#include <cstdlib>

#include <CoreFoundation/CoreFoundation.h>

using namespace fxtend;

using namespace fxtest;

TEST_CASE ("The plugin ends its body on the bar line reported by the host", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    FakePlayHead playHead;

    setParameter (processor, ParamIDs::tailMode, 0.0f);     // Strict
    setParameter (processor, ParamIDs::lengthUnit, 0.0f);
    setParameter (processor, ParamIDs::lengthValue, 4.0f);

    SECTION ("128 BPM: 4 bars = 7.5 s")
    {
        const long long last = playOneNote (processor, playHead, 512, 9 * 48000);
        REQUIRE (last < 360000);
        REQUIRE (last > 360000 - 480);
    }

    SECTION ("100 BPM: 4 bars = 9.6 s")
    {
        playHead.bpm = 100.0;
        const long long last = playOneNote (processor, playHead, 256, 11 * 48000);
        REQUIRE (last < 460800);
        REQUIRE (last > 460800 - 480);
    }

    SECTION ("1 beat at 96 kHz")
    {
        setParameter (processor, ParamIDs::lengthUnit, 1.0f);
        setParameter (processor, ParamIDs::lengthValue, 1.0f);
        const long long last = playOneNote (processor, playHead, 64, 96000, 96000.0);
        REQUIRE (last < 45000);
        REQUIRE (last > 45000 - 960);
    }
}

TEST_CASE ("Saving and restoring the plugin state brings back the same sound", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    TempStorage storage;
    juce::MemoryBlock saved;
    Patch original;
    EngineSettings originalSettings;

    {
        FXtendAudioProcessor processor (storage.root);
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Whoosh 02 Wide Resonant")).wasOk());
        setParameter (processor, ParamIDs::lengthValue, 8.0f);
        setParameter (processor, ParamIDs::macro (1), 0.9f);

        original = processor.getCurrentPatch();
        originalSettings = processor.getCurrentSettings();
        processor.getStateInformation (saved);
    }

    FXtendAudioProcessor restored (storage.root);
    restored.setStateInformation (saved.getData(), (int) saved.getSize());

    const Patch patch = restored.getCurrentPatch();
    REQUIRE (restored.getCurrentPresetName() == "Whoosh 02 Wide Resonant");
    REQUIRE (patch.fxType == original.fxType);
    REQUIRE (patch.tailMode == original.tailMode);
    REQUIRE (patch.macros[1] == Catch::Approx (0.9f));
    REQUIRE (restored.getCurrentSettings().lengthValue == Catch::Approx (8.0));

    for (size_t layer = 0; layer < patch.synth.size(); ++layer)
    {
        for (const auto& field : getSynthLayerFields())
        {
            INFO ("layer " << layer << " " << field.id);
            REQUIRE (patch.synth[layer].*(field.member) == Catch::Approx (original.synth[layer].*(field.member)).epsilon (1.0e-4).margin (1.0e-4));
        }

        // Custom curve points are not host parameters but must come back too.
        REQUIRE (patch.synth[layer].ampPoints == original.synth[layer].ampPoints);
    }

    // Garbage must not crash or change anything.
    const char junk[] = "this is not plugin state";
    restored.setStateInformation (junk, (int) sizeof (junk));
    REQUIRE (restored.getCurrentPatch().fxType == original.fxType);
}

TEST_CASE ("Choosing an FX type loads its layers; Random can be undone", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);

    processor.selectFxType (FxType::clap);
    REQUIRE (processor.getCurrentPatch().fxType == FxType::clap);
    REQUIRE (processor.getCurrentPatch().synth[0].getType() == SynthType::clap);
    REQUIRE (processor.getCurrentPatch().tailMode == TailMode::natural);

    const auto before = processor.getCurrentPatch().macros;
    REQUIRE_FALSE (processor.canUndoRandomise());

    processor.randomise();
    REQUIRE (processor.getCurrentPatch().fxType == FxType::clap);
    REQUIRE (processor.getCurrentPatch().macros != before);
    REQUIRE (processor.canUndoRandomise());

    processor.undoRandomise();

    for (size_t i = 0; i < before.size(); ++i)
        REQUIRE (processor.getCurrentPatch().macros[i] == Catch::Approx (before[i]));
}

TEST_CASE ("The current user preset can be renamed; factory presets cannot", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);

    REQUIRE_FALSE (processor.isCurrentPresetUserPreset());
    REQUIRE (processor.renameCurrentPreset ("Nope").failed());
    REQUIRE (processor.deleteCurrentPreset().failed());

    REQUIRE (processor.saveUserPreset ("First Name").wasOk());
    REQUIRE (processor.isCurrentPresetUserPreset());

    REQUIRE (processor.renameCurrentPreset ("Second Name").wasOk());
    REQUIRE (processor.getCurrentPresetName() == "Second Name");
    REQUIRE (processor.getPresetManager().indexOf ("First Name") == -1);
    REQUIRE (storage.root.getChildFile ("Presets/Second Name.fxpreset").existsAsFile());

    // The renamed preset loads back as the same sound.
    const auto before = processor.getCurrentPatch();
    REQUIRE (processor.loadPreset (0).wasOk());
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Second Name")).wasOk());
    REQUIRE (processor.getCurrentPatch().fxType == before.fxType);
}

// Saves a picture of the editor for checking the layout:
//   FXTEND_RENDER_DIR=/some/folder FXtendTests "[.snapshot]"
// Pictures that are already there are left alone; FXTEND_RENDER_OVERWRITE=1
// replaces those of an earlier run (see DevelopmentFiles.h).
TEST_CASE ("Render the editor to PNG files", "[.snapshot]")
{
    const auto output = DevelopmentOutput::fromEnvironment();

    {
        // Before anything is rendered: all of the pictures can be written, or none is.
        const auto check = output.checkNames ({ "editor.png", "editor-presets.png", "editor-mixer.png", "editor-advanced.png",
                                                "editor-master.png", "editor-audition.png", "editor-audition-short.png" });
        INFO (check.getErrorMessage());
        REQUIRE (check.wasOk());
    }

    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    const auto sample = storage.root.getChildFile ("Vocal Chop.wav");
    writeSineFile (sample, 2.0, 220.0);
    REQUIRE (processor.loadSample (0, sample).wasOk());

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);

    // Let timers and the background preview render run before each picture.
    const auto pump = [] (int milliseconds)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) milliseconds;

        while (juce::Time::getMillisecondCounter() < end)
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.02, true);
    };

    pump (1200);
    const auto collapsed = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);

    // The page buttons sit in a segmented control (the Kit's), so they are searched for at every depth.
    const std::function<void (juce::Component&, const char*)> clickButton = [&] (juce::Component& parent, const char* name)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* button = dynamic_cast<juce::TextButton*> (child); button != nullptr && button->getButtonText() == name)
                button->triggerClick();

            clickButton (*child, name);
        }
    };

    const auto openPage = [&] (const char* name)
    {
        clickButton (*editor, name);

        pump (600);
        return editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    };

    const auto presets = openPage ("Presets");
    const auto mixer = openPage ("Mixer");
    const auto expanded = openPage ("Advanced");

    // The Master tab of the Advanced page (its button is inside the layer editor).
    const std::function<void (juce::Component&)> clickMaster = [&] (juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* button = dynamic_cast<juce::TextButton*> (child); button != nullptr && button->getButtonText() == "Master")
                button->triggerClick();

            clickMaster (*child);
        }
    };

    clickMaster (*editor);
    pump (600);
    const auto master = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);

    // Every page fits the same window.
    REQUIRE (presets.getBounds() == collapsed.getBounds());
    REQUIRE (mixer.getBounds() == collapsed.getBounds());
    REQUIRE (expanded.getBounds() == collapsed.getBounds());

    const auto save = [&output] (const juce::Image& image, const char* name)
    {
        INFO (name << ": " << image.getWidth() << " x " << image.getHeight());
        REQUIRE (image.isValid());
        const auto written = output.writePng (name, image);
        INFO (written.getErrorMessage());
        REQUIRE (written.wasOk());
    };

    save (collapsed, "editor.png");
    save (presets, "editor-presets.png");
    save (mixer, "editor-mixer.png");
    save (expanded, "editor-advanced.png");
    save (master, "editor-master.png");

    // The Presets page while another preset is being auditioned.
    openPage ("Presets");
    REQUIRE (processor.auditionPreset (processor.getPresetManager().indexOf ("Sub Drop 04 808 Dive")).wasOk());
    pump (1500);
    save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), "editor-audition.png");

    // The same with a short body and a long tail.
    REQUIRE (processor.auditionPreset (processor.getPresetManager().indexOf ("Impact 09 Cinematic")).wasOk());
    setParameter (processor, ParamIDs::lengthValue, 0.5f);
    pump (1500);
    save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), "editor-audition-short.png");
}

TEST_CASE ("Loading a preset while a sound plays never continues it from the middle", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    const auto runBlocks = [&] (int count)
    {
        float peak = 0.0f;

        for (int i = 0; i < count; ++i)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);
            midi.clear();
            peak = std::max (peak, buffer.getMagnitude (0, 512));
        }

        return peak;
    };

    // Host stopped: a riser is half way through when another preset is chosen.
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Riser 01 Classic Noise")).wasOk());
    runBlocks (4);
    processor.triggerPreview();
    runBlocks (200);
    const double phaseBefore = processor.getEngine().getStatus().phase.load();
    REQUIRE (phaseBefore > 0.2);

    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Riser 02 Tonal")).wasOk());
    runBlocks (2);

    // It plays again from the start rather than carrying on.
    const double phaseAfter = processor.getEngine().getStatus().phase.load();
    REQUIRE (phaseAfter >= 0.0);
    REQUIRE (phaseAfter < 0.05);
    REQUIRE (processor.getEngine().getStatus().activeVoices.load() == 1);

    // Nothing sounding: loading stays silent.
    runBlocks (3000);
    REQUIRE (processor.getEngine().getStatus().activeVoices.load() == 0);
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Impact 01 Deep")).wasOk());
    REQUIRE (runBlocks (20) == 0.0f);
}

TEST_CASE ("Auditioning plays a preset from the start without loading it", "[plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    const auto runBlocks = [&] (int count)
    {
        float peak = 0.0f;

        for (int i = 0; i < count; ++i)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);
            peak = std::max (peak, buffer.getMagnitude (0, 512));
        }

        return peak;
    };

    // From silence: it plays, and nothing is loaded.
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Impact 01 Deep")).wasOk());
    runBlocks (4);
    REQUIRE_FALSE (processor.isSounding());
    const auto loaded = processor.getCurrentPatch();
    const int riser = processor.getPresetManager().indexOf ("Riser 01 Classic Noise");
    const int tonal = processor.getPresetManager().indexOf ("Riser 02 Tonal");

    REQUIRE (processor.auditionPreset (riser).wasOk());
    REQUIRE (processor.getAuditionIndex() == riser);
    REQUIRE (runBlocks (100) > 0.001f);
    REQUIRE (processor.isSounding());
    REQUIRE (processor.getEngine().getStatus().phase.load() > 0.1);     // an impact would be over by now
    REQUIRE (processor.getCurrentPresetName() == "Impact 01 Deep");
    REQUIRE (processor.getCurrentPatch().fxType == loaded.fxType);
    REQUIRE (processor.getCurrentPatch().synth[0].type == loaded.synth[0].type);

    // Another one while it plays: one voice, from the start.
    REQUIRE (processor.auditionPreset (tonal).wasOk());
    runBlocks (2);
    REQUIRE (processor.getAuditionIndex() == tonal);
    REQUIRE (processor.getEngine().getStatus().phase.load() < 0.05);
    REQUIRE (processor.getEngine().getStatus().activeVoices.load() == 1);

    // Stop: silent at once, tail included.
    processor.stopSound();
    runBlocks (1);
    REQUIRE (runBlocks (20) == 0.0f);
    REQUIRE (processor.getAuditionIndex() == -1);

    // It ends by itself when the sound is over.
    REQUIRE (processor.auditionPreset (riser).wasOk());
    runBlocks (3000);
    REQUIRE (processor.getAuditionIndex() == -1);

    // A played note stops the audition and sounds the loaded preset.
    REQUIRE (processor.auditionPreset (riser).wasOk());
    runBlocks (50);
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
    runBlocks (1);
    midi.clear();
    REQUIRE (processor.getAuditionIndex() == -1);
    REQUIRE (processor.getEngine().getPatch().fxType == loaded.fxType);

    // Loading by name during an audition only stops it.
    REQUIRE (processor.auditionPreset (riser).wasOk());
    runBlocks (50);
    REQUIRE (processor.loadPreset (tonal).wasOk());
    runBlocks (1);
    REQUIRE (runBlocks (20) == 0.0f);
    REQUIRE (processor.getCurrentPresetName() == "Riser 02 Tonal");
}

namespace
{
    /** The first component at any depth that passes the test, or nullptr. */
    juce::Component* findComponent (juce::Component& parent, const std::function<bool (juce::Component&)>& test)
    {
        for (auto* child : parent.getChildren())
        {
            if (test (*child))
                return child;

            if (auto* found = findComponent (*child, test))
                return found;
        }

        return nullptr;
    }

    juce::TextButton* findButton (juce::Component& parent, const juce::String& text)
    {
        return dynamic_cast<juce::TextButton*> (findComponent (parent, [&text] (juce::Component& c)
        {
            auto* button = dynamic_cast<juce::TextButton*> (&c);
            return button != nullptr && button->getButtonText() == text;
        }));
    }

    /** The sample thumbnail (the one component whose tooltip is about the Anchor). */
    juce::Component* findThumbnail (juce::Component& parent)
    {
        return findComponent (parent, [] (juce::Component& c)
        {
            auto* tooltip = dynamic_cast<juce::SettableTooltipClient*> (&c);
            return tooltip != nullptr && tooltip->getTooltip().startsWith ("Anchor");
        });
    }

    juce::MouseEvent mouseAt (juce::Component& component, float x, juce::ModifierKeys mods, float downX, int clicks = 1)
    {
        auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (source, { x, 5.0f }, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component, now,
                                 { downX, 5.0f }, now, clicks, std::abs (x - downX) > 0.0f);
    }

    /** Remembers the gestures a host is told about. */
    struct GestureCounter final : public juce::AudioProcessorParameter::Listener
    {
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { (starting ? begun : ended)++; }
        int begun = 0, ended = 0;
    };
}

TEST_CASE ("Anchor in the editor: Peak sets it and switches to One-shot, Align End; the thumbnail drags it", "[plugin][anchor][ui]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    writeSwellFile (storage.root.getChildFile ("Reverse Cymbal.wav"), 2.0, 1.2);
    REQUIRE (processor.loadSample (0, storage.root.getChildFile ("Reverse Cymbal.wav")).wasOk());

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);

    auto* peak = findButton (*editor, "Peak");
    auto* thumbnail = findThumbnail (*editor);
    REQUIRE (peak != nullptr);
    REQUIRE (thumbnail != nullptr);
    REQUIRE (thumbnail->getWidth() > 50);

    const auto before = processor.getCurrentPatch().samples[0];
    REQUIRE (before.getMode() != SampleMode::oneShot);
    REQUIRE (before.anchor == 1.0f);

    auto* anchorParameter = processor.getParameters().getParameter ("p1_anchor");
    REQUIRE (anchorParameter != nullptr);
    GestureCounter gestures;
    anchorParameter->addListener (&gestures);

    SECTION ("Peak")
    {
        peak->triggerClick();           // posted: runs on the message loop

        const auto until = juce::Time::getMillisecondCounter() + 400;

        while (juce::Time::getMillisecondCounter() < until)
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.02, true);

        const auto after = processor.getCurrentPatch().samples[0];
        REQUIRE (after.getMode() == SampleMode::oneShot);
        REQUIRE (after.isEndAligned());
        REQUIRE (after.anchor == Catch::Approx (0.6).margin (0.002));           // 1.2 s of 2 s, within a cycle of the tone
        REQUIRE (gestures.begun == 1);
        REQUIRE (gestures.ended == 1);

        // The other slots are left alone.
        REQUIRE (processor.getCurrentPatch().samples[1].anchor == 1.0f);
    }

    SECTION ("Drag, Shift-drag, double-click")
    {
        const auto width = (float) thumbnail->getWidth();

        thumbnail->mouseDown (mouseAt (*thumbnail, 0.25f * width, {}, 0.25f * width));
        thumbnail->mouseDrag (mouseAt (*thumbnail, 0.5f * width, {}, 0.25f * width));
        thumbnail->mouseUp (mouseAt (*thumbnail, 0.5f * width, {}, 0.25f * width));
        REQUIRE (processor.getCurrentPatch().samples[0].anchor == Catch::Approx (0.5f).margin (0.01f));
        REQUIRE (gestures.begun == 1);
        REQUIRE (gestures.ended == 1);

        // Only the anchor: the mode is not touched.
        REQUIRE (processor.getCurrentPatch().samples[0].getMode() == before.getMode());

        // Shift: a tenth of the movement, from where the anchor was.
        const juce::ModifierKeys shift (juce::ModifierKeys::shiftModifier);
        thumbnail->mouseDown (mouseAt (*thumbnail, 0.1f * width, shift, 0.1f * width));
        thumbnail->mouseDrag (mouseAt (*thumbnail, 0.3f * width, shift, 0.1f * width));
        thumbnail->mouseUp (mouseAt (*thumbnail, 0.3f * width, shift, 0.1f * width));
        REQUIRE (processor.getCurrentPatch().samples[0].anchor == Catch::Approx (0.52f).margin (0.005f));

        // Never outside 0..1.
        thumbnail->mouseDown (mouseAt (*thumbnail, 0.5f * width, {}, 0.5f * width));
        thumbnail->mouseDrag (mouseAt (*thumbnail, 3.0f * width, {}, 0.5f * width));
        thumbnail->mouseUp (mouseAt (*thumbnail, 3.0f * width, {}, 0.5f * width));
        REQUIRE (processor.getCurrentPatch().samples[0].anchor == 1.0f);

        thumbnail->mouseDown (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width));
        thumbnail->mouseUp (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width));
        thumbnail->mouseDoubleClick (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width, 2));
        REQUIRE (processor.getCurrentPatch().samples[0].anchor == 1.0f);         // back to the end: no anchor
        REQUIRE (gestures.begun == gestures.ended);
    }

    anchorParameter->removeListener (&gestures);
}

TEST_CASE ("Anchor in the editor: every gesture the thumbnail begins is ended, whatever happens during the drag", "[plugin][anchor][ui]")
{
    // A host that saw a gesture begin and never end keeps the parameter "touched" (in Touch or Latch automation it goes
    // on writing). The drag may outlive what it was attached to: the slot shown changes, or the editor is closed.
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    writeSwellFile (storage.root.getChildFile ("Reverse Cymbal.wav"), 2.0, 1.2);
    writeSwellFile (storage.root.getChildFile ("Hit.wav"), 1.0, 0.5);
    REQUIRE (processor.loadSample (0, storage.root.getChildFile ("Reverse Cymbal.wav")).wasOk());
    REQUIRE (processor.loadSample (1, storage.root.getChildFile ("Hit.wav")).wasOk());

    auto editor = std::unique_ptr<juce::AudioProcessorEditor> (processor.createEditor());
    REQUIRE (editor != nullptr);
    auto* thumbnail = findThumbnail (*editor);
    REQUIRE (thumbnail != nullptr);
    const auto width = (float) thumbnail->getWidth();

    auto* first = processor.getParameters().getParameter ("p1_anchor");
    auto* second = processor.getParameters().getParameter ("p2_anchor");
    REQUIRE (first != nullptr);
    REQUIRE (second != nullptr);
    GestureCounter onFirst, onSecond;
    first->addListener (&onFirst);
    second->addListener (&onSecond);

    SECTION ("The editor is closed during a drag")
    {
        thumbnail->mouseDown (mouseAt (*thumbnail, 0.25f * width, {}, 0.25f * width));
        thumbnail->mouseDrag (mouseAt (*thumbnail, 0.5f * width, {}, 0.25f * width));
        REQUIRE (onFirst.begun == 1);
        editor.reset();
        REQUIRE (onFirst.ended == 1);
    }

    SECTION ("Another slot is shown during a drag: the gesture ends on the slot it began on, and the drag goes no further")
    {
        thumbnail->mouseDown (mouseAt (*thumbnail, 0.25f * width, {}, 0.25f * width));
        auto* hit = findButton (*editor, "Hit.wav");
        REQUIRE (hit != nullptr);
        hit->onClick();
        REQUIRE (onFirst.begun == 1);
        REQUIRE (onFirst.ended == 1);

        const auto secondBefore = second->getValue();
        thumbnail->mouseDrag (mouseAt (*thumbnail, 0.75f * width, {}, 0.25f * width));
        thumbnail->mouseUp (mouseAt (*thumbnail, 0.75f * width, {}, 0.25f * width));
        REQUIRE (second->getValue() == secondBefore);
        REQUIRE (onSecond.begun == 0);
        REQUIRE (onSecond.ended == 0);
        REQUIRE (onFirst.ended == 1);
    }

    SECTION ("A double-click, with the events in the order JUCE sends them: no anchor, every gesture ended")
    {
        thumbnail->mouseDown (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width));
        thumbnail->mouseUp (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width));
        thumbnail->mouseDown (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width, 2));
        thumbnail->mouseUp (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width, 2));
        thumbnail->mouseDoubleClick (mouseAt (*thumbnail, 0.3f * width, {}, 0.3f * width, 2));
        REQUIRE (processor.getCurrentPatch().samples[0].anchor == 1.0f);
        REQUIRE (onFirst.begun == 3);
        REQUIRE (onFirst.ended == 3);
    }

    first->removeListener (&onFirst);
    second->removeListener (&onSecond);
}

TEST_CASE ("A type tab asks before it removes loaded samples; without samples it changes at once", "[plugin][ui]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    const auto pump = [] (int milliseconds)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) milliseconds;

        while (juce::Time::getMillisecondCounter() < end)
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.02, true);
    };

    const auto question = [] { return dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent()); };

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);
    auto* clap = findButton (*editor, "Clap");
    REQUIRE (clap != nullptr);

    SECTION ("No samples: no question, the type changes")
    {
        clap->triggerClick();
        pump (400);
        CHECK (question() == nullptr);
        CHECK (processor.getCurrentPatch().fxType == FxType::clap);
        CHECK (processor.getCurrentPresetName() == "Clap (init)");
    }

    SECTION ("Samples loaded")
    {
        writeSwellFile (storage.root.getChildFile ("Reverse Cymbal.wav"), 2.0, 1.2);
        REQUIRE (processor.loadSample (1, storage.root.getChildFile ("Reverse Cymbal.wav")).wasOk());
        const auto typeBefore = processor.getCurrentPatch().fxType;
        const auto nameBefore = processor.getCurrentPresetName();

        clap->triggerClick();
        pump (400);
        auto* asked = question();
        REQUIRE (asked != nullptr);
        CHECK (asked->getName() == "Change to Clap?");
        CHECK (findButton (*asked, "Change") != nullptr);
        CHECK (findButton (*asked, "Cancel") != nullptr);

        // Nothing changes while the question is open.
        CHECK (processor.getCurrentPatch().fxType == typeBefore);
        CHECK (! processor.getCurrentPreset (nameBefore).sampleRefs[1].isEmpty());

        SECTION ("Cancel keeps everything")
        {
            findButton (*asked, "Cancel")->triggerClick();
            pump (400);
            CHECK (question() == nullptr);
            CHECK (processor.getCurrentPatch().fxType == typeBefore);
            CHECK (processor.getCurrentPresetName() == nameBefore);
            CHECK (processor.getCurrentPreset (nameBefore).sampleRefs[1].name == "Reverse Cymbal.wav");
        }

        SECTION ("Change removes them, and Undo brings them back")
        {
            findButton (*asked, "Change")->triggerClick();
            pump (400);
            CHECK (question() == nullptr);
            CHECK (processor.getCurrentPatch().fxType == FxType::clap);
            CHECK (processor.getCurrentPresetName() == "Clap (init)");
            CHECK (processor.getCurrentPreset ({}).sampleRefs[1].isEmpty());
            REQUIRE (processor.canUndoRandomise());

            processor.undoRandomise();
            CHECK (processor.getCurrentPatch().fxType == typeBefore);
            CHECK (processor.getCurrentPreset (nameBefore).sampleRefs[1].name == "Reverse Cymbal.wav");
        }

        SECTION ("Closing the editor with the question open changes nothing")
        {
            editor.reset();
            pump (300);
            CHECK (processor.getCurrentPatch().fxType == typeBefore);
            CHECK (processor.getCurrentPreset (nameBefore).sampleRefs[1].name == "Reverse Cymbal.wav");
        }
    }
}

// Pictures of the Anchor (see "Render the editor to PNG files"):
//   FXTEND_RENDER_DIR=/some/folder FXtendTests "Render the Anchor to PNG files"
TEST_CASE ("Render the Anchor to PNG files", "[.snapshot]")
{
    const auto output = DevelopmentOutput::fromEnvironment();

    {
        const auto check = output.checkNames ({ "editor-anchor.png", "editor-anchor-advanced.png", "editor-anchor-stretch.png", "editor-type-change.png" });
        INFO (check.getErrorMessage());
        REQUIRE (check.wasOk());
    }

    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);

    // 3 s with its peak at 2.4 s: longer than the 1.875 s body before the peak, so a head is cut too.
    writeSwellFile (storage.root.getChildFile ("REV_CYM long name for the slot.wav"), 3.0, 2.4);
    REQUIRE (processor.loadSample (0, storage.root.getChildFile ("REV_CYM long name for the slot.wav")).wasOk());
    setParameter (processor, ParamIDs::lengthValue, 1.0f);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);

    const auto pump = [] (int milliseconds)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) milliseconds;

        while (juce::Time::getMillisecondCounter() < end)
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.02, true);
    };

    const auto save = [&output] (const juce::Image& image, const char* name)
    {
        REQUIRE (image.isValid());
        const auto written = output.writePng (name, image);
        INFO (written.getErrorMessage());
        REQUIRE (written.wasOk());
    };

    pump (800);
    save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), "editor-anchor-stretch.png");     // before: dimmed marker

    auto* peak = findButton (*editor, "Peak");
    REQUIRE (peak != nullptr);
    peak->triggerClick();
    pump (1200);
    save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), "editor-anchor.png");

    if (auto* advanced = findButton (*editor, "Advanced"))
        advanced->triggerClick();

    pump (300);

    if (auto* sampleTab = findButton (*editor, "Sample 1"))
        sampleTab->triggerClick();

    pump (800);
    save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), "editor-anchor-advanced.png");

    // The question a type tab asks while a sample is loaded (answered Cancel).
    if (auto* main = findButton (*editor, "Main"))
        main->triggerClick();

    pump (300);
    auto* impact = findButton (*editor, "Impact");
    REQUIRE (impact != nullptr);
    impact->triggerClick();
    pump (500);
    auto* question = dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent());
    REQUIRE (question != nullptr);
    save (question->createComponentSnapshot (question->getLocalBounds(), true, 2.0f), "editor-type-change.png");
    question->exitModalState (0);
    pump (300);
}
