#pragma once

#include "Parameters.h"
#include "dsp/TimeStretchProcessor.h"
#include "engine/FxEngine.h"
#include "engine/OfflineRenderer.h"
#include "engine/SampleHandoff.h"
#include "engine/WavExport.h"
#include "preset/PresetManager.h"
#include "sample/SampleManager.h"

#include <juce_audio_processors/juce_audio_processors.h>

/** What the editor needs to know about one sample slot. */
struct SampleSlotInfo
{
    fxtend::SampleRef ref;
    bool loaded = false;            // audio is in memory
    bool missing = false;           // a sample is assigned but its file cannot be found
    double seconds = 0.0;           // length of the file

    bool stretchMode = false;       // the slot is in Stretch mode
    bool stretchReady = false;      // the stretched audio for the current length is ready
    bool stretchExtreme = false;    // ratio outside 0.25x .. 8x: quality not guaranteed
    double stretchRatio = 1.0;

    double headCutSeconds = 0.0;    // One-shot, Align End: how much of the sample's start is not heard
};

class FXtendAudioProcessor final : public juce::AudioProcessor,
                                    private juce::Timer
{
public:
    /** storageRoot: where user presets and managed samples live. Leave empty
        for the standard location (tests pass a temporary folder). */
    explicit FXtendAudioProcessor (const juce::File& storageRoot = {});
    ~FXtendAudioProcessor() override;

    static juce::File getDefaultStorageRoot();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlockBypassed;
    /** The host's reset (any thread; an AU host that has already prepared the
        plugin calls this instead of prepareToPlay). Done by the audio thread at
        the start of the next block, empty or not, before that block's MIDI:
        voices, tails, the MIDI kept from empty blocks, an audition. */
    void reset() override                                   { hostResetRequested.store (true, std::memory_order_release); }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                         { return true; }

    const juce::String getName() const override             { return JucePlugin_Name; }
    bool acceptsMidi() const override                       { return true; }
    bool producesMidi() const override                      { return false; }
    bool isMidiEffect() const override                      { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override                           { return 1; }
    int getCurrentProgram() override                        { return 0; }
    void setCurrentProgram (int) override                   {}
    const juce::String getProgramName (int) override        { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==========================================================================
    // Everything below is for the editor (message thread).

    fxtend::FxEngine& getEngine() noexcept                         { return engine; }
    juce::AudioProcessorValueTreeState& getParameters() noexcept    { return parameters; }
    fxtend::PresetManager& getPresetManager() noexcept             { return presetManager; }
    fxtend::SampleManager& getSampleManager() noexcept             { return sampleManager; }

    /** The sound as it is set up right now (parameters plus custom curves). */
    fxtend::Patch getCurrentPatch() const;
    fxtend::EngineSettings getCurrentSettings() const;

    /** Replaces the whole sound (not the samples assigned to the slots). */
    void setCurrentPatch (const fxtend::Patch& patch);

    /** Everything needed to render the current FX offline at the tempo the
        engine is currently following: sound, length, tempo and sample audio. */
    fxtend::RenderRequest makeRenderRequest() const;

    /** The current sound with its sample references, as a preset. */
    fxtend::PresetData getCurrentPreset (const juce::String& name) const;

    /** Loads a complete preset, including (where they can be found) its samples.
        revision: for a user preset this instance has just read from or written
        to disk, that version (see saveUserPreset). Leave empty otherwise. */
    void applyPreset (const fxtend::PresetData& preset, const juce::String& revision = {});

    /** Writes the current sound and the sample files it uses into one file.
        Without a confirmation the file is only ever a new one (see exportWav). */
    juce::Result exportPresetPackage (const juce::File& target, const fxtend::OverwriteConfirmation& confirmation = {}) const;

    /** Loads a package made by exportPresetPackage and keeps it as a user preset. */
    juce::Result importPresetPackage (const juce::File& package);

    juce::Result loadPreset (int index);
    /** Plays a preset from its start WITHOUT loading it: the current sound
        and its parameters stay as they are. Sample layers are not part of an
        audition. It ends by itself, on stopSound(), on a MIDI note, or when
        anything is loaded or previewed. */
    juce::Result auditionPreset (int index);
    /** Index of the preset being auditioned, or -1. */
    int getAuditionIndex() const noexcept           { return auditioning.load() ? auditionIndex : -1; }
    /** The sound and name of the preset being auditioned (message thread). */
    const fxtend::Patch& getAuditionPatch() const noexcept   { return auditionShownPatch; }
    juce::String getAuditionName() const                      { return auditionName; }
    /** Silences whatever is playing, tails included, and ends an audition. */
    void stopSound() noexcept                       { endAudition(); engine.stopAll(); }
    bool isSounding() const noexcept
    {
        const auto& status = engine.getStatus();
        return status.activeVoices.load() > 0 || status.tailActive.load();
    }
    /** Saves the current sound as a user preset.

        A new name makes a new preset. The preset this instance itself loaded
        or last saved is replaced without a question, as long as it is still
        that version on disk. Every other preset of that name - another one, a
        name differing only in case, one changed by another FXtend in the
        meantime, or the namesake of a sound that came with the project rather
        than from the preset folder - is only replaced if the user says so:
        the result then is needsConfirmation, with the question to ask in
        `message`. Call again with the result's revision to say yes. If the
        preset has changed again by then, nothing is saved. */
    fxtend::PresetSaveResult trySaveUserPreset (const juce::String& name, const juce::String& confirmedRevision = {});

    /** trySaveUserPreset without anybody to ask: where a confirmation would
        be needed, nothing is saved and the result is a failure. */
    juce::Result saveUserPreset (const juce::String& name);
    juce::String getCurrentPresetName() const;

    /** A project or host preset could not be restored (it was damaged or not
        FXtend's): the text to show the user, once. Empty if there is none. */
    juce::String takeStateRejection();

    //==========================================================================
    // WAV export. It runs on a thread this object owns and waits for when it
    // is destroyed, so nothing of it is left running in a host that unloads
    // the plugin; closing the editor does not interrupt it.

    /** Renders the current FX to a file in the background. False if an export is still running. */
    bool startWavExport (const juce::File& target, const fxtend::WavExportOptions& options,
                         const fxtend::OverwriteConfirmation& confirmation);
    bool isExportingWav() const noexcept;

    /** True once after each export has ended, with how it went. */
    bool takeWavExportResult (juce::Result& result, juce::File& target);

    /** User presets can be renamed and deleted; factory presets cannot. */
    bool isCurrentPresetUserPreset() const;
    juce::Result renameCurrentPreset (const juce::String& newName);
    juce::Result deleteCurrentPreset();

    /** Switches FX type: a new sound from that type's starting-point layers.
        The sample slots are emptied too (another kind of FX wants other
        samples); if that discards anything, Undo brings the previous sound back. */
    void selectFxType (fxtend::FxType type);

    /** Randomises the macro knobs of the current FX type. Undo (below) takes
        back the last Random or the last FX type change that discarded samples. */
    void randomise();
    bool canUndoRandomise() const noexcept                          { return hasUndoPatch.load(); }
    void undoRandomise();

    /** Plays the current FX once, as if a key had been pressed. */
    void triggerPreview()                                           { endAudition(); engine.triggerPreview(); }

    /** Call when the whole sound is replaced (a preset or an FX type): what was
        playing stops rather than carrying on in the middle of the new sound.
        If the host is not running and something was sounding, the new sound
        is played from its start instead, so presets can be compared by clicking. */
    void restartOrStopForNewSound();

    /** Incremented whenever the sound changes in a way parameters alone do not show. */
    int getPatchRevision() const noexcept                           { return patchRevision.load(); }

    //==========================================================================
    // Samples

    /** Imports a WAV/AIFF into the managed sample folder and assigns it to a slot.
        Also used to re-link a missing sample. */
    juce::Result loadSample (int slot, const juce::File& file);
    void clearSample (int slot);

    SampleSlotInfo getSampleInfo (int slot) const;
    fxtend::SampleData::Ptr getSampleData (int slot) const;

    /** Incremented whenever a slot's sample or its stretch state changes. */
    int getSampleRevision() const noexcept                          { return sampleRevision.load(); }

    /** Starts background stretch renders for slots whose settings, length or
        tempo changed. Called regularly by a timer; public for tests and export. */
    void updateStretchRequests();

    /** Blocks until all pending stretch renders have finished (tests, export). */
    bool waitForStretches (int timeoutMilliseconds);

private:
    using LayerCurves = std::array<fxtend::CurvePoints, 3>;        // amp, pitch, cutoff
    using CurveSet = std::array<LayerCurves, fxtend::numSynthLayers>;

    struct SampleSlot
    {
        fxtend::SampleRef ref;
        bool missing = false;
        fxtend::SampleData::Ptr data;
        fxtend::SampleData::Ptr stretched;
        fxtend::StretchJob stretchedJob;       // what `stretched` was rendered for
        fxtend::StretchJob wantedJob;          // what the current settings ask for
        double headCutSeconds = 0.0;           // see SampleSlotInfo
    };

    class StretchWorker;
    class ExportWorker;
    struct DecodedState;

    void timerCallback() override;
    fxtend::TransportState readTransport() const;

    /** Parameters and curves in one consistent read (any thread but the audio thread). */
    void readCurrentSound (fxtend::Patch& patch, fxtend::EngineSettings& settings) const;

    /** Also bumps the patch revision, so the editor shows the new name. */
    void setCurrentPresetName (const juce::String& name);

    /** Stops what is playing because the sound is being replaced. Returns
        whether the new sound should be played from its start once it is in place. */
    bool stopForNewSound();

    void notifyHostOfStateChange();

    /** Audio thread: remembers the tempo of the block about to be rendered,
        for the stretch renders to aim at. */
    void noteTempo (const fxtend::TransportState& transport, const fxtend::EngineSettings& settings) noexcept;
    void setCurves (const fxtend::Patch& patch);
    static void copyCurves (const CurveSet& curves, fxtend::Patch& patch) noexcept;

    void restoreSamples (const std::array<fxtend::SampleRef, fxtend::numSampleLayers>& refs);
    void installSample (int slot, const fxtend::SampleRef& ref, fxtend::SampleData::Ptr data, bool missing);
    void stretchFinished (int slot, const fxtend::StretchJob& job, fxtend::SampleData::Ptr result);
    void publishSources();
    std::array<fxtend::SampleRef, fxtend::numSampleLayers> getSampleRefs() const;

    juce::AudioProcessorValueTreeState parameters;
    ParameterReader reader;
    fxtend::PresetManager presetManager;
    fxtend::SampleManager sampleManager;
    fxtend::FxEngine engine;

    // Custom curve points are not host parameters. The message thread owns
    // `curves`; the audio thread picks up changes without ever waiting.
    CurveSet curves;
    CurveSet audioCurves;
    mutable juce::SpinLock curveLock;
    std::atomic<bool> curvesChanged { true };

    // Sample slots, shared between the message thread and the stretch worker
    // under slotMutex. The audio thread never touches them: every change
    // publishes a whole new set of sources through sampleHandoff, which the
    // audio thread takes up at its next block without waiting. The handoff
    // keeps the audio of the sets it replaced until the audio thread has moved
    // on, and frees it on the thread that collects.
    std::array<SampleSlot, fxtend::numSampleLayers> slots;
    mutable juce::CriticalSection slotMutex;
    fxtend::SampleHandoff sampleHandoff;
    std::unique_ptr<StretchWorker> stretchWorker;
    std::unique_ptr<ExportWorker> exportWorker;
    std::atomic<int> sampleRevision { 0 };
    std::atomic<double> stretchBpm { 120.0 };
    // The length of each slot's audio, for getTailLengthSeconds(): written under
    // slotMutex when a sample is put in place, read from any thread without it.
    struct SampleLength { std::atomic<double> frames { 0.0 }, sampleRate { 0.0 }; };
    std::array<SampleLength, fxtend::numSampleLayers> sampleLengths;
    std::atomic<int> stretchTimeSigNumerator { 4 }, stretchTimeSigDenominator { 4 };

    fxtend::Patch audioPatch;

    // Audition: a preset played in place of the current sound without being
    // loaded. The message thread hands the patch over under auditionLock; the
    // audio thread takes it only if it gets the lock without waiting.
    void endAudition() noexcept;
    fxtend::Patch pendingAudition;         // guarded by auditionLock
    juce::SpinLock auditionLock;
    std::atomic<bool> auditionRequested { false }, auditionCancelled { false }, auditioning { false };
    int auditionIndex = -1;                 // message thread
    fxtend::Patch auditionShownPatch;      // message thread
    juce::String auditionName;              // message thread
    fxtend::Patch auditionPatch;           // audio thread
    bool auditionActive = false;            // audio thread
    std::atomic<bool> hostResetRequested { false };     // reset() -> audio thread (takeHostReset)
    void takeHostReset() noexcept;          // audio thread
    fxtend::EngineSettings audioSettings;

    // Hosts may save and restore state from a thread of their own while the
    // editor reads the name, hence the lock.
    juce::String currentPresetName;
    mutable juce::CriticalSection nameLock;

    // Which user preset, in which version on disk, the current sound was
    // loaded from or saved to by this instance (PresetManager::getRevision).
    // Empty when the sound has another origin - above all a restored project:
    // the preset folder may hold a newer preset of that name, and what is
    // there now was never loaded here. Guarded by nameLock.
    juce::String loadedRevision;
    juce::String stateRejection;                // guarded by nameLock
    void setLoadedRevision (const juce::String& revision);
    juce::String getLoadedRevision() const;

    // One setStateInformation or getStateInformation at a time: two restores
    // never mix, and a state is never saved half way through a restore.
    //
    // That is all it covers. The message thread replacing the sound (loading a
    // preset, choosing an FX type, Undo, loading a sample) does not take it,
    // because it reports every parameter to the host as it goes, and holding a
    // lock across those calls could leave a host waiting for itself. So a host
    // that saves the state from another thread at the very moment a preset is
    // being loaded can still get a mixture of the old and the new sound in
    // that one save - as it always could.
    //
    // setStateInformation does report parameters to the host while it holds
    // this lock (replaceState). That is safe only because JUCE's VST3 and AU
    // wrappers drop those reports during a restore the host started (inSetState,
    // restoringState); check that again whenever JUCE is updated.
    juce::CriticalSection stateLock;

    // Set when a state has been restored; taken by the audio thread at the
    // start of its next block (see FxEngine::primeMasterIfIdle). Loading
    // another sound in between withdraws it.
    std::atomic<bool> masterPrimeAfterRestore { false };
    void rejectState (const juce::String& reason);
    fxtend::Patch undoPatch;
    std::atomic<bool> hasUndoPatch { false };
    fxtend::PresetData undoPreset;     // used instead of undoPatch when undoIncludesSamples
    juce::String undoRevision;         // what loadedRevision was for undoPreset
    bool undoIncludesSamples = false;
    juce::Random random;
    std::atomic<int> patchRevision { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FXtendAudioProcessor)
};
