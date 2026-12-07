#pragma once

#include "SampleData.h"

#include <cstdint>

namespace fxtend
{

/** The per-voice state of one sample layer.

    Stretch and Resample read through their audio in step with the voice
    progress, so they always arrive at the end of the region exactly at the
    layer's end, whatever the tempo does. Loop and One-shot play at the
    sample's own speed and are simply cut (with a fade) at the layer's end.

    One-shot with Align = End also plays at the sample's own speed, but is
    placed so that its last frame falls on the layer's end: it stays silent
    until then, or starts part-way into the sample if the sample is longer
    than the layer. Like Stretch and Resample it is held to the host timeline,
    so a tempo change during the layer nudges its speed and the end still lands.

    With an Anchor inside the trim, the anchor frame takes the place of the last
    frame: it lands on the layer's end, and what follows it plays on at the
    sample's own speed (times Pitch) until the end of the region, past the
    layer's end and past the Body End (see continuesAfterBody()). */
class SampleLayer
{
public:
    /** One-shot, Align End: how far into the region (in frames, counted in the
        order they are played) the frame that lands on the layer's end is.
        The anchor (0..1 of the whole file, like the trim) counts only when it
        lies strictly inside the region; otherwise this is regionLength - the
        end of the region, as without an anchor. Never more than regionLength. */
    static double getAnchorOffset (double anchor, double fileFrames, double regionStart, double regionLength, bool reversed) noexcept;

    /** The part of the raw file a layer reads (Trim, kept to a playable length), in frames. */
    struct Region { double start = 0.0, length = 0.0; };
    static Region getRegion (const SampleLayerParams& params, double fileFrames) noexcept;

    /** One-shot, Align End, at the sample's own speed: the frames of the region
        played before the layer's end (head cut included) and after it. */
    struct EndAlignedSplit { double beforeEnd = 0.0, afterEnd = 0.0; };
    static EndAlignedSplit splitAtAnchor (const SampleLayerParams& params, double fileFrames) noexcept;

    static constexpr int maxChunk = 16;

    void prepare (double sampleRate) noexcept;
    void start() noexcept;

    /** Call at the start of every block, before control()/render(): the audio
        this layer was reading may have been replaced or taken away. */
    void beginBlock (const SampleSource& source) noexcept;

    /** voicePhase: 0..1 progress of the voice body.
        bodySamples: length of the whole body in samples at the current tempo. */
    void control (const SampleLayerParams& params, const SampleSource& source, double voicePhase,
                  double bodySamples, int numSamples) noexcept;

    /** Adds numSamples (<= maxChunk) to left/right. */
    void render (float* left, float* right, int numSamples) noexcept;

    /** True for an anchored one-shot that is sounding (or still waiting to)
        and has audio after its anchor: it is not to be cut at the Body End. */
    bool continuesAfterBody() const noexcept    { return stage == Stage::playing && playsOnAfterEnd; }

    /** Whether there is anything left to render (playing or fading out). */
    bool isSounding() const noexcept            { return stage == Stage::playing || stage == Stage::ending; }

    /** Output samples until this layer has nothing more to play, at its current
        speed (for a voice deciding when its last part ends). */
    double getRemainingSamples() const noexcept;

    /** Ends the layer at once, without a fade (the voice has faded it already). */
    void stop() noexcept                        { stage = Stage::done; buffer = nullptr; }

private:
    enum class Stage { waiting, playing, ending, done };

    void readFrame (double position, float& left, float& right) const noexcept;

    double sampleRate = 44100.0;
    Stage stage = Stage::waiting;
    std::int64_t samplesPlayed = 0;
    std::int64_t samplesHeard = 0;      // samples actually read from the audio (End-aligned fade-in)

    // What is being read, as decided at the last control point.
    const SampleData* rawInUse = nullptr;
    const SampleData* stretchedInUse = nullptr;
    const juce::AudioBuffer<float>* buffer = nullptr;
    double regionStart = 0.0;           // frames
    double regionLength = 0.0;          // frames
    bool reversed = false;
    bool phaseLocked = true;
    bool endAligned = false;            // One-shot that finishes at the layer's end
    double anchorOffset = 0.0;          // End-aligned: the frame (from regionStart, in playing order) on the layer's end
    bool playsOnAfterEnd = false;       // End-aligned with audio after the anchor
    bool looping = false;
    double loopCrossfade = 0.0;         // frames
    bool firstLoopCycle = true;

    double position = 0.0;              // frames from regionStart
    double increment = 1.0;             // frames per output sample
    bool needsReposition = true;
    bool pastLayerEnd = false;          // the last control point was at or after the layer's end
    double ownSpeed = 1.0;              // End-aligned: the sample's own speed (times Pitch), frames per output sample

    float width = 1.0f;
    float gainLeft = 0.0f, gainRight = 0.0f;
    float gainLeftStep = 0.0f, gainRightStep = 0.0f;
    float endingStep = 0.0f;
    int endingSamples = 0;
};

} // namespace fxtend
