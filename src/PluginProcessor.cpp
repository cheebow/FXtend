#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "NumberText.h"
#include "Storage.h"
#include "engine/FxTemplates.h"
#include "preset/PresetPackage.h"

#include <cmath>
#include <new>
#include <set>
#include <thread>

using namespace fxtend;

namespace
{
    const juce::Identifier stateRootId ("FXtend");
    const juce::Identifier extraStateId ("Extra");
    const juce::Identifier presetNameId ("presetName");
    const juce::Identifier sampleStateId ("Sample");
    const juce::Identifier slotId ("slot");
    const juce::Identifier sampleIdId ("id");
    const juce::Identifier sampleFileNameId ("fileName");
    const juce::Identifier sampleNameId ("name");
    const juce::Identifier samplePathId ("originalPath");

    /** One curve value as text. The shortest decimal that every reader turns
        back into exactly this float: this version's and, since they read with
        JUCE's own number parser, every earlier one's. (They wrote nine decimal
        places, which loses small values: 1e-10 became 0.) */
    juce::String pointToText (float point)
    {
        // Never "nan" or "inf": no version reads those back as a curve.
        if (! std::isfinite (point))
            return "0";

        for (int digits = 1; digits <= 17; ++digits)
        {
            const auto text = floatToText (point, digits);
            const auto strict = parseDecimalFloat (text);

            if (strict.has_value() && juce::exactlyEqual (*strict, point)
                && juce::exactlyEqual (juce::String (text).getFloatValue(), point))
                return text;
        }

        return juce::String (point, 9);
    }

    juce::String pointsToString (const CurvePoints& points)
    {
        juce::StringArray values;

        for (float point : points)
            values.add (pointToText (point));

        return values.joinIntoString (" ");
    }

    /** The values of a curve, separated by single spaces. All of the text has
        to be right: the wrong number of values, or one that is not a plain
        number, means the state is damaged, and nothing is taken from it. */
    bool pointsFromString (const juce::String& text, CurvePoints& points)
    {
        const auto values = juce::StringArray::fromTokens (text, " ", "");

        if (values.size() != (int) points.size())
            return false;

        CurvePoints read {};

        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& value = values[(int) i];

            if (! parseDecimalFloat (value.toStdString()).has_value())
                return false;

            // Checked above; read as every version has read it.
            read[i] = juce::jlimit (0.0f, 1.0f, value.getFloatValue());
        }

        points = read;
        return true;
    }

    juce::Identifier curveId (int layer, int curve)
    {
        static const char* const names[] = { "ampPoints", "pitchPoints", "cutoffPoints" };
        return juce::Identifier ("s" + juce::String (layer + 1) + "_" + names[curve]);
    }

    // How long an offline render waits for the stretch renders it needs.
    constexpr int offlineStretchTimeoutMs = 120000;

    bool sameMaterial (const StretchJob& a, const StretchJob& b) noexcept
    {
        StretchJob withSameLength = a;
        withSameLength.targetSeconds = b.targetSeconds;
        return withSameLength == b;
    }
}

//==============================================================================
/** Renders time-stretched audio in the background, one slot at a time. A newer
    request for a slot abandons the one in progress. */
class FXtendAudioProcessor::StretchWorker final : private juce::Thread
{
public:
    using Callback = std::function<void (int, const StretchJob&, SampleData::Ptr)>;

    explicit StretchWorker (Callback callbackToUse)
        : juce::Thread ("FXtend stretch"), callback (std::move (callbackToUse))
    {
        startThread (juce::Thread::Priority::low);
    }

    ~StretchWorker() override
    {
        signalThreadShouldExit();
        notify();
        stopThread (15000);
    }

    void request (int slot, const StretchJob& job)
    {
        {
            const juce::ScopedLock scoped (lock);
            pending[(size_t) slot] = job;
            hasPending[(size_t) slot] = true;
            ++generation[(size_t) slot];
        }

        notify();
    }

    void cancel (int slot)
    {
        const juce::ScopedLock scoped (lock);
        pending[(size_t) slot] = {};
        hasPending[(size_t) slot] = false;
        ++generation[(size_t) slot];
    }

    bool isIdle() const
    {
        const juce::ScopedLock scoped (lock);

        for (bool waiting : hasPending)
            if (waiting)
                return false;

        return ! running;
    }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            int slot = -1;
            int startedGeneration = 0;
            StretchJob job;

            {
                const juce::ScopedLock scoped (lock);

                for (int i = 0; i < numSampleLayers && slot < 0; ++i)
                {
                    if (hasPending[(size_t) i])
                    {
                        slot = i;
                        job = pending[(size_t) i];
                        pending[(size_t) i] = {};
                        hasPending[(size_t) i] = false;
                        startedGeneration = generation[(size_t) i];
                        running = true;
                    }
                }
            }

            if (slot < 0)
            {
                wait (-1);
                continue;
            }

            const auto superseded = [&]
            {
                const juce::ScopedLock scoped (lock);
                return generation[(size_t) slot] != startedGeneration;
            };

            SampleData::Ptr result;

            try
            {
                result = stretchSample (job, [&] { return threadShouldExit() || superseded(); });
            }
            catch (const std::bad_alloc&)
            {
                // Too big to render: the layer keeps playing at variable speed.
            }

            if (result != nullptr && ! threadShouldExit() && ! superseded())
                callback (slot, job, std::move (result));

            const juce::ScopedLock scoped (lock);
            running = false;
        }
    }

    Callback callback;
    mutable juce::CriticalSection lock;
    std::array<StretchJob, numSampleLayers> pending;
    std::array<bool, numSampleLayers> hasPending {};
    std::array<int, numSampleLayers> generation {};
    bool running = false;
};

//==============================================================================
/** Renders and writes one WAV export at a time on a thread of its own. The
    thread works on a copy of everything it needs and touches nothing of the
    plugin. Its result is collected by the editor's timer; nothing is posted to
    the message thread, so nothing can arrive after the plugin has gone. The
    destructor asks the export to stop and waits until the thread has ended. */
