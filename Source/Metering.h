#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <ebur128.h>
#include <array>

struct MeterReadings
{
    double momentary = -INFINITY, shortTerm = -INFINITY, integrated = -INFINITY;
    double truePeak = -INFINITY, loudnessRange = 0, seconds = 0;
    double correlation = 0, midRms = -INFINITY, sideRms = -INFINITY;
    double updatedAt = 0;
    int channels = 2, context = -1;
    bool valid = false, correlationValid = false, interrupted = false;
    std::array<juce::Point<float>, 512> scope {};
    int scopeCount = 0;
};

// Runs exclusively on the meter worker (or in deterministic offline tests).
class LoudnessStereoAnalysis
{
public:
    ~LoudnessStereoAnalysis();
    bool prepare(double sampleRate, int channels);
    bool process(const float* interleaved, int frames);
    MeterReadings readings() const;
    static juce::Point<float> scopePoint(float left, float right) { return { (right - left) * 0.5f, (left + right) * 0.5f }; }
private:
    ebur128_state* meter = nullptr;
    double rate = 48000, leftPower = 0, rightPower = 0, crossPower = 0, midPower = 0, sidePower = 0;
    uint64_t samples = 0;
    std::array<juce::Point<float>, 512> scope {};
    int scopePosition = 0, scopeCount = 0, scopeStride = 0;
};

class MeterEngine final : private juce::Thread
{
public:
    MeterEngine();
    ~MeterEngine() override;
    void prepare(double rate);
    void push(float left, float right, int channels, int context);
    void reset();
    MeterReadings snapshot() const;
private:
    static constexpr int blockSize = 512, capacity = 64;
    struct Block
    {
        std::array<float, blockSize * 2> samples {};
        double rate = 48000;
        int channels = 2, context = 0;
        unsigned generation = 0;
    };
    void run() override;
    juce::AbstractFifo fifo { capacity };
    std::array<Block, capacity> blocks;
    Block staging;
    int position = 0;
    double sampleRate = 48000;
    std::atomic<unsigned> generation { 0 };
    std::atomic<bool> dropped { false };
    mutable juce::CriticalSection resultLock;
    MeterReadings result;
};

class StereoDisplay final : public juce::Component
{
public:
    StereoDisplay(MeterEngine&, juce::AudioProcessorValueTreeState&);
    void update();
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    MeterEngine& engine;
    juce::AudioProcessorValueTreeState& parameters;
    juce::TextButton stereo { "Stereo" }, mid { "Mid" }, side { "Side" };
    MeterReadings values;
    struct TrailFrame
    {
        std::array<juce::Point<float>, 512> points {};
        int count = 0;
        double at = 0;
    };
    std::array<TrailFrame, 20> trail;
    size_t trailPosition = 0;
    double lastTrailAt = 0;
    int trailContext = -1, trailChannels = 0;
};
