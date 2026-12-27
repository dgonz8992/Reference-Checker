#pragma once
#include "SpectrumAnalyzer.h"
#include <ebur128.h>

struct ComparisonReadings
{
    static constexpr int bands = 96;
    std::array<float, bands> mix {}, reference {};
    double mixLufs = -INFINITY, referenceLufs = -INFINITY, seconds = 0, updatedAt = 0;
    double mixMomentary = -INFINITY, referenceMomentary = -INFINITY;
    double mixIntegrated = -INFINITY, referenceIntegrated = -INFINITY;
    double mixPeak = -INFINITY, referencePeak = -INFINITY, mixRange = 0, referenceRange = 0;
    double mixMeasuredSeconds = 0, referenceMeasuredSeconds = 0;
    unsigned integrationRevision = 0;
    bool spectrumReady = false, referenceAvailable = false, loudnessReady = false;
    float mixGain = 1, referenceGain = 1;
    int identity = -1;
    unsigned revision = 0;
};

// Worker-only analysis, also exercised directly in deterministic audio tests.
class ComparisonAnalysis
{
public:
    ComparisonAnalysis();
    ~ComparisonAnalysis();
    void prepare(double rate, int channels);
    void process(const float* a, const float* b, int frames);
    void resetSpectra();
    ComparisonReadings readings() const;
    static double frequency(int band);
private:
    ebur128_state *mixMeter = nullptr, *referenceMeter = nullptr;
    SpectrumFeed mixFeed, referenceFeed;
    SpectrumAnalysis mixSpectrum, referenceSpectrum;
    SpectrumFeed::Frame frame;
    juce::AudioBuffer<float> mixBuffer, referenceBuffer;
    double sampleRate = 48000;
    uint64_t samples = 0;
    int channelCount = 2;
    bool haveSpectrum = false;
};

// Independent integrated session: pausing never stops the live/short-term meters.
class IntegratedMeasurement
{
public:
    ~IntegratedMeasurement();
    void prepare(double rate, int channels);
    void process(const float* a, const float* b, int frames, bool referenceAvailable, float matchDb);
    void appendTo(ComparisonReadings&) const;
private:
    ebur128_state *aMeter = nullptr, *bMeter = nullptr;
    double sampleRate = 48000;
    int channelCount = 2;
    uint64_t aSamples = 0, bSamples = 0;
    std::array<float, 1024> matchedReference {};
};

class ReferenceComparison final : private juce::Thread
{
public:
    ReferenceComparison();
    ~ReferenceComparison() override;
    void prepare(double rate);
    void reset();
    void resetSpectra() { spectraRevision.fetch_add(1); notify(); }
    void startIntegrated() { integrationRunning.store(true); }
    void pauseIntegrated() { integrationRunning.store(false); }
    void resetIntegrated() { integrationRevision.fetch_add(1); notify(); }
    std::atomic<bool> integrationRunning { false };
    std::atomic<unsigned> integrationRevision { 0 };
    void push(float aL, float aR, float bL, float bR, int channels, int identity,
              bool available, float mixGain, float referenceGain, float matchDb = 0);
    ComparisonReadings snapshot() const;
    std::atomic<unsigned> revision { 0 };
private:
    friend struct ComparisonTestAccess;
    static constexpr int blockSize = 512, capacity = 128;
    struct Block
    {
        std::array<float, blockSize * 2> a {}, b {};
        double rate = 48000;
        float aGain = 1, bGain = 1;
        int channels = 2, identity = -1;
        bool available = false;
        unsigned revision = 0, integrationRevision = 0;
        bool integrating = false;
        float matchDb = 0;
    };
    void run() override;
    std::atomic<unsigned> spectraRevision { 0 };
    juce::AbstractFifo fifo { capacity };
    std::unique_ptr<std::array<Block, capacity>> blocks;
    Block staging;
    double sampleRate = 48000;
    int position = 0;
    mutable juce::CriticalSection resultLock;
    ComparisonReadings result;
};

class ComparisonDisplay final : public juce::Component
{
public:
    explicit ComparisonDisplay(ReferenceComparison&, std::function<float()> matchedGain);
    void update();
    void setActive(bool active);
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
private:
    juce::Rectangle<float> plotBounds() const;
    void updateHover(juce::Point<float>);
    void clearHover();
    float hoverX = -1;
    ReferenceComparison& engine;
    std::function<float()> gain;
    ComparisonReadings values;
    juce::TextButton reset { "Reset" };
};

class DualLoudnessDisplay final : public juce::Component
{
public:
    DualLoudnessDisplay(ReferenceComparison&, std::function<float()> matchedGain);
    void update();
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    ReferenceComparison& engine;
    std::function<float()> gain;
    ComparisonReadings values;
    juce::TextButton start { "Start" }, reset { "Reset" };
};
