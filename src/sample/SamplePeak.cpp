#include "SamplePeak.h"

#include <algorithm>
#include <cmath>

namespace fxtend
{

std::optional<double> findSamplePeak (const juce::AudioBuffer<float>& audio, double sampleRate,
                                      double trimStart, double trimEnd, double windowSeconds)
{
    const int frames = audio.getNumSamples();
    const int channels = audio.getNumChannels();

    if (frames <= 0 || channels <= 0 || ! (sampleRate > 0.0))
        return std::nullopt;

    const double lower = std::clamp (std::min (trimStart, trimEnd), 0.0, 1.0);
    const double upper = std::clamp (std::max (trimStart, trimEnd), 0.0, 1.0);
    const int from = std::clamp ((int) std::ceil (lower * frames), 0, frames);
    const int to = std::clamp ((int) std::floor (upper * frames), from, frames);

    if (to - from < 1)
        return std::nullopt;

    const auto energyAt = [&audio, channels] (int frame)
    {
        double sum = 0.0;

        for (int c = 0; c < channels; ++c)
        {
            const double value = audio.getSample (c, frame);
            sum += std::isfinite (value) ? value * value : 0.0;
        }

        return sum;
    };

    // The window with the most energy, slid one frame at a time (a running sum).
    const int window = std::clamp ((int) std::lround (windowSeconds * sampleRate), 1, to - from);
    double energy = 0.0;

    for (int n = from; n < from + window; ++n)
        energy += energyAt (n);

    double bestEnergy = energy;
    int bestStart = from;

    for (int start = from + 1; start + window <= to; ++start)
    {
        energy += energyAt (start + window - 1) - energyAt (start - 1);

        if (energy > bestEnergy)
        {
            bestEnergy = energy;
            bestStart = start;
        }
    }

    // A running sum can drift by rounding: what decides "silence" is measured afresh.
    double windowEnergy = 0.0;
    int loudest = bestStart;
    double loudestEnergy = -1.0;

    for (int n = bestStart; n < bestStart + window; ++n)
    {
        const double e = energyAt (n);
        windowEnergy += e;

        if (e > loudestEnergy)
        {
            loudestEnergy = e;
            loudest = n;
        }
    }

    if (windowEnergy < 1.0e-12 * window)        // below -120 dB: nothing to find
        return std::nullopt;

    // That frame itself, unless it is the trim's first: the Anchor counts only
    // strictly inside the trim, so there it moves half a frame in.
    const double position = (double) loudest / frames;
    return position > lower ? std::min (position, upper) : std::min ((loudest + 0.5) / frames, upper);
}

} // namespace fxtend
