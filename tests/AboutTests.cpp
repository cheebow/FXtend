// About and the manual check for updates: what the screen says comes from the build, nothing is fetched until the
// button is pressed, and neither the screen nor a check that is still running touches the sound. The network is never
// used here: the fetch is a stand-in. How the answer is fetched and handed over is tested with the shared library.
#include "PluginEditor.h"
#include "PluginTestSupport.h"

#include <atomic>
#include <memory>

using fxtest::TempStorage;
namespace kit = fxui::kit;

namespace
{
juce::MemoryBlock stateOf (FXtendAudioProcessor& processor)
{
    juce::MemoryBlock block;
    processor.getStateInformation (block);
    return block;
}

kit::FetchFunction slowFetch (std::shared_ptr<std::atomic<int>> calls)
{
    return [calls] (const juce::String&, int, int, kit::FetchCancel& cancel)
    {
        ++*calls;
        for (int i = 0; i < 100 && ! cancel.cancelled(); ++i)
            juce::Thread::sleep (10);
        return kit::FetchResponse {};
    };
}
} // namespace

TEST_CASE ("About: the version and the kind of build come from the build", "[ui][about]")
{
    const auto info = FXtendAudioProcessorEditor::productInfo (juce::AudioProcessor::wrapperType_VST3);
    CHECK (info.id == "fxtend");
    CHECK (info.name == "FXtend");
    CHECK (info.format == "VST3");
    CHECK (info.version == juce::String (FXTEND_TEST_VERSION));          // the CMake project version
    CHECK (info.kind != kit::BuildKind::release);                        // only a distribution build is a release
    CHECK (info.commit.isNotEmpty());
    CHECK (kit::isAllowedLink (info.productUrl));
    CHECK (kit::isAllowedLink (info.guideUrl));
    CHECK (info.thirdParty.size() >= 3);
    CHECK (kit::versionInfoText (info).contains ("FXtend " + info.version));
    CHECK (FXtendAudioProcessorEditor::productInfo (juce::AudioProcessor::wrapperType_AudioUnit).format == "AU");
}

TEST_CASE ("About: opened from the logo, inside the editor; nothing is fetched until the button is pressed", "[ui][about]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> owned (processor.createEditor());
    auto* editor = dynamic_cast<FXtendAudioProcessorEditor*> (owned.get());
    REQUIRE (editor != nullptr);

    CHECK (editor->aboutButton().isVisible());
    CHECK (editor->aboutButton().getTooltip() == "About FXtend");
    CHECK (editor->getLocalBounds().contains (editor->aboutButton().getBounds()));
    CHECK_FALSE (editor->aboutLauncher().isOpen());

    const auto before = stateOf (processor);
    auto calls = std::make_shared<std::atomic<int>> (0);
    editor->showAbout (slowFetch (calls));
    auto* panel = editor->aboutLauncher().get();
    REQUIRE (panel != nullptr);
    CHECK (panel->getParentComponent() == editor);                       // no window of its own
    CHECK (editor->getLocalBounds().contains (panel->cardBounds()));
    CHECK (panel->updateResult().state == kit::UpdateState::notChecked);
    CHECK (panel->siteButton().isVisible());
    CHECK (panel->guideButton().isVisible());

    juce::Image image (juce::Image::ARGB, editor->getWidth() * 2, editor->getHeight() * 2, true);
    {
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        editor->paintEntireComponent (g, true);
    }
    CHECK (calls->load() == 0);                                          // opening and drawing fetch nothing

    // For a look at the screen: FXTEND_ABOUT_SNAPSHOT_DIR=<folder> writes about.png there
    if (const auto folder = juce::SystemStats::getEnvironmentVariable ("FXTEND_ABOUT_SNAPSHOT_DIR", {}); folder.isNotEmpty())
    {
        const auto file = juce::File (folder).getChildFile ("fxtend_about.png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        CHECK (juce::PNGImageFormat().writeImageToStream (image, out));
    }

    // Closing while a check is running is safe (Escape, and the editor going away)
    panel->checkNow();
    CHECK (panel->updateResult().state == kit::UpdateState::checking);
    CHECK (panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (editor->aboutLauncher().isOpen());
    CHECK (calls->load() <= 1);

    editor->showAbout (slowFetch (calls));
    REQUIRE (editor->aboutLauncher().get() != nullptr);
    editor->aboutLauncher().get()->checkNow();
    owned.reset();                                                       // the host closes the window during the check

    CHECK (stateOf (processor) == before);                               // About and the check leave the state alone
}

TEST_CASE ("About: the published version list is read for this product", "[ui][about]")
{
    const auto info = FXtendAudioProcessorEditor::productInfo (juce::AudioProcessor::wrapperType_Standalone);
    const auto json = [] (const juce::String& version)
    {
        return juce::String (R"({"schemaVersion":1,"products":{"fxtend":{"name":"FXtend","version":")") + version
             + R"(","releaseDate":"2027-01-01","minimumMacOS":"12.0","architectures":["arm64","x86_64"],)"
               R"("productUrl":"https://cheebow.info/AudioPlugins/fxtend/","downloadUrl":"https://cheebow.info/AudioPlugins/fxtend/",)"
               R"("releaseNotesUrl":"https://github.com/cheebow/FXtend/releases/tag/v9.0.0"}}})";
    };
    const kit::SystemInfo system { "14.0", "arm64" };

    CHECK (kit::evaluateVersions (json ("9.0.0"), info, system).state == kit::UpdateState::updateAvailable);
    // a development or trial build of the released version says so, never "up to date"
    CHECK (kit::evaluateVersions (json (info.version), info, system).state == kit::UpdateState::releaseOfThisVersion);
    CHECK (kit::evaluateVersions (R"({"schemaVersion":1,"products":{}})", info, system).state == kit::UpdateState::productMissing);
    CHECK (kit::evaluateVersions ("not json", info, system).state == kit::UpdateState::invalidData);
}
