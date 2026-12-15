#pragma once
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_cryptography/juce_cryptography.h>
#include <deque>
#include <functional>

// Owns all network and Keychain work. The audio callback only updates atomics.
class SpotifyClient final : private juce::Thread
{
public:
    struct Snapshot
    {
        bool connected = false, busy = false, playing = false, canSeek = false;
        int positionMs = 0, durationMs = 0;
        double sampledAt = 0;
        juce::String status = "Enter your Spotify app Client ID, then Connect.", track = "No Spotify track loaded";
    };
    struct SearchTrack
    {
        juce::String uri, title, artist;
        int durationMs = 0;
    };
    struct SearchSnapshot
    {
        juce::Array<SearchTrack> tracks;
        juce::String error;
        bool searching = false, playPending = false, playSucceeded = false;
        unsigned request = 0, completedPlay = 0;
    };
    void searchTracks(juce::String query);
    unsigned playSearchTrack(SearchTrack);
    SearchSnapshot searchSnapshot() const;
    SpotifyClient(std::atomic<float>& mode, std::atomic<float>& listen,
                  std::atomic<float>& volume, std::atomic<float>& follow);
    ~SpotifyClient() override;
    void connect(juce::String clientID);
    void disconnect();
    void play();
    void pause();
    void togglePlayback();
    void skip(bool next);
    void refresh();
    void seekTo(int positionMs);
    void takeControl();
    Snapshot snapshot() const;
    std::atomic<bool> monitorBActive { false };
    std::atomic<int> hostPlaying { -1 }; // -1: standalone/no transport
    std::atomic<unsigned> audioHeartbeat { 0 };
    std::atomic<bool> offline { false };
    std::atomic<bool> routeCaptureRequested { false }, routeCaptureAvailable { false };

    static bool isValidClientID(const juce::String&);
    static juce::String pkceChallenge(const juce::String& verifier);
    static juce::String callbackCode(const juce::String& requestTarget, const juce::String& expectedState);
    static constexpr const char* redirectURI = "http://127.0.0.1:43821/callback";
private:
    friend struct SpotifyClientTestAccess;
    struct Response { int status = 0; juce::var json; juce::StringPairArray headers; };
    std::function<Response(const juce::String&, juce::URL, const juce::String&)> requestOverride;
    static bool validTrackURI(const juce::String&);
    void performSearch(const juce::String&, unsigned request);
    void performSearchPlayback(const SearchTrack&, unsigned request);
    void run() override;
    bool enqueue(std::function<void()>);
    void message(const juce::String&);
    void authorise(const juce::String&);
    bool exchange(const juce::String& body);
    bool ensureToken();
    Response request(const juce::String& method, juce::URL url, const juce::String& headers = {});
    Response api(const juce::String& method, const juce::String& path, const juce::String& body = {});
    bool command(const juce::String& method, const juce::String& path, const juce::String& body = {});
    bool setVolume(int);
    void pollPlayback();
    void performSeek(int positionMs);
    void updatePlaying(bool);
    void performTransport(bool play);
    void syncMonitor();
    void stopControl();
    static juce::String randomURLSafe(int bytes);

    std::atomic<float>& modeParameter;
    std::atomic<float>& listenParameter;
    std::atomic<float>& volumeParameter;
    std::atomic<float>& followParameter;
    mutable juce::CriticalSection stateLock;
    Snapshot state;
    SearchSnapshot searchState;
    std::atomic<unsigned> searchSerial { 0 }, playSerial { 0 };
    juce::CriticalSection queueLock;
    std::deque<std::function<void()>> queue;
    juce::String clientID, accessToken, refreshToken, deviceID;
    double expiresAt = 0, blockedUntil = 0, nextPoll = 0, nextSync = 0, lastHeartbeatAt = 0, transportSettlesAt = 0, errorVisibleUntil = 0;
    bool deviceAvailable = false, volumeSupported = true, shutdownCleanup = false, transportNeedsSync = false;
    bool controlling = false, lastB = false, lastPlaying = false, lastHostRuns = false, manualPause = false, manualPlay = false;
    int lastHostTransport = -2;
    int appliedVolume = -1;
    bool captureVolumePrimed = false;
    unsigned lastHeartbeat = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpotifyClient)
};

namespace SpotifyCredentials
{
    juce::String load(const juce::String& clientID);
    bool save(const juce::String& clientID, const juce::String& token);
    void remove(const juce::String& clientID);
    juce::String secureRandom(int bytes);
}

namespace SpotifyPreferences
{
    juce::String loadClientID();
    bool saveClientID(const juce::String&);
}
