// One-shot, Align End, with an Anchor (development/SPEC_ONESHOT_ANCHOR.md):
// the anchor frame lands on the layer's end, and what follows it plays on.

#include "TestHost.h"
#include "engine/FxTemplates.h"
#include "engine/OfflineRenderer.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace fxtend;
using fxtest::HostSim;

namespace
{
    using Audio = std::vector<std::vector<float>>;

    /** A quiet 440 Hz bed (0.1) with a short loud peak (1.0 at `peakSeconds`, a
        triangle 1/3 ms either side, so it is heard however fast it is read):
        the peak to put on the bar line. */
    SampleData::Ptr makePeakSample (double seconds, double peakSeconds, double sampleRate = 48000.0)
    {
        auto sample = fxtest::makeSineSample (seconds, 440.0, sampleRate, 0.1f, 0.1f);
        const int peak = (int) std::llround (peakSeconds * sampleRate);
        const int halfWidth = std::max (2, (int) std::llround (sampleRate / 3000.0));

        for (int n = -halfWidth + 1; n < halfWidth; ++n)
        {
            const float value = 1.0f - (float) std::abs (n) / (float) halfWidth;
            sample->audio.setSample (0, peak + n, std::max (value, sample->audio.getSample (0, peak + n)));
            sample->audio.setSample (1, peak + n, std::max (value, sample->audio.getSample (1, peak + n)));
        }

        return sample;
    }

    /** Only sample slot 1, One-shot, Align End, anchored at `anchor`; no fades, no limiter. */
    Patch anchoredPatch (float anchor)
    {
        Patch patch;
        auto& slot = patch.samples[0];
        slot.enabled = 1.0f;
        slot.mode = (float) (int) SampleMode::oneShot;
        slot.align = 1.0f;
        slot.anchor = anchor;
        slot.levelDb = 0.0f;
        slot.fadeInMs = 0.0f;
        slot.fadeOutMs = 0.0f;
        patch.master.limiter = 0.0f;
        return patch;
    }

    /** Where the body of a note at sample 0 ends, for a host that keeps each block's tempo for the whole block. */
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

    struct Run
    {
        Audio audio;
        long long first = -1, last = -1, loudest = -1;
    };

    long long loudestSample (const Audio& audio)
    {
        long long best = -1;
        float peak = 0.0f;

        for (size_t n = 0; n < audio[0].size(); ++n)
        {
            if (std::abs (audio[0][n]) > peak)
            {
                peak = std::abs (audio[0][n]);
                best = (long long) n;
            }
        }

        return best;
    }

    /** One note at sample 0, a body of `bars` bars. `change`, if given, runs before every block. */
    Run play (const Patch& patch, const SampleData::Ptr& sample, HostSim host, long long total, EngineSettings settings = {},
              const std::function<void (long long, FxEngine&, HostSim&, double&)>& change = {}, double bars = 1.0)
    {
        if (host.events.empty())
            host.events = { { 0, true, 60, 127 } };

        host.sources[0] = { sample.get(), nullptr };

        FxEngine engine;
        settings.lengthValue = bars;
        engine.setSettings (settings);
        engine.setPatch (patch);
        engine.prepare (host.sampleRate, host.blockSize);

        if (change)
            host.beforeBlock = [&engine, &change] (long long position, HostSim& h, double& ppq) { change (position, engine, h, ppq); };

        Run run;
        run.audio = host.render (engine, total);
        run.first = fxtest::firstAudible (run.audio, 1.0e-5f);
        run.last = fxtest::lastAudible (run.audio, 1.0e-5f);
        run.loudest = loudestSample (run.audio);
        return run;
    }

    bool allFinite (const Audio& audio)
    {
        for (const auto& channel : audio)
            for (const float value : channel)
                if (! std::isfinite (value))
                    return false;

        return true;
    }
}

