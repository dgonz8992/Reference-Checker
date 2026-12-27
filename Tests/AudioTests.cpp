#include "PluginProcessor.h"
#include "SpotifySearch.h"
#include <iostream>
#include <stdexcept>

static void check(bool passed, const char* message)
{
    if (!passed) throw std::runtime_error(message);
}
static void set(SpotifyABProcessor& p, const char* id, float value)
{
    auto* parameter = p.parameters.getParameter(id);
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}
static void run(SpotifyABProcessor& p, float input, float expected)
{
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    for (int block = 0; block < 6; ++block)
    {
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill(buffer.getWritePointer(ch), input, 512);
        p.processBlock(buffer, midi);
    }
    for (int ch = 0; ch < 2; ++ch)
        if (std::abs(buffer.getSample(ch, 511) - expected) >= 0.0015f)
        {
            std::cerr << "Expected " << expected << ", got " << buffer.getSample(ch, 511) << '\n';
            check(false, "Unexpected output sample");
        }
}
struct SpotifyAudioInputTestAccess
{
    static void connect(SpotifyAudioInput& input)
    {
        input.stopThread(3000);
        input.connected.store(true);
    }
    static void run()
    {
        std::atomic<float> capture { 0 }, source { 1 };
        SpotifyAudioInput input(capture, source);
        connect(input);
        input.prepare(48000);
        check(!input.beginBlock(512), "Empty capture FIFO should not play");
        CaptureProtocol::Packet packet;
        packet.header.frames = CaptureProtocol::maxFrames;
        packet.header.frames++;
        check(!input.acceptPacket(packet), "Oversized capture packet accepted");
        packet.header.frames--;
        packet.audio[0] = std::numeric_limits<float>::quiet_NaN();
        check(!input.acceptPacket(packet), "Nonfinite capture audio accepted");
        packet.audio[0] = 0;
        packet.header.signature = 0;
        check(!input.acceptPacket(packet), "Wrong capture signature accepted");
        packet.header.signature = CaptureProtocol::magic;
        for (const auto rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            input.generation.fetch_add(1);
            input.beginBlock(512);
            packet.header.sampleRate = rate;
            check(input.acceptPacket(packet), "Capture format change rejected");
            input.beginBlock(512); // Discard old-format samples before priming the new stream.
            for (size_t i = 0; i < packet.audio.size(); i += 2)
            { packet.audio[i] = 0.3f; packet.audio[i + 1] = -0.2f; }
            for (int i = 0; i < 100; ++i) check(input.acceptPacket(packet), "Valid capture packet rejected");
            for (int block = 0; block < 4; ++block)
            {
                check(input.beginBlock(512), "Primed capture did not play at supported sample rate");
                for (int i = 0; i < 512; ++i)
                {
                    auto sample = input.nextSample();
                    check(std::abs(sample[0] - 0.3f) < 1e-6f && std::abs(sample[1] + 0.2f) < 1e-6f,
                          "Capture resampling lost channel identity or amplitude");
                }
            }
        }
        input.connected.store(false);
        check(!input.beginBlock(512), "Disconnected capture must release B");
        check(std::abs(input.nextSample()[0]) < 1e-8f, "Disconnected capture emitted stale audio");

        SpotifyABProcessor processor;
        connect(processor.spotifyAudio);
        set(processor, "spotifyMode", 1);
        set(processor, "spotifyCapture", 1);
        set(processor, "spotifyVolume", 50);
        processor.prepareToPlay(48000, 512);
        packet.header.sampleRate = 48000;
        for (size_t i = 0; i < packet.audio.size(); i += 2)
        { packet.audio[i] = 0.6f; packet.audio[i + 1] = 0.6f; }
        for (int i = 0; i < 100; ++i) processor.spotifyAudio.acceptPacket(packet);
        ::run(processor, 0.25f, 0.25f); // A passes the mix while consuming Spotify silently.
        set(processor, "reference", 1);
        ::run(processor, 0.25f, 0.3f); // B gain is local, not an API volume request.
        set(processor, "monoMonitor", 1);
        ::run(processor, 0.25f, 0.3f);
        set(processor, "matchTrim4", -6); set(processor, "matchLocked4", 1);
        ::run(processor, 0.25f, 0.3f * juce::Decibels::decibelsToGain(-6.0f));
        processor.clearLoudnessMatch(); ::run(processor, 0.25f, 0.3f);
        set(processor, "monoMonitor", 0);
        set(processor, "stereoListen", 2);
        ::run(processor, 0.25f, 0.0f); // Captured identical L/R cancels in Side listening.
        set(processor, "stereoListen", 0);
        set(processor, "referenceBand", 5);
        ::run(processor, 0.25f, 0.0f); // Captured DC is rejected by B's high-frequency solo.
        processor.setNonRealtime(true);
        ::run(processor, 0.25f, 0.25f); // Spotify must never enter an offline bounce.
        processor.setNonRealtime(false);
        processor.spotifyAudio.connected.store(false);
        ::run(processor, 0.25f, 0.25f); // Losing capture fades back to the mix.
    }
};
struct SpotifyClientTestAccess
{
    static void previewSearch(SpotifyClient& client)
    {
        juce::ScopedLock lock(client.stateLock); client.state.connected = true;
        client.searchState.tracks.clear();
        client.searchState.tracks.add({ "spotify:track:0123456789ABCDEFGHIJKL", "Midnight City", "M83", 243000 });
        client.searchState.tracks.add({ "spotify:track:abcdefghijklmnopqrstuv", "Get Lucky", "Daft Punk, Pharrell Williams", 369000 });
    }
    static void searchTests()
    {
        std::atomic<float> mode {1}, listen {0}, volume {45}, follow {1};
        SpotifyClient client(mode, listen, volume, follow); client.stopThread(3000);
        client.shutdownCleanup = true; client.accessToken = "test-only-token";
        client.expiresAt = juce::Time::getMillisecondCounterHiRes() + 60000;
        client.state.connected = true; client.deviceAvailable = true; client.deviceID = "this-mac";
        client.hostPlaying.store(0);
        const juce::String uri = "spotify:track:0123456789ABCDEFGHIJKL", otherURI = "spotify:track:abcdefghijklmnopqrstuv";
        auto catalog = juce::JSON::parse(R"({"tracks":{"items":[
            {"uri":"spotify:track:0123456789ABCDEFGHIJKL","name":"Reference One","artists":[{"name":"First Artist"},{"name":"Second Artist"}],"duration_ms":180000},
            {"uri":"spotify:track:0123456789ABCDEFGHIJKL","name":"Duplicate","duration_ms":180000},
            {"uri":"https://invalid.example/track","name":"Invalid","duration_ms":180000},
            {"uri":"spotify:track:abcdefghijklmnopqrstuv","name":"Blocked","duration_ms":180000,"is_playable":false},
            {"uri":"spotify:track:abcdefghijklmnopqrstuv","name":"Local","duration_ms":180000,"is_local":true},
            {"uri":"spotify:track:abcdefghijklmnopqrstuv","name":"Restricted","duration_ms":180000,"restrictions":{"reason":"market"}},
            {"uri":"spotify:track:abcdefghijklmnopqrstuv","name":"Reference Two","artists":[{"name":"Another Artist"}],"duration_ms":200000,"restrictions":{}}
        ]}})");
        int statusCode = 200;
        juce::StringArray requests; juce::String lastBody, lastHeaders;
        client.requestOverride = [&](const juce::String& method, juce::URL url, const juce::String& headers)
        {
            requests.add(method + " " + url.toString(true)); lastBody = url.getPostData(); lastHeaders = headers;
            SpotifyClient::Response response; response.status = statusCode; response.json = catalog;
            response.headers.set("Retry-After", "2"); return response;
        };
        const auto pump = [&]
        {
            while (!client.queue.empty()) { auto task = std::move(client.queue.front()); client.queue.pop_front(); task(); }
        };
        client.searchTracks(juce::String::fromUTF8("Björk & bass")); pump();
        auto result = client.searchSnapshot();
        check(!result.searching && result.error.isEmpty() && result.tracks.size() == 2, "Search parsing failed to filter malformed, duplicate or unavailable tracks");
        check(result.tracks[0].artist == "First Artist, Second Artist" && result.tracks[1].uri == otherURI, "Search lost artist or track identity");
        const juce::URL queryURL(requests[0].fromFirstOccurrenceOf(" ", false, false));
        check(queryURL.getParameterValues()[queryURL.getParameterNames().indexOf("q")] == juce::String::fromUTF8("Björk & bass"), "Search query encoding corrupted Unicode or ampersands");
        check(requests[0].contains("type=track&limit=10"), "Search requested the wrong result type or limit");
        requests.clear(); client.searchTracks("old"); client.searchTracks("new"); pump();
        check(requests.size() == 1 && requests[0].contains("q=new"), "Superseded searches were sent to Spotify");
        requests.clear(); client.searchTracks("cancel"); client.searchTracks({}); pump();
        check(requests.isEmpty() && client.searchSnapshot().tracks.isEmpty() && !client.searchSnapshot().searching, "Clearing search did not cancel pending results");
        statusCode = 403; client.searchTracks("denied"); pump();
        check(client.searchSnapshot().error.contains("403") && client.searchSnapshot().tracks.isEmpty(), "Search failure retained stale results or hid its error");
        statusCode = 200; catalog = juce::JSON::parse("{}"); client.searchTracks("malformed"); pump();
        check(client.searchSnapshot().error.isNotEmpty(), "Malformed search response looked successful");
        statusCode = 429; client.searchTracks("rate limit"); pump();
        check(client.searchSnapshot().error == "Rate limited" && client.blockedUntil > juce::Time::getMillisecondCounterHiRes(), "Search did not honor Retry-After");
        requests.clear(); client.searchTracks("retry too early"); pump(); check(requests.isEmpty(), "Search ignored a rate-limit backoff");
        client.blockedUntil = 0; client.state.connected = false;
        client.searchTracks("logged out"); pump(); check(requests.isEmpty() && client.searchSnapshot().error == "Connect Spotify", "Logged-out search sent a request");
        client.state.connected = true;
        for (int i = 0; i < 16; ++i) client.enqueue([] {});
        client.searchTracks("busy"); check(!client.searchSnapshot().searching && client.searchSnapshot().error == "Busy", "Full request queue left search spinning"); pump();

        SpotifyClient::SearchTrack track {uri, "Reference One", "First Artist", 180000};
        requests.clear(); client.routeCaptureRequested.store(true); client.routeCaptureAvailable.store(false);
        client.playSearchTrack(track); pump(); check(requests.isEmpty() && !client.searchSnapshot().playSucceeded, "Search played externally before routing was ready");
        client.routeCaptureAvailable.store(true); statusCode = 204;
        const auto request = client.playSearchTrack(track); pump(); result = client.searchSnapshot();
        check(result.playSucceeded && result.completedPlay == request && !result.playPending, "Selected search result did not acknowledge playback");
        check(requests.size() == 2 && requests[0].contains("volume_percent=100&device_id=this-mac")
            && requests[1].contains("/me/player/play?device_id=this-mac"), "Search playback did not use local capture gain and active device");
        const auto body = juce::JSON::parse(lastBody);
        check(body["uris"].isArray() && body["uris"][0].toString() == uri && static_cast<int>(body["position_ms"]) == 0
            && lastHeaders.contains("Content-Type: application/json"), "Selected track was not sent as a valid Spotify playback JSON body");
        check(client.snapshot().playing && client.manualPlay && listen.load() < 0.5f, "Search playback changed A/B or failed to override stopped Logic transport");
        requests.clear(); client.nextSync = 0; client.syncMonitor();
        check(requests.isEmpty(), "Automatic sync reversed or restarted selected-track playback");
        auto other = track; other.uri = otherURI;
        client.playSearchTrack(other); client.playSearchTrack(track); pump();
        check(requests.size() == 1 && juce::JSON::parse(lastBody)["uris"][0].toString() == uri, "Superseded track selections played out of order");
        requests.clear(); statusCode = 403; const auto previousTitle = client.snapshot().track;
        client.playSearchTrack(other); pump();
        check(!client.searchSnapshot().playSucceeded && !client.searchSnapshot().playPending && client.snapshot().track == previousTitle, "Failed search playback changed track state");
        requests.clear(); track.uri = "https://example.com"; client.playSearchTrack(track); pump();
        check(requests.isEmpty(), "Search playback accepted an arbitrary URL");
        track.uri = uri; client.offline.store(true); client.playSearchTrack(track); pump();
        check(requests.isEmpty(), "Search playback ran during an offline bounce");
        client.offline.store(false); client.deviceAvailable = false; statusCode = 204;
        client.playSearchTrack(track); pump();
        check(!client.searchSnapshot().playSucceeded && requests.size() == 1 && requests[0].startsWith("GET"), "Search tried playing without an active Spotify device");
        client.accessToken.clear(); client.controlling = false;
    }
    static void run()
    {
        check(SpotifyClient::pkceChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk")
            == "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM", "PKCE RFC 7636 vector failed");
        check(SpotifyClient::callbackCode("/callback?code=abc&state=expected", "expected") == "abc", "Valid callback rejected");
        check(SpotifyClient::callbackCode("/callback?code=abc&state=forged", "expected").isEmpty(), "Forged OAuth state accepted");
        check(SpotifyClient::callbackCode("/other?code=abc&state=expected", "expected").isEmpty(), "Wrong callback path accepted");
        check(SpotifyClient::callbackCode("/callback?error=access_denied&state=expected", "expected").isEmpty(), "Denied callback accepted");
        std::atomic<float> mode { 1 }, listen { 0 }, volume { 45 }, follow { 0 };
        SpotifyClient client(mode, listen, volume, follow);
        client.stopThread(3000);
        client.accessToken = "test-only-token";
        client.expiresAt = juce::Time::getMillisecondCounterHiRes() + 60000;
        client.deviceAvailable = true;
        juce::StringArray requests;
        int responseCode = 204;
        juce::var playbackResponse;
        client.requestOverride = [&](const juce::String& method, juce::URL url, const juce::String&)
        {
            requests.add(method + " " + url.toString(true).fromFirstOccurrenceOf("/v1", false, false));
            SpotifyClient::Response response;
            response.status = method == "GET" && playbackResponse.isObject() ? 200 : responseCode;
            response.json = method == "GET" ? playbackResponse : juce::var{};
            return response;
        };
        const auto tick = [&] { client.nextSync = 0; client.syncMonitor(); };
        tick();
        check(requests.isEmpty(), "Connecting in A unexpectedly controlled Spotify");
        listen.store(1); tick();
        check(requests.size() == 2 && requests[0] == "PUT /me/player/volume?volume_percent=45"
            && requests[1] == "PUT /me/player/play", "B did not set volume and resume playback");
        check(client.monitorBActive.load(), "B did not mute the mix after Spotify acknowledged");
        requests.clear(); listen.store(0); tick();
        check(requests.size() == 1 && requests[0] == "PUT /me/player/volume?volume_percent=0", "A paused Spotify instead of muting it");
        check(!client.monitorBActive.load(), "A did not release the mix");
        requests.clear(); listen.store(1); tick();
        check(requests.size() == 1 && requests[0] == "PUT /me/player/volume?volume_percent=45", "Returning to B restarted playback");
        requests.clear(); follow.store(1); client.hostPlaying.store(0); tick();
        check(requests.contains("PUT /me/player/pause"), "Host stop did not pause Spotify");
        check(!client.monitorBActive.load(), "Paused Spotify kept the mix muted");
        requests.clear(); client.hostPlaying.store(1);
        client.lastHeartbeatAt = juce::Time::getMillisecondCounterHiRes(); tick();
        check(requests.contains("PUT /me/player/play"), "Host play did not resume Spotify");
        requests.clear(); client.manualPause = true; tick(); tick();
        check(!requests.contains("PUT /me/player/play"), "Manual pause was undone by an unchanged running host");
        check(!client.monitorBActive.load(), "Manual pause kept the mix muted");
        client.manualPause = false; tick();
        requests.clear(); volume.store(55); responseCode = 503; tick();
        check(!client.monitorBActive.load(), "Failed Spotify request did not release the mix");
        responseCode = 204; tick();
        check(client.monitorBActive.load(), "Spotify control did not recover");
        requests.clear(); client.offline.store(true); tick();
        check(requests.contains("PUT /me/player/pause"), "Offline render did not pause remote playback");
        check(!client.monitorBActive.load(), "Offline render kept B active");
        requests.clear();
        client.state.connected = true;
        client.state.canSeek = true;
        client.state.durationMs = 180000;
        client.performSeek(24000);
        check(requests.contains("PUT /me/player/seek?position_ms=24000"), "Scrubber did not send Spotify seek");
        check(client.snapshot().positionMs == 24000, "Successful seek did not update displayed position");
        client.performSeek(999999);
        check(requests.contains("PUT /me/player/seek?position_ms=179999"), "Seeking past the end could skip the song");
        client.performSeek(-100);
        check(requests.contains("PUT /me/player/seek?position_ms=0"), "Negative seek was not clamped");
        requests.clear(); client.state.canSeek = false;
        client.performSeek(4000);
        check(requests.isEmpty(), "Unavailable scrubber sent a seek request");
        client.state.canSeek = true; responseCode = 503;
        client.performSeek(4000);
        check(client.snapshot().positionMs == 0, "Failed seek changed the displayed position");
        // Reproduce a Pause click before the A/B controller has taken ownership.
        requests.clear(); responseCode = 204;
        client.offline.store(false); follow.store(0); listen.store(1); volume.store(37);
        client.controlling = false; client.lastB = false; client.lastPlaying = false;
        client.pause();
        auto pauseTask = std::move(client.queue.front()); client.queue.pop_front(); pauseTask();
        tick(); tick();
        check(!requests.contains("PUT /me/player/play"), "First Pause click was immediately undone by A/B initialization");
        check(requests.contains("PUT /me/player/volume?volume_percent=37"), "Volume changes were dropped while paused");
        check(!client.snapshot().playing, "Pause did not update transport icon state");
        // Spotify can briefly return its pre-command state after acknowledging Pause.
        playbackResponse = juce::JSON::parse(R"({
            "is_playing": true, "progress_ms": 1200,
            "item": { "name": "Reference", "duration_ms": 180000, "artists": [] },
            "device": { "id": "desktop-device", "name": "This Mac", "volume_percent": 99,
                        "supports_volume": true, "is_restricted": false }
        })");
        requests.clear(); client.pollPlayback(); tick();
        check(!client.snapshot().playing, "Stale playback polling undid the Pause icon");
        check(!requests.contains("PUT /me/player/play?device_id=desktop-device"), "Stale polling resumed manually paused Spotify");
        volume.store(12); tick();
        check(requests.contains("PUT /me/player/volume?volume_percent=12&device_id=desktop-device"), "Paused volume did not target the displayed Spotify device");
        // Pause must remain usable even on a Spotify device that rejects volume control.
        requests.clear(); client.volumeSupported = false;
        client.pause();
        auto task = std::move(client.queue.front()); client.queue.pop_front(); task(); tick();
        check(requests.contains("PUT /me/player/pause?device_id=desktop-device"), "Unsupported volume blocked Pause");
        const auto failure = client.snapshot().status;
        check(failure.contains("volume control"), "Unsupported volume error was not displayed");
        client.volumeSupported = true; tick();
        check(client.snapshot().status == failure, "Automatic sync immediately hid a volume error");
        // Explicit Play should work while Logic is stopped; the next host edge resumes transport follow.
        requests.clear(); follow.store(1); client.hostPlaying.store(0);
        client.play(); task = std::move(client.queue.front()); client.queue.pop_front(); task(); tick();
        check(requests.contains("PUT /me/player/play?device_id=desktop-device"), "Logic's stopped transport blocked an explicit Play click");
        check(client.snapshot().playing, "Play acknowledgement did not update the transport button");
        requests.clear(); client.togglePlayback();
        task = std::move(client.queue.front()); client.queue.pop_front(); task(); tick(); tick();
        check(!client.snapshot().playing, "Play/pause toggle did not remain paused");
        check(!requests.contains("PUT /me/player/play?device_id=desktop-device"), "Automatic sync reversed the explicit Pause toggle");

        // Captured audio uses local A/B gain and must not mute Spotify via its API.
        requests.clear(); client.routeCaptureRequested.store(true); client.routeCaptureAvailable.store(true);
        follow.store(0); listen.store(1); client.manualPause = false; client.manualPlay = false;
        client.captureVolumePrimed = false; tick();
        check(requests.contains("PUT /me/player/volume?volume_percent=100&device_id=desktop-device"), "Capture did not restore Spotify device gain");
        requests.clear(); listen.store(0); volume.store(20); tick(); tick();
        check(requests.isEmpty(), "Captured A/B or local gain unexpectedly changed Spotify device volume");
        client.routeCaptureAvailable.store(false); tick();
        check(requests.contains("PUT /me/player/pause?device_id=desktop-device"), "Lost capture did not pause Spotify");
        client.accessToken.clear();
    }
};

