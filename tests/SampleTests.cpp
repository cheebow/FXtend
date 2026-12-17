#include "TestHost.h"
#include "dsp/TimeStretchProcessor.h"
#include "engine/FxTemplates.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace fxtend;
using fxtest::HostSim;

namespace
{
    constexpr long long oneBar = 90000;     // 1 bar at 128 BPM, 48 kHz = 1.875 s

    /** A patch that plays only sample slot 1, with no fades getting in the way of measurements. */
    Patch samplePatch (SampleMode mode)
    {
        Patch patch;
        patch.samples[0].enabled = 1.0f;
        patch.samples[0].mode = (float) (int) mode;
        patch.samples[0].levelDb = 0.0f;
        patch.samples[0].fadeInMs = 0.0f;
        patch.samples[0].fadeOutMs = 0.0f;
        patch.master.limiter = 0.0f;
        return patch;
    }

    struct Rendered
    {
        std::vector<std::vector<float>> audio;
        long long last = -1;
    };

    Rendered render (const Patch& patch, const SampleData::Ptr& sample, double bars = 1.0, long long totalSamples = 3 * 48000,
                     const SampleData::Ptr& stretched = {}, HostSim host = {})
    {
        host.events = { { 0, true, 60, 127 } };
        host.sources[0] = { sample.get(), stretched.get() };

        FxEngine engine;
        EngineSettings settings;
        settings.lengthValue = bars;
        engine.setSettings (settings);
        engine.setPatch (patch);
        engine.prepare (host.sampleRate, host.blockSize);

        Rendered result;
        result.audio = host.render (engine, totalSamples);
        result.last = fxtest::lastAudible (result.audio, 1.0e-5f);
        return result;
    }
}

TEST_CASE ("Resample: the sample is sped up or slowed down to fill the body exactly", "[sample]")
{
    // 3 s of 440 Hz squeezed into 1.875 s must sound at 440 * 3 / 1.875 = 704 Hz.
    const auto sample = fxtest::makeSineSample (3.0, 440.0);
    const auto result = render (samplePatch (SampleMode::resample), sample);

    REQUIRE (result.last < oneBar);
    REQUIRE (result.last > oneBar - 480);
    REQUIRE (fxtest::estimateFrequency (result.audio[0], 10000, 80000, 48000.0) == Catch::Approx (704.0).epsilon (0.002));
    REQUIRE (fxtest::peakBetween (result.audio, 20000, 70000) == Catch::Approx (0.5f).epsilon (0.02));
}

TEST_CASE ("One-shot: original speed and pitch whatever the file's sample rate; never stretched", "[sample]")
{
    for (const double fileRate : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("file sample rate " << fileRate);
        const auto sample = fxtest::makeSineSample (0.5, 440.0, fileRate);
        const auto result = render (samplePatch (SampleMode::oneShot), sample);

        // Half a second long, although the body lasts 1.875 s.
        REQUIRE (result.last > 24000 - 200);
        REQUIRE (result.last < 24000 + 50);
        REQUIRE (fxtest::estimateFrequency (result.audio[0], 2000, 22000, 48000.0) == Catch::Approx (440.0).epsilon (0.002));
    }

    SECTION ("A longer sample is cut at the Body End")
    {
        const auto sample = fxtest::makeSineSample (4.0, 440.0);
        const auto result = render (samplePatch (SampleMode::oneShot), sample);
        REQUIRE (result.last < oneBar);
        REQUIRE (result.last > oneBar - 480);
    }

    SECTION ("Pitch transposes a one-shot")
    {
        Patch patch = samplePatch (SampleMode::oneShot);
        patch.samples[0].pitch = 12.0f;
        const auto sample = fxtest::makeSineSample (1.0, 440.0);
        const auto result = render (patch, sample);
        REQUIRE (fxtest::estimateFrequency (result.audio[0], 2000, 20000, 48000.0) == Catch::Approx (880.0).epsilon (0.002));
        REQUIRE (result.last < 24000 + 50);     // twice as fast, so half as long
    }
}