TEST_CASE ("Anchor: the anchor frame lands on the Body End and the rest plays on at the sample's own speed", "[sample][anchor]")
{
    // 1 s, peak at 0.6 s: 0.6 s before the bar line, 0.4 s after it.
    for (const double hostRate : { 44100.0, 48000.0, 96000.0 })
    {
        for (const double fileRate : { 44100.0, 96000.0 })
        {
            const auto sample = makePeakSample (1.0, 0.6, fileRate);
            const float anchor = (float) ((double) std::llround (0.6 * fileRate) / (double) sample->getNumFrames());

            for (const int blockSize : { 1, 37, 512, 4096 })
            {
                INFO ("host " << hostRate << " Hz, file " << fileRate << " Hz, blocks of " << blockSize);
                HostSim host;
                host.sampleRate = hostRate;
                host.blockSize = blockSize;

                const auto end = bodyEnd (host, 4.0);
                const auto run = play (anchoredPatch (anchor), sample, host, end + (long long) hostRate);
                const auto before = (long long) std::llround (0.6 * hostRate);
                const auto after = (long long) std::llround (0.4 * hostRate);

                REQUIRE (allFinite (run.audio));
                REQUIRE (std::abs (run.loudest - end) <= 2);
                REQUIRE (run.first >= end - before - 2);
                REQUIRE (run.first < end - before + 50);
                REQUIRE (run.last > end + after - 50);
                REQUIRE (run.last < end + after + 2);

                // Both sides at the original pitch: the part after the Body End is not cut or faded.
                REQUIRE (fxtest::estimateFrequency (run.audio[0], run.first + 500, end - 500, hostRate) == Catch::Approx (440.0).epsilon (0.002));
                REQUIRE (fxtest::estimateFrequency (run.audio[0], end + 500, run.last - 500, hostRate) == Catch::Approx (440.0).epsilon (0.002));
                REQUIRE (fxtest::peakBetween (run.audio, end + 100, end + 1000) > 0.09f);
                REQUIRE (fxtest::peakBetween (run.audio, run.last - 1000, run.last) > 0.09f);
            }
        }
    }
}

TEST_CASE ("Anchor at its default (or outside the trim) is exactly Align End without an anchor", "[sample][anchor]")
{
    const auto sample = makePeakSample (1.0, 0.6);
    HostSim host;
    host.blockSize = 256;
    const auto end = bodyEnd (host, 4.0);

    for (const bool reversed : { false, true })
    {
        for (const float trimEnd : { 1.0f, 0.8f })
        {
            INFO ("reversed " << (int) reversed << ", trim end " << trimEnd);
            Patch reference = anchoredPatch (1.0f);
            reference.samples[0].reverse = reversed ? 1.0f : 0.0f;
            reference.samples[0].trimStart = 0.1f;
            reference.samples[0].trimEnd = trimEnd;

            const auto expected = play (reference, sample, host, end + 48000);
            REQUIRE (expected.last < end);          // nothing after the Body End

            // On the trim's ends and outside it, the anchor means "the end of the region".
            for (const float anchor : { 0.0f, 0.05f, 0.1f, trimEnd, 0.95f, 1.0f })
            {
                if (anchor > 0.1f && anchor < trimEnd)
                    continue;

                INFO ("anchor " << anchor);
                Patch patch = reference;
                patch.samples[0].anchor = anchor;
                REQUIRE (play (patch, sample, host, end + 48000).audio == expected.audio);
            }
        }
    }
}

TEST_CASE ("Anchor reversed: the anchor is the point seen in the file, and what came before it plays after the bar line", "[sample][anchor]")
{
    // Peak at 0.3 s of a 1 s file. Reversed, 0.7 s lead up to it and 0.3 s follow.
    const auto sample = makePeakSample (1.0, 0.3);
    Patch patch = anchoredPatch (0.3f);
    patch.samples[0].reverse = 1.0f;

    HostSim host;
    const auto end = bodyEnd (host, 4.0);
    const auto run = play (patch, sample, host, end + 48000);

    REQUIRE (std::abs (run.loudest - end) <= 2);
    REQUIRE (run.first >= end - 33600 - 2);
    REQUIRE (run.first < end - 33600 + 50);
    REQUIRE (run.last > end + 14400 - 50);
    REQUIRE (run.last < end + 14400 + 2);
}