static double toneGain(SpotifyABProcessor& processor, double frequency)
{
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    double outputEnergy = 0, inputEnergy = 0;
    for (int block = 0; block < 96; ++block)
    {
        for (int sample = 0; sample < 512; ++sample)
        {
            const auto value = static_cast<float>(0.2 * std::sin(juce::MathConstants<double>::twoPi * frequency * (block * 512 + sample) / 48000));
            for (int channel = 0; channel < 2; ++channel) buffer.setSample(channel, sample, value);
            if (block >= 48) inputEnergy += value * value;
        }
        processor.processBlock(buffer, midi);
        if (block >= 48)
            for (int sample = 0; sample < 512; ++sample)
            {
                const auto value = buffer.getSample(0, sample);
                check(std::isfinite(value), "Listening filter produced a non-finite sample");
                outputEnergy += value * value;
            }
    }
    return std::sqrt(outputEnergy / inputEnergy);
}

static void combinedBandTests()
{
    check(ListeningBands::clickedMask(0, 0, true) == 1, "Shift-click from Full Range did not select a band");
    check(ListeningBands::clickedMask(1, 1, true) == 3, "Shift-click did not add a band");
    check(ListeningBands::clickedMask(3, 0, true) == 2, "Shift-click did not remove one selected band");
    check(ListeningBands::clickedMask(1, 0, true) == 0, "Removing the last selected band did not restore Full Range");
    check(ListeningBands::clickedMask(3, 0, false) == 1 && ListeningBands::clickedMask(1, 0, false) == 0,
          "Regular click did not retain exclusive solo behavior");
    check(ListeningBands::groupsFor(3) == 2, "Adjacent bands were not merged into one range");
    SpotifyABProcessor processor; set(processor, "spotifyMode", 0);
    processor.prepareToPlay(48000, 512);
    set(processor, "mixBandMask", 3); // Subs + Lows = one 20–250 Hz band.
    const auto crossover = toneGain(processor, 80);
    check(crossover > 0.97 && crossover < 1.03, "Adjacent combined bands have a crossover dip or gain bump");
    check(toneGain(processor, 1000) < 0.006, "Combined range did not retain strict outer cutoffs");
    set(processor, "mixBandMask", 9); // Subs + Highs, leaving a gap.
    check(toneGain(processor, 40) > 0.95 && toneGain(processor, 4000) > 0.95, "Nonadjacent solos lost a selected band");
    check(toneGain(processor, 700) < 0.01, "Nonadjacent solos passed an unselected gap");
    set(processor, "referenceBandMask", 6);
    juce::MemoryBlock state; processor.getStateInformation(state);
    SpotifyABProcessor restored; restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(std::abs(restored.parameters.getRawParameterValue("mixBandMask")->load() - 9) < 0.001f
        && std::abs(restored.parameters.getRawParameterValue("referenceBandMask")->load() - 6) < 0.001f,
        "A/B combined solo choices did not survive session restore");
    set(processor, "mixBandMask", 31);
    for (const auto hz : { 80, 250, 2000, 8000 })
    {
        const auto gain = toneGain(processor, hz);
        check(gain > 0.97 && gain < 1.03, "All-band combination has an internal crossover artifact");
    }
    processor.setNonRealtime(true);
    check(std::abs(toneGain(processor, 700) - 1) < 0.0001, "Combined solos affected offline bounce");
}