class FXtendAudioProcessor::ExportWorker final
{
public:
    ~ExportWorker()
    {
        abort.store (true, std::memory_order_release);

        if (thread.joinable())
            thread.join();
    }

    bool start (RenderRequest request, const juce::File& targetToUse, const WavExportOptions& options,
                const OverwriteConfirmation& confirmation)
    {
        if (running.load (std::memory_order_acquire))
            return false;

        if (thread.joinable())
            thread.join();          // the previous export: it has finished

        {
            const juce::ScopedLock scoped (lock);
            target = targetToUse;
            hasResult = false;
        }

        running.store (true, std::memory_order_release);

        thread = std::thread ([this, job = std::move (request), targetToUse, options, confirmation]
        {
            auto outcome = juce::Result::fail ("The export failed.");

            try
            {
                outcome = exportWav (job, targetToUse, options, [this] { return abort.load (std::memory_order_acquire); }, confirmation);
            }
            catch (const std::bad_alloc&)
            {
                outcome = juce::Result::fail ("There is not enough memory for this export.");
            }

            {
                const juce::ScopedLock scoped (lock);
                result = outcome;
                hasResult = true;
            }

            running.store (false, std::memory_order_release);
        });

        return true;
    }

    bool isRunning() const noexcept     { return running.load (std::memory_order_acquire); }

    bool takeResult (juce::Result& resultToFill, juce::File& targetToFill)
    {
        const juce::ScopedLock scoped (lock);

        if (! hasResult)
            return false;

        hasResult = false;
        resultToFill = result;
        targetToFill = target;
        return true;
    }

private:
    std::thread thread;
    std::atomic<bool> running { false }, abort { false };
    juce::CriticalSection lock;
    juce::Result result = juce::Result::ok();       // guarded by lock, like the two below
    juce::File target;
    bool hasResult = false;
};

//==============================================================================

juce::File FXtendAudioProcessor::getDefaultStorageRoot()
{
    return getAppDataDirectory();
}

namespace
{
    juce::File storageFolder (const juce::File& root, const char* name)
    {
        return (root == juce::File() ? getAppDataDirectory() : root).getChildFile (name);
    }
}

FXtendAudioProcessor::FXtendAudioProcessor (const juce::File& storageRoot)
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, stateRootId, createParameterLayout()),
      reader (parameters),
      presetManager (storageFolder (storageRoot, "Presets")),
      sampleManager (storageFolder (storageRoot, "Samples"))
{
    for (auto& layer : curves)
        layer.fill (defaultCurvePoints);

    audioCurves = curves;

    stretchWorker = std::make_unique<StretchWorker> ([this] (int slot, const StretchJob& job, SampleData::Ptr result)
    {
        stretchFinished (slot, job, std::move (result));
    });

    exportWorker = std::make_unique<ExportWorker>();

    loadPreset (presetManager.indexOf ("Riser 01 Classic Noise"));
    startTimerHz (8);
}

FXtendAudioProcessor::~FXtendAudioProcessor()
{
    stopTimer();
    exportWorker.reset();       // waits for an export in progress to stop
    stretchWorker.reset();      // before the slots it reports into go away
}

void FXtendAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    Patch patch;
    EngineSettings settings;
    readCurrentSound (patch, settings);

    engine.setSettings (settings);
    engine.setPatch (patch);
    engine.prepare (sampleRate, samplesPerBlock);
}

void FXtendAudioProcessor::releaseResources()
{
    engine.reset();
}

bool FXtendAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& output = layouts.getMainOutputChannelSet();
    return output == juce::AudioChannelSet::stereo() || output == juce::AudioChannelSet::mono();
}

namespace
{
    /** What an anchored one-shot plays after the Body End: the part of its trim after the anchor. */
    double secondsAfterBodyEnd (const SampleLayerParams& params, double frames, double sampleRate) noexcept
    {
        if (frames <= 0.0 || sampleRate <= 0.0 || ! params.isEnabled()
            || params.getMode() != SampleMode::oneShot || ! params.isEndAligned())
            return 0.0;

        return SampleLayer::splitAtAnchor (params, frames).afterEnd / sampleRate / std::pow (2.0, (double) params.pitch / 12.0);
    }
}

double FXtendAudioProcessor::getTailLengthSeconds() const
{
    // A Natural tail rings on after the body, and so does what an anchored
    // one-shot plays after its anchor; give hosts room to render them.
    // Hosts ask from any thread, at any moment (right after a change, before
    // an offline render): this works it out from the parameters as they are
    // now and the length of each slot's audio, without locks or allocation.
    Patch patch;
    EngineSettings settings;
    reader.read (patch, settings);

    double afterBody = 0.0;

    for (int slot = 0; slot < numSampleLayers; ++slot)
    {
        const auto& length = sampleLengths[(size_t) slot];
        afterBody = juce::jmax (afterBody, secondsAfterBodyEnd (patch.samples[(size_t) slot], length.frames.load(), length.sampleRate.load()));
    }

    return (patch.tailMode == TailMode::natural ? 8.0 : 0.0) + afterBody;
}

TransportState FXtendAudioProcessor::readTransport() const
{
    TransportState state;

    if (auto* playHead = getPlayHead())
    {
        if (const auto position = playHead->getPosition())
        {
            state.isPlaying = position->getIsPlaying();

            if (const auto ppq = position->getPpqPosition())
            {
                state.hasPpq = true;
                state.ppq = *ppq;
            }

            if (const auto bpm = position->getBpm())
            {
                state.hasBpm = true;
                state.bpm = *bpm;
            }

            if (const auto signature = position->getTimeSignature())
            {
                state.hasTimeSig = true;
                state.timeSig = { signature->numerator, signature->denominator };
            }
        }
    }

    return state;
}

void FXtendAudioProcessor::copyCurves (const CurveSet& source, Patch& patch) noexcept
{
    for (size_t layer = 0; layer < source.size(); ++layer)
    {
        patch.synth[layer].ampPoints = source[layer][0];
        patch.synth[layer].pitchPoints = source[layer][1];
        patch.synth[layer].cutoffPoints = source[layer][2];
    }
}

void FXtendAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    // A host reset is done before anything of this block, its MIDI included:
    // what came before the reset is not played, what comes with this block is.
    takeHostReset();

    // Some hosts send empty blocks (to flush parameter changes, or the MIDI of
    // a transport change). There is nothing to render: the engine keeps the
    // MIDI for the next block, and nothing else here may act on one - an
    // audition would be taken for finished before it had played a sample.
    if (buffer.getNumSamples() == 0)
    {
        engine.process (buffer, midi, {});
        midi.clear();
        return;
    }

    if (curvesChanged.load (std::memory_order_acquire))
    {
        const juce::SpinLock::ScopedTryLockType lock (curveLock);

        if (lock.isLocked())
        {
            audioCurves = curves;
            curvesChanged.store (false, std::memory_order_release);
        }
    }

    // A restored state asks for the master section's levels to start on its
    // settings. Taken before the parameters are read: the request is made
    // after the last of them is in place, so if it is seen here, what is read
    // below is the restored sound, all of it. (Not while a preset is being
    // auditioned: this block does not play the restored sound.)
    const bool primeMaster = ! auditionActive && masterPrimeAfterRestore.exchange (false, std::memory_order_acquire);

    reader.read (audioPatch, audioSettings);
    copyCurves (audioCurves, audioPatch);

    const auto transport = readTransport();
    noteTempo (transport, audioSettings);

    // A bounce runs faster than real time and often starts the moment a project
    // has been opened - before the background stretch renders have caught up
    // with the project's tempo. Offline there is no hurry, so wait for them:
    // the file must sound like playback does.
    const bool offline = isNonRealtime();

    if (offline)
    {
        updateStretchRequests();
        waitForStretches (offlineStretchTimeoutMs);
    }

    // ---- Audition: a preset heard without being loaded ---------------------
    bool endAuditionNow = auditionCancelled.exchange (false, std::memory_order_acquire)
                          || (auditionActive && engine.hasHeldNoteOn());

    if (auditionActive && ! endAuditionNow)
        for (const auto event : midi)
            if (isNoteOn (event))                       // a played note always means the real sound
                endAuditionNow = true;

    if (endAuditionNow && auditionActive)
    {
        auditionActive = false;
        engine.stopAll();
    }

    bool auditionStartsNow = false;

    if (auditionRequested.load (std::memory_order_acquire))
    {
        const juce::SpinLock::ScopedTryLockType lock (auditionLock);

        if (lock.isLocked())
        {
            auditionPatch = pendingAudition;
            auditionRequested.store (false, std::memory_order_release);
            auditionActive = auditionStartsNow = true;
            auditioning.store (true, std::memory_order_release);    // in case the flag was cleared just before the request
            engine.stopAll();               // handled before the preview, inside process()
            engine.triggerPreview();
        }
    }

    engine.setSettings (audioSettings);
    engine.setPatch (auditionActive ? auditionPatch : audioPatch);

    if (primeMaster && ! auditionActive)
        engine.primeMasterIfIdle();

    // The newest sample audio, without waiting: it stays alive until the
    // audio thread has taken up a newer set (SampleHandoff).
    engine.setSampleSources (sampleHandoff.acquire());
    engine.process (buffer, midi, transport);

    if (auditionActive && ! auditionStartsNow && engine.isSilent())
        auditionActive = false;             // it has rung out

    if (! auditionActive && ! auditionRequested.load (std::memory_order_acquire))
        auditioning.store (false, std::memory_order_release);

    midi.clear();
}

void FXtendAudioProcessor::noteTempo (const TransportState& transport, const EngineSettings& settings) noexcept
{
    // The same rules as the engine's clock: the host's tempo and time
    // signature where it reports them, the manual tempo and 4/4 otherwise.
    const bool fromHost = transport.hasBpm && transport.bpm > 0.0;
    stretchBpm.store (fromHost ? transport.bpm : juce::jlimit (20.0, 999.0, settings.manualBpm), std::memory_order_relaxed);

    const bool signatureFromHost = transport.hasTimeSig && transport.timeSig.numerator > 0 && transport.timeSig.denominator > 0;
    const TimeSignature signature = signatureFromHost ? transport.timeSig : TimeSignature {};
    stretchTimeSigNumerator.store (signature.numerator, std::memory_order_relaxed);
    stretchTimeSigDenominator.store (signature.denominator, std::memory_order_relaxed);
}

void FXtendAudioProcessor::takeHostReset() noexcept
{
    if (! hostResetRequested.exchange (false, std::memory_order_acquire))
        return;

    // Voices, reverb and delay tails, the musical clock and the MIDI kept from
    // empty blocks (FxEngine::reset: no allocation, no lock). An audition ends
    // with them. A Stop, a preview or an audition asked for after the reset
    // are separate requests and are still done.
    engine.reset();
    auditionActive = false;
}

void FXtendAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    takeHostReset();

    // Whatever was playing ends here, rather than carrying on from the middle
    // when the bypass is lifted.
    endAudition();
    engine.stopAll();
    engine.dropHeldMidi();
    buffer.clear();
    midi.clear();
}

juce::AudioProcessorEditor* FXtendAudioProcessor::createEditor()
{
    return new FXtendAudioProcessorEditor (*this);
}

//==============================================================================

void FXtendAudioProcessor::readCurrentSound (Patch& patch, EngineSettings& settings) const
{
    reader.read (patch, settings);

    const juce::SpinLock::ScopedLockType lock (curveLock);
    copyCurves (curves, patch);
}

Patch FXtendAudioProcessor::getCurrentPatch() const
{
    Patch patch;
    EngineSettings settings;
    readCurrentSound (patch, settings);
    return patch;
}

EngineSettings FXtendAudioProcessor::getCurrentSettings() const
{
    Patch patch;
    EngineSettings settings;
    readCurrentSound (patch, settings);
    return settings;
}

juce::String FXtendAudioProcessor::getCurrentPresetName() const
{
    const juce::ScopedLock scoped (nameLock);
    return currentPresetName;
}

void FXtendAudioProcessor::setCurrentPresetName (const juce::String& name)
{
    {
        const juce::ScopedLock scoped (nameLock);
        currentPresetName = name;
    }

    ++patchRevision;
}