TEST_CASE ("Anchor with Pitch, a layer End before the Body End, a head cut and tempo changes", "[sample][anchor]")
{
    SECTION ("Pitch +12: twice as fast on both sides of the anchor")
    {
        Patch patch = anchoredPatch (0.6f);
        patch.samples[0].pitch = 12.0f;
        HostSim host;
        const auto end = bodyEnd (host, 4.0);
        const auto run = play (patch, makePeakSample (1.0, 0.6), host, end + 48000);

        REQUIRE (std::abs (run.loudest - end) <= 2);
        REQUIRE (run.first >= end - 14400 - 2);
        REQUIRE (run.last > end + 9600 - 50);
        REQUIRE (run.last < end + 9600 + 2);
        REQUIRE (fxtest::estimateFrequency (run.audio[0], end + 300, run.last - 300, 48000.0) == Catch::Approx (880.0).epsilon (0.003));
    }

    SECTION ("The layer's End is where the anchor lands; the rest plays through the body and past its end")
    {
        // Layer End 0.75: the anchor lands at 3/4 of the bar, and the 1 s after it runs 0.53 s past the Body End.
        Patch patch = anchoredPatch (0.5f);
        patch.samples[0].end = 0.75f;
        HostSim host;
        const auto end = bodyEnd (host, 4.0);
        const auto layerEnd = (long long) std::ceil (3.0 * 60.0 * 48000.0 / 128.0);
        const auto run = play (patch, makePeakSample (2.0, 1.0), host, end + 96000);

        REQUIRE (std::abs (run.loudest - layerEnd) <= 2);
        REQUIRE (fxtest::peakBetween (run.audio, layerEnd + 100, end - 100) > 0.09f);
        REQUIRE (fxtest::peakBetween (run.audio, end - 100, end + 100) > 0.09f);        // no fade at the Body End
        REQUIRE (run.last > layerEnd + 48000 - 50);
        REQUIRE (run.last < layerEnd + 48000 + 2);
    }

    SECTION ("What comes before the anchor is longer than the layer: its start is cut, the anchor still lands")
    {
        // 2.5 s before the anchor, 1.875 s of body: the first 0.625 s are not heard.
        HostSim host;
        const auto end = bodyEnd (host, 4.0);
        const auto run = play (anchoredPatch (2.5f / 3.0f), makePeakSample (3.0, 2.5), host, end + 48000);

        REQUIRE (run.first < 50);
        REQUIRE (std::abs (run.loudest - end) <= 2);
        REQUIRE (run.last > end + 24000 - 50);
        REQUIRE (run.last < end + 24000 + 2);
    }

    SECTION ("A tempo change before the anchor moves the anchor with the bar line; after it, the speed stays")
    {
        struct Change { const char* what; double before, after; long long at; };
        const Change changes[] =
        {
            { "slower while sounding, before the anchor",  128.0,  90.0, 256 * 300 },
            { "faster while waiting",                      100.0, 140.0, 256 * 40 },
            { "much slower after the Body End",            128.0,  60.0, 256 * 360 },
        };

        for (const auto& change : changes)
        {
            INFO (change.what);
            HostSim host;
            host.blockSize = 256;
            host.bpmAt = [change] (long long position) { return position < change.at ? change.before : change.after; };

            const auto end = bodyEnd (host, 4.0);
            const auto run = play (anchoredPatch (0.6f), makePeakSample (1.0, 0.6), host, end + 48000);

            REQUIRE (allFinite (run.audio));
            REQUIRE (std::abs (run.loudest - end) <= 2);

            // After the anchor: the sample's own speed and length, whatever the tempo does.
            REQUIRE (run.last > end + 19200 - 50);
            REQUIRE (run.last <= end + 19200 + 2);          // as exact as the anchor itself (within 2 samples)
            REQUIRE (fxtest::estimateFrequency (run.audio[0], end + 500, run.last - 500, 48000.0) == Catch::Approx (440.0).epsilon (0.002));

            float largestStep = 0.0f;

            for (long long n = run.first + 1; n < run.last; ++n)
                if (std::abs (n - end) > 40)        // the peak itself is steep
                    largestStep = std::max (largestStep, std::abs (run.audio[0][(size_t) n] - run.audio[0][(size_t) n - 1]));

            REQUIRE (largestStep < 0.02f);          // a 0.1 sine at 440 Hz moves less than 0.006 per sample
        }
    }
}