static void bandTests()
{
    const double centers[] { 40, 140, 700, 4000, 12000 };
    const double rejected[] { 1000, 4000, 40, 100, 500 };
    const double lower[] { 20, 80, 250, 2000, 8000 }, upper[] { 80, 250, 2000, 8000, 20000 };
    for (int band = 1; band <= 5; ++band)
    {
        SpotifyABProcessor processor;
        set(processor, "mixBand", static_cast<float>(band));
        processor.prepareToPlay(48000, 512);
        check(toneGain(processor, centers[band - 1]) > 0.65, "Listening band rejected its center frequency");
        check(toneGain(processor, rejected[band - 1]) < 0.08, "Listening band did not suppress an out-of-band tone");
        check(toneGain(processor, lower[band - 1] * 0.5) < 0.006, "Solo lower edge failed 48 dB/octave rejection");
        if (upper[band - 1] * 2 < 24000)
            check(toneGain(processor, upper[band - 1] * 2) < 0.006, "Solo upper edge failed 48 dB/octave rejection");
        processor.setNonRealtime(true);
        check(std::abs(toneGain(processor, rejected[band - 1]) - 1.0) < 0.0001, "Monitoring filter changed offline export");
    }
    juce::TemporaryFile file(juce::File::getCurrentWorkingDirectory().getChildFile("SpotifyAB-band-test.wav"));
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = file.getFile().createOutputStream();
    auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
    check(writer != nullptr, "Could not create band reference fixture");
    juce::AudioBuffer<float> tone(1, 48000);
    for (int sample = 0; sample < tone.getNumSamples(); ++sample)
        tone.setSample(0, sample, static_cast<float>(0.2 * std::sin(juce::MathConstants<double>::twoPi * 1000 * sample / 48000)));
    check(writer->writeFromAudioSampleBuffer(tone, 0, tone.getNumSamples()), "Could not write band reference fixture");
    writer.reset();
    SpotifyABProcessor processor;
    set(processor, "spotifyMode", 0); set(processor, "reference", 1); set(processor, "mixBand", 1);
    processor.prepareToPlay(48000, 512);
    check(processor.loadReference(file.getFile()).isEmpty(), "Could not load band reference fixture");
    check(toneGain(processor, 1000) > 0.99, "A's listening band affected B's full-range reference");
    set(processor, "referenceBand", 1);
    check(toneGain(processor, 1000) < 0.02, "B's selected band was not applied to the reference file");
    set(processor, "referenceBandMask", 5);
    check(toneGain(processor, 1000) > 0.99, "B's combined solos lost a selected band");
    set(processor, "referenceBandMask", 9);
    check(toneGain(processor, 1000) < 0.02, "B's combined solos passed an unselected gap");
    set(processor, "referenceBandMask", -1);
    set(processor, "mixBand", 0); set(processor, "reference", 0);
    check(toneGain(processor, 1000) > 0.99, "B's listening band affected A's full-range mix");
    set(processor, "mixBand", 4); set(processor, "referenceBand", 5);
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    SpotifyABProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(static_cast<int>(restored.parameters.getRawParameterValue("mixBand")->load()) == 4
          && static_cast<int>(restored.parameters.getRawParameterValue("referenceBand")->load()) == 5, "Listening bands were not restored with the session");
    // Low sample rates must safely limit the upper edge or silence unavailable bands.
    ListeningBands filters;
    filters.prepare(11025, 5);
    for (int sample = 0; sample < 100; ++sample)
    {
        filters.nextSample();
        check(std::abs(filters.process(0, 0.2f)) < 1.0e-9f, "Unavailable high band was not safely silenced");
    }
}

