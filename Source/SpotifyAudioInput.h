#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "CaptureProtocol.h"

class SpotifyAudioInput final : private juce::Thread
{
public:
    SpotifyAudioInput(std::atomic<float>& capture, std::atomic<float>& source);
    ~SpotifyAudioInput() override;
    void prepare(double sampleRate);
    void tick(bool offline);
    bool beginBlock(int samples);
    std::array<float, 2> nextSample();
    bool routed() const { return connected.load(); }
    juce::String status() const;
    static bool launchCompanion(bool background = true);
    // Test seam also used by the receiver: validates packets before touching the FIFO.
    bool acceptPacket(const CaptureProtocol::Packet&);
private:
    friend struct SpotifyAudioInputTestAccess;
    void run() override;
    bool pop(std::array<float, 2>&);
    void message(const juce::String&);
    std::atomic<float>& captureParameter;
    std::atomic<float>& sourceParameter;
    std::atomic<unsigned> heartbeat { 0 }, generation { 0 };
    std::atomic<bool> connected { false }, offline { false };
    std::atomic<double> receivedAt { 0 }, sourceRate { 48000 };
    struct Sample { float l = 0, r = 0; unsigned generation = 0; };
    static constexpr int capacity = 32768;
    juce::AbstractFifo fifo { capacity };
    std::array<Sample, capacity> audio;
    double hostRate = 48000, phase = 0, ratio = 1;
    unsigned readGeneration = 0;
    bool primed = false;
    std::array<float, 2> previous {}, next {};
    mutable juce::CriticalSection statusLock;
    juce::String state = "Open the capture app and enable routing.";
};