void FXtendAudioProcessor::setLoadedRevision (const juce::String& revision)
{
    const juce::ScopedLock scoped (nameLock);
    loadedRevision = revision;
}

juce::String FXtendAudioProcessor::getLoadedRevision() const
{
    const juce::ScopedLock scoped (nameLock);
    return loadedRevision;
}

void FXtendAudioProcessor::rejectState (const juce::String& reason)
{
    const juce::ScopedLock scoped (nameLock);
    stateRejection = reason;
}

juce::String FXtendAudioProcessor::takeStateRejection()
{
    const juce::ScopedLock scoped (nameLock);
    return std::exchange (stateRejection, {});
}

bool FXtendAudioProcessor::startWavExport (const juce::File& target, const WavExportOptions& options,
                                           const OverwriteConfirmation& confirmation)
{
    if (exportWorker->isRunning())
        return false;

    // The request holds everything the render needs (including the sample
    // audio), so the work runs in the background without touching the plugin.
    return exportWorker->start (makeRenderRequest(), target, options, confirmation);
}

bool FXtendAudioProcessor::isExportingWav() const noexcept
{
    return exportWorker->isRunning();
}

bool FXtendAudioProcessor::takeWavExportResult (juce::Result& result, juce::File& target)
{
    return exportWorker->takeResult (result, target);
}

void FXtendAudioProcessor::setCurves (const Patch& patch)
{
    {
        const juce::SpinLock::ScopedLockType lock (curveLock);

        for (size_t layer = 0; layer < curves.size(); ++layer)
            curves[layer] = { patch.synth[layer].ampPoints, patch.synth[layer].pitchPoints, patch.synth[layer].cutoffPoints };
    }

    curvesChanged.store (true, std::memory_order_release);
}

void FXtendAudioProcessor::setCurrentPatch (const Patch& patch)
{
    setCurves (patch);
    applyPatchToParameters (parameters, patch);
    ++patchRevision;
}

RenderRequest FXtendAudioProcessor::makeRenderRequest() const
{
    const auto& status = engine.getStatus();

    RenderRequest request;
    readCurrentSound (request.patch, request.settings);
    request.bpm = status.bpm.load();
    request.timeSig = { status.timeSigNumerator.load(), status.timeSigDenominator.load() };

    const juce::ScopedLock scoped (slotMutex);

    for (size_t i = 0; i < slots.size(); ++i)
    {
        request.samples[i] = slots[i].data;
        request.stretched[i] = slots[i].stretched;
    }

    return request;
}

PresetData FXtendAudioProcessor::getCurrentPreset (const juce::String& name) const
{
    PresetData preset;
    preset.name = name;
    preset.patch = getCurrentPatch();
    preset.sampleRefs = getSampleRefs();
    return preset;
}

juce::Result FXtendAudioProcessor::auditionPreset (int index)
{
    PresetData preset;
    const auto result = presetManager.load (index, preset);

    if (result.failed())
        return result;

    // The sample slots belong to the loaded sound, so an audition is synth only.
    for (auto& sample : preset.patch.samples)
        sample.enabled = 0.0f;

    {
        const juce::SpinLock::ScopedLockType lock (auditionLock);
        pendingAudition = preset.patch;
    }

    auditionIndex = index;
    auditionShownPatch = preset.patch;
    auditionName = preset.name;
    auditionCancelled.store (false, std::memory_order_release);
    auditioning.store (true, std::memory_order_release);
    auditionRequested.store (true, std::memory_order_release);
    return result;
}

void FXtendAudioProcessor::endAudition() noexcept
{
    auditionRequested.store (false, std::memory_order_release);

    if (auditioning.load (std::memory_order_acquire))
        auditionCancelled.store (true, std::memory_order_release);
}

bool FXtendAudioProcessor::stopForNewSound()
{
    const auto& status = engine.getStatus();
    const bool wasAuditioning = auditioning.load (std::memory_order_acquire);
    const bool wasSounding = ! wasAuditioning && (status.activeVoices.load() > 0 || status.tailActive.load());
    const bool hostRunning = status.hostSynced.load();

    endAudition();      // an audition is only stopped, never turned into a preview
    engine.stopAll();

    // With the host running, a restart would land off the grid: just stop.
    return wasSounding && ! hostRunning;
}

void FXtendAudioProcessor::restartOrStopForNewSound()
{
    if (stopForNewSound())
        engine.triggerPreview();
}

void FXtendAudioProcessor::applyPreset (const PresetData& preset, const juce::String& revision)
{
    // The preview of the new sound must not start before its settings and
    // samples are in place (loading samples can take a moment), or it would
    // begin with the old samples under the new settings.
    const bool playAgain = stopForNewSound();

    // This sound is not the restored state any more: what was asked for it
    // (see setStateInformation) no longer applies. Presets change as they always have.
    masterPrimeAfterRestore.store (false, std::memory_order_release);

    setCurrentPatch (preset.patch);
    restoreSamples (preset.sampleRefs);
    hasUndoPatch = false;
    setLoadedRevision (revision);
    setCurrentPresetName (preset.name);

    if (playAgain)
        engine.triggerPreview();
}

juce::Result FXtendAudioProcessor::exportPresetPackage (const juce::File& target, const OverwriteConfirmation& confirmation) const
{
    auto name = getCurrentPresetName();

    if (name.endsWith ("(init)"))
        name.clear();

    if (name.isEmpty())
        name = target.getFileNameWithoutExtension();

    return PresetPackage::exportPackage (getCurrentPreset (name), sampleManager, target, confirmation);
}

juce::Result FXtendAudioProcessor::importPresetPackage (const juce::File& package)
{
    PresetData preset;

    if (const auto result = PresetPackage::importPackage (package, sampleManager, preset); result.failed())
        return result;

    if (preset.name.trim().isEmpty())
        preset.name = package.getFileNameWithoutExtension();

    preset.name = juce::File::createLegalFileName (preset.name.trim());

    // An import never replaces a preset that is already there, factory or the
    // user's own: it is kept beside it under a name of its own. Finding the
    // free name and taking it is one step under the preset folder's lock, so
    // two imports at once cannot end up with the same one.
    const auto saved = presetManager.saveUserAsNew (preset.name, preset);

    if (saved.wasOk())
    {
        preset.name = saved.name;
        applyPreset (preset, saved.revision);
        return juce::Result::ok();
    }

    // The sound is loaded either way; failing to store it as a user preset is
    // reported but not fatal. It does not count as loaded from any preset on disk.
    applyPreset (preset);
    return juce::Result::fail (saved.message);
}