static void multipleReferenceTests()
{
    std::array<std::unique_ptr<juce::TemporaryFile>, 4> fixtures;
    juce::Array<juce::File> files;
    const int rates[] { 22050, 44100, 48000, 96000 };
    for (int i = 0; i < 4; ++i)
    {
        fixtures[static_cast<size_t>(i)] = std::make_unique<juce::TemporaryFile>(
            juce::File::getCurrentWorkingDirectory().getChildFile("reference-slot-" + juce::String(i) + ".wav"));
        files.add(fixtures[static_cast<size_t>(i)]->getFile());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = files[i].createOutputStream();
        auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(rates[i]).withNumChannels(1).withBitsPerSample(24));
        check(writer != nullptr, "Could not create reference-slot fixture");
        juce::AudioBuffer<float> audio(1, rates[i]);
        juce::FloatVectorOperations::fill(audio.getWritePointer(0), 0.1f * static_cast<float>(i + 1), audio.getNumSamples());
        check(writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()), "Could not write reference-slot fixture");
    }
    SpotifyABProcessor processor;
    set(processor, "spotifyMode", 0); set(processor, "reference", 1);
    processor.prepareToPlay(48000, 512);
    check(processor.loadReferences(files).isEmpty(), "Could not batch-load four references");
    check(processor.referenceNames().size() == 4, "Reference menu does not contain four slots");
    run(processor, 0.05f, 0.1f);
    const auto firstPosition = processor.progress.load();
    for (int i = 1; i < 4; ++i)
    {
        set(processor, "referenceSlot", static_cast<float>(i));
        run(processor, 0.05f, 0.1f * static_cast<float>(i + 1));
        check(processor.referenceName() == files[i].getFileName(), "Selected reference name is incorrect");
    }
    set(processor, "referenceSlot", 0); run(processor, 0.05f, 0.1f);
    check(processor.progress.load() > firstPosition + 0.03f, "Switching references restarted its saved play position");
    set(processor, "referenceSlot", 3);
    juce::AudioBuffer<float> transition(2, 512); transition.clear();
    juce::MidiBuffer midi;
    processor.processBlock(transition, midi);
    auto previous = 0.1f;
    for (int sample = 0; sample < transition.getNumSamples(); ++sample)
    {
        const auto current = transition.getSample(0, sample);
        check(std::abs(current - previous) < 0.005f, "Reference switch introduced a hard audio step");
        previous = current;
    }
    run(processor, 0.05f, 0.4f);
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    SpotifyABProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    restored.prepareToPlay(48000, 512);
    run(restored, 0.05f, 0.4f);
    for (int i = 0; i < 4; ++i)
        check(restored.referenceName(i) == files[i].getFileName(), "A reference slot was lost on state restoration");
    juce::Array<juce::File> failedBatch { files[0], juce::File::getCurrentWorkingDirectory().getChildFile("missing-reference-file.wav") };
    check(processor.loadReferences(failedBatch).isNotEmpty(), "Invalid batch did not fail");
    run(processor, 0.05f, 0.4f);
    check(processor.referenceName(0) == files[0].getFileName(), "Failed batch replaced an existing slot");
    auto tooMany = files; tooMany.add(files[0]);
    check(processor.loadReferences(tooMany).isNotEmpty(), "More than four files were accepted");
    check(processor.loadReference(files[1]).isEmpty(), "Could not replace selected reference");
    run(processor, 0.05f, 0.2f);
    // A legacy single-reference session restores into slot 1 regardless of prior selection.
    auto legacy = processor.parameters.copyState();
    for (int i = 0; i < 4; ++i) legacy.removeProperty("referencePath" + juce::String(i), nullptr);
    legacy.setProperty("referencePath", files[2].getFullPathName(), nullptr);
    juce::AudioProcessor::copyXmlToBinary(*legacy.createXml(), state);
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    run(restored, 0.05f, 0.3f);
    check(static_cast<int>(restored.parameters.getRawParameterValue("referenceSlot")->load()) == 0, "Legacy reference did not select slot 1");
    set(restored, "referenceSlot", 1);
    run(restored, 0.05f, 0.05f); // Empty selected slots leave the mix audible.
}

static std::array<float, 2> constantOutput(SpotifyABProcessor& processor, float left, float right, int channels = 2)
{
    juce::AudioBuffer<float> audio(channels, 512);
    juce::MidiBuffer midi;
    for (int block = 0; block < 6; ++block)
    {
        juce::FloatVectorOperations::fill(audio.getWritePointer(0), left, 512);
        if (channels == 2) juce::FloatVectorOperations::fill(audio.getWritePointer(1), right, 512);
        processor.processBlock(audio, midi);
    }
    return { audio.getSample(0, 511), audio.getSample(channels - 1, 511) };
}
static void monoTests()
{
    const auto near = [](float actual, float expected) { return std::abs(actual - expected) < 0.00001f; };
    SpotifyABProcessor processor;
    processor.prepareToPlay(48000, 512);
    auto output = constantOutput(processor, 0.6f, -0.2f);
    check(near(output[0], 0.6f) && near(output[1], -0.2f), "Mono-off changed the stereo mix");
    set(processor, "monoMonitor", 1);
    output = constantOutput(processor, 0.6f, -0.2f);
    check(near(output[0], 0.2f) && near(output[1], 0.2f), "Mono monitoring did not average left and right");
    output = constantOutput(processor, 0.5f, 0.5f);
    check(near(output[0], 0.5f) && near(output[1], 0.5f), "Mono monitoring boosted a centered signal");
    output = constantOutput(processor, 0.5f, -0.5f);
    check(near(output[0], 0) && near(output[1], 0), "Mono monitoring failed the anti-phase cancellation check");
    processor.setNonRealtime(true);
    output = constantOutput(processor, 0.6f, -0.2f);
    check(near(output[0], 0.6f) && near(output[1], -0.2f), "Mono monitoring changed offline export");
    processor.setNonRealtime(false);
    juce::MemoryBlock state; processor.getStateInformation(state);
    SpotifyABProcessor restored; restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    restored.prepareToPlay(48000, 512);
    output = constantOutput(restored, 0.6f, -0.2f);
    check(near(output[0], 0.2f) && near(output[1], 0.2f), "Mono monitoring was not saved with the session");

    juce::TemporaryFile file(juce::File::getCurrentWorkingDirectory().getChildFile("stereo-to-mono-reference.wav"));
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = file.getFile().createOutputStream();
    auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(2).withBitsPerSample(24));
    check(writer != nullptr, "Could not create stereo reference fixture");
    juce::AudioBuffer<float> audio(2, 4800);
    juce::FloatVectorOperations::fill(audio.getWritePointer(0), 0.8f, 4800);
    juce::FloatVectorOperations::fill(audio.getWritePointer(1), -0.2f, 4800);
    check(writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()), "Could not write stereo reference fixture");
    writer.reset();
    set(processor, "spotifyMode", 0); set(processor, "reference", 1);
    check(processor.loadReference(file.getFile()).isEmpty(), "Could not load stereo reference fixture");
    output = constantOutput(processor, 0, 0);
    check(near(output[0], 0.3f) && near(output[1], 0.3f), "Mono monitoring did not fold the local reference");
    set(processor, "monoMonitor", 0);
    output = constantOutput(processor, 0, 0);
    check(near(output[0], 0.8f) && near(output[1], -0.2f), "Mono-off did not preserve the stereo reference");
    auto layout = processor.getBusesLayout();
    layout.inputBuses.set(0, juce::AudioChannelSet::mono());
    layout.outputBuses.set(0, juce::AudioChannelSet::mono());
    check(processor.setBusesLayout(layout), "Plugin rejected a mono track");
    processor.prepareToPlay(48000, 512);
    output = constantOutput(processor, 0, 0, 1);
    check(near(output[0], 0.3f), "Mono track dropped one side of a stereo reference");
    set(processor, "reference", 0);
    output = constantOutput(processor, 0.25f, 0, 1);
    check(near(output[0], 0.25f), "Mono-track mix passthrough failed");
    layout.outputBuses.set(0, juce::AudioChannelSet::stereo());
    check(!processor.isBusesLayoutSupported(layout), "Mismatched input/output layout was accepted");
}

