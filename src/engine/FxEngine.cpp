#include "FxEngine.h"
#include "FxTemplates.h"

#include <algorithm>
#include <cmath>

namespace fxtend
{

namespace
{
    constexpr double minLengthQn = 0.25;
    constexpr double maxLengthBars = 32.0;
    constexpr float silenceThreshold = 1.0e-4f;

    constexpr juce::uint8 allNotesOffBytes[] { 0xb0, 123, 0 };
    constexpr juce::uint8 allSoundOffBytes[] { 0xb0, 120, 0 };

    juce::MidiMessageMetadata heldEvent (const juce::uint8* bytes) noexcept { return { bytes, 3, 0 }; }
}

FxEngine::FxEngine()
{
    patch = makeTemplate (FxType::riser);
    effectivePatch = patch;
    heldNotes.fill (notHeld);
}

void FxEngine::prepare (double newSampleRate, int maxBlockSize)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    mixBuffer.setSize (3, std::max (16, maxBlockSize), false, false, true);
    clock.prepare (sampleRate);
    masterFx.prepare (sampleRate, maxBlockSize, applyMacros (patch).master);
    outputActive = false;
    quietSeconds = 0.0;
    heldMidi.clear();

    for (auto& voice : voices)
        voice.prepare (sampleRate);

    newestVoice = nullptr;
}

void FxEngine::reset() noexcept
{
    silenceNow();
    heldMidi.clear();
    clock.reset();
}

double FxEngine::lengthInQuarterNotes (LengthUnit unit, double value, TimeSignature timeSig) noexcept
{
    const int numerator = timeSig.numerator > 0 ? timeSig.numerator : 4;
    const int denominator = timeSig.denominator > 0 ? timeSig.denominator : 4;

    const double qnPerBeat = 4.0 / denominator;     // a beat is the denominator's note value
    const double qnPerBar = numerator * qnPerBeat;

    double qn = value;

    if (unit == LengthUnit::bars)
        qn = value * qnPerBar;
    else if (unit == LengthUnit::beats)
        qn = value * qnPerBeat;

    return std::clamp (qn, minLengthQn, maxLengthBars * qnPerBar);
}

void FxEngine::HeldMidi::add (const juce::MidiMessageMetadata& event) noexcept
{
    if (! (isNoteOn (event) || isNoteOff (event) || isAllNotesOff (event) || isAllSoundOff (event)))
        return;

    if (count == capacity)
    {
        for (int i = 0; i < count; ++i)
            soundOff = soundOff || isAllSoundOff (heldEvent (events[(size_t) i].data()));

        releaseAll = true;
        count = 0;
    }

    std::copy (event.data, event.data + 3, events[(size_t) count++].begin());
}

bool FxEngine::hasHeldNoteOn() const noexcept
{
    for (int i = 0; i < heldMidi.count; ++i)
        if (isNoteOn (heldEvent (heldMidi.events[(size_t) i].data())))
            return true;

    return false;
}

void FxEngine::triggerPreview (float velocity) noexcept
{
    pendingPreviewVelocity.store (std::clamp (velocity, 0.0f, 1.0f), std::memory_order_release);
}

void FxEngine::killAllVoices() noexcept
{
    for (auto& voice : voices)
        voice.kill();

    heldNotes.fill (notHeld);
    newestVoice = nullptr;
}

void FxEngine::silenceNow() noexcept
{
    killAllVoices();
    masterFx.reset();
    outputActive = false;
    endedByRelease = false;
}

void FxEngine::releaseHeldNotes (int noteKey, int sampleOffset) noexcept
{
    bool released = false;

    for (size_t i = 0; i < voices.size(); ++i)
    {
        if (heldNotes[i] == notHeld || (noteKey != anyNote && heldNotes[i] != noteKey))
            continue;

        heldNotes[i] = notHeld;

        // A key let go after its FX has finished changes nothing: the whole
        // sound was heard, and a Natural tail may ring out. (What an anchored
        // one-shot plays after the Body End is still the FX: it stops.)
        if (voices[i].canRelease())
        {
            voices[i].release (sampleOffset);
            released = true;
        }
    }

    if (! released)
        return;

    for (const auto& voice : voices)
        if (voice.isInBody())
            return;         // other keys are still held

    endedByRelease = true;
}

