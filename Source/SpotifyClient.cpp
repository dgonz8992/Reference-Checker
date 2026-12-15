#include "SpotifyClient.h"

namespace
{
double now() { return juce::Time::getMillisecondCounterHiRes(); }
juce::String encoded(const juce::String& text) { return juce::URL::addEscapeChars(text, true); }
}

SpotifyClient::SpotifyClient(std::atomic<float>& mode, std::atomic<float>& listen,
                             std::atomic<float>& volume, std::atomic<float>& follow)
    : Thread("Spotify controls"), modeParameter(mode), listenParameter(listen),
      volumeParameter(volume), followParameter(follow)
{
    startThread();
}
SpotifyClient::~SpotifyClient()
{
    signalThreadShouldExit();
    notify();
    // The worker pauses playback and restores the configured volume before exiting.
    stopThread(15000);
}
SpotifyClient::Snapshot SpotifyClient::snapshot() const { juce::ScopedLock lock(stateLock); return state; }
void SpotifyClient::message(const juce::String& text) { juce::ScopedLock lock(stateLock); state.status = text; }
bool SpotifyClient::enqueue(std::function<void()> task)
{
    { juce::ScopedLock lock(queueLock); if (queue.size() >= 16) return false; queue.push_back(std::move(task)); }
    notify(); return true;
}
void SpotifyClient::connect(juce::String id)
{
    searchSerial.fetch_add(1); playSerial.fetch_add(1);
    { juce::ScopedLock lock(stateLock); searchState = {}; }
    enqueue([this, id] { authorise(id.trim()); });
}
void SpotifyClient::disconnect()
{
    searchSerial.fetch_add(1); playSerial.fetch_add(1);
    { juce::ScopedLock lock(stateLock); searchState = {}; }
    enqueue([this]
    {
        stopControl();
        SpotifyCredentials::remove(clientID);
        accessToken.clear(); refreshToken.clear(); clientID.clear(); deviceID.clear();
        deviceAvailable = false; volumeSupported = true;
        juce::ScopedLock lock(stateLock);
        state = Snapshot{};
        state.status = "Disconnected. Saved login removed from Keychain.";
    });
}
SpotifyClient::SearchSnapshot SpotifyClient::searchSnapshot() const { juce::ScopedLock lock(stateLock); return searchState; }
bool SpotifyClient::validTrackURI(const juce::String& uri)
{
    return uri.startsWith("spotify:track:") && uri.length() == 36
        && uri.substring(14).containsOnly("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
}
void SpotifyClient::searchTracks(juce::String query)
{
    query = query.trim().substring(0, 250);
    const auto serial = searchSerial.fetch_add(1) + 1;
    { juce::ScopedLock lock(stateLock); searchState.request = serial; searchState.searching = query.isNotEmpty(); searchState.tracks.clear(); searchState.error.clear(); }
    if (query.isEmpty()) return;
    if (!enqueue([this, query, serial] { if (serial == searchSerial.load()) performSearch(query, serial); }))
    { juce::ScopedLock lock(stateLock); searchState.searching = false; searchState.error = "Busy"; }
}
void SpotifyClient::performSearch(const juce::String& query, unsigned serial)
{
    juce::String error;
    juce::Array<SearchTrack> tracks;
    if (!snapshot().connected) error = "Connect Spotify";
    else
    {
        const auto response = api("GET", "/search?q=" + encoded(query) + "&type=track&limit=10");
        if (response.status == 200)
        {
            if (const auto* items = response.json["tracks"]["items"].getArray())
            {
                juce::StringArray seen;
                for (const auto& item : *items)
                {
                    const auto uri = item["uri"].toString(), title = item["name"].toString();
                    if (!validTrackURI(uri) || title.isEmpty() || seen.contains(uri) || static_cast<bool>(item["is_local"])
                        || (!item["is_playable"].isVoid() && !static_cast<bool>(item["is_playable"])) || item["restrictions"]["reason"].toString().isNotEmpty()) continue;
                    juce::StringArray artists;
                    if (const auto* names = item["artists"].getArray()) for (const auto& artist : *names) artists.add(artist["name"].toString());
                    const int duration = static_cast<int>(item["duration_ms"]);
                    if (duration <= 0) continue;
                    tracks.add({uri, title, artists.joinIntoString(", "), duration}); seen.add(uri);
                    if (tracks.size() == 10) break;
                }
            }
            else error = "Search response unavailable";
        }
        else if (response.status == 429 || now() < blockedUntil)
        {
            if (response.status == 429) blockedUntil = juce::jmax(blockedUntil, now() + juce::jmax(1, response.headers["Retry-After"].getIntValue()) * 1000.0);
            error = "Rate limited";
        }
        else error = response.status > 0 ? "Search failed (" + juce::String(response.status) + ")" : "Search unavailable";
    }
    juce::ScopedLock lock(stateLock);
    if (serial != searchSerial.load()) return;
    searchState.searching = false; searchState.tracks = std::move(tracks); searchState.error = error;
}
unsigned SpotifyClient::playSearchTrack(SearchTrack track)
{
    const auto serial = playSerial.fetch_add(1) + 1;
    { juce::ScopedLock lock(stateLock); searchState.playPending = true; searchState.playSucceeded = false; searchState.error.clear(); }
    if (!enqueue([this, track, serial] { if (serial == playSerial.load()) performSearchPlayback(track, serial); }))
    { juce::ScopedLock lock(stateLock); searchState.playPending = false; searchState.completedPlay = serial; searchState.error = "Busy"; }
    return serial;
}
void SpotifyClient::performSearchPlayback(const SearchTrack& track, unsigned serial)
{
    juce::String error;
    bool success = false;
    if (!validTrackURI(track.uri)) error = "Invalid track";
    else if (!snapshot().connected) error = "Connect Spotify";
    else if (modeParameter.load() < 0.5f || offline.load()) error = "Playback unavailable";
    else if (routeCaptureRequested.load() && !routeCaptureAvailable.load()) error = "Routing unavailable";
    else
    {
        if (!deviceAvailable) pollPlayback();
        if (!deviceAvailable) error = "No active Spotify device";
        else
        {
            const bool captured = routeCaptureRequested.load();
            if (captured && !captureVolumePrimed) { setVolume(100); captureVolumePrimed = true; }
            const bool gainOK = captured || setVolume(listenParameter.load() > 0.5f ? juce::roundToInt(volumeParameter.load()) : 0);
            if (!gainOK) error = "Volume control unavailable";
            else
            {
                auto body = std::make_unique<juce::DynamicObject>();
                body->setProperty("uris", juce::var(juce::Array<juce::var>{juce::var(track.uri)}));
                body->setProperty("position_ms", 0);
                if (command("PUT", "/me/player/play", juce::JSON::toString(juce::var(body.release()))))
                {
                    success = true; controlling = true; manualPlay = true; manualPause = false;
                    lastB = listenParameter.load() > 0.5f; lastHostTransport = hostPlaying.load();
                    lastPlaying = true; transportNeedsSync = false; transportSettlesAt = now() + 1500;
                    nextSync = 0; nextPoll = transportSettlesAt;
                    updatePlaying(true);
                    juce::ScopedLock lock(stateLock); state.track = track.title + " / " + track.artist;
                    state.positionMs = 0; state.durationMs = track.durationMs; state.canSeek = true;
                }
                else error = "Playback failed";
            }
        }
    }
    juce::ScopedLock lock(stateLock);
    if (serial != playSerial.load()) return;
    searchState.playPending = false; searchState.playSucceeded = success; searchState.completedPlay = serial; searchState.error = error;
}

void SpotifyClient::play() { enqueue([this] { performTransport(true); }); }
void SpotifyClient::pause() { enqueue([this] { performTransport(false); }); }
void SpotifyClient::togglePlayback()
{
    // Resolve the toggle on the same worker that handles the commands, not from a stale UI poll.
    enqueue([this] { performTransport(!snapshot().playing); });
}
void SpotifyClient::performTransport(bool playing)
{
    controlling = true;
    manualPause = !playing;
    manualPlay = playing;
    lastB = listenParameter.load() > 0.5f;
    lastHostTransport = hostPlaying.load();
    transportNeedsSync = true;
    if (!playing)
    {
        if (command("PUT", "/me/player/pause"))
        {
            lastPlaying = false;
            transportNeedsSync = false;
            transportSettlesAt = now() + 1500;
            monitorBActive.store(false);
            updatePlaying(false);
            message("Spotify paused.");
        }
    }
    nextSync = 0;
    nextPoll = juce::jmax(nextPoll, transportSettlesAt);
}
void SpotifyClient::skip(bool next)
{
    enqueue([this, next] { command("POST", next ? "/me/player/next" : "/me/player/previous"); nextPoll = 0; });
}
void SpotifyClient::refresh() { enqueue([this] { nextPoll = 0; }); }
void SpotifyClient::takeControl()
{
    enqueue([this]
    {
        if (accessToken.isEmpty() && refreshToken.isEmpty()) { message("Connect Spotify first."); return; }
        controlling = true;
        manualPause = false;
        manualPlay = false;
        lastHostTransport = hostPlaying.load();
        appliedVolume = -1; // Explicit A must also mute Spotify on the first click.
        nextSync = 0;
    });
}
void SpotifyClient::seekTo(int positionMs)
{
    enqueue([this, positionMs] { performSeek(positionMs); });
}
void SpotifyClient::performSeek(int positionMs)
{
    const auto playback = snapshot();
    if (!playback.connected || !playback.canSeek || playback.durationMs <= 0)
    { message("Seeking is unavailable for this Spotify item or device."); return; }
    const auto target = juce::jlimit(0, playback.durationMs - 1, positionMs);
    if (command("PUT", "/me/player/seek?position_ms=" + juce::String(target)))
    {
        juce::ScopedLock lock(stateLock);
        state.positionMs = target;
        state.sampledAt = now();
        nextPoll = now() + 1000;
    }
    else nextSync = now() + 5000;
}
void SpotifyClient::updatePlaying(bool playing)
{
    juce::ScopedLock lock(stateLock);
    const auto time = now();
    if (state.playing && state.sampledAt > 0)
        state.positionMs = juce::jlimit(0, juce::jmax(0, state.durationMs - 1),
            state.positionMs + static_cast<int>(time - state.sampledAt));
    state.sampledAt = time;
    state.playing = playing;
}


bool SpotifyClient::isValidClientID(const juce::String& id)
{
    return id.length() == 32 && id.containsOnly("0123456789abcdefABCDEF");
}
juce::String SpotifyClient::randomURLSafe(int bytes) { return SpotifyCredentials::secureRandom(bytes); }
juce::String SpotifyClient::pkceChallenge(const juce::String& verifier)
{
    const auto digest = juce::SHA256(verifier.toRawUTF8(), verifier.getNumBytesAsUTF8()).getRawData();
    return juce::Base64::toBase64(digest.getData(), digest.getSize()).replaceCharacter('+', '-').replaceCharacter('/', '_').removeCharacters("=");
}
juce::String SpotifyClient::callbackCode(const juce::String& target, const juce::String& expectedState)
{
    if (!target.startsWith("/callback?") || expectedState.isEmpty()) return {};
    const juce::URL url("http://127.0.0.1" + target);
    const auto& names = url.getParameterNames();
    const auto& values = url.getParameterValues();
    if (names.indexOf("state") < 0 || names.indexOf("code") < 0 || names.contains("error")) return {};
    if (values[names.indexOf("state")] != expectedState) return {};
    return values[names.indexOf("code")];
}

SpotifyClient::Response SpotifyClient::request(const juce::String& method, juce::URL url, const juce::String& headers)
{
    Response response;
    if (threadShouldExit() && !shutdownCleanup) return response;
    if (requestOverride) return requestOverride(method, url, headers);
    auto stream = url.createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
        .withHttpRequestCmd(method).withExtraHeaders(headers).withConnectionTimeoutMs(3000)
        .withNumRedirectsToFollow(0).withStatusCode(&response.status).withResponseHeaders(&response.headers));
    if (stream) response.json = juce::JSON::parse(stream->readEntireStreamAsString());
    if (response.status == 429)
    {
        blockedUntil = now() + juce::jmax(1, response.headers["Retry-After"].getIntValue()) * 1000.0;
        message("Spotify rate limit. Waiting before sending more requests.");
    }
    return response;
}