TEST_CASE ("Anchor: Fade Out counts from the end of the region; Amp stays at its end value after the anchor", "[sample][anchor]")
{
    HostSim host;
    const auto end = bodyEnd (host, 4.0);

    Patch patch = anchoredPatch (0.6f);
    patch.samples[0].fadeOutMs = 100.0f;           // 4800 samples
    patch.samples[0].ampStart = 0.2f;
    patch.samples[0].ampEnd = 1.0f;

    const auto run = play (patch, makePeakSample (1.0, 0.6), host, end + 48000);

    REQUIRE (std::abs (run.loudest - end) <= 2);
    REQUIRE (fxtest::peakBetween (run.audio, end + 100, end + 4800) > 0.095f);        // full level, no fade at the anchor
    REQUIRE (fxtest::peakBetween (run.audio, end + 9600, end + 14000) > 0.095f);
    REQUIRE (fxtest::peakBetween (run.audio, end + 19200 - 480, end + 19200) < 0.02f);   // faded at the very end
}

TEST_CASE ("Anchor moved while it plays: finite, never out of range, and it still ends", "[sample][anchor]")
{
    const auto sample = makePeakSample (1.0, 0.6);
    HostSim host;
    host.blockSize = 256;
    const auto end = bodyEnd (host, 4.0);

    struct Edit { const char* what; float from, to; long long at; };
    const Edit edits[] =
    {
        { "earlier, behind what has played",  0.6f, 0.1f, end - 20000 },
        { "later, while sounding",            0.6f, 0.9f, end - 20000 },
        { "to the end, after the Body End",   0.6f, 1.0f, end + 4096 },
        { "from the end, after the Body End", 1.0f, 0.3f, end + 4096 },
        { "back and forth every block",       0.6f, 0.2f, -1 },
    };

    for (const auto& edit : edits)
    {
        INFO (edit.what);
        const auto run = play (anchoredPatch (edit.from), sample, host, end + 3 * 48000, {},
                               [&] (long long position, FxEngine& engine, HostSim&, double&)
                               {
                                   if (edit.at < 0)
                                       engine.setPatch (anchoredPatch ((position / 256) % 2 == 0 ? edit.from : edit.to));
                                   else if (position <= edit.at && edit.at < position + 256)
                                       engine.setPatch (anchoredPatch (edit.to));
                               });

        REQUIRE (allFinite (run.audio));
        REQUIRE (fxtest::peakBetween (run.audio, 0, (long long) run.audio[0].size()) <= 1.01f);     // the peak, interpolated
        REQUIRE (run.last < end + 48000 + 2);       // never longer than the whole file after the bar line
    }
}

TEST_CASE ("Anchor changes nothing in Stretch, Resample, Loop and One-shot with Align Start", "[sample][anchor]")
{
    const auto sample = makePeakSample (0.5, 0.2);
    HostSim host;

    for (const auto mode : { SampleMode::stretch, SampleMode::resample, SampleMode::loop, SampleMode::oneShot })
    {
        INFO ("mode " << (int) mode);
        Patch without = anchoredPatch (1.0f);
        without.samples[0].mode = (float) (int) mode;
        without.samples[0].align = 0.0f;
        Patch with = without;
        with.samples[0].anchor = 0.4f;

        REQUIRE (play (with, sample, host, 3 * 48000).audio == play (without, sample, host, 3 * 48000).audio);
    }
}