juce::Result FXtendAudioProcessor::loadPreset (int index)
{
    PresetData preset;
    juce::String revision;
    const auto result = presetManager.load (index, preset, &revision);

    if (result.wasOk())
        applyPreset (preset, revision);

    return result;
}

PresetSaveResult FXtendAudioProcessor::trySaveUserPreset (const juce::String& name, const juce::String& confirmedRevision)
{
    // What may be replaced without asking is only the version of a preset
    // that this instance itself read or wrote.
    const auto ownRevision = getLoadedRevision();

    PresetSaveIntent intent;
    intent.confirmedByUser = confirmedRevision.isNotEmpty();
    intent.replaceRevision = intent.confirmedByUser ? confirmedRevision : ownRevision;

    auto result = presetManager.saveUser (name, getCurrentPreset (name), intent);

    if (result.wasOk())
    {
        setLoadedRevision (result.revision);
        setCurrentPresetName (result.name);
    }
    else if (result.targetIsGone && ! intent.confirmedByUser)
    {
        setLoadedRevision ({});     // saving again makes a new preset
    }
    else if (result.status == PresetSaveResult::Status::needsConfirmation)
    {
        const auto quoted = "\"" + result.name + "\"";

        if (result.existingIsUnreadable)
            result.message = "A file named " + quoted + " is in the preset folder, but FXtend cannot read it as a preset. Replace it with the current sound?";
        else if (result.name != getCurrentPresetName())
            result.message = "A preset named " + quoted + " already exists. Replace it with the current sound?";
        else if (ownRevision.isEmpty())
            result.message = "This sound came with the project, not from the preset folder. The preset " + quoted
                             + " there may have been changed since. Replace it with the current sound?";
        else
            result.message = quoted + " was changed in another FXtend since it was loaded here. Replace it with the current sound?";
    }

    return result;
}

juce::Result FXtendAudioProcessor::saveUserPreset (const juce::String& name)
{
    const auto result = trySaveUserPreset (name);

    if (result.wasOk())
        return juce::Result::ok();

    if (result.status == PresetSaveResult::Status::needsConfirmation)
        return juce::Result::fail ("A preset named \"" + result.name + "\" already exists; it was not replaced.");

    return juce::Result::fail (result.message);
}

bool FXtendAudioProcessor::isCurrentPresetUserPreset() const
{
    const int index = presetManager.indexOf (getCurrentPresetName());
    return index >= 0 && ! presetManager.isFactory (index);
}

juce::Result FXtendAudioProcessor::renameCurrentPreset (const juce::String& newName)
{
    const int index = presetManager.indexOf (getCurrentPresetName());
    const auto listedRevision = presetManager.getRevision (index);
    juce::String newRevision;
    const auto result = presetManager.renameUser (index, newName, &newRevision);

    if (result.wasOk())
    {
        // The file has a new name and the same contents. If it was this
        // instance's own version before, it still is.
        const bool wasOwn = listedRevision.isNotEmpty() && listedRevision == getLoadedRevision();
        setLoadedRevision (wasOwn ? newRevision : juce::String());
        setCurrentPresetName (newName.trim());
    }

    return result;
}

juce::Result FXtendAudioProcessor::deleteCurrentPreset()
{
    const auto result = presetManager.deleteUser (presetManager.indexOf (getCurrentPresetName()));

    // The sound stays as it is; it just no longer belongs to a saved preset.
    if (result.wasOk())
    {
        setLoadedRevision ({});
        setCurrentPresetName ({});
    }

    return result;
}

void FXtendAudioProcessor::selectFxType (FxType type)
{
    const auto previous = getCurrentPreset (getCurrentPresetName());

    bool hadSamples = false;

    for (const auto& ref : previous.sampleRefs)
        hadSamples = hadSamples || ! ref.isEmpty();

    Patch patch = makeTemplate (type);
    patch.masterGainDb = previous.patch.masterGainDb;

    const bool playAgain = stopForNewSound();
    masterPrimeAfterRestore.store (false, std::memory_order_release);      // as in applyPreset

    setCurrentPatch (patch);
    restoreSamples ({});                        // another kind of FX wants other samples

    // Losing loaded samples to one click must be reversible.
    hasUndoPatch = hadSamples;
    undoIncludesSamples = hadSamples;

    if (hadSamples)
    {
        undoPreset = previous;
        undoRevision = getLoadedRevision();     // Undo gives the sound back as it was, not as the folder is by then
    }

    setLoadedRevision ({});
    setCurrentPresetName (juce::String (getFxTypeName (type)) + " (init)");

    if (playAgain)
        engine.triggerPreview();
}

void FXtendAudioProcessor::randomise()
{
    undoPatch = getCurrentPatch();
    hasUndoPatch = true;
    undoIncludesSamples = false;

    Patch patch = undoPatch;

    for (auto& macro : patch.macros)
        macro = 0.1f + 0.8f * random.nextFloat();

    setCurrentPatch (patch);
}

void FXtendAudioProcessor::undoRandomise()
{
    if (! hasUndoPatch)
        return;

    if (undoIncludesSamples)
    {
        const auto preset = undoPreset;
        const auto revision = undoRevision;
        applyPreset (preset, revision);     // also clears the undo state
    }
    else
    {
        setCurrentPatch (undoPatch);
        hasUndoPatch = false;
    }
}

//==============================================================================
// Samples

void FXtendAudioProcessor::publishSources()
{
    // Call with slotMutex held, so that sets are published in the order the
    // slots changed. The sets it replaces are freed by sampleHandoff.collect()
    // (after the lock, or at the timer).
    auto set = std::make_unique<SampleHandoff::Set>();

    for (size_t i = 0; i < slots.size(); ++i)
    {
        set->sources[i] = { slots[i].data.get(), slots[i].stretched.get() };
        set->keep[2 * i] = slots[i].data;
        set->keep[2 * i + 1] = slots[i].stretched;
    }

    sampleHandoff.publish (std::move (set));
}