void FxEngine::noteOn (int blockOffset, int spanStart, float velocity, const BlockTiming& timing, int heldNote) noexcept
{
    const int sampleOffset = blockOffset - spanStart;        // what the voices count in

    if (settings.retrigger == RetriggerMode::restart)
    {
        for (auto& voice : voices)
            voice.release (sampleOffset);
    }
    else
    {
        // Overlap: keep at most maxOverlapVoices bodies, fading out the oldest.
        int bodies = 0;
        FxVoice* oldest = nullptr;

        for (auto& voice : voices)
        {
            if (voice.isInBody())
            {
                ++bodies;

                if (oldest == nullptr || voice.getAge() > oldest->getAge())
                    oldest = &voice;
            }
        }

        if (bodies >= maxOverlapVoices && oldest != nullptr)
            oldest->release (sampleOffset);
    }

    FxVoice* target = nullptr;

    for (auto& voice : voices)
    {
        if (! voice.isActive())
        {
            target = &voice;
            break;
        }
    }

    if (target == nullptr)
    {
        // Every slot is busy (only possible under a burst of retriggers):
        // take over the voice that has been sounding longest.
        target = &voices[0];

        for (auto& voice : voices)
            if (voice.getAge() > target->getAge())
                target = &voice;
    }

    VoiceStart start;
    start.startPpq = timing.ppqAt (blockOffset);
    start.lengthQn = lengthInQuarterNotes (settings.lengthUnit, settings.lengthValue, timing.timeSig);
    start.gain = velocity * velocity;
    start.sampleOffset = sampleOffset;
    start.seed = (seedCounter += 0x9e3779b9u);

    target->start (start);
    newestVoice = target;
    heldNotes[(size_t) (target - voices.data())] = heldNote;
    endedByRelease = false;

    status.lastNoteOnOffset.store (blockOffset, std::memory_order_relaxed);
    status.lastNoteOnPpq.store (start.startPpq, std::memory_order_relaxed);
    status.noteOnCount.fetch_add (1, std::memory_order_relaxed);
}

void FxEngine::renderSpan (juce::AudioBuffer<float>& buffer, Span& span, int end, const BlockTiming& timing) noexcept
{
    if (end <= span.end)
        return;             // All Sound Offs at the same sample, or at the block's first

    span.start = span.end;
    span.end = end;
    span.earlierPeakLeft = std::max (span.earlierPeakLeft, span.peakLeft);
    span.earlierPeakRight = std::max (span.earlierPeakRight, span.peakRight);
    span.peakLeft = span.peakRight = 0.0f;

    bool voicesSounding = false;

    for (const auto& voice : voices)
        voicesSounding = voicesSounding || voice.isActive();

    // Master section. It is skipped entirely while nothing sounds, and its
    // delay/reverb memory is wiped when the sound has ended, so a Strict FX
    // can never leak an old tail into the next trigger.
    span.strict = effectivePatch.tailMode == TailMode::strict || endedByRelease;

    if (voicesSounding)
    {
        outputActive = true;
        quietSeconds = 0.0;
    }

    float* left = mixBuffer.getWritePointer (0);
    float* right = mixBuffer.getWritePointer (1);
    float* bodyGate = mixBuffer.getWritePointer (2);

    // The working memory is as long as prepare() made it. A host that sends a
    // longer block than it promised gets it rendered in pieces of that length.
    const int capacity = mixBuffer.getNumSamples();

    for (int start = span.start; start < end; start += capacity)
    {
        const int count = std::min (capacity, end - start);

        juce::FloatVectorOperations::clear (left, count);
        juce::FloatVectorOperations::clear (right, count);
        juce::FloatVectorOperations::clear (bodyGate, count);

        BlockTiming piece = timing;
        piece.sampleOffset = start;

        for (auto& voice : voices)
            voice.render (left, right, bodyGate, count, piece, effectivePatch, sampleSources);

        if (outputActive)
            masterFx.process (left, right, count, effectivePatch.master, effectivePatch.masterGainDb,
                              timing.bpm, bodyGate, span.strict);

        for (int n = 0; n < count; ++n)
        {
            span.peakLeft = std::max (span.peakLeft, std::abs (left[n]));
            span.peakRight = std::max (span.peakRight, std::abs (right[n]));

            if (++status.scopeCounter >= EngineStatus::scopeDecimation)
            {
                status.scopeCounter = 0;
                status.scopeLeft[(size_t) status.scopeWrite].store (left[n], std::memory_order_relaxed);
                status.scopeRight[(size_t) status.scopeWrite].store (right[n], std::memory_order_relaxed);
                status.scopeWrite = (status.scopeWrite + 1) % EngineStatus::scopeSize;
            }
        }

        writeOutput (buffer, start, count, left, right);
    }
}