bool SpotifyClient::exchange(const juce::String& body)
{
    auto response = request("POST", juce::URL("https://accounts.spotify.com/api/token").withPOSTData(body),
                            "Content-Type: application/x-www-form-urlencoded\r\n");
    if (response.status != 200)
    {
        message("Spotify login expired or unavailable. Press Connect to sign in again.");
        accessToken.clear();
        { juce::ScopedLock lock(stateLock); state.connected = false; }
        if (response.status == 400 || response.status == 401) refreshToken.clear();
        return false;
    }
    accessToken = response.json["access_token"].toString();
    const auto replacement = response.json["refresh_token"].toString();
    if (replacement.isNotEmpty()) refreshToken = replacement;
    expiresAt = now() + juce::jmax(30, static_cast<int>(response.json["expires_in"]) - 60) * 1000.0;
    if (accessToken.isEmpty()) return false;
    if (replacement.isNotEmpty() && !SpotifyCredentials::save(clientID, refreshToken))
        message("Connected for this session; Keychain could not save the login.");
    else message("Connected. Open Spotify on this Mac and choose a song.");
    { juce::ScopedLock lock(stateLock); state.connected = true; }
    return true;
}

bool SpotifyClient::ensureToken()
{
    if (threadShouldExit()) return shutdownCleanup && accessToken.isNotEmpty();
    if (now() < blockedUntil) return false;
    if (accessToken.isNotEmpty() && now() < expiresAt) return true;
    if (refreshToken.isNotEmpty())
        return exchange("grant_type=refresh_token&client_id=" + encoded(clientID) + "&refresh_token=" + encoded(refreshToken));
    message("Connect Spotify first.");
    return false;
}