void FXtendAudioProcessor::installSample (int slot, const SampleRef& ref, SampleData::Ptr data, bool missing)
{
    // The old audio stays alive in the set the audio thread may still be
    // using; collect() frees it after that (here, or at the timer).
    SampleData::Ptr oldData, oldStretched;

    {
        const juce::ScopedLock scoped (slotMutex);
        auto& target = slots[(size_t) slot];

        oldData = std::move (target.data);
        oldStretched = std::move (target.stretched);

        target.ref = ref;
        target.missing = missing;
        target.data = std::move (data);
        target.stretched = nullptr;
        target.stretchedJob = {};
        target.wantedJob = {};
        publishSources();

        sampleLengths[(size_t) slot].frames.store (target.data != nullptr ? (double) target.data->getNumFrames() : 0.0);
        sampleLengths[(size_t) slot].sampleRate.store (target.data != nullptr ? target.data->sampleRate : 0.0);

        // Under the lock, so that a request made for this slot by another
        // thread at the same moment cannot be undone by this cancel.
        stretchWorker->cancel (slot);
    }

    sampleHandoff.collect();
    ++sampleRevision;
    updateStretchRequests();
}

juce::Result FXtendAudioProcessor::loadSample (int slot, const juce::File& file)
{
    if (! juce::isPositiveAndBelow (slot, numSampleLayers))
        return juce::Result::fail ("No such sample slot.");

    SampleRef ref;

    if (const auto imported = sampleManager.importFile (file, ref); imported.failed())
        return imported;

    juce::String error;
    auto data = sampleManager.load (ref, error);

    if (data == nullptr)
        return juce::Result::fail (error);

    installSample (slot, ref, std::move (data), false);
    notifyHostOfStateChange();
    return juce::Result::ok();
}

void FXtendAudioProcessor::clearSample (int slot)
{
    if (juce::isPositiveAndBelow (slot, numSampleLayers))
    {
        installSample (slot, {}, nullptr, false);
        notifyHostOfStateChange();
    }
}