static void spectrumTests()
{
    SpectrumAnalysis analysis;
    SpectrumFeed::Frame frame;
    frame.sampleRate = 48000; frame.context = 0;
    constexpr int bin = 64;
    for (int i = 0; i < SpectrumFeed::size; ++i)
    {
        const auto tone = static_cast<float>(0.5 * std::sin(juce::MathConstants<double>::twoPi * bin * i / SpectrumFeed::size));
        frame.left[static_cast<size_t>(i)] = tone;
        frame.right[static_cast<size_t>(i)] = -tone;
    }
    analysis.process(frame);
    check(std::abs(analysis.liveDb[bin] + 6.0206f) < 0.05f, "Spectrum amplitude calibration failed or stereo phase cancelled");
    const auto peak = std::distance(analysis.liveDb.begin(), std::max_element(analysis.liveDb.begin(), analysis.liveDb.end()));
    check(peak == bin, "Spectrum peak was at the wrong frequency");
    frame.left.fill(0); frame.right.fill(0);
    for (int i = 0; i < 16; ++i) analysis.process(frame);
    check(analysis.averageDb[bin] > analysis.liveDb[bin] + 10, "Averaged spectrum did not decay more slowly than the live trace");
    frame.context = 1; analysis.process(frame);
    check(analysis.averageDb[bin] < -99, "Spectrum average leaked across A/B changes");
    frame.sampleRate = 96000; analysis.process(frame);
    check(std::abs(analysis.sampleRate - 96000) < 0.01, "Spectrum ignored sample-rate changes");
    for (auto value : analysis.liveDb) check(std::isfinite(value), "Spectrum produced non-finite levels on silence");
    SpectrumFeed feed;
    feed.prepare(48000);
    juce::AudioBuffer<float> audio(2, SpectrumFeed::size);
    juce::FloatVectorOperations::fill(audio.getWritePointer(0), 0.25f, audio.getNumSamples());
    juce::FloatVectorOperations::fill(audio.getWritePointer(1), -0.25f, audio.getNumSamples());
    feed.push(audio, 0);
    check(!feed.pop(frame), "Closed-editor spectrum feed produced frames");
    feed.enabled.store(true); feed.push(audio, 5);
    check(feed.pop(frame), "Spectrum capture did not produce a complete frame");
    check(frame.context == 5 && std::abs(frame.left[100] - 0.25f) < 0.000001f
          && std::abs(frame.right[100] + 0.25f) < 0.000001f, "Spectrum capture changed channels or context");
    for (int i = 0; i < 100; ++i) feed.push(audio, 5);
    int queued = 0; while (feed.pop(frame)) ++queued;
    check(queued > 0 && queued <= 4, "Spectrum capture did not bound its visual queue");
    SpotifyABProcessor processor;
    processor.prepareToPlay(48000, 512); processor.spectrumFeed.enabled.store(true);
    constantOutput(processor, 0.6f, -0.2f); constantOutput(processor, 0.6f, -0.2f);
    check(processor.spectrumFeed.pop(frame), "Processor did not feed the analyzer");
    check(std::abs(frame.left[100] - 0.6f) < 0.00001f && std::abs(frame.right[100] + 0.2f) < 0.00001f,
          "Analyzer capture did not reflect monitored output");
    while (processor.spectrumFeed.pop(frame)) {}
    processor.setNonRealtime(true); constantOutput(processor, 0.6f, -0.2f); constantOutput(processor, 0.6f, -0.2f);
    check(!processor.spectrumFeed.pop(frame), "Offline render fed the monitoring spectrum");
}

static void loudnessAndStereoTests()
{
    const auto tone = [](int channels, double amplitude, bool opposite = false)
    {
        std::vector<float> samples(static_cast<size_t>(48000 * 4 * channels));
        for (int i = 0; i < 48000 * 4; ++i)
            for (int ch = 0; ch < channels; ++ch)
                samples[static_cast<size_t>(i * channels + ch)] = static_cast<float>(amplitude * std::sin(juce::MathConstants<double>::twoPi * 1000 * i / 48000) * (opposite && ch == 1 ? -1 : 1));
        return samples;
    };
    LoudnessStereoAnalysis analysis;
    check(analysis.prepare(48000, 1), "Mono loudness initialization failed");
    auto mono = tone(1, 0.1); check(analysis.process(mono.data(), 48000 * 4), "Mono loudness processing failed");
    auto values = analysis.readings();
    check(std::abs(values.momentary + 23) < 0.1 && std::abs(values.shortTerm + 23) < 0.1
          && std::abs(values.integrated + 23) < 0.1, "LUFS calibration failed for -20 dBFS mono 1 kHz sine");
    analysis.prepare(48000, 2);
    auto stereo = tone(2, 0.1); analysis.process(stereo.data(), 48000 * 4); values = analysis.readings();
    check(std::abs(values.integrated + 20) < 0.1, "LUFS stereo channel summation failed");
    check(std::abs(values.truePeak + 20) < 0.2, "True-peak sine measurement failed");
    check(values.correlationValid && std::abs(values.correlation - 1) < 0.00001, "In-phase stereo correlation failed");
    check(!std::isfinite(values.sideRms), "Centered source contained Side energy");
    analysis.prepare(48000, 2);
    auto opposite = tone(2, 0.1, true); analysis.process(opposite.data(), 48000 * 4); values = analysis.readings();
    check(values.correlationValid && std::abs(values.correlation + 1) < 0.00001, "Opposite-phase stereo correlation failed");
    check(!std::isfinite(values.midRms), "Opposite-phase source contained Mid energy");
    analysis.prepare(48000, 2);
    auto independent = stereo;
    for (int i = 0; i < 48000 * 4; ++i)
        independent[static_cast<size_t>(i * 2 + 1)] = static_cast<float>(0.1 * std::sin(juce::MathConstants<double>::twoPi * 1500 * i / 48000));
    analysis.process(independent.data(), 48000 * 4);
    check(analysis.readings().correlationValid && std::abs(analysis.readings().correlation) < 0.001, "Independent stereo correlation was not near zero");
    analysis.prepare(48000, 2);
    auto intersample = stereo;
    for (int i = 0; i < 48000 * 4; ++i)
        for (int ch = 0; ch < 2; ++ch)
            intersample[static_cast<size_t>(i * 2 + ch)] = static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * i / 4 + juce::MathConstants<double>::pi / 4));
    analysis.process(intersample.data(), 48000 * 4);
    check(analysis.readings().truePeak > -1.0, "True peak did not detect an inter-sample peak above sample peak");

    auto quiet = tone(2, 0.000001);
    analysis.prepare(48000, 2); analysis.process(quiet.data(), 48000 * 4); values = analysis.readings();
    check(!std::isfinite(values.integrated) && std::isfinite(values.momentary), "Integrated absolute gating incorrectly affected Momentary LUFS");
    analysis.prepare(48000, 2);
    for (int i = 0; i < 3; ++i) analysis.process(stereo.data(), 48000 * 4);
    auto lower = tone(2, 0.00316227766);
    for (int i = 0; i < 3; ++i) analysis.process(lower.data(), 48000 * 4);
    check(std::abs(analysis.readings().integrated + 20) < 0.2, "Integrated relative gating included the quiet section");

    SpotifyABProcessor processor; processor.prepareToPlay(48000, 512);
    set(processor, "stereoListen", 1);
    auto output = constantOutput(processor, 0.6f, -0.2f);
    check(std::abs(output[0] - 0.2f) < 0.00001f && std::abs(output[1] - 0.2f) < 0.00001f, "Mid listening matrix failed");
    set(processor, "stereoListen", 2);
    output = constantOutput(processor, 0.6f, -0.2f);
    check(std::abs(output[0] - 0.4f) < 0.00001f && std::abs(output[1] - 0.4f) < 0.00001f, "Side listening matrix failed");
    output = constantOutput(processor, 0.5f, 0.5f);
    check(std::abs(output[0]) < 0.00001f && std::abs(output[1]) < 0.00001f, "Side listening retained the centered source");
    processor.setNonRealtime(true); output = constantOutput(processor, 0.6f, -0.2f);
    check(std::abs(output[0] - 0.6f) < 0.00001f && std::abs(output[1] + 0.2f) < 0.00001f, "Side listening affected offline export");
    juce::MemoryBlock state; processor.getStateInformation(state);
    SpotifyABProcessor restored; restored.setStateInformation(state.getData(), static_cast<int>(state.getSize())); restored.prepareToPlay(48000, 512);
    output = constantOutput(restored, 0.6f, -0.2f);
    check(std::abs(output[0] - 0.4f) < 0.00001f, "Side listening did not restore with the session");
    set(restored, "monoMonitor", 1); output = constantOutput(restored, 0.6f, -0.2f);
    check(std::abs(output[0] - 0.2f) < 0.00001f, "Mono and Side controls produced conflicting listening modes");
    MeterEngine engine; engine.prepare(48000);
    const auto waitFor = [&](const std::function<bool(const MeterReadings&)>& condition)
    {
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 2000;
        while (!condition(engine.snapshot()) && juce::Time::getMillisecondCounterHiRes() < deadline) juce::Thread::sleep(5);
        return condition(engine.snapshot());
    };
    for (int i = 0; i < 512 * 24; ++i) engine.push(0.2f, 0.2f, 2, 0);
    check(waitFor([](const MeterReadings& result) { return result.valid && result.context == 0; }), "Meter worker did not publish readings");
    for (int i = 0; i < 512 * 24; ++i) engine.push(0.2f, -0.2f, 2, 1);
    check(waitFor([](const MeterReadings& result) { return result.valid && result.context == 1 && result.seconds < 0.3; }), "Meter worker did not reset on A/B change");
    engine.reset(); check(waitFor([](const MeterReadings& result) { return !result.valid; }), "Reset did not clear integrated measurement");
    for (int i = 0; i < 512; ++i) engine.push(0, 0, 2, 3);
    check(waitFor([](const MeterReadings& result) { return result.context == 3 && !result.valid; }), "Spotify external mode displayed misleading meter data");
}

