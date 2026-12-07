#include "sample/SamplePeak.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace fxtend;

namespace
{
    /** A reverse-cymbal-like shape: rising noise-free tone to a peak at `peakFrame`, then a decay. */
    juce::AudioBuffer<float> makeSwell (int frames, int peakFrame, double sampleRate = 48000.0)
    {
        juce::AudioBuffer<float> audio (2, frames);

        for (int n = 0; n < frames; ++n)
        {
            const double level = n <= peakFrame ? std::pow ((double) n / peakFrame, 3.0)
                                                : std::exp (-(double) (n - peakFrame) / (0.2 * sampleRate));
            const auto value = (float) (0.8 * level * std::sin (6.283185307179586 * 300.0 * n / sampleRate));
            audio.setSample (0, n, value);
            audio.setSample (1, n, value * 0.9f);
        }

        return audio;
    }
}

TEST_CASE ("Peak: the loudest moment of the trim, as a position in the whole file", "[sample][anchor][peak]")
{
    const int frames = 96000;
    const auto audio = makeSwell (frames, 60000);

    SECTION ("A swell into a decay: the peak, within a cycle of the tone")
    {
        const auto peak = findSamplePeak (audio, 48000.0, 0.0, 1.0);
        REQUIRE (peak.has_value());
        REQUIRE (*peak * frames == Catch::Approx (60000.0).margin (160.0));          // 300 Hz: 160 frames a cycle
        REQUIRE (*peak > 0.0);
        REQUIRE (*peak < 1.0);
    }

    SECTION ("Only inside the trim")
    {
        const auto before = findSamplePeak (audio, 48000.0, 0.0, 0.5);           // the swell's own top: its end
        REQUIRE (before.has_value());
        REQUIRE (*before <= 0.5);
        REQUIRE (*before * frames > 48000 - 500);

        const auto after = findSamplePeak (audio, 48000.0, 0.7, 1.0);            // the decay's start
        REQUIRE (after.has_value());
        REQUIRE (*after > 0.7);
        REQUIRE (*after * frames < 0.7 * frames + 500);
    }

    SECTION ("Strictly inside, so that it counts as an anchor even on the trim's first frame")
    {
        juce::AudioBuffer<float> decay (2, 4800);

        for (int n = 0; n < 4800; ++n)
        {
            decay.setSample (0, n, (float) std::exp (-n / 400.0));
            decay.setSample (1, n, 0.0f);
        }

        const auto peak = findSamplePeak (decay, 48000.0, 0.0, 1.0);
        REQUIRE (peak.has_value());
        REQUIRE (*peak > 0.0);
        REQUIRE (*peak * 4800 < 1.0);
    }

    SECTION ("A single loud click does not beat a real peak")
    {
        auto clicked = audio;
        clicked.setSample (0, 10000, 1.0f);
        const auto peak = findSamplePeak (clicked, 48000.0, 0.0, 1.0);
        REQUIRE (peak.has_value());
        REQUIRE (*peak * frames == Catch::Approx (60000.0).margin (160.0));
    }

    SECTION ("Trim ends in either order")
    {
        REQUIRE (findSamplePeak (audio, 48000.0, 1.0, 0.0) == findSamplePeak (audio, 48000.0, 0.0, 1.0));
    }

    SECTION ("Nothing to find: silence, an empty trim, no audio")
    {
        juce::AudioBuffer<float> silence (2, 48000);
        silence.clear();
        REQUIRE_FALSE (findSamplePeak (silence, 48000.0, 0.0, 1.0).has_value());
        REQUIRE_FALSE (findSamplePeak (audio, 48000.0, 0.5, 0.5).has_value());
        REQUIRE_FALSE (findSamplePeak (juce::AudioBuffer<float> (), 48000.0, 0.0, 1.0).has_value());
        REQUIRE_FALSE (findSamplePeak (audio, 0.0, 0.0, 1.0).has_value());
    }

    SECTION ("A NaN in the file is not a peak")
    {
        auto broken = audio;
        broken.setSample (0, 20000, std::nanf (""));
        const auto peak = findSamplePeak (broken, 48000.0, 0.0, 1.0);
        REQUIRE (peak.has_value());
        REQUIRE (*peak * frames == Catch::Approx (60000.0).margin (160.0));
    }
}