TEST_CASE ("Anchor next to layers without one: they still end at the Body End, the anchored one plays on", "[sample][anchor]")
{
    const auto peak = makePeakSample (1.0, 0.6);
    const auto other = fxtest::makeSineSample (3.0, 1000.0, 48000.0, 0.2f, 0.2f);

    HostSim host;
    host.sources[1] = { other.get(), nullptr };
    host.sources[2] = { other.get(), nullptr };
    const auto end = bodyEnd (host, 4.0);
    const long long total = end + 48000;

    // A synth layer, slot 2 a plain Loop, slot 3 an End-aligned one-shot without an anchor.
    Patch all = anchoredPatch (0.6f);
    all.synth[0].enabled = 1.0f;
    all.synth[0].type = (float) (int) SynthType::sub;
    all.synth[0].levelDb = -12.0f;
    all.samples[1] = all.samples[0];
    all.samples[1].mode = (float) (int) SampleMode::loop;
    all.samples[1].align = 0.0f;
    all.samples[2] = all.samples[0];
    all.samples[2].anchor = 1.0f;

    Patch others = all;
    others.samples[0].enabled = 0.0f;

    Patch anchoredOnly = all;
    anchoredOnly.synth[0].enabled = 0.0f;
    anchoredOnly.samples[1].enabled = 0.0f;
    anchoredOnly.samples[2].enabled = 0.0f;

    const auto mixed = play (all, peak, host, total);
    const auto withoutAnchored = play (others, peak, host, total);
    const auto anchored = play (anchoredOnly, peak, host, total);

    // The others alone end at the Body End, as they always have.
    REQUIRE (withoutAnchored.last < end);
    REQUIRE (withoutAnchored.last > end - 200);

    // Together, the mix is the sum of the two (away from the last 3 ms of the
    // body, where Strict's master gate closes on the others alone).
    float largestDifference = 0.0f;

    for (long long n = 0; n < total; ++n)
    {
        if (n >= end - 200 && n < end)
            continue;

        for (size_t c = 0; c < 2; ++c)
        {
            const float sum = withoutAnchored.audio[c][(size_t) n] + anchored.audio[c][(size_t) n];
            largestDifference = std::max (largestDifference, std::abs (mixed.audio[c][(size_t) n] - sum));
        }
    }

    REQUIRE (largestDifference < 1.0e-4f);
    REQUIRE (mixed.last > end + 19200 - 50);
}

