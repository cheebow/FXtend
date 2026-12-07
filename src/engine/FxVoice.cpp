#include "FxVoice.h"

#include <algorithm>
#include <cmath>

namespace fxtend
{

namespace
{
    constexpr double endFadeSeconds = 0.003;
    constexpr double releaseSeconds = 0.005;
    constexpr int controlInterval = SynthLayer::maxChunk;
}

void FxVoice::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    endFadeSamples = std::max (1.0, endFadeSeconds * sampleRate);
    releaseStep = (float) (1.0 / std::max (1.0, releaseSeconds * sampleRate));

    for (auto& layer : synthLayers)
        layer.prepare (sampleRate);

    for (auto& layer : sampleLayers)
        layer.prepare (sampleRate);

    kill();
}

void FxVoice::start (const VoiceStart& s) noexcept
{
    startPpq = s.startPpq;
    lengthQn = std::max (1.0e-6, s.lengthQn);
    endPpq = startPpq + lengthQn;
    gain = s.gain;
    pendingStartOffset = std::max (0, s.sampleOffset);
    pendingReleaseOffset = 0;
    releaseGain = 1.0f;
    releasing = false;
    phase = 0.0;
    age = 0;

    std::uint32_t layerSeed = s.seed != 0 ? s.seed : 1u;

    for (auto& layer : synthLayers)
        layer.start (layerSeed += 0x9e3779b9u);

    for (auto& layer : sampleLayers)
        layer.start();

    state = State::body;
}

void FxVoice::release (int sampleOffset) noexcept
{
    if (canRelease())
    {
        releasing = true;
        pendingReleaseOffset = std::max (0, sampleOffset);
    }
}

void FxVoice::kill() noexcept
{
    state = State::idle;
    releasing = false;
    pendingStartOffset = 0;
    pendingReleaseOffset = 0;
    phase = 0.0;
}

void FxVoice::render (float* left, float* right, float* bodyGate, int numSamples, const BlockTiming& timing,
                      const Patch& patch, const SampleSources& sources) noexcept
{
    if (state == State::idle)
        return;

    const int first = std::min (pendingStartOffset, numSamples);
    pendingStartOffset -= first;

    if (first >= numSamples)
    {
        // Not started yet. (Only when a block is rendered in pieces: a start
        // always lies inside its block.) A release asked for later in the
        // same block is counted from the block's start as well, so it has to
        // move along with the pieces that pass before the voice begins.
        if (releasing)
            pendingReleaseOffset = std::max (0, pendingReleaseOffset - numSamples);

        return;
    }

    // Sample position (relative to this block, or this piece of it) at which the body ends.
    const double endPosition = timing.positionOf (endPpq);
    const int last = (int) std::clamp (std::ceil (endPosition - 1.0e-6), 0.0, (double) numSamples);

    int releaseFrom = numSamples;

    if (releasing)
    {
        releaseFrom = std::clamp (pendingReleaseOffset, 0, numSamples);
        pendingReleaseOffset = std::max (0, pendingReleaseOffset - numSamples);
    }

    for (size_t i = 0; i < sampleLayers.size(); ++i)
        sampleLayers[i].beginBlock (sources[i]);

    const double bodySamples = lengthQn / timing.qnPerSample;      // at the current tempo

    bool finished = false;
    int n = first;

    while (n < last && ! finished)
    {
        // Control points sit on a fixed grid counted from the voice start, so
        // the result does not depend on how the host slices its buffers.
        const int untilControl = controlInterval - (int) (age % (std::uint64_t) controlInterval);
        const int chunk = std::min (untilControl, last - n);

        float chunkLeft[SynthLayer::maxChunk] = {};
        float chunkRight[SynthLayer::maxChunk] = {};

        // Only update on the grid: a chunk cut short by a buffer boundary
        // carries on with the ramps it already has.
        if (untilControl == controlInterval)
        {
            phase = (timing.ppqAt (n) - startPpq) / lengthQn;

            for (size_t i = 0; i < synthLayers.size(); ++i)
                synthLayers[i].control (patch.synth[i], phase, controlInterval);

            for (size_t i = 0; i < sampleLayers.size(); ++i)
                sampleLayers[i].control (patch.samples[i], sources[i], phase, bodySamples, controlInterval);
        }

        for (auto& layer : synthLayers)
            layer.render (chunkLeft, chunkRight, chunk);

        // A layer that plays on after the body is kept apart: the body's end
        // fade is not for it.
        float laterLeft[SynthLayer::maxChunk] = {};
        float laterRight[SynthLayer::maxChunk] = {};
        bool anyLater = false;

        for (auto& layer : sampleLayers)
        {
            if (layer.continuesAfterBody())
            {
                layer.render (laterLeft, laterRight, chunk);
                anyLater = true;
            }
            else
            {
                layer.render (chunkLeft, chunkRight, chunk);
            }
        }

        for (int i = 0; i < chunk; ++i)
        {
            const int position = n + i;
            float envelope = (float) std::min (1.0, (endPosition - position) / endFadeSamples);
            float laterGain = 1.0f;

            if (position >= releaseFrom)
            {
                releaseGain -= releaseStep;

                if (releaseGain <= 0.0f)
                {
                    finished = true;
                    break;
                }

                envelope *= releaseGain;
                laterGain = releaseGain;
            }

            left[position] += gain * envelope * chunkLeft[i];
            right[position] += gain * envelope * chunkRight[i];

            if (anyLater)
            {
                // Strict keeps the master open for it, through the Body End.
                bodyGate[position] = std::max (bodyGate[position], std::max (envelope, laterGain));
                left[position] += gain * laterGain * laterLeft[i];
                right[position] += gain * laterGain * laterRight[i];
            }
            else
            {
                bodyGate[position] = std::max (bodyGate[position], envelope);
            }
        }

        n += chunk;
        age += (std::uint64_t) chunk;
    }

    if (state == State::body && ! finished && last < numSamples)
    {
        // The body is over. Anything still sounding was faded out with it,
        // except what an anchored one-shot plays after its anchor.
        bool continuing = false;

        for (auto& layer : sampleLayers)
        {
            if (layer.continuesAfterBody())
                continuing = true;
            else
                layer.stop();
        }

        if (continuing)
            state = State::after;
    }

    if (state == State::after)
        finished = finished || ! renderAfterBody (left, right, bodyGate, n, numSamples, releaseFrom, timing, patch, sources, bodySamples);

    if (finished || (state == State::body && last < numSamples))
        kill();
    else
        phase = (timing.ppqAt (numSamples) - startPpq) / lengthQn;
}