void SpotifyClient::authorise(const juce::String& id)
{
    if (!isValidClientID(id))
    { message("Enter the 32-character Client ID from your Spotify developer app (no client secret)."); return; }
    stopControl();
    clientID = id;
    deviceID.clear(); deviceAvailable = false; volumeSupported = true;
    accessToken.clear(); refreshToken = SpotifyCredentials::load(id);
    if (refreshToken.isNotEmpty() && ensureToken()) { nextPoll = 0; return; }
    if (threadShouldExit()) return;
    { juce::ScopedLock lock(stateLock); state.busy = true; state.connected = false; }
    juce::StreamingSocket listener;
    if (!listener.createListener(43821, "127.0.0.1"))
    {
        message("Login port 43821 is busy. Finish login in other instances, then retry.");
        juce::ScopedLock lock(stateLock); state.busy = false; return;
    }
    const auto verifier = randomURLSafe(48), oauthState = randomURLSafe(24);
    if (verifier.isEmpty() || oauthState.isEmpty())
    { message("Could not generate secure login keys."); juce::ScopedLock lock(stateLock); state.busy = false; return; }
    const auto url = juce::URL("https://accounts.spotify.com/authorize")
        .withParameter("client_id", clientID).withParameter("response_type", "code")
        .withParameter("redirect_uri", redirectURI).withParameter("code_challenge_method", "S256")
        .withParameter("code_challenge", pkceChallenge(verifier)).withParameter("state", oauthState)
        .withParameter("scope", "user-read-playback-state user-modify-playback-state");
    juce::MessageManager::callAsync([url] { url.launchInDefaultBrowser(); });
    message("Finish Spotify login in your browser (2 minute timeout).");
    const auto deadline = now() + 120000;
    juce::String code;
    while (!threadShouldExit() && now() < deadline && code.isEmpty())
    {
        if (listener.waitUntilReady(true, 100) != 1) continue;
        std::unique_ptr<juce::StreamingSocket> socket(listener.waitForNextConnection());
        if (!socket) continue;
        juce::String requestLine;
        const auto readDeadline = now() + 1500;
        while (!threadShouldExit() && now() < readDeadline && requestLine.length() < 8192 && !requestLine.contains("\r\n"))
        {
            if (socket->waitUntilReady(true, 100) != 1) continue;
            char data[1024];
            const auto bytes = socket->read(data, sizeof(data), false);
            if (bytes <= 0) break;
            requestLine += juce::String::fromUTF8(data, bytes);
        }
        const auto target = requestLine.fromFirstOccurrenceOf("GET ", false, false).upToFirstOccurrenceOf(" HTTP/", false, false);
        code = requestLine.startsWith("GET ") ? callbackCode(target, oauthState) : juce::String{};
        const juce::String page = code.isEmpty() ? "Login not accepted. Return to SpotifyAB and retry." : "Spotify login received. You can return to Logic.";
        const auto response = "HTTP/1.1 " + juce::String(code.isEmpty() ? "400 Bad Request" : "200 OK")
            + "\r\nContent-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "
            + juce::String(page.getNumBytesAsUTF8()) + "\r\n\r\n" + page;
        if (socket->waitUntilReady(false, 100) == 1) socket->write(response.toRawUTF8(), static_cast<int>(response.getNumBytesAsUTF8()));
    }
    listener.close();
    if (!threadShouldExit())
    {
        if (code.isEmpty()) message("Login timed out or was declined. Press Connect to retry.");
        else exchange("grant_type=authorization_code&client_id=" + encoded(clientID)
            + "&code=" + encoded(code) + "&redirect_uri=" + encoded(redirectURI) + "&code_verifier=" + encoded(verifier));
    }
    { juce::ScopedLock lock(stateLock); state.busy = false; }
    nextPoll = 0;
}