struct ComparisonTestAccess
{
    static void seed(ReferenceComparison& engine, ComparisonReadings value)
    {
        engine.stopThread(3000);
        value.revision = engine.revision.load(); value.updatedAt = juce::Time::getMillisecondCounterHiRes();
        juce::ScopedLock lock(engine.resultLock); engine.result = value;
    }
};
static void integratedAndScopeTests()
{
    IntegratedMeasurement measurement; measurement.prepare(48000, 2);
    std::array<float, 1024> a {}, b {};
    for (int block = 0; block < 300; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            const auto tone = static_cast<float>(0.1 * std::sin(juce::MathConstants<double>::twoPi * 1000 * (block * 512 + i) / 48000));
            a[static_cast<size_t>(i * 2)] = a[static_cast<size_t>(i * 2 + 1)] = tone;
            b[static_cast<size_t>(i * 2)] = b[static_cast<size_t>(i * 2 + 1)] = tone * 2;
        }
        measurement.process(a.data(), b.data(), 512, true, -6.0206f);
    }
    ComparisonReadings matched; measurement.appendTo(matched);
    check(std::abs(matched.mixIntegrated - matched.referenceIntegrated) < 0.03, "Integrated B did not include its locked match gain");
    measurement.process(a.data(), b.data(), 512, false, 0);
    ComparisonReadings unavailable; measurement.appendTo(unavailable);
    check(unavailable.mixMeasuredSeconds > matched.mixMeasuredSeconds && std::abs(unavailable.referenceMeasuredSeconds - matched.referenceMeasuredSeconds) < 1e-9,
          "Missing B interrupted A or recorded an unavailable reference");
    const auto mono = LoudnessStereoAnalysis::scopePoint(0.4f, 0.4f);
    const auto opposite = LoudnessStereoAnalysis::scopePoint(0.4f, -0.4f);
    check(std::abs(mono.x) < 1e-6f && mono.y > 0, "Goniometer mono signal is not vertical");
    check(std::abs(opposite.y) < 1e-6f && std::abs(opposite.x) > 0.1f, "Goniometer opposite-phase signal is not horizontal");
    check(LoudnessStereoAnalysis::scopePoint(1, 0).x < 0 && LoudnessStereoAnalysis::scopePoint(0, 1).x > 0, "Goniometer left/right orientation is reversed");
    LoudnessStereoAnalysis analysis; check(analysis.prepare(48000, 2), "Could not prepare scope analysis");
    for (int i = 0; i < 6; ++i) analysis.process(a.data(), 512);
    const auto scope = analysis.readings();
    check(scope.scopeCount == 512, "Goniometer trace did not populate");
    for (int i = 0; i < scope.scopeCount; ++i) check(std::abs(scope.scope[static_cast<size_t>(i)].x) < 1e-6f, "Goniometer trace changed a mono source's geometry");
}

static void comparisonTests()
{
    auto analysis = std::make_unique<ComparisonAnalysis>();
    std::array<float, 1024> a {}, b {};
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        analysis->prepare(rate, 2);
        juce::Random noise(1234);
        for (int block = 0; block < static_cast<int>(rate * 4 / 512); ++block)
        {
            for (size_t i = 0; i < a.size(); ++i) { a[i] = (noise.nextFloat() - 0.5f) * 0.15f; b[i] = a[i] * 2; }
            analysis->process(a.data(), b.data(), 512);
        }
        const auto value = analysis->readings();
        check(value.loudnessReady && value.spectrumReady, "Dual-source analysis did not warm up");
        check(std::abs(value.referenceLufs - value.mixLufs - 6.0206) < 0.03, "LUFS match did not detect known gain difference");
        for (int i = 0; i < ComparisonReadings::bands; ++i)
        {
            const auto j = static_cast<size_t>(i);
            check(std::abs(value.reference[j] - value.mix[j] - 6.0206f) < 0.04f, "A/B overlay did not preserve known gain difference");
        }
    }
    analysis->prepare(48000, 2);
    for (int block = 0; block < 400; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            const auto t = (block * 512 + i) / 48000.0;
            const auto low = static_cast<float>(0.15 * std::sin(juce::MathConstants<double>::twoPi * 100 * t));
            const auto high = static_cast<float>(0.15 * std::sin(juce::MathConstants<double>::twoPi * 4000 * t));
            a[static_cast<size_t>(i * 2)] = a[static_cast<size_t>(i * 2 + 1)] = low + high;
            b[static_cast<size_t>(i * 2)] = b[static_cast<size_t>(i * 2 + 1)] = low * 0.5f + high * 2;
        }
        analysis->process(a.data(), b.data(), 512);
    }
    const auto shaped = analysis->readings();
    const auto bandFor = [](double hz) { return static_cast<size_t>(std::llround(std::log(hz / 20) / std::log(1000.0) * (ComparisonReadings::bands - 1))); };
    check(std::abs(shaped.mix[bandFor(100)] - shaped.reference[bandFor(100)] - 6.0206f) < 0.1f,
          "Overlay lost the bass level difference");
    check(std::abs(shaped.reference[bandFor(4000)] - shaped.mix[bandFor(4000)] - 6.0206f) < 0.1f,
          "Overlay lost the treble level difference");
    analysis->prepare(48000, 1); a.fill(0); b.fill(0);
    for (int i = 0; i < 300; ++i) analysis->process(a.data(), b.data(), 512);
    check(!analysis->readings().loudnessReady, "Silence produced a valid loudness match");

    SpotifyABProcessor processor;
    set(processor, "spotifyMode", 0); processor.prepareToPlay(48000, 512);
    check(!processor.matchLoudness(), "Missing reference was loudness matched");
    ComparisonReadings value;
    value.identity = 0; value.loudnessReady = value.referenceAvailable = true;
    value.mixLufs = -20; value.referenceLufs = -14;
    ComparisonTestAccess::seed(processor.comparison, value);
    check(processor.matchLoudness() && processor.loudnessMatchLocked(), "Valid loudness match did not lock");
    check(std::abs(processor.loudnessMatchDb() + 6) < 0.001f, "Locked match gain has wrong sign");
    value.mixLufs = -30; ComparisonTestAccess::seed(processor.comparison, value);
    check(std::abs(processor.loudnessMatchDb() + 6) < 0.001f, "Locked match pumped with the music");
    set(processor, "referenceSlot", 1);
    check(!processor.loudnessMatchLocked(), "Match gain leaked into another reference slot");
    check(!processor.matchLoudness(), "Stale data from a different source could be matched");
    set(processor, "referenceSlot", 0);
    check(processor.loudnessMatchLocked(), "Returning to reference lost locked gain");
    juce::MemoryBlock state; processor.getStateInformation(state);
    SpotifyABProcessor restored; restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(restored.loudnessMatchLocked() && std::abs(restored.loudnessMatchDb() + 6) < 0.001f, "Match did not survive session restore");
    processor.clearLoudnessMatch();
    check(!processor.loudnessMatchLocked() && std::abs(processor.loudnessMatchDb()) < 0.001f, "Clear did not remove match gain");
    value.identity = 0; value.mixLufs = 5; value.referenceLufs = -40;
    ComparisonTestAccess::seed(processor.comparison, value); processor.matchLoudness();
    check(std::abs(processor.loudnessMatchDb() - 24) < 0.001f, "Extreme match gain was not bounded");
    set(processor, "spotifyMode", 1);
    value.identity = 4; value.referenceGain = 0.5f;
    ComparisonTestAccess::seed(processor.comparison, value);
    check(!processor.matchLoudness(), "External Spotify was loudness matched");
    set(processor, "spotifyCapture", 1);
    check(processor.matchLoudness(), "Routed Spotify could not be loudness matched");
    processor.setNonRealtime(true); ::run(processor, 0.25f, 0.25f);
}