TEST_CASE ("Loop: a short sample repeats smoothly until the Body End", "[sample]")
{
    const auto sample = fxtest::makeSineSample (0.2, 441.0);       // whole number of cycles
    const auto result = render (samplePatch (SampleMode::loop), sample);

    REQUIRE (result.last < oneBar);
    REQUIRE (result.last > oneBar - 480);

    // Sounding the whole way through, at the original pitch...
    for (long long from = 0; from < oneBar - 4800; from += 4800)
        REQUIRE (fxtest::peakBetween (result.audio, from, from + 4800) > 0.3f);

    REQUIRE (fxtest::estimateFrequency (result.audio[0], 1000, 80000, 48000.0) == Catch::Approx (441.0).epsilon (0.01));

    // ...and without clicks at the loop joins: a 441 Hz sine at 0.5 never moves more than ~0.03 per sample.
    float largestStep = 0.0f;

    for (long long n = 1; n < oneBar - 480; ++n)
        largestStep = std::max (largestStep, std::abs (result.audio[0][(size_t) n] - result.audio[0][(size_t) n - 1]));

    REQUIRE (largestStep < 0.06f);
}

TEST_CASE ("Trim and Reverse select which part of the file plays, and in which direction", "[sample]")
{
    // Level rises from silent to full over the file.
    const auto sample = fxtest::makeSineSample (2.0, 440.0, 44100.0, 0.0f, 1.0f);

    SECTION ("Forwards it gets louder, reversed it gets quieter")
    {
        const auto forwards = render (samplePatch (SampleMode::resample), sample);
        REQUIRE (fxtest::peakBetween (forwards.audio, 80000, 89000) > 3.0f * fxtest::peakBetween (forwards.audio, 2000, 12000));

        Patch patch = samplePatch (SampleMode::resample);
        patch.samples[0].reverse = 1.0f;
        const auto backwards = render (patch, sample);
        REQUIRE (fxtest::peakBetween (backwards.audio, 2000, 12000) > 3.0f * fxtest::peakBetween (backwards.audio, 80000, 89000));
    }

    SECTION ("Trimming to the second half plays only the loud half")
    {
        Patch patch = samplePatch (SampleMode::resample);
        patch.samples[0].trimStart = 0.5f;
        const auto result = render (patch, sample);

        REQUIRE (fxtest::peakBetween (result.audio, 0, 4800) > 0.45f);
        REQUIRE (fxtest::peakBetween (result.audio, 85000, 89900) > 0.9f);
        REQUIRE (result.last < oneBar);

        // Half the material over the same time: half the speed, half the pitch change.
        REQUIRE (fxtest::estimateFrequency (result.audio[0], 10000, 80000, 48000.0) == Catch::Approx (440.0 * 1.0 / 1.875).epsilon (0.003));
    }
}

TEST_CASE ("Stretch: reads the prepared audio in step with the FX; falls back to the raw file meanwhile", "[sample]")
{
    const auto raw = fxtest::makeSineSample (3.0, 440.0);

    // Stand-in for a time-stretched render: the same pitch, already 1.875 s long.
    const auto stretched = fxtest::makeSineSample (1.875, 440.0);

    const auto prepared = render (samplePatch (SampleMode::stretch), raw, 1.0, 3 * 48000, stretched);
    REQUIRE (prepared.last < oneBar);
    REQUIRE (prepared.last > oneBar - 480);
    REQUIRE (fxtest::estimateFrequency (prepared.audio[0], 10000, 80000, 48000.0) == Catch::Approx (440.0).epsilon (0.002));

    // Not ready yet: still the right length, with the pitch following the speed for now.
    const auto fallback = render (samplePatch (SampleMode::stretch), raw);
    REQUIRE (fallback.last < oneBar);
    REQUIRE (fallback.last > oneBar - 480);
    REQUIRE (fxtest::estimateFrequency (fallback.audio[0], 10000, 80000, 48000.0) == Catch::Approx (704.0).epsilon (0.002));
}