SpotifyClient::Response SpotifyClient::api(const juce::String& method, const juce::String& path, const juce::String& body)
{
    if (now() < blockedUntil || !ensureToken()) return {};
    auto url = juce::URL("https://api.spotify.com/v1" + path);
    if (body.isNotEmpty()) url = url.withPOSTData(body);
    const auto headers = [&] { return "Authorization: Bearer " + accessToken + "\r\n" + (body.isEmpty() ? juce::String{} : "Content-Type: application/json\r\n"); };
    auto response = request(method, url, headers());
    if (response.status == 401 && !threadShouldExit())
    {
        expiresAt = 0;
        if (ensureToken()) response = request(method, url, headers());
    }
    return response;
}

bool SpotifyClient::command(const juce::String& method, const juce::String& path, const juce::String& body)
{
    auto target = path;
    if (deviceID.isNotEmpty()) target += (path.containsChar('?') ? "&device_id=" : "?device_id=") + encoded(deviceID);
    const auto response = api(method, target, body);
    if (response.status >= 200 && response.status < 300) return true;
    errorVisibleUntil = now() + 5000;
    const auto action = path.contains("/volume") ? "volume" : path.contains("/pause") ? "pause" : path.contains("/play") ? "playback" : "control";
    const auto detail = response.json["error"]["message"].toString().substring(0, 180);
    if (response.status == 404) message("No active Spotify device. Start a song in Spotify on this Mac, then retry.");
    else if (response.status == 403) message("Spotify refused " + juce::String(action) + " (403). " + (detail.isNotEmpty() ? detail : "Check Premium, app access, and selected device support."));
    else if (response.status != 429 && response.status != 0) message("Spotify request failed (HTTP " + juce::String(response.status) + "). Retry in Spotify.");
    else if (response.status == 0 && now() >= blockedUntil) message("Spotify unavailable. Check connection and sign in again if needed.");
    return false;
}
bool SpotifyClient::setVolume(int volume)
{
    if (!volumeSupported)
    {
        errorVisibleUntil = now() + 5000;
        message("Spotify's selected device does not support volume control. Choose this Mac in Spotify.");
        return false;
    }
    if (appliedVolume == volume) return true;
    if (!command("PUT", "/me/player/volume?volume_percent=" + juce::String(juce::jlimit(0, 100, volume)))) return false;
    appliedVolume = volume;
    return true;
}

