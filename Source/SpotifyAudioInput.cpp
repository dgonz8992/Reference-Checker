#include "SpotifyAudioInput.h"

SpotifyAudioInput::SpotifyAudioInput(std::atomic<float>& capture, std::atomic<float>& source)
    : Thread("Spotify audio bridge"), captureParameter(capture), sourceParameter(source) { startThread(); }
SpotifyAudioInput::~SpotifyAudioInput() { stopThread(3000); }
void SpotifyAudioInput::prepare(double rate) { hostRate = rate; primed = false; phase = 0; }
void SpotifyAudioInput::tick(bool renderingOffline) { offline.store(renderingOffline); heartbeat.fetch_add(1); }
juce::String SpotifyAudioInput::status() const { juce::ScopedLock lock(statusLock); return state; }
void SpotifyAudioInput::message(const juce::String& text) { juce::ScopedLock lock(statusLock); state = text; }
bool SpotifyAudioInput::launchCompanion(bool background)
{
    const auto app = juce::File::getSpecialLocation(juce::File::userHomeDirectory)
        .getChildFile("Applications/Reference Check Capture.app");
    if (!app.isDirectory()) return false;
    juce::StringArray arguments { "/usr/bin/open" };
    if (background) { arguments.add("-g"); arguments.add("-j"); }
    arguments.add("-a"); arguments.add(app.getFullPathName());
    arguments.add("--args"); arguments.add(background ? "--background" : "--show");
    juce::ChildProcess launcher;
    return launcher.start(arguments, 0);
}
bool SpotifyAudioInput::acceptPacket(const CaptureProtocol::Packet& packet)
{
    if (!CaptureProtocol::valid(packet.header) || packet.header.status != 0) return false;
    for (size_t i = 0; i < packet.header.frames * 2; ++i)
        if (!std::isfinite(packet.audio[i])) return false;
    const auto rate = packet.header.sampleRate;
    if (std::abs(sourceRate.load() - rate) > 0.001) generation.fetch_add(1);
    sourceRate.store(rate);
    if (packet.header.frames == 0) return true;
    int start1, count1, start2, count2;
    fifo.prepareToWrite(static_cast<int>(packet.header.frames), start1, count1, start2, count2);
    if (count1 + count2 != static_cast<int>(packet.header.frames)) { generation.fetch_add(1); return true; }
    const auto serial = generation.load();
    for (int i = 0; i < count1 + count2; ++i)
    {
        const auto index = i < count1 ? start1 + i : start2 + i - count1;
        audio[static_cast<size_t>(index)] = { packet.audio[static_cast<size_t>(i * 2)], packet.audio[static_cast<size_t>(i * 2 + 1)], serial };
    }
    fifo.finishedWrite(count1 + count2);
    receivedAt.store(CaptureProtocol::now());
    return true;
}
bool SpotifyAudioInput::pop(std::array<float, 2>& sample)
{
    int start1, count1, start2, count2;
    for (int attempts = 0; attempts < 8; ++attempts)
    {
        fifo.prepareToRead(1, start1, count1, start2, count2);
        if (count1 == 0) return false;
        const auto value = audio[static_cast<size_t>(start1)]; fifo.finishedRead(1);
        if (value.generation == readGeneration) { sample = { value.l, value.r }; return true; }
    }
    return false;
}
bool SpotifyAudioInput::beginBlock(int samples)
{
    const auto serial = generation.load();
    if (readGeneration != serial)
    {
        readGeneration = serial; primed = false; phase = 0;
        fifo.finishedRead(fifo.getNumReady());
    }
    if (!connected.load() || CaptureProtocol::now() - receivedAt.load() > 300)
    { primed = false; return false; }
    const auto rate = sourceRate.load();
    const int target = static_cast<int>(rate * 0.06);
    if (!primed)
    {
        if (fifo.getNumReady() < juce::jmax(target, static_cast<int>(samples * rate / hostRate) + 2)) return false;
        if (!pop(previous) || !pop(next)) return false;
        primed = true; phase = 0;
    }
    // Gently correct independent clocks by holding a short playback buffer.
    const auto correction = juce::jlimit(-0.002, 0.002, (fifo.getNumReady() - target) / rate * 0.04);
    ratio = rate / hostRate * (1 + correction);
    if (fifo.getNumReady() < static_cast<int>(samples * ratio) + 2) { primed = false; return false; }
    return true;
}
std::array<float, 2> SpotifyAudioInput::nextSample()
{
    if (!primed) return {};
    const auto fraction = static_cast<float>(phase);
    const std::array<float, 2> output { previous[0] + fraction * (next[0] - previous[0]), previous[1] + fraction * (next[1] - previous[1]) };
    phase += ratio;
    while (phase >= 1)
    {
        previous = next;
        if (!pop(next)) { primed = false; return {}; }
        phase -= 1;
    }
    return output;
}
void SpotifyAudioInput::run()
{
    unsigned lastHeartbeat = heartbeat.load();
    double activeAt = 0, lastLaunchAt = -10000;
    while (!threadShouldExit())
    {
        const auto count = heartbeat.load();
        if (count != lastHeartbeat) { lastHeartbeat = count; activeAt = CaptureProtocol::now(); }
        const auto wantsAudio = [&]
        {
            const auto beats = heartbeat.load();
            if (beats != lastHeartbeat) { lastHeartbeat = beats; activeAt = CaptureProtocol::now(); }
            return captureParameter.load() > 0.5f && sourceParameter.load() > 0.5f && !offline.load()
                && CaptureProtocol::now() - activeAt < 1000;
        };
        if (!wantsAudio()) { wait(100); continue; }
        const auto startHelper = [&]
        {
            if (CaptureProtocol::now() - lastLaunchAt < 10000) return;
            lastLaunchAt = CaptureProtocol::now();
            message(launchCompanion() ? "Starting Spotify audio routing in the background..."
                : "Capture helper is missing. Install Reference Check Capture in ~/Applications.");
        };
        const auto key = CaptureProtocol::token(false);
        if (key.isEmpty()) { startHelper(); wait(500); continue; }
        juce::StreamingSocket socket;
        if (!socket.connect("127.0.0.1", CaptureProtocol::port, 250))
        { startHelper(); wait(500); continue; }
        CaptureProtocol::timeouts(socket);
        if (!CaptureProtocol::write(socket, key.toRawUTF8(), 64)) { wait(250); continue; }
        generation.fetch_add(1);
        double lastLease = 0;
        uint32_t sequence = 0;
        bool haveSequence = false;
        while (!threadShouldExit() && wantsAudio())
        {
            if (CaptureProtocol::now() - lastLease >= 150)
            {
                const uint32_t lease = CaptureProtocol::magic;
                if (!CaptureProtocol::write(socket, &lease, sizeof(lease))) break;
                lastLease = CaptureProtocol::now();
            }
            CaptureProtocol::Packet packet;
            if (!CaptureProtocol::read(socket, &packet.header, sizeof(packet.header), *this) || !CaptureProtocol::valid(packet.header)) break;
            if (packet.header.status != 0)
            {
                message("Capture setup failed (" + juce::String(packet.header.status) + "). Check the capture app and macOS audio-recording permission.");
                break;
            }
            if (packet.header.frames > 0)
            {
                if (!CaptureProtocol::read(socket, packet.audio.data(), static_cast<int>(packet.header.frames * 2 * sizeof(float)), *this)) break;
                if (haveSequence && packet.header.sequence != sequence + 1) generation.fetch_add(1);
                sequence = packet.header.sequence; haveSequence = true;
            }
            if (!acceptPacket(packet)) { message("Invalid audio from capture app; routing stopped."); break; }
            connected.store(true);
            message("Spotify is routed into the plugin. A/B and volume are local.");
        }
        connected.store(false); generation.fetch_add(1); socket.close();
        if (status().startsWith("Spotify is routed")) message("Routing stopped. Start Logic and check the capture app to reconnect.");
        wait(250);
    }
    connected.store(false);
}