TEST_CASE ("Phase-locked sample layers end on the bar line even when the tempo changes", "[sample]")
{
    HostSim host;
    host.blockSize = 256;
    host.bpmAt = [] (long long position) { return position < 256 * 150 ? 128.0 : 90.0; };

    const auto sample = fxtest::makeSineSample (3.0, 440.0);
    const auto stretched = fxtest::makeSineSample (1.875, 440.0);
    const auto result = render (samplePatch (SampleMode::stretch), sample, 1.0, 4 * 48000, stretched, host);

    const double qnBefore = 256.0 * 150 * 128.0 / (60.0 * 48000.0);
    const auto expectedEnd = (long long) std::ceil (256.0 * 150 + (4.0 - qnBefore) * 60.0 * 48000.0 / 90.0);

    REQUIRE (result.last < expectedEnd);
    REQUIRE (result.last > expectedEnd - 480);

    // The whole file was played: its last cycles are heard just before the end, not cut off or run out early.
    REQUIRE (fxtest::peakBetween (result.audio, expectedEnd - 4800, expectedEnd - 480) > 0.4f);
}

TEST_CASE ("One-shot, Align End: the sample keeps its own speed and its last frame lands on the layer's end", "[sample]")
{
    const auto endAligned = []
    {
        Patch patch = samplePatch (SampleMode::oneShot);
        patch.samples[0].align = 1.0f;
        return patch;
    };

    SECTION ("A short sample waits, then finishes on the bar line")
    {
        const auto sample = fxtest::makeSineSample (0.5, 440.0);        // 24000 samples at 48 kHz
        const auto result = render (endAligned(), sample);
        const auto first = fxtest::firstAudible (result.audio, 1.0e-5f);

        REQUIRE (fxtest::peakBetween (result.audio, 0, oneBar - 24000 - 2) == 0.0f);
        REQUIRE (first >= oneBar - 24000 - 2);
        REQUIRE (first < oneBar - 24000 + 50);
        REQUIRE (result.last < oneBar);
        REQUIRE (result.last > oneBar - 50);
        REQUIRE (fxtest::estimateFrequency (result.audio[0], first + 2000, oneBar - 2000, 48000.0) == Catch::Approx (440.0).epsilon (0.002));
    }

    SECTION ("Reversed, a decaying sample swells into the bar line")
    {
        Patch patch = endAligned();
        patch.samples[0].reverse = 1.0f;
        const auto sample = fxtest::makeSineSample (0.5, 440.0, 44100.0, 0.5f, 0.0f);
        const auto result = render (patch, sample);

        REQUIRE (result.last < oneBar);
        REQUIRE (result.last > oneBar - 50);
        REQUIRE (fxtest::peakBetween (result.audio, oneBar - 480, oneBar) > 0.45f);
        REQUIRE (fxtest::peakBetween (result.audio, oneBar - 24000, oneBar - 23000) < 0.05f);
    }

    SECTION ("Pitch changes the speed, and the end still lands")
    {
        Patch patch = endAligned();
        patch.samples[0].pitch = 12.0f;
        const auto sample = fxtest::makeSineSample (0.5, 440.0);
        const auto result = render (patch, sample);
        const auto first = fxtest::firstAudible (result.audio, 1.0e-5f);

        REQUIRE (first >= oneBar - 12000 - 2);
        REQUIRE (first < oneBar - 12000 + 50);
        REQUIRE (result.last > oneBar - 50);
        REQUIRE (result.last < oneBar);
        REQUIRE (fxtest::estimateFrequency (result.audio[0], first + 1000, oneBar - 1000, 48000.0) == Catch::Approx (880.0).epsilon (0.002));
    }

    SECTION ("The layer's End is the target, not the Body End")
    {
        Patch patch = endAligned();
        patch.samples[0].end = 0.5f;
        const auto result = render (patch, fxtest::makeSineSample (0.25, 440.0));

        REQUIRE (result.last < oneBar / 2);
        REQUIRE (result.last > oneBar / 2 - 50);
        REQUIRE (fxtest::firstAudible (result.audio, 1.0e-5f) < oneBar / 2 - 12000 + 50);
    }

    SECTION ("A sample longer than the layer loses its start, not its end")
    {
        // 4 s rising from silence: 2.125 s of it is cut, so it starts at 2.125 / 4 of full level.
        const auto sample = fxtest::makeSineSample (4.0, 440.0, 44100.0, 0.0f, 0.5f);
        const auto result = render (endAligned(), sample);

        REQUIRE (fxtest::peakBetween (result.audio, 0, 480) == Catch::Approx (0.5 * 2.125 / 4.0).epsilon (0.05));
        REQUIRE (result.last < oneBar);
        REQUIRE (result.last > oneBar - 50);
        REQUIRE (fxtest::peakBetween (result.audio, oneBar - 480, oneBar) > 0.48f);
    }

    SECTION ("Fade In starts where the audio starts")
    {
        Patch patch = endAligned();
        patch.samples[0].fadeInMs = 100.0f;                             // 4800 samples
        const auto result = render (patch, fxtest::makeSineSample (0.5, 440.0));
        const long long onset = oneBar - 24000;

        REQUIRE (fxtest::peakBetween (result.audio, onset, onset + 480) < 0.1f);
        REQUIRE (fxtest::peakBetween (result.audio, onset + 2000, onset + 2600) > 0.15f);
        REQUIRE (fxtest::peakBetween (result.audio, onset + 9600, onset + 12000) > 0.45f);
    }
}