static void comparisonPipelineTests()
{
    juce::TemporaryFile file(juce::File::getCurrentWorkingDirectory().getChildFile("comparison-pipeline.wav"));
    juce::AudioBuffer<float> reference(1, 48000);
    juce::Random noise(4321);
    for (int i = 0; i < 48000; ++i) reference.setSample(0, i, (noise.nextFloat() - 0.5f) * 0.3f);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = file.getFile().createOutputStream();
    auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
    check(writer && writer->writeFromAudioSampleBuffer(reference, 0, 48000), "Could not write comparison fixture"); writer.reset();
    SpotifyABProcessor processor; set(processor, "spotifyMode", 0);
    processor.prepareToPlay(48000, 512);
    check(processor.loadReference(file.getFile()).isEmpty(), "Could not load comparison fixture");
    juce::AudioBuffer<float> buffer(2, 512); juce::MidiBuffer midi;
    const auto revision = processor.comparison.revision.load();
    processor.comparison.startIntegrated();
    for (int block = 0; block < 400; ++block)
    {
        for (int i = 0; i < 512; ++i)
            for (int ch = 0; ch < 2; ++ch) buffer.setSample(ch, i, reference.getSample(0, (block * 512 + i) % 48000) * 0.5f);
        if (block == 120) processor.comparison.pauseIntegrated();
        if (block == 250) processor.comparison.startIntegrated();
        if (block == 200) set(processor, "reference", 1);
        if (block == 250) { set(processor, "mixBand", 3); set(processor, "referenceBand", 4); set(processor, "monoMonitor", 1); }
        processor.processBlock(buffer, midi);
        if (block % 8 == 0) juce::Thread::sleep(2);
    }
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + 1500;
    while (processor.comparison.snapshot().seconds < 400 * 512 / 48000.0 && juce::Time::getMillisecondCounterHiRes() < deadline) juce::Thread::sleep(2);
    auto result = processor.comparison.snapshot();
    check(result.seconds >= 4 && result.loudnessReady && result.referenceAvailable, "Live comparison worker did not measure both sources");
    check(processor.comparison.revision.load() == revision, "A/B switching reset the comparison history");
    check(std::abs(result.mixMeasuredSeconds - 270 * 512 / 48000.0) < 0.001, "Integrated Start/Pause/Resume recorded the wrong duration");
    check(std::abs(result.referenceMeasuredSeconds - result.mixMeasuredSeconds) < 0.001, "A/B integrated timers disagree");
    check(std::abs(result.referenceIntegrated - result.mixIntegrated - 6.0206) < 0.03, "Simultaneous A/B integrated levels are incorrect");
    processor.comparison.pauseIntegrated();
    processor.comparison.resetSpectra();
    for (int block = 400; block < 405; ++block)
    {
        for (int i = 0; i < 512; ++i)
            for (int ch = 0; ch < 2; ++ch) buffer.setSample(ch, i, reference.getSample(0, (block * 512 + i) % 48000) * 0.5f);
        processor.processBlock(buffer, midi);
    }
    const auto heldDeadline = juce::Time::getMillisecondCounterHiRes() + 1500;
    while (processor.comparison.snapshot().seconds < 405 * 512 / 48000.0 && juce::Time::getMillisecondCounterHiRes() < heldDeadline) juce::Thread::sleep(2);
    const auto held = processor.comparison.snapshot();
    check(std::abs(held.mixMeasuredSeconds - result.mixMeasuredSeconds) < 0.001, "Paused integrated measurement continued recording");
    check(std::abs(held.mixIntegrated - result.mixIntegrated) < 0.001, "Spectrum reset cleared integrated LUFS");
    processor.comparison.resetIntegrated();
    const auto resetDeadline = juce::Time::getMillisecondCounterHiRes() + 1500;
    while (processor.comparison.snapshot().integrationRevision != processor.comparison.integrationRevision.load() && juce::Time::getMillisecondCounterHiRes() < resetDeadline) juce::Thread::sleep(2);
    const auto cleared = processor.comparison.snapshot();
    check(!std::isfinite(cleared.mixIntegrated) && !std::isfinite(cleared.referenceIntegrated) && cleared.mixMeasuredSeconds < 0.001, "Reset did not clear both integrated readings");
    check(cleared.seconds >= 4 && std::isfinite(cleared.mixMomentary), "Integrated reset interrupted live loudness metering");
    check(processor.matchLoudness(), "Live comparison could not lock loudness");
    check(std::abs(processor.loudnessMatchDb() + 6.0f) < 0.11f, "Live reference matching measured wrong correction");
    check(processor.matchLoudness() && std::abs(processor.loudnessMatchDb() + 6) < 0.11f, "Re-matching compounded an existing gain offset");
    juce::MemoryBlock state; processor.getStateInformation(state);
    SpotifyABProcessor restored; restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(restored.loudnessMatchLocked(), "Loading reference paths on restore erased the saved match");
    check(processor.loadReference(file.getFile()).isEmpty() && !processor.loudnessMatchLocked(), "Replacing a reference retained its old match");
    check(!processor.matchLoudness(), "Reset source accepted stale loudness data");
}

static juce::Button* findButton(juce::Component& component, const juce::String& name)
{
    if (auto* button = dynamic_cast<juce::Button*>(&component))
        if (button->getName() == name) return button;
    for (int i = 0; i < component.getNumChildComponents(); ++i)
        if (auto* button = findButton(*component.getChildComponent(i), name)) return button;
    return nullptr;
}

static void matchToggleTests()
{
    SpotifyABProcessor processor;
    set(processor, "spotifyMode", 0);
    set(processor, "matchLocked0", 1);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    auto* match = findButton(*editor, juce::String::fromUTF8("Match B → A"));
    check(match && match->getToggleState() && match->isEnabled(), "Locked match cannot be deselected without fresh measurements");
    match->onClick();
    check(!processor.loudnessMatchLocked(), "Clicking the selected match did not remove the trim");
    check(!match->getToggleState(), "Match button stayed selected after removing the trim");
}

static void spotifySourceSelectionTests()
{
    SpotifyABProcessor processor;
    set(processor, "spotifyMode", 0); set(processor, "spotifyCapture", 0);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    auto* source = findButton(*editor, "Spotify");
    auto* settings = findButton(*editor, "Connect Spotify");
    auto* mono = findButton(*editor, "Mono");
    check(source && settings && mono, "Spotify source/settings controls are missing");
    source->onClick();
    check(processor.parameters.getRawParameterValue("spotifyMode")->load() > 0.5f, "Spotify selector did not change the source");
    check(processor.parameters.getRawParameterValue("spotifyCapture")->load() < 0.5f, "Source selection activated routing");
    check(mono->getParentComponent()->isVisible() && settings->isVisible(), "Source selection unexpectedly opened settings");
    settings->onClick();
    check(!mono->getParentComponent()->isVisible() && findButton(*editor, "Back to A/B")->isVisible(), "Header Connect Spotify did not open settings");
    check(processor.parameters.getRawParameterValue("spotifyCapture")->load() < 0.5f, "Opening settings activated routing");
}