void FxEngine::handleEvent (const juce::MidiMessageMetadata& event, int offset, Span& span, StoppedNotes whenStopped,
                            const BlockTiming& timing, juce::AudioBuffer<float>& buffer) noexcept
{
    if (isNoteOn (event))
    {
        if (whenStopped != StoppedNotes::off)
            noteOn (offset, span.end, getNoteVelocity (event), timing,
                    whenStopped == StoppedNotes::gate ? getNoteKey (event) : notHeld);
    }
    else if (isNoteOff (event))
    {
        releaseHeldNotes (getNoteKey (event), offset - span.end);
    }
    else if (isAllNotesOff (event))
    {
        releaseHeldNotes (anyNote, offset - span.end);
    }
    else if (isAllSoundOff (event))     // a host's "panic"
    {
        renderSpan (buffer, span, offset, timing);
        silenceNow();
    }
}

void FxEngine::process (juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi, const TransportState& transport)
{
    const int numSamples = buffer.getNumSamples();

    if (numSamples <= 0)
    {
        for (const auto event : midi)
            heldMidi.add (event);

        sampleSources = {};     // the promise below holds for an empty block too
        return;
    }

    if (mixBuffer.getNumSamples() <= 0)
    {
        buffer.clear();         // never prepared: nothing to render with
        sampleSources = {};
        primeMasterRequested = false;
        return;
    }

    clock.setManualBpm (settings.manualBpm);
    const BlockTiming timing = clock.beginBlock (transport, numSamples);

    if (timing.discontinuity)
    {
        killAllVoices();
        status.discontinuityCount.fetch_add (1, std::memory_order_relaxed);
    }

    if (pendingStop.exchange (false, std::memory_order_acquire))
        silenceNow();

    const float previewVelocity = pendingPreviewVelocity.exchange (-1.0f, std::memory_order_acquire);

    if (previewVelocity > 0.0f)
        noteOn (0, 0, previewVelocity, timing);

    effectivePatch = applyMacros (patch);

    if (primeMasterRequested)
    {
        // Only from silence. (outputActive still says how the last block
        // ended: no note of this block has switched it on yet.)
        if (! outputActive)
            masterFx.primeLevels (effectivePatch.master);

        primeMasterRequested = false;
    }

    // With the host playing, a note plays its full length and Note Offs are
    // ignored. While it is stopped, the notes that arrive are mostly the host
    // auditioning a note being drawn or moved in an editor, where a whole
    // 4-bar FX each time is a nuisance: the setting decides what they do.
    const bool stopped = ! timing.hostSynced;
    const auto whenStopped = stopped ? settings.stoppedNotes : StoppedNotes::full;

    // Audio is made up to an All Sound Off, and from there to the next one or
    // the end of the block: what comes before it is heard, what comes after it
    // starts from silence. A block without one is made in a single span.
    Span span;

    // Every other event is placed on the whole block's timeline here, before
    // the audio around it is made: a voice remembers the sample it starts or is
    // released at and counts down to it, from the start of the span.
    // First what came in empty blocks since the last block, at its start.
    if (heldMidi.releaseAll)
        handleEvent (heldEvent (heldMidi.soundOff ? allSoundOffBytes : allNotesOffBytes), 0, span, whenStopped, timing, buffer);

    for (int i = 0; i < heldMidi.count; ++i)
        handleEvent (heldEvent (heldMidi.events[(size_t) i].data()), 0, span, whenStopped, timing, buffer);

    heldMidi.clear();

    for (const auto event : midi)
        handleEvent (event, std::clamp (event.samplePosition, 0, numSamples - 1), span, whenStopped, timing, buffer);

    renderSpan (buffer, span, numSamples, timing);

    sampleSources = {};      // never keep pointers beyond the call they were given for

    int active = 0;

    for (auto& voice : voices)
        if (voice.isActive())
            ++active;

    if (outputActive && active == 0)
    {
        // The tail is over when it can no longer be heard. The wet signal is
        // measured before the output gain, compressor and limiter boost, which
        // can lift it by tens of dB, so what actually leaves is checked too.
        // (After an All Sound Off only what followed it is of interest.)
        const bool audible = ! span.strict && (masterFx.getWetPeak() > silenceThreshold
                                                  || std::max (span.peakLeft, span.peakRight) > silenceThreshold);
        quietSeconds = audible ? 0.0 : quietSeconds + (span.end - span.start) / sampleRate;

        if (span.strict || quietSeconds > masterFx.getDelaySeconds() + 0.15)
        {
            masterFx.reset();
            outputActive = false;
        }
    }

    publishStatus (timing, active, std::max (span.earlierPeakLeft, span.peakLeft), std::max (span.earlierPeakRight, span.peakRight));
}