TEST_CASE ("Align End follows a tempo change during the sample and still ends on the bar line", "[sample]")
{
    HostSim host;
    host.blockSize = 256;
    const long long change = 256 * 300;                                 // 1.6 s in, while the sample plays
    host.bpmAt = [change] (long long position) { return position < change ? 128.0 : 90.0; };

    Patch patch = samplePatch (SampleMode::oneShot);
    patch.samples[0].align = 1.0f;

    const auto sample = fxtest::makeSineSample (1.0, 440.0, 48000.0);
    const auto result = render (patch, sample, 1.0, 4 * 48000, {}, host);

    const double qnBefore = (double) change * 128.0 / (60.0 * 48000.0);
    const auto expectedEnd = (long long) std::ceil ((double) change + (4.0 - qnBefore) * 60.0 * 48000.0 / 90.0);

    REQUIRE (result.last < expectedEnd);
    REQUIRE (result.last > expectedEnd - 50);

    // Started at its own speed, as planned for 128 BPM...
    REQUIRE (fxtest::firstAudible (result.audio, 1.0e-5f) < oneBar - 48000 + 50);
    REQUIRE (fxtest::estimateFrequency (result.audio[0], oneBar - 46000, change - 500, 48000.0) == Catch::Approx (440.0).epsilon (0.002));

    // ...then slowed down smoothly for the rest: no jump, no click.
    float largestStep = 0.0f;

    for (long long n = oneBar - 47000; n < expectedEnd - 50; ++n)
        largestStep = std::max (largestStep, std::abs (result.audio[0][(size_t) n] - result.audio[0][(size_t) n - 1]));

    REQUIRE (largestStep < 0.06f);
}

namespace
{
    /** Where the body of a note at sample 0 ends (lengthQn quarter notes), for a
        host that keeps each block's tempo for the whole block, as HostSim does. */
    long long bodyEnd (const HostSim& host, double lengthQn)
    {
        double ppq = 0.0;

        for (long long position = 0;; position += host.blockSize)
        {
            const double perSample = host.bpmAt (position) / (60.0 * host.sampleRate);

            if (ppq + host.blockSize * perSample >= lengthQn)
                return position + (long long) std::ceil ((lengthQn - ppq) / perSample);

            ppq += host.blockSize * perSample;
        }
    }

    bool allFinite (const std::vector<std::vector<float>>& audio)
    {
        for (const auto& channel : audio)
            for (const float value : channel)
                if (! std::isfinite (value))
                    return false;

        return true;
    }

    struct AlignRun
    {
        std::vector<std::vector<float>> audio;
        long long first = -1, last = -1;
        float largestStep = 0.0f;
    };