static void preview()
{
    SpotifyABProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    const auto save = [&](const char* name)
    {
        auto file = juce::File::getCurrentWorkingDirectory().getChildFile(name);
        file.deleteFile();
        auto output = file.createOutputStream();
        check(output != nullptr, "Could not create preview file");
        check(juce::PNGImageFormat{}.writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds(), true, 2.0f), *output), "Could not render editor preview");
    };
    save("SpotifyAB-main.png");
    if (auto* button = findButton(*editor, "Connect Spotify")) button->onClick();
    save("SpotifyAB-settings.png");
    editor.reset();
    set(processor, "spotifyMode", 0);
    juce::TemporaryFile previewFile(juce::File::getCurrentWorkingDirectory().getChildFile("comparison-preview.wav"));
    juce::AudioBuffer<float> previewAudio(1, 48000);
    juce::Random previewNoise(321);
    for (int i = 0; i < 48000; ++i)
    {
        const auto t = i / 48000.0;
        previewAudio.setSample(0, i, static_cast<float>(0.28 * std::sin(juce::MathConstants<double>::twoPi * 55 * t)
            + 0.06 * std::sin(juce::MathConstants<double>::twoPi * 440 * t)
            + 0.10 * std::sin(juce::MathConstants<double>::twoPi * 3500 * t)) + (previewNoise.nextFloat() - 0.5f) * 0.06f);
    }
    juce::WavAudioFormat previewWav;
    std::unique_ptr<juce::OutputStream> previewStream = previewFile.getFile().createOutputStream();
    auto previewWriter = previewWav.createWriterFor(previewStream, juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
    check(previewWriter && previewWriter->writeFromAudioSampleBuffer(previewAudio, 0, 48000), "Could not write preview reference"); previewWriter.reset();
    check(processor.loadReference(previewFile.getFile()).isEmpty(), "Could not load preview reference");
    editor.reset(processor.createEditor());
    save("SpotifyAB-reference.png");
    for (int i = 0; i < editor->getNumChildComponents(); ++i)
        if (auto* button = dynamic_cast<juce::Button*>(editor->getChildComponent(i)))
            if (button->getName() == "Spectral Analysis") button->onClick();
    juce::Desktop::getInstance().getAnimator().cancelAllAnimations(true);
    save("ReferenceCheck-analysis-card.png");
    processor.prepareToPlay(48000, 512);
    processor.comparison.startIntegrated();
    ComparisonDisplay* display = nullptr;
    const std::function<void(juce::Component&)> findDisplay = [&](juce::Component& component)
    {
        if (auto* candidate = dynamic_cast<ComparisonDisplay*>(&component)) display = candidate;
        for (int i = 0; i < component.getNumChildComponents(); ++i) findDisplay(*component.getChildComponent(i));
    };
    findDisplay(*editor);
    juce::Random random(1234);
    juce::AudioBuffer<float> signal(2, 512);
    juce::MidiBuffer midi;
    for (int block = 0; block < 400; ++block)
    {
        for (int sample = 0; sample < signal.getNumSamples(); ++sample)
        {
            const auto t = (block * 512 + sample) / 48000.0;
            auto value = static_cast<float>(0.28 * std::sin(juce::MathConstants<double>::twoPi * 55 * t)
                + 0.14 * std::sin(juce::MathConstants<double>::twoPi * 440 * t)
                + 0.04 * std::sin(juce::MathConstants<double>::twoPi * 3500 * t)) + (random.nextFloat() - 0.5f) * 0.06f;
            if (block > 350) value *= 0.3f;
            signal.setSample(0, sample, value); signal.setSample(1, sample, value);
        }
        processor.processBlock(signal, midi);
        if (display != nullptr) display->update();
        juce::Thread::sleep(1);
    }
    save("ReferenceCheck-spectrum.png");
    const auto showTab = [&](const char* name)
    {
        for (int i = 0; i < editor->getNumChildComponents(); ++i)
            if (auto* button = dynamic_cast<juce::Button*>(editor->getChildComponent(i)))
                if (button->getName() == name) button->onClick();
        juce::Desktop::getInstance().getAnimator().cancelAllAnimations(true);
    };
    processor.matchLoudness();
    editor.reset(); editor.reset(processor.createEditor());
    save("ReferenceCheck-matched.png");
    showTab("Spectral Analysis"); findDisplay(*editor);
    if (display)
    {
        display->update(); save("ReferenceCheck-overlay.png");
        const auto plotWidth = static_cast<float>(display->getWidth() - 61);
        const juce::Point<float> position(43 + static_cast<float>(std::log(440.0 / 20) / std::log(1000.0)) * plotWidth, 200);
        const auto time = juce::Time::getCurrentTime();
        const juce::MouseEvent hover(juce::Desktop::getInstance().getMainMouseSource(), position, {}, 0, 0, 0, 0, 0, display, display, time, position, time, 0, false);
        display->mouseMove(hover); save("ReferenceCheck-overlay-hover.png");
        const auto edge = hover.withNewPosition(juce::Point<float>(43 + plotWidth - 0.5f, 200));
        display->mouseMove(edge); save("ReferenceCheck-overlay-hover-edge.png");
        display->mouseExit(edge);
    }
    const std::function<void(juce::Component&)> updateMeters = [&](juce::Component& component)
    {
        if (auto* card = dynamic_cast<DualLoudnessDisplay*>(&component)) card->update();
        if (auto* card = dynamic_cast<StereoDisplay*>(&component)) card->update();
        for (int i = 0; i < component.getNumChildComponents(); ++i) updateMeters(*component.getChildComponent(i));
    };
    showTab("Loudness"); updateMeters(*editor); save("ReferenceCheck-loudness.png");
    showTab("Stereo Analysis");
    for (int block = 0; block < 36; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            const auto t = (block * 512 + i) / 48000.0;
            const auto m = static_cast<float>(0.18 * std::sin(juce::MathConstants<double>::twoPi * 220 * t) + 0.04 * std::sin(juce::MathConstants<double>::twoPi * 660 * t));
            const auto s = static_cast<float>(0.14 * std::cos(juce::MathConstants<double>::twoPi * 330 * t) + 0.025 * std::sin(juce::MathConstants<double>::twoPi * 1320 * t));
            signal.setSample(0, i, m + s); signal.setSample(1, i, m - s);
        }
        processor.processBlock(signal, midi); juce::Thread::sleep(15); updateMeters(*editor);
    }
    save("ReferenceCheck-stereo.png");
    set(processor, "mixBand", 1);
    set(processor, "referenceBand", 3);
    editor.reset();
    editor.reset(processor.createEditor());
    save("SpotifyAB-frequency-solos.png");
    editor.reset(); set(processor, "spotifyMode", 1); SpotifyClientTestAccess::previewSearch(processor.spotify);
    editor.reset(processor.createEditor());
    if (auto* button = findButton(*editor, "Search Spotify")) button->onClick();
    for (int i = 0; i < editor->getNumChildComponents(); ++i)
        if (auto* panel = dynamic_cast<SpotifySearchPanel*>(editor->getChildComponent(i)))
            for (int j = 0; j < panel->getNumChildComponents(); ++j)
                if (auto* field = dynamic_cast<juce::TextEditor*>(panel->getChildComponent(j))) field->setText("Reference", false);
    juce::Thread::sleep(110); juce::Timer::callPendingTimersSynchronously();
    save("ReferenceCheck-spotify-search.png");
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto file = juce::File::getCurrentWorkingDirectory()
        .getNonexistentChildFile("SpotifyAB-test", ".wav");
    try
    {
        if (argc > 1 && juce::String(argv[1]) == "--preview")
        {
            preview();
            return 0;
        }
        SpotifyClientTestAccess::run();
        SpotifyClientTestAccess::searchTests();
        SpotifyAudioInputTestAccess::run();
        integratedAndScopeTests();
        comparisonTests();
        comparisonPipelineTests();
        matchToggleTests();
        spotifySourceSelectionTests();
        bandTests();
        combinedBandTests();
        multipleReferenceTests();
        monoTests();
        spectrumTests();
        loudnessAndStereoTests();
        SpotifyABProcessor processor;
        set(processor, "spotifyMode", 0);
        processor.prepareToPlay(48000, 512);
        run(processor, 0.25f, 0.25f);
        set(processor, "reference", 1);
        run(processor, 0.25f, 0.25f); // Missing reference must not mute the mix.
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(44100).withNumChannels(1).withBitsPerSample(16));
        check(writer != nullptr, "Could not create test file");
        juce::AudioBuffer<float> reference(1, 4410);
        juce::FloatVectorOperations::fill(reference.getWritePointer(0), 0.5f, 4410);
        check(writer->writeFromAudioSampleBuffer(reference, 0, 4410), "Could not write test file");
        writer.reset();
        check(processor.loadReference(file).isEmpty(), "Could not load reference");
        run(processor, 0.25f, 0.5f); // Mono to stereo, sample-rate conversion and loop wrap.
        for (int i = 0; i < 30; ++i) run(processor, 0.25f, 0.5f);
        processor.matchLevel();
        run(processor, 0.25f, 0.25f);
        set(processor, "spotifyMode", 1);
        run(processor, 0.25f, 0.25f); // Spotify unavailable: the mix must remain audible.
        set(processor, "spotifyMode", 0);
        processor.setNonRealtime(true);
        set(processor, "mixGain", -12);
        run(processor, 0.25f, 0.25f); // Offline export ignores monitoring gain and B.
        juce::MemoryBlock state;
        processor.getStateInformation(state);
        SpotifyABProcessor restored;
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        restored.prepareToPlay(48000, 512);
        run(restored, 0.25f, 0.25f);
        check(restored.referenceName() == file.getFileName(), "Reference path did not restore");
        file.deleteFile();
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        set(restored, "mixGain", 0);
        run(restored, 0.25f, 0.25f);
        std::cout << "PASS: mix passthrough, missing-file fallback, reference playback, looping, resampling, RMS matching, offline bounce, state restore, PKCE, OAuth callback validation, Spotify A/B and transport transitions\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        file.deleteFile();
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