void FxEngine::writeOutput (juce::AudioBuffer<float>& buffer, int start, int numSamples, const float* left, const float* right) noexcept
{
    const int numChannels = buffer.getNumChannels();

    if (numChannels == 1)
    {
        float* out = buffer.getWritePointer (0) + start;

        for (int n = 0; n < numSamples; ++n)
            out[n] = 0.5f * (left[n] + right[n]);
    }
    else
    {
        buffer.copyFrom (0, start, left, numSamples);
        buffer.copyFrom (1, start, right, numSamples);

        for (int channel = 2; channel < numChannels; ++channel)
            buffer.clear (channel, start, numSamples);
    }
}

void FxEngine::publishStatus (const BlockTiming& timing, int active, float peakLeft, float peakRight) noexcept
{
    status.peakLeft.store (peakLeft, std::memory_order_relaxed);
    status.peakRight.store (peakRight, std::memory_order_relaxed);
    status.tailActive.store (outputActive && active == 0, std::memory_order_relaxed);

    if (peakLeft > 1.0f || peakRight > 1.0f)
        status.clipCount.fetch_add (1, std::memory_order_relaxed);

    status.bpm.store (timing.bpm, std::memory_order_relaxed);
    status.ppq.store (timing.ppqStart, std::memory_order_relaxed);
    status.timeSigNumerator.store (timing.timeSig.numerator, std::memory_order_relaxed);
    status.timeSigDenominator.store (timing.timeSig.denominator, std::memory_order_relaxed);
    status.hostSynced.store (timing.hostSynced, std::memory_order_relaxed);
    status.tempoFromHost.store (timing.tempoFromHost, std::memory_order_relaxed);
    status.timeSigFromHost.store (timing.timeSigFromHost, std::memory_order_relaxed);
    status.lengthQn.store (lengthInQuarterNotes (settings.lengthUnit, settings.lengthValue, timing.timeSig),
                           std::memory_order_relaxed);
    status.activeVoices.store (active, std::memory_order_relaxed);
    status.phase.store (newestVoice != nullptr && newestVoice->isActive() ? newestVoice->getPhase() : -1.0,
                        std::memory_order_relaxed);
}

} // namespace fxtend