    /** Plays one note of an End-aligned one-shot; `change`, if given, is called
        before every block and may hand the engine a new patch. */
    AlignRun renderAligned (Patch patch, const SampleData::Ptr& sample, HostSim host, long long total,
                            const std::function<void (long long, FxEngine&)>& change = {})
    {
        patch.samples[0].align = 1.0f;
        host.events = { { 0, true, 60, 127 } };
        host.sources[0] = { sample.get(), nullptr };

        FxEngine engine;
        EngineSettings settings;
        settings.lengthValue = 1.0;
        engine.setSettings (settings);
        engine.setPatch (patch);
        engine.prepare (host.sampleRate, host.blockSize);

        if (change)
            host.beforeBlock = [&engine, &change] (long long position, HostSim&, double&) { change (position, engine); };

        AlignRun run;
        run.audio = host.render (engine, total);
        run.first = fxtest::firstAudible (run.audio, 1.0e-5f);
        run.last = fxtest::lastAudible (run.audio, 1.0e-5f);

        for (long long n = std::max (1LL, run.first + 1); run.first >= 0 && n < run.last; ++n)
            run.largestStep = std::max (run.largestStep, std::abs (run.audio[0][(size_t) n] - run.audio[0][(size_t) n - 1]));

        return run;
    }
}

TEST_CASE ("Align End lands on the bar line at every sample rate and block size", "[sample]")
{
    for (const double hostRate : { 44100.0, 48000.0, 96000.0 })
    {
        for (const double fileRate : { 44100.0, 96000.0 })
        {
            const auto sample = fxtest::makeSineSample (0.5, 440.0, fileRate);

            for (const int blockSize : { 1, 37, 512, 4096 })
            {
                INFO ("host " << hostRate << " Hz, file " << fileRate << " Hz, blocks of " << blockSize);
                HostSim host;
                host.sampleRate = hostRate;
                host.blockSize = blockSize;

                const auto end = bodyEnd (host, 4.0);
                const auto run = renderAligned (samplePatch (SampleMode::oneShot), sample, host, end + (long long) hostRate / 4);
                const auto length = (long long) std::llround (0.5 * hostRate);

                REQUIRE (allFinite (run.audio));
                REQUIRE (run.last < end);
                REQUIRE (run.last > end - 50);
                REQUIRE (run.first >= end - length - 2);
                REQUIRE (run.first < end - length + 50);
                REQUIRE (fxtest::estimateFrequency (run.audio[0], run.first + 1000, run.last - 1000, hostRate) == Catch::Approx (440.0).epsilon (0.002));
            }
        }
    }
}

TEST_CASE ("Align End follows the tempo up and down, while waiting and while sounding", "[sample]")
{
    const auto sample = fxtest::makeSineSample (1.0, 440.0, 48000.0);

    struct Change { const char* what; double before, after; long long at; };
    const Change changes[] =
    {
        { "faster while sounding",  128.0, 160.0, 256 * 250 },
        { "slower while sounding",  128.0,  90.0, 256 * 250 },
        { "faster before it sounds", 100.0, 140.0, 256 * 40 },
        { "slower before it sounds", 140.0,  80.0, 256 * 40 },
    };

    for (const auto& change : changes)
    {
        INFO (change.what);
        HostSim host;
        host.blockSize = 256;
        host.bpmAt = [change] (long long position) { return position < change.at ? change.before : change.after; };

        const auto end = bodyEnd (host, 4.0);
        const auto run = renderAligned (samplePatch (SampleMode::oneShot), sample, host, end + 24000);

        REQUIRE (allFinite (run.audio));
        REQUIRE (run.last < end);
        REQUIRE (run.last > end - 50);
        REQUIRE (run.largestStep < 0.06f);        // the speed changes smoothly: no jump in the waveform
    }

    SECTION ("A tempo that keeps changing (an automated ramp)")
    {
        HostSim host;
        host.blockSize = 128;
        host.bpmAt = [] (long long position) { return 100.0 + 60.0 * std::min (1.0, (double) position / 120000.0); };

        const auto end = bodyEnd (host, 4.0);
        const auto run = renderAligned (samplePatch (SampleMode::oneShot), sample, host, end + 24000);

        REQUIRE (allFinite (run.audio));
        REQUIRE (run.last < end);
        REQUIRE (run.last > end - 50);
        REQUIRE (run.largestStep < 0.06f);
    }
}