void SpotifyClient::pollPlayback()
{
    const auto requestedAt = now();
    nextPoll = requestedAt + 5000;
    const auto response = api("GET", "/me/player");
    if (response.status == 204) { { juce::ScopedLock lock(stateLock); state.playing = false; state.canSeek = false; state.durationMs = 0; state.positionMs = 0; state.track = "Choose a song in Spotify"; } deviceAvailable = false; monitorBActive.store(false); message("Open Spotify on this Mac and start a song to activate its player."); return; }
    if (response.status != 200) { { juce::ScopedLock lock(stateLock); state.canSeek = false; state.playing = false; } deviceAvailable = false; monitorBActive.store(false); return; }
    const bool settled = requestedAt >= transportSettlesAt;
    const bool reportedPlaying = static_cast<bool>(response.json["is_playing"]);
    if (settled && controlling && lastPlaying && !reportedPlaying)
    {
        manualPause = true;
        manualPlay = false;
        lastPlaying = false;
        monitorBActive.store(false);
    }
    const auto item = response.json["item"];
    juce::StringArray artists;
    if (auto* array = item["artists"].getArray())
        for (const auto& artist : *array) artists.add(artist["name"].toString());
    const auto device = response.json["device"];
    const auto nextDeviceID = device["id"].toString();
    const bool changedDevice = deviceID != nextDeviceID;
    deviceID = nextDeviceID;
    if (changedDevice) appliedVolume = -1;
    const auto deviceVolume = static_cast<int>(device["volume_percent"]);
    // Notice volume changes made outside the plugin instead of trusting a stale cache.
    if (!device["volume_percent"].isVoid() && settled) appliedVolume = deviceVolume;
    deviceAvailable = true;
    volumeSupported = device["supports_volume"].isVoid() || static_cast<bool>(device["supports_volume"]);
    if (static_cast<bool>(device["is_restricted"]))
    {
        deviceAvailable = false;
        monitorBActive.store(false);
        message("Active Spotify device cannot provide these controls. Choose this Mac in Spotify.");
    }
    juce::ScopedLock lock(stateLock);
    state.positionMs = juce::jmax(0, static_cast<int>(response.json["progress_ms"]));
    state.durationMs = juce::jmax(0, static_cast<int>(item["duration_ms"]));
    state.sampledAt = now();
    if (settled) state.playing = reportedPlaying;
    if (settled && controlling && reportedPlaying != lastPlaying) transportNeedsSync = true;
    state.canSeek = deviceAvailable && state.durationMs > 0 && !static_cast<bool>(response.json["actions"]["disallows"]["seeking"]);
    state.track = item["name"].toString() + " — " + artists.joinIntoString(", ") + "  [" + device["name"].toString() + "]";
}

