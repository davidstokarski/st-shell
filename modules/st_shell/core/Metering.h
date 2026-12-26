#pragma once

#include "RealFft.h"

namespace st
{

/** Lock-free level meter feed. Audio thread pushes, UI thread reads. */
class MeterSource
{
public:
    static constexpr int maxChannels = 2;

    void prepare (double sampleRate, float rmsWindowMs = 300.0f);
    void reset();

    /** Audio thread. */
    void push (const float* const* channels, int numChannels, int numSamples) noexcept;
    void push (const juce::AudioBuffer<float>& b, int numSamples) noexcept { push (b.getArrayOfReadPointers(), b.getNumChannels(), numSamples); }

    struct Reading
    {
        std::array<float, maxChannels> peak {};   // linear, max since last read
        std::array<float, maxChannels> rms {};    // linear, smoothed
        int numChannels = 2;
    };

    /** UI thread: returns peak-since-last-read and current RMS. */
    Reading read() noexcept;

private:
    std::array<std::atomic<float>, maxChannels> peaks {}, rmsValues {};
    std::array<float, maxChannels> meanSquare {};
    std::atomic<int> channelsSeen { 2 };
    float rmsCoeff = 0.999f;
    float rmsA16 = 0.98412f;
    alignas (16) float rmsWeights[16] {};
};

//==============================================================================
/** Audio-thread sample feed for a spectrum analyser (mono sum, lock-free FIFO). */
class AnalyzerSource
{
public:
    AnalyzerSource();

    void prepare (double sampleRate);
    /** Audio thread. Sums channels to mono. Drops samples if the UI isn't reading. */
    void push (const float* const* channels, int numChannels, int numSamples) noexcept;
    void push (const juce::AudioBuffer<float>& b, int numSamples) noexcept { push (b.getArrayOfReadPointers(), b.getNumChannels(), numSamples); }

    /** UI thread: pull up to `max` samples, returns count. (Single consumer: the plugin's own analyser.) */
    int pull (float* dest, int max) noexcept;

    /** Non-consuming tap for any number of readers on any thread (e.g. another instance's editor):
        the latest history samples are always kept, whether or not the FIFO is active or read.
        getHistoryPosition() counts samples written so far (wraps); readLatest copies the newest n <= historySize. */
    static constexpr int historySize = 1 << 14;
    uint32_t getHistoryPosition() const noexcept { return historyWrite.load (std::memory_order_acquire); }
    void readLatest (float* dest, int n) const noexcept;
    /** Copies n <= historySize samples starting at absolute history position `position` (as counted by
        getHistoryPosition). Readers that track their own position use this, so a block written between their
        position read and this call can't make them skip or repeat samples. */
    void readFrom (uint32_t position, float* dest, int n) const noexcept;
    double getSampleRate() const noexcept { return sampleRate.load(); }

    void setActive (bool shouldBeActive) noexcept { active.store (shouldBeActive); }
    bool isActive() const noexcept { return active.load(); }

private:
    static constexpr int fifoSize = 1 << 15;
    juce::AbstractFifo fifo { fifoSize };
    std::vector<float> buffer;
    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<bool> active { true };
    std::vector<float> history;
    std::atomic<uint32_t> historyWrite { 0 };
};

//==============================================================================
struct SpectrumAnalyzerOptions
{
    int fftOrder = 13;              // 8192
    int numDisplayPoints = 320;
    float minHz = 10.0f, maxHz = 30000.0f;
    float slopeDbPerOct = 4.5f;     // tilt so pink noise looks flat
    float releaseDbPerSec = 42.0f;  // fall speed
    float attack = 0.65f;           // 0..1 rise smoothing per 1/60 s (time based: same speed at any frame rate)
    float floorDb = -120.0f;
    int smoothingPasses = 3;        // ~1/6-octave smoothing at 300 points
    int hopSize = 0;                // minimum new samples per FFT. 0 = in sync with the display: a fresh FFT on every
                                    // update() (every display frame) once >= 64 new samples arrived. Larger values
                                    // save CPU in compact views (e.g. 1024 for multiview modules).
    bool nonConsuming = false;      // read the source's history tap instead of its FIFO (several analysers per source)
    float lowestShownDb = -1000.0f; // bottom of the display: what moves below it does not count as a change (update())
};

/** UI-side FFT analyser. Call update() from a timer; read display levels. */
class SpectrumAnalyzer
{
public:
    using Options = SpectrumAnalyzerOptions;

    explicit SpectrumAnalyzer (AnalyzerSource&, Options = {});

    /** Pulls new samples, runs FFT, updates smoothed levels. Call it once per display frame (st::FrameClock) with the
        frame's dt: the analyser then moves on every refresh of the monitor.

        Returns true if the picture has to be drawn again: some level moved by more than an eye can see since the last
        time it said so. With silence, or a signal below the display, it is false, so a window that only repaints on
        true costs nothing then (hosts keep calling a plug-in with silence while the transport stands still). */
    bool update (double elapsedSeconds);

    /** The bottom of the display when it can change (see SpectrumAnalyzerOptions::lowestShownDb). */
    void setLowestShownDb (float db) noexcept { opts.lowestShownDb = db; }

    const std::vector<float>& getLevelsDb() const noexcept { return levels; }
    float getFrequencyForPoint (int i) const noexcept { return freqs[(size_t) i]; }
    int getNumPoints() const noexcept { return (int) levels.size(); }

    /** Builds a smooth path. x maps log(freq) in [minHz,maxHz] -> bounds.x..right, y maps dB [minDb,maxDb] -> bottom..top. */
    juce::Path createPath (juce::Rectangle<float> bounds, float minDb, float maxDb, float minHz, float maxHz, bool closed) const;

    /** The line createPath() draws, as points: many where it bends, few where it is nearly straight, so that straight pieces
        between them stay within about `tolerance` pixels of it. For spectra that are drawn several times per frame (body,
        line, threads): what such a drawing costs is mostly the number of its points. `out` is reused. */
    void createOutline (juce::Rectangle<float> bounds, float minDb, float maxDb, float minHz, float maxHz, std::vector<juce::Point<float>>& out,
                        float tolerance = 0.25f) const;
    /** Leaves out the points of a line running from left to right that lie within `tolerance` (up or down) of the straight
        pieces between those that stay. */
    static void thinOut (std::vector<juce::Point<float>>& line, float tolerance);

    void clear();

private:
    AnalyzerSource& source;
    Options opts;

    /** How one display point is read from the bins: the average power of first..last where it covers several, else in
        dB between `first` and the next one. */
    struct Point
    {
        int first = 0, last = 0;      // last < first: between two bins
        float fraction = 0.0f;
        float offsetDb = 0.0f;        // the tilt
        bool aboveNyquist = false;
    };

    std::unique_ptr<dsp::RealFft> fft;
    std::vector<float> ring, window, time, re, im, power, binDb, levels, shown, targets, freqs, scratch;
    std::vector<Point> points;
    int ringPos = 0, fftSize = 0, newSamples = 0;
    int numSeparateBins = 0;          // bins 0 .. n - 1 are needed in dB one by one
    int silentSamples = 0;            // how many of the newest samples lie below anything the bins can show
    bool targetsAreSilence = false;
    uint32_t lastHistory = 0;
    bool historyPrimed = false;
    double pendingSeconds = 0.0, idleSeconds = 0.0;   // ballistics time since the last update / without any data
    double lastSampleRate = 0.0;

    void rebuildMapping (double sr);
    void feed (const float* samples, int n) noexcept;
    void readTargets() noexcept;
    bool movedVisibly() noexcept;
};

} // namespace st