TEST_CASE ("Align End: changing Trim or Pitch while it plays keeps the end, and nothing goes out of range", "[sample]")
{
    const auto sample = fxtest::makeSineSample (1.0, 440.0, 48000.0);
    HostSim host;
    host.blockSize = 256;
    const auto end = bodyEnd (host, 4.0);

    struct Edit { const char* what; float trimStart, trimEnd, pitch; long long at; };
    const Edit edits[] =
    {
        { "Trim Start later while sounding",  0.4f, 1.0f, 0.0f, oneBar - 30000 },
        { "Trim End earlier while sounding",  0.0f, 0.5f, 0.0f, oneBar - 30000 },
        { "Trim to almost nothing",           0.5f, 0.5f, 0.0f, oneBar - 30000 },
        { "Trim changed before it sounds",    0.2f, 0.9f, 0.0f, 4096 },
        { "Pitch up while sounding",          0.0f, 1.0f, 12.0f, oneBar - 30000 },
        { "Pitch down before it sounds",      0.0f, 1.0f, -24.0f, 4096 },
    };

    for (const auto& edit : edits)
    {
        INFO (edit.what);
        Patch edited = samplePatch (SampleMode::oneShot);
        edited.samples[0].align = 1.0f;
        edited.samples[0].trimStart = edit.trimStart;
        edited.samples[0].trimEnd = edit.trimEnd;
        edited.samples[0].pitch = edit.pitch;

        const auto run = renderAligned (samplePatch (SampleMode::oneShot), sample, host, end + 24000,
                                        [&] (long long position, FxEngine& engine)
                                        {
                                            if (position == edit.at)
                                                engine.setPatch (edited);
                                        });

        REQUIRE (allFinite (run.audio));
        REQUIRE (run.last < end);

        if (edit.trimStart < edit.trimEnd)
            REQUIRE (run.last > end - 50);
    }
}

TEST_CASE ("Align End with extreme settings stays finite and silent where it should", "[sample]")
{
    HostSim host;
    host.blockSize = 512;
    const auto end = bodyEnd (host, 4.0);

    SECTION ("A layer squeezed into the last moment of the body")
    {
        Patch patch = samplePatch (SampleMode::oneShot);
        patch.samples[0].start = 0.9999f;
        const auto run = renderAligned (patch, fxtest::makeSineSample (2.0, 440.0), host, end + 4800);
        REQUIRE (allFinite (run.audio));
        REQUIRE (run.last < end);
    }

    SECTION ("Pitch at both ends of its range")
    {
        for (const float pitch : { -24.0f, 24.0f })
        {
            Patch patch = samplePatch (SampleMode::oneShot);
            patch.samples[0].pitch = pitch;
            const auto run = renderAligned (patch, fxtest::makeSineSample (0.5, 440.0), host, end + 4800);
            REQUIRE (allFinite (run.audio));
            REQUIRE (run.last < end);
            REQUIRE (run.last > end - 50);
        }
    }

    SECTION ("A sample too short to play is silent")
    {
        const auto run = renderAligned (samplePatch (SampleMode::oneShot), fxtest::makeSineSample (10.0 / 44100.0, 440.0), host, end + 4800);
        REQUIRE (run.last == -1);
    }

    SECTION ("A trim of zero length plays its few frames, at the end")
    {
        Patch patch = samplePatch (SampleMode::oneShot);
        patch.samples[0].trimStart = patch.samples[0].trimEnd = 0.5f;
        const auto run = renderAligned (patch, fxtest::makeSineSample (0.5, 440.0), host, end + 4800);
        REQUIRE (allFinite (run.audio));
        REQUIRE (run.first >= end - 100);
        REQUIRE (run.last < end);
    }
}

TEST_CASE ("Align only changes One-shot", "[sample]")
{
    const auto sample = fxtest::makeSineSample (0.5, 440.0);

    for (const auto mode : { SampleMode::stretch, SampleMode::resample, SampleMode::loop })
    {
        INFO ("mode " << (int) mode);
        Patch start = samplePatch (mode);
        Patch end = start;
        end.samples[0].align = 1.0f;

        REQUIRE (render (start, sample).audio == render (end, sample).audio);
    }
}

