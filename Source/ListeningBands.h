#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

// Monitoring-only union of selected ranges. Adjacent selections share their outer
// cutoffs so internal crossovers cannot create a dip or gain bump.
class ListeningBands
{
public:
    static juce::StringArray names()
    {
        return { "Full Range", "Subs / 20-80 Hz", "Lows / 80-250 Hz", "Mids / 250 Hz-2 kHz",
                 "Highs / 2-8 kHz", "High Highs / 8-20 kHz" };
    }
    static int singleMask(int band) { return band >= 1 && band <= 5 ? 1 << (band - 1) : 0; }
    static int effectiveMask(int legacyBand, int mask) { return mask < 0 ? singleMask(legacyBand) : mask & 31; }
    static int clickedMask(int current, int index, bool shift)
    {
        const auto bit = 1 << juce::jlimit(0, 4, index);
        return shift ? (current ^ bit) : current == bit ? 0 : bit;
    }
    static unsigned groupsFor(int mask)
    {
        unsigned groups = 0;
        for (int first = 0; first < 5; ++first)
        {
            if ((mask & (1 << first)) == 0) continue;
            int last = first;
            while (last < 4 && (mask & (1 << (last + 1))) != 0) ++last;
            const auto index = first * 5 - first * (first - 1) / 2 + last - first;
            groups |= 1u << index; first = last;
        }
        return groups;
    }
    void prepare(double rate, int legacyBand) { prepareMask(rate, singleMask(legacyBand)); }
    void prepareMask(double sampleRate, int mask)
    {
        constexpr std::array<double, 4> q { 0.5097955791, 0.6013448869, 0.8999762231, 2.5629154477 };
        size_t index = 0;
        for (size_t first = 0; first < 5; ++first)
        {
            const auto low = boundaries[first];
            lowerAvailable[first] = low < sampleRate * 0.49;
            for (auto& channel : highPass[first])
                for (size_t stage = 0; stage < q.size(); ++stage)
                {
                    channel[stage].reset();
                    if (lowerAvailable[first]) channel[stage].setCoefficients(juce::IIRCoefficients::makeHighPass(sampleRate, low, q[stage]));
                }
            for (size_t last = first; last < 5; ++last, ++index)
            {
                const auto high = juce::jmin(boundaries[last + 1], sampleRate * 0.49);
                available[index] = low < high;
                for (auto& channel : lowPass[index])
                    for (size_t stage = 0; stage < q.size(); ++stage)
                    {
                        channel[stage].reset();
                        if (available[index]) channel[stage].setCoefficients(juce::IIRCoefficients::makeLowPass(sampleRate, high, q[stage]));
                    }
            }
        }
        const auto groups = groupsFor(mask);
        for (size_t i = 0; i < weights.size(); ++i)
        {
            weights[i].reset(sampleRate, 0.015);
            weights[i].setCurrentAndTargetValue(i == 0 ? (mask == 0 ? 1.0f : 0.0f) : (groups & (1u << (i - 1))) != 0 ? 1.0f : 0.0f);
        }
    }
    void select(int band) { selectMask(singleMask(band)); }
    void selectMask(int mask)
    {
        mask &= 31;
        const auto groups = groupsFor(mask);
        weights[0].setTargetValue(mask == 0 ? 1.0f : 0.0f);
        for (size_t i = 1; i < weights.size(); ++i) weights[i].setTargetValue((groups & (1u << (i - 1))) != 0 ? 1.0f : 0.0f);
    }
    void nextSample()
    {
        for (size_t i = 0; i < weights.size(); ++i) currentWeights[i] = weights[i].getNextValue();
    }
    float process(int channel, float input)
    {
        float output = input * currentWeights[0];
        size_t index = 0;
        for (size_t first = 0; first < 5; ++first)
        {
            auto high = input;
            if (lowerAvailable[first]) for (auto& stage : highPass[first][static_cast<size_t>(channel)]) high = stage.processSingleSampleRaw(high);
            for (size_t last = first; last < 5; ++last, ++index)
            {
                if (!available[index]) continue;
                auto isolated = high;
                for (auto& stage : lowPass[index][static_cast<size_t>(channel)]) isolated = stage.processSingleSampleRaw(isolated);
                output += isolated * currentWeights[index + 1];
            }
        }
        return output;
    }
private:
    using Stages = std::array<juce::IIRFilter, 4>;
    inline static constexpr std::array<double, 6> boundaries { 20, 80, 250, 2000, 8000, 20000 };
    std::array<std::array<Stages, 2>, 5> highPass;
    std::array<std::array<Stages, 2>, 15> lowPass;
    std::array<bool, 5> lowerAvailable {};
    std::array<bool, 15> available {};
    std::array<juce::SmoothedValue<float>, 16> weights;
    std::array<float, 16> currentWeights {};
};