void FXtendAudioProcessor::notifyHostOfStateChange()
{
    // Sample assignments are saved with the project but are not parameters,
    // so the host would not otherwise know there is something to save.
    //
    // Known limit (independent review 1, X-1): JUCE's VST3 wrapper passes this
    // on (the host is told the state is dirty); its AU wrapper (9.0.5, 9.0.6) does
    // not look at nonParameterStateChanged, so an AU host hears nothing. The
    // state itself is complete whenever the host asks for it. Whether an AU
    // host then offers to save a project in which only a sample was changed
    // has not been checked in a host.
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void FXtendAudioProcessor::restoreSamples (const std::array<SampleRef, numSampleLayers>& refs)
{
    for (int slot = 0; slot < numSampleLayers; ++slot)
    {
        const auto& ref = refs[(size_t) slot];

        if (ref.isEmpty())
        {
            installSample (slot, {}, nullptr, false);
            continue;
        }

        {
            // Already loaded (for example when browsing presets that share a sample).
            const juce::ScopedLock scoped (slotMutex);

            if (slots[(size_t) slot].ref == ref && slots[(size_t) slot].data != nullptr)
                continue;
        }

        juce::String error;
        SampleData::Ptr data;

        if (sampleManager.locate (ref))
            data = sampleManager.load (ref, error);

        // Not found: keep the reference and report it. Never substitute another sound.
        installSample (slot, ref, data, data == nullptr);
    }
}

std::array<SampleRef, numSampleLayers> FXtendAudioProcessor::getSampleRefs() const
{
    std::array<SampleRef, numSampleLayers> refs;
    const juce::ScopedLock scoped (slotMutex);

    for (size_t i = 0; i < slots.size(); ++i)
        refs[i] = slots[i].ref;

    return refs;
}

SampleSlotInfo FXtendAudioProcessor::getSampleInfo (int slot) const
{
    SampleSlotInfo info;

    if (! juce::isPositiveAndBelow (slot, numSampleLayers))
        return info;

    const juce::ScopedLock scoped (slotMutex);
    const auto& source = slots[(size_t) slot];

    info.ref = source.ref;
    info.loaded = source.data != nullptr;
    info.missing = source.missing;
    info.seconds = source.data != nullptr ? source.data->getNumFrames() / source.data->sampleRate : 0.0;
    info.stretchMode = source.wantedJob.isValid();

    if (info.stretchMode)
    {
        info.stretchReady = source.stretched != nullptr && source.stretchedJob == source.wantedJob;
        info.stretchRatio = source.wantedJob.getRatio();
        info.stretchExtreme = source.wantedJob.isExtreme();
    }

    info.headCutSeconds = source.headCutSeconds;
    return info;
}

SampleData::Ptr FXtendAudioProcessor::getSampleData (int slot) const
{
    if (! juce::isPositiveAndBelow (slot, numSampleLayers))
        return {};

    const juce::ScopedLock scoped (slotMutex);
    return slots[(size_t) slot].data;
}

void FXtendAudioProcessor::updateStretchRequests()
{
    Patch patch;
    EngineSettings settings;
    readCurrentSound (patch, settings);

    // The tempo of the block being processed (see noteTempo), not the engine's
    // status: that only shows a block once it has been rendered.
    const double bpm = juce::jmax (1.0, stretchBpm.load());
    const TimeSignature signature { stretchTimeSigNumerator.load(), stretchTimeSigDenominator.load() };
    const double bodySeconds = FxEngine::lengthInQuarterNotes (settings.lengthUnit, settings.lengthValue, signature) * 60.0 / bpm;

    for (int slot = 0; slot < numSampleLayers; ++slot)
    {
        const auto& params = patch.samples[(size_t) slot];

        SampleData::Ptr released;
        bool changed = false;

        {
            const juce::ScopedLock scoped (slotMutex);
            auto& target = slots[(size_t) slot];

            const auto wanted = makeStretchJob (target.data, params, bodySeconds);

            // An End-aligned one-shot longer than its part of the body loses
            // its start: what comes before its anchor (without an anchor, the
            // whole trim) is longer than the layer. (What comes after the
            // anchor plays on past the Body End: see getTailLengthSeconds.)
            double headCut = 0.0;

            if (target.data != nullptr && target.data->sampleRate > 0.0
                && params.getMode() == SampleMode::oneShot && params.isEndAligned())
            {
                const auto split = SampleLayer::splitAtAnchor (params, (double) target.data->getNumFrames());
                const double secondsPerFrame = 1.0 / target.data->sampleRate / std::pow (2.0, (double) params.pitch / 12.0);
                const double layerSeconds = bodySeconds * juce::jmax (0.0, (double) juce::jlimit (0.0f, 1.0f, params.end) - (double) juce::jlimit (0.0f, 1.0f, params.start));
                headCut = juce::jmax (0.0, split.beforeEnd * secondsPerFrame - layerSeconds);
            }

            // Shown to the nearest millisecond: no need to refresh the editor for less.
            if (std::abs (headCut - target.headCutSeconds) >= 0.001 || ((headCut > 0.0) != (target.headCutSeconds > 0.0)))
            {
                target.headCutSeconds = headCut;
                changed = true;
            }

            if (wanted != target.wantedJob)
            {
                changed = true;
                target.wantedJob = wanted;

                // A render for another length of the same material is still
                // worth playing (a little fast or slow) until the new one is
                // ready; a render of different material is not.
                if (target.stretched != nullptr && (! wanted.isValid() || ! sameMaterial (target.stretchedJob, wanted)))
                {
                    released = std::move (target.stretched);
                    target.stretched = nullptr;
                    target.stretchedJob = {};
                    publishSources();
                }

                // Asked for while the lock is held: this runs on more than one
                // thread (the timer, and whoever restores a project), and the
                // worker must end up with the job this slot is now waiting for.
                if (wanted.isValid() && (target.stretched == nullptr || target.stretchedJob != wanted))
                    stretchWorker->request (slot, wanted);
                else
                    stretchWorker->cancel (slot);
            }
        }

        if (changed)
            ++sampleRevision;
    }

    sampleHandoff.collect();

}

void FXtendAudioProcessor::stretchFinished (int slot, const StretchJob& job, SampleData::Ptr result)
{
    // Called on the stretch worker thread.
    SampleData::Ptr released;

    {
        const juce::ScopedLock scoped (slotMutex);
        auto& target = slots[(size_t) slot];

        if (target.wantedJob != job)
            return;         // settings moved on while this was rendering

        released = std::move (target.stretched);
        target.stretched = std::move (result);
        target.stretchedJob = job;
        publishSources();
    }

    sampleHandoff.collect();
    ++sampleRevision;
}

bool FXtendAudioProcessor::waitForStretches (int timeoutMilliseconds)
{
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmax (0, timeoutMilliseconds);

    while (! stretchWorker->isIdle())
    {
        if (juce::Time::getMillisecondCounter() > deadline)
            return false;

        juce::Thread::sleep (5);
    }

    return true;
}

void FXtendAudioProcessor::timerCallback()
{
    updateStretchRequests();
    sampleHandoff.collect();        // what the audio thread was still using at the last change
}

//==============================================================================

void FXtendAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // Not while a restore is half way through (hosts call both from threads
    // of their own): the state saved is one whole sound.
    const juce::ScopedLock stateScope (stateLock);

    auto state = parameters.copyState();

    state.removeChild (state.getChildWithName (extraStateId), nullptr);
    juce::ValueTree extra (extraStateId);
    extra.setProperty (presetNameId, getCurrentPresetName(), nullptr);

    CurveSet savedCurves;

    {
        const juce::SpinLock::ScopedLockType lock (curveLock);
        savedCurves = curves;
    }

    for (int layer = 0; layer < numSynthLayers; ++layer)
        for (int curve = 0; curve < 3; ++curve)
            extra.setProperty (curveId (layer, curve), pointsToString (savedCurves[(size_t) layer][(size_t) curve]), nullptr);

    // Samples are saved as references to the managed copies, never as audio.
    const auto refs = getSampleRefs();

    for (int slot = 0; slot < numSampleLayers; ++slot)
    {
        const auto& ref = refs[(size_t) slot];

        if (ref.isEmpty())
            continue;

        juce::ValueTree sample (sampleStateId);
        sample.setProperty (slotId, slot, nullptr);
        sample.setProperty (sampleIdId, ref.id, nullptr);
        sample.setProperty (sampleFileNameId, ref.fileName, nullptr);
        sample.setProperty (sampleNameId, ref.name, nullptr);
        sample.setProperty (samplePathId, ref.originalPath, nullptr);
        extra.appendChild (sample, nullptr);
    }

    state.appendChild (extra, nullptr);

    if (const auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

/** A saved state, read and checked in full before any of it is used. */
struct FXtendAudioProcessor::DecodedState
{
    juce::ValueTree tree;
    juce::StringArray repaired;     // parameters whose saved value was "nan": they get their default
    Patch curves;       // only the curve points are used
    std::array<SampleRef, numSampleLayers> refs;
    juce::String presetName;

    /** Parameters that versions after 0.1.0 added, so a project may lack them:
        Stopped Notes (0.1.3) and each sample slot's Align and Anchor. */
    static bool isAddedLater (const juce::String& id)
    {
        if (id == ParamIDs::stoppedNotes)
            return true;

        for (const auto& field : getSampleLayerFields())
            if (juce::String (field.id) == "align" || juce::String (field.id) == "anchor")
                for (int slot = 0; slot < numSampleLayers; ++slot)
                    if (id == ParamIDs::sampleLayer (slot, field))
                        return true;

        return false;
    }

    /** Fills this in from the state, or returns false and why. Every version
        of FXtend has written the same things: a PARAM child for each of its
        parameters, and one Extra child with the preset name, the
        twelve curves and the sample references. What is missing or malformed
        there was never written by FXtend, so such a state is refused as a
        whole instead of being applied in part (which would reset the curves
        and unassign the samples of the sound that is loaded). The one
        exception is a parameter a later version added: an older project does
        not have it, that is not damage, and it gets its default. */
    bool decode (const void* data, int sizeInBytes, const juce::AudioProcessor& owner, juce::String& problem)
    {
        const auto xml = getXmlFromBinary (data, sizeInBytes);

        if (xml == nullptr || ! xml->hasTagName (stateRootId))
        {
            problem = "it is not FXtend's";
            return false;
        }

        tree = juce::ValueTree::fromXml (*xml);

        // ---- Parameters
        std::set<juce::String> known, seen;

        for (auto* parameter : owner.getParameters())
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter))
                known.insert (withId->paramID);

        juce::ValueTree extra;
        int numExtra = 0;

        for (const auto& child : tree)
        {
            if (child.hasType (extraStateId))
            {
                // The APVTS takes any child with a parameter's id for that
                // parameter, whatever its type. FXtend never writes an id
                // here; one that is there would slip a value past every check
                // below and override the real parameter.
                if (known.count (child["id"].toString()) != 0)
                {
                    problem = "the curves and sample references carry a parameter's id";
                    return false;
                }

                extra = child;
                ++numExtra;
                continue;
            }

            // Whatever its type, a child with a parameter's id is read as
            // that parameter.
            const auto id = child["id"].toString();

            if (known.count (id) == 0)
                continue;       // something a newer version added

            if (! seen.insert (id).second)
            {
                problem = "the parameter " + id + " is in it twice";
                return false;
            }

            // A parameter without a value is not damage: 0.1.3 saves the
            // parameter it added that way after restoring an older project,
            // and it means the default, as it always has. A value that is
            // there must be a number a float can hold, all of it. (This also
            // keeps numbers with absurd exponents away from the conversion
            // that follows.)
            // One thing that is not a number is not damage either: "nan".
            // Versions up to 0.1.3 turned "nan" typed into a value box into
            // a parameter that was not a number, and saved it like that. Such
            // a project must still open: the parameter gets its default (it
            // had no usable value anyway) and everything else is restored.
            const auto valueText = child["value"].toString().trim();

            if (valueText.equalsIgnoreCase ("nan") || valueText.equalsIgnoreCase ("-nan"))
            {
                juce::ValueTree (child).removeProperty ("value", nullptr);
                repaired.add (id);
                continue;
            }

            if (child.hasProperty ("value") && ! parseDecimalFloat (child["value"].toString().toStdString()).has_value())
            {
                problem = "the value of " + id + " is not a number";
                return false;
            }
        }

        for (const auto& id : known)
        {
            // Added in later versions: projects saved before do not have them,
            // and restoring such a project sets them to their defaults.
            const bool addedLater = isAddedLater (id);

            if (seen.count (id) == 0 && ! addedLater)
            {
                problem = "the parameter " + id + " is missing";
                return false;
            }
        }

        // ---- Extra
        if (numExtra != 1)
        {
            problem = numExtra == 0 ? "the curves and sample references are missing" : "the curves and sample references are in it twice";
            return false;
        }

        presetName = extra[presetNameId].toString();

        for (int layer = 0; layer < numSynthLayers; ++layer)
        {
            auto& synth = curves.synth[(size_t) layer];
            CurvePoints* const points[] = { &synth.ampPoints, &synth.pitchPoints, &synth.cutoffPoints };

            for (int curve = 0; curve < 3; ++curve)
            {
                const auto id = curveId (layer, curve);

                if (! extra.hasProperty (id) || ! pointsFromString (extra[id].toString(), *points[curve]))
                {
                    problem = "the curve " + id.toString() + " is missing or damaged";
                    return false;
                }
            }
        }

        std::array<bool, numSampleLayers> slotSeen {};

        for (const auto& child : extra)
        {
            if (! child.hasType (sampleStateId))
                continue;

            const auto slot = parseInteger (child[slotId].toString().toStdString());

            if (! slot.has_value() || ! juce::isPositiveAndBelow (*slot, numSampleLayers) || slotSeen[(size_t) *slot]
                || child[sampleIdId].toString().isEmpty())
            {
                problem = "a sample reference is damaged";
                return false;
            }

            slotSeen[(size_t) *slot] = true;

            auto& ref = refs[(size_t) *slot];
            ref.id = child[sampleIdId].toString();
            ref.fileName = child[sampleFileNameId].toString();
            ref.name = child[sampleNameId].toString();
            ref.originalPath = child[samplePathId].toString();
        }

        return true;
    }
};

void FXtendAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // First read and check all of it, touching nothing...
    DecodedState decoded;
    juce::String problem;

    if (! decoded.decode (data, sizeInBytes, *this, problem))
    {
        // ...so that a state that is damaged, incomplete or somebody else's
        // changes nothing: the sound, its curves and its samples stay.
        rejectState ("The saved state could not be restored (" + problem + "). The current sound was kept.");
        return;
    }

    // ...then put all of it in place, one restore at a time. This runs on
    // whatever thread the host uses and needs nothing from the message thread:
    // the parameters, curves and sample audio are in place for the next audio
    // block when it returns.
    const juce::ScopedLock stateScope (stateLock);

    setCurves (decoded.curves);
    hasUndoPatch = false;

    parameters.replaceState (decoded.tree);
    restoreSamples (decoded.refs);

    // The sound comes from the project. A preset of the same name in the
    // preset folder may be a different, newer one: it was not loaded here.
    setLoadedRevision ({});
    setCurrentPresetName (decoded.presetName);

    // Last, when everything is in place: the first note of the restored sound
    // should not start at the levels of whatever was loaded before. The audio
    // thread acts on this at the start of its next block, and only from
    // silence; a newer restore simply asks again.
    masterPrimeAfterRestore.store (true, std::memory_order_release);

    if (! decoded.repaired.isEmpty())
        rejectState ("The saved state had no usable value for " + decoded.repaired.joinIntoString (", ")
                     + " (it was saved as \"nan\"). The default is used; everything else was restored.");
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FXtendAudioProcessor();
}