TEST_CASE ("Layer fades and the layer's part of the body apply to samples", "[sample]")
{
    const auto sample = fxtest::makeSineSample (3.0, 440.0);

    Patch patch = samplePatch (SampleMode::resample);
    patch.samples[0].start = 0.5f;
    patch.samples[0].fadeInMs = 100.0f;
    patch.samples[0].fadeOutMs = 100.0f;

    const auto result = render (patch, sample);
    const long long half = oneBar / 2;

    REQUIRE (fxtest::peakBetween (result.audio, 0, half - 32) == 0.0f);
    REQUIRE (fxtest::peakBetween (result.audio, half, half + 480) < 0.1f);                 // fading in
    REQUIRE (fxtest::peakBetween (result.audio, half + 9600, half + 19200) > 0.45f);       // full level
    REQUIRE (fxtest::peakBetween (result.audio, oneBar - 480, oneBar) < 0.1f);             // fading out
}

TEST_CASE ("A missing sample is silent but everything else keeps playing", "[sample]")
{
    Patch patch = fxtest::steadyNoisePatch();
    patch.samples[0].enabled = 1.0f;

    const auto result = render (patch, {});
    REQUIRE (fxtest::peakBetween (result.audio, 1000, 80000) > 0.1f);
    REQUIRE (result.last < oneBar);

    const auto silent = render (samplePatch (SampleMode::stretch), {});
    REQUIRE (silent.last == -1);
}

TEST_CASE ("Replacing or removing a sample while it plays is safe", "[sample]")
{
    const auto first = fxtest::makeSineSample (3.0, 440.0);
    const auto second = fxtest::makeSineSample (1.0, 880.0);

    HostSim host;
    host.beforeBlock = [&] (long long position, HostSim& h, double&)
    {
        if (position == 512 * 40)
            h.sources[0] = { second.get(), nullptr };       // swapped for another file

        if (position == 512 * 100)
            h.sources[0] = {};                              // taken away
    };

    const auto result = render (samplePatch (SampleMode::resample), first, 1.0, 3 * 48000, {}, host);

    REQUIRE (fxtest::peakBetween (result.audio, 5000, 15000) > 0.4f);
    REQUIRE (fxtest::peakBetween (result.audio, 512 * 45, 512 * 95) > 0.4f);

    // 1 s of 880 Hz over 1.875 s.
    REQUIRE (fxtest::estimateFrequency (result.audio[0], 512 * 45, 512 * 95, 48000.0) == Catch::Approx (880.0 / 1.875).epsilon (0.01));
    REQUIRE (result.last < 512 * 101);
}

TEST_CASE ("A block without access to the sample audio is a gap, not the end of the layer", "[sample]")
{
    // A block may come without the sample audio (the engine's contract allows
    // it; the plugin itself always hands over the newest audio since
    // SampleHandoff). The layer must carry on afterwards.
    const auto sample = fxtest::makeSineSample (3.0, 440.0);
    const auto* audio = sample.get();

    for (const auto mode : { SampleMode::resample, SampleMode::loop, SampleMode::oneShot })
    {
        INFO ("mode " << (int) mode);

        HostSim host;
        host.beforeBlock = [audio] (long long position, HostSim& sim, double&)
        {
            const bool unavailable = position >= 59 * 512 && position < 60 * 512;
            sim.sources[0].raw = unavailable ? nullptr : audio;
        };

        const auto result = render (samplePatch (mode), sample, 1.0, 3 * 48000, {}, host);

        REQUIRE (fxtest::peakBetween (result.audio, 59 * 512 + 16, 60 * 512 - 16) == 0.0f);
        REQUIRE (fxtest::peakBetween (result.audio, 62 * 512, 80000) == Catch::Approx (0.5f).epsilon (0.05));
        REQUIRE (result.last < oneBar);
    }
}

TEST_CASE ("Stretch renders are refused when they would be too short or enormous", "[sample]")
{
    const auto sample = fxtest::makeSineSample (3.0, 440.0);
    auto params = samplePatch (SampleMode::stretch).samples[0];

    REQUIRE (makeStretchJob (sample, params, 7.5).isValid());

    // 32 bars at a crawl: minutes of audio per slot.
    REQUIRE_FALSE (makeStretchJob (sample, params, 1500.0).isValid());

    // A sliver of the body: stretchSample would not render it either.
    params.start = 0.0f;
    params.end = 0.02f;
    REQUIRE_FALSE (makeStretchJob (sample, params, 0.06).isValid());
}