TEST_CASE ("The part after the Body End: Strict keeps it, Natural adds its tail; Restart, Gate and a jump stop it, Overlap keeps it", "[sample][anchor][tail]")
{
    const auto sample = makePeakSample (1.0, 0.6);
    HostSim host;
    const auto end = bodyEnd (host, 4.0);

    SECTION ("Strict: heard to its end, then silence")
    {
        const auto run = play (anchoredPatch (0.6f), sample, host, end + 48000);
        REQUIRE (run.last > end + 19200 - 50);
        REQUIRE (run.last < end + 19200 + 2);
    }

    SECTION ("Natural: a reverb rings on after it")
    {
        Patch patch = anchoredPatch (0.6f);
        patch.tailMode = TailMode::natural;
        patch.master.reverbMix = 0.5f;
        const auto run = play (patch, sample, host, end + 4 * 48000);
        REQUIRE (run.last > end + 19200 + 4800);
    }

    const long long second = end + 4800;            // a new note 0.1 s after the bar line

    SECTION ("Restart: the next note stops it with a short fade")
    {
        HostSim h = host;
        h.events = { { 0, true, 60, 127 }, { second, true, 60, 127 } };
        const auto run = play (anchoredPatch (0.6f), sample, h, end + 48000);

        REQUIRE (fxtest::peakBetween (run.audio, second - 480, second) > 0.09f);
        REQUIRE (fxtest::peakBetween (run.audio, second + 300, second + 20000) < 1.0e-5f);   // the new note is still waiting
    }

    SECTION ("Overlap: it plays on next to the new note")
    {
        HostSim h = host;
        h.events = { { 0, true, 60, 127 }, { second, true, 60, 127 } };
        EngineSettings settings;
        settings.retrigger = RetriggerMode::overlap;
        const auto run = play (anchoredPatch (0.6f), sample, h, end + 48000, settings);

        REQUIRE (fxtest::peakBetween (run.audio, end + 19200 - 1000, end + 19200 - 50) > 0.09f);
    }

    SECTION ("Gate, host stopped: letting go of the key stops it")
    {
        HostSim h = host;
        h.playing = false;
        h.bpmAt = [] (long long) { return 120.0; };
        const auto stoppedEnd = (long long) std::ceil (4.0 * 60.0 * 48000.0 / 120.0);
        const long long noteOff = stoppedEnd + 4800;
        h.events = { { 0, true, 60, 127 }, { noteOff, false, 60, 0 } };

        EngineSettings settings;
        settings.manualBpm = 120.0;
        settings.stoppedNotes = StoppedNotes::gate;
        const auto run = play (anchoredPatch (0.6f), sample, h, stoppedEnd + 48000, settings);

        REQUIRE (std::abs (run.loudest - stoppedEnd) <= 2);
        REQUIRE (fxtest::peakBetween (run.audio, noteOff - 480, noteOff) > 0.09f);
        REQUIRE (run.last < noteOff + 480);
    }

    SECTION ("A jump of the playhead stops it at once")
    {
        const long long jump = (end / 512 + 8) * 512;        // a block start, 8 blocks after the bar line
        const auto run = play (anchoredPatch (0.6f), sample, host, end + 48000, {},
                               [jump] (long long position, FxEngine&, HostSim&, double& ppq)
                               {
                                   if (position <= jump && jump < position + 512)
                                       ppq += 64.0;
                               });

        REQUIRE (fxtest::peakBetween (run.audio, jump - 480, jump) > 0.09f);
        REQUIRE (fxtest::peakBetween (run.audio, jump, end + 48000) == 0.0f);
    }
}

TEST_CASE ("Anchor in an offline render (Export WAV): the part after the anchor is in the tail, up to the tail limit", "[sample][anchor][export]")
{
    RenderRequest request;
    request.patch = anchoredPatch (0.6f);
    request.settings.lengthValue = 1.0;
    request.bpm = 128.0;
    request.sampleRate = 48000.0;
    request.samples[0] = makePeakSample (1.0, 0.6);

    const auto result = renderOffline (request);
    REQUIRE (result.completed);
    REQUIRE (result.bodySamples == getBodyLengthInSamples (request));

    Audio audio (2);

    for (int c = 0; c < 2; ++c)
        audio[(size_t) c].assign (result.audio.getReadPointer (c), result.audio.getReadPointer (c) + result.audio.getNumSamples());

    REQUIRE (std::abs (loudestSample (audio) - result.bodySamples) <= 2);
    REQUIRE (result.audio.getNumSamples() > result.bodySamples + 19200 - 50);
    REQUIRE (result.audio.getNumSamples() < result.bodySamples + 19200 + 2);

    SECTION ("Longer than the tail limit: cut at the limit with a fade, the body untouched")
    {
        request.samples[0] = makePeakSample (13.0, 0.5);
        request.patch.samples[0].anchor = 0.5f / 13.0f;
        request.maxTailSeconds = 2.0;

        const auto limited = renderOffline (request);
        REQUIRE (limited.completed);
        REQUIRE (limited.audio.getNumSamples() > limited.bodySamples + 96000 - 50);
        REQUIRE (limited.audio.getNumSamples() <= limited.bodySamples + 96000);
        REQUIRE (std::abs (limited.audio.getSample (0, limited.audio.getNumSamples() - 1)) < 1.0e-3f);
        REQUIRE (std::abs (limited.audio.getSample (0, limited.audio.getNumSamples() - 4800)) > 1.0e-3f);
    }
}