bool FxVoice::renderAfterBody (float* left, float* right, float* bodyGate, int n, int numSamples, int releaseFrom,
                               const BlockTiming& timing, const Patch& patch, const SampleSources& sources,
                               double bodySamples) noexcept
{
    while (n < numSamples)
    {
        const int untilControl = controlInterval - (int) (age % (std::uint64_t) controlInterval);
        const int chunk = std::min (untilControl, numSamples - n);

        if (untilControl == controlInterval)
        {
            phase = (timing.ppqAt (n) - startPpq) / lengthQn;

            for (size_t i = 0; i < sampleLayers.size(); ++i)
                sampleLayers[i].control (patch.samples[i], sources[i], phase, bodySamples, controlInterval);
        }

        float laterLeft[SynthLayer::maxChunk] = {};
        float laterRight[SynthLayer::maxChunk] = {};
        double remaining = 0.0;         // until the last layer has played everything it has

        for (auto& layer : sampleLayers)
        {
            if (layer.isSounding())
            {
                remaining = std::max (remaining, layer.getRemainingSamples());
                layer.render (laterLeft, laterRight, chunk);
            }
        }

        if (remaining <= 0.0)
            return false;

        for (int i = 0; i < chunk; ++i)
        {
            const int position = n + i;

            // Strict: the master closes on the last few milliseconds, as it does at a Body End.
            float envelope = (float) std::clamp ((remaining - i) / endFadeSamples, 0.0, 1.0);
            float laterGain = 1.0f;

            if (position >= releaseFrom)
            {
                releaseGain -= releaseStep;

                if (releaseGain <= 0.0f)
                    return false;

                envelope *= releaseGain;
                laterGain = releaseGain;
            }

            bodyGate[position] = std::max (bodyGate[position], envelope);
            left[position] += gain * laterGain * laterLeft[i];
            right[position] += gain * laterGain * laterRight[i];
        }

        n += chunk;
        age += (std::uint64_t) chunk;
    }

    return true;
}

} // namespace fxtend