void SpotifyClient::stopControl()
{
    if (controlling && accessToken.isNotEmpty())
    {
        command("PUT", "/me/player/pause");
        if (!routeCaptureRequested.load()) setVolume(juce::roundToInt(volumeParameter.load()));
    }
    monitorBActive.store(false);
    updatePlaying(false);
    controlling = false; appliedVolume = -1; lastB = false; lastPlaying = false;
    manualPause = false; manualPlay = false; transportNeedsSync = false;
    lastHostTransport = -2; transportSettlesAt = 0;
}

void SpotifyClient::syncMonitor()
{
    const auto time = now();
    if (time < nextSync || time < blockedUntil) return;
    nextSync = time + 250;
    const bool captured = routeCaptureRequested.load();
    const bool enabled = modeParameter.load() > 0.5f && !offline.load();
    if (!captured) captureVolumePrimed = false;
    if (enabled && captured && !routeCaptureAvailable.load())
    {
        if (controlling && lastPlaying && command("PUT", "/me/player/pause"))
        { lastPlaying = false; updatePlaying(false); }
        captureVolumePrimed = false; monitorBActive.store(false);
        return;
    }
    if (!enabled) { if (controlling) stopControl(); return; }
    if (!deviceAvailable) { monitorBActive.store(false); return; }
    const bool b = listenParameter.load() > 0.5f;
    const auto transport = hostPlaying.load();
    const bool following = followParameter.load() > 0.5f && transport >= 0;
    const bool hostRuns = !following || (transport == 1 && time - lastHeartbeatAt < 1500);
    if (!controlling && !b) return;
    const bool justStarted = !controlling;
    if (justStarted) { controlling = true; appliedVolume = -1; }
    // Explicit transport clicks record their baseline. Only a subsequent host edge or A/B change releases them.
    if (b != lastB || (following && lastHostTransport != -2 && transport != lastHostTransport))
    {
        manualPause = false;
        manualPlay = false;
    }
    lastHostTransport = transport;
    lastHostRuns = hostRuns;
    const bool shouldPlay = manualPlay || (hostRuns && !manualPause);
    const int desiredVolume = b ? juce::roundToInt(volumeParameter.load()) : 0;
    bool transportOK = true;
    // A failed volume request must never prevent Pause from reaching Spotify.
    if (!shouldPlay && (justStarted || lastPlaying || transportNeedsSync))
    {
        transportOK = command("PUT", "/me/player/pause");
        if (transportOK) transportSettlesAt = now() + 1500;
    }
    // Device volume is independent of transport, including while Spotify/Logic is stopped.
    if (captured && !captureVolumePrimed)
    {
        // The tap captures Spotify's own gain. Set the player to unity once;
        // subsequent volume and A/B changes happen entirely inside the plugin.
        setVolume(100);
        captureVolumePrimed = true; // Do not repeatedly retry an unsupported volume endpoint.
    }
    const bool volumeOK = captured || setVolume(desiredVolume);
    if (shouldPlay && volumeOK && (!lastPlaying || transportNeedsSync))
    {
        transportOK = command("PUT", "/me/player/play");
        if (transportOK) transportSettlesAt = now() + 1500;
    }
    monitorBActive.store(transportOK && volumeOK && shouldPlay && b);
    if (transportOK && (!shouldPlay || volumeOK))
    {
        updatePlaying(shouldPlay);
        lastPlaying = shouldPlay;
        transportNeedsSync = false;
    }
    lastB = b;
    if (transportOK && volumeOK)
    {
        if (now() >= errorVisibleUntil)
            message(captured ? (shouldPlay ? "Spotify routed: local A/B and volume controls." : "Spotify paused.") : shouldPlay ? (b ? "B: Spotify audible through its own output." : "A: your mix. Spotify continues at volume zero.")
                               : "Spotify paused. Your mix remains available.");
    }
    else nextSync = now() + 5000;
}

void SpotifyClient::run()
{
    while (!threadShouldExit())
    {
        std::function<void()> task;
        { juce::ScopedLock lock(queueLock); if (!queue.empty()) { task = std::move(queue.front()); queue.pop_front(); } }
        if (task) task();
        if (threadShouldExit()) break;
        const auto heartbeat = audioHeartbeat.load();
        if (heartbeat != lastHeartbeat) { lastHeartbeat = heartbeat; lastHeartbeatAt = now(); }
        if (accessToken.isNotEmpty() || refreshToken.isNotEmpty())
        {
            syncMonitor();
            if (now() >= nextPoll && now() >= blockedUntil && now() >= transportSettlesAt) pollPlayback();
        }
        wait(100);
    }
    shutdownCleanup = true;
    stopControl();
}
