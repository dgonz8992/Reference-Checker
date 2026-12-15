#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "SpotifyClient.h"
#include "ListeningBands.h"
#include "SpectrumAnalyzer.h"
#include "Metering.h"
#include "SpotifyAudioInput.h"
#include "ReferenceComparison.h"

class SpotifyABProcessor final : public juce::AudioProcessor
{
public:
    SpotifyABProcessor();
    void prepareToPlay(double, int) override;
    void releaseResources() override { spotify.hostPlaying.store(0); spotifyAudio.tick(true); }
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Reference Check"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::String loadReference(const juce::File&, int slot = -1);
    juce::String loadReferences(const juce::Array<juce::File>&);
    juce::String referenceName(int slot = -1) const;
    juce::StringArray referenceNames() const;
    void matchLevel(); // Legacy RMS matching retained for session/test compatibility.
    bool matchLoudness();
    void clearLoudnessMatch(int source = -1);
    float loudnessMatchDb() const;
    bool loudnessMatchLocked() const;
    int comparisonSource() const;
    bool comparisonReady(const ComparisonReadings&) const;
    juce::String spotifyClientID() const;
    bool setSpotifyClientID(const juce::String&);
    std::atomic<bool> restart { false };
    std::atomic<float> mixRms { 0 }, referenceRms { 0 }, progress { 0 };
    juce::AudioProcessorValueTreeState parameters;
    SpotifyClient spotify;
    SpectrumFeed spectrumFeed;
    MeterEngine meters;
    ReferenceComparison comparison;
    SpotifyAudioInput spotifyAudio;
private:
    static juce::AudioProcessorValueTreeState::ParameterLayout makeParameters();
    juce::AudioFormatManager formats;
    mutable juce::CriticalSection referenceLock;
    struct ReferenceSlot
    {
        juce::AudioBuffer<float> audio;
        juce::String path;
        double sampleRate = 44100, cursor = 0;
    };
    juce::String decodeReference(const juce::File&, ReferenceSlot&);
    int selectedReference() const;
    std::array<ReferenceSlot, 4> references;
    std::array<std::atomic<float>*, 5> matchTrims {}, matchLocks {};
    bool restoringReferences = false;
    double hostRate = 44100;
    int activeSlot = 0, previousSlot = -1;
    juce::SmoothedValue<float> slotFade;
    juce::SmoothedValue<float> blend, mixGain, referenceGain, monoBlend, sideBlend;
    ListeningBands mixBands, referenceBands;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpotifyABProcessor)
};
