#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

// One audio producer and one editor consumer; no FFT, allocation or locks in push().
class SpectrumFeed
{
public:
    static constexpr int order = 12, size = 1 << order, hop = size / 2;
    struct Frame
    {
        std::array<float, size> left {}, right {};
        double sampleRate = 48000;
        int context = 0;
    };
    std::atomic<bool> enabled { false };
    std::atomic<int> context { -1 };
    void prepare(double rate);
    void push(const juce::AudioBuffer<float>&, int sourceContext);
    bool pop(Frame&);
private:
    static constexpr int capacity = 4;
    juce::AbstractFifo fifo { capacity };
    std::array<Frame, capacity> frames;
    std::array<float, size> left {}, right {};
    double sampleRate = 48000;
    int writePosition = 0, collected = 0, sinceFrame = 0, previousContext = -1;
};

class SpectrumAnalysis
{
public:
    static constexpr int bins = SpectrumFeed::size / 2 + 1;
    SpectrumAnalysis();
    void reset();
    void process(const SpectrumFeed::Frame&);
    std::array<float, bins> liveDb {}, averageDb {};
    double sampleRate = 48000;
private:
    juce::dsp::FFT fft { SpectrumFeed::order };
    std::array<float, SpectrumFeed::size> window {};
    std::array<float, SpectrumFeed::size * 2> left {}, right {};
    std::array<float, bins> livePower {}, averagePower {};
    float normalisation = 1;
    int context = -1;
    bool initialised = false;
};

class SpectrumDisplay final : public juce::Component
{
public:
    explicit SpectrumDisplay(SpectrumFeed&);
    ~SpectrumDisplay() override;
    void update();
    void setActive(bool);
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    SpectrumFeed& feed;
    SpectrumAnalysis analysis;
    SpectrumFeed::Frame frame;
    juce::TextButton resetAverage { "Reset average" };
    juce::String sourceLabel = "A / Mix";
    bool externalAudio = false;
    double lastFrameAt = 0, lastTickAt = 0;
};
