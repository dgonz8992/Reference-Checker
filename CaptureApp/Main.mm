#import <Foundation/Foundation.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreAudio/CATapDescription.h>
#import <CoreAudio/AudioHardwareTapping.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "CaptureProtocol.h"
#include <iostream>

class CaptureService final : private juce::Thread
{
public:
    CaptureService()
        : Thread("Spotify process capture")
    {
        if (CaptureProtocol::token(true).isEmpty()) setStatus("Could not create a private routing key.");
        else startThread();
    }
    ~CaptureService() override { stopThread(5000); }
    juce::String status() const { juce::ScopedLock lock(statusLock); return state; }
private:
    void setStatus(const juce::String& text) { juce::ScopedLock lock(statusLock); state = text; }
    static OSStatus callback(AudioObjectID, const AudioTimeStamp*, const AudioBufferList* input,
                             const AudioTimeStamp*, AudioBufferList*, const AudioTimeStamp*, void* context)
    {
        static_cast<CaptureService*>(context)->capture(input);
        return noErr;
    }
    void capture(const AudioBufferList* input)
    {
        if (input == nullptr || input->mNumberBuffers == 0) return;
        const auto& first = input->mBuffers[0];
        if (first.mData == nullptr || first.mNumberChannels == 0) return;
        const auto frames = first.mDataByteSize / (sizeof(float) * first.mNumberChannels);
        const auto* left = static_cast<const float*>(first.mData);
        const bool planar = input->mNumberBuffers > 1 && first.mNumberChannels == 1;
        const auto* right = planar && input->mBuffers[1].mData != nullptr ? static_cast<const float*>(input->mBuffers[1].mData) : left;
        if (planar && input->mBuffers[1].mDataByteSize < frames * sizeof(float)) return;
        for (uint32_t offset = 0; offset < frames; offset += CaptureProtocol::maxFrames)
        {
            const auto count = juce::jmin(static_cast<uint32_t>(CaptureProtocol::maxFrames), static_cast<uint32_t>(frames - offset));
            const auto serial = sequence.fetch_add(1);
            int start1, count1, start2, count2;
            fifo.prepareToWrite(1, start1, count1, start2, count2);
            if (count1 == 0) continue;
            auto& packet = packets[static_cast<size_t>(start1)];
            packet.header = {}; packet.header.frames = count; packet.header.sampleRate = format.mSampleRate; packet.header.sequence = serial;
            for (uint32_t i = 0; i < count; ++i)
            {
                packet.audio[i * 2] = left[(offset + i) * first.mNumberChannels];
                packet.audio[i * 2 + 1] = planar ? right[offset + i] : left[(offset + i) * first.mNumberChannels + (first.mNumberChannels > 1 ? 1 : 0)];
            }
            fifo.finishedWrite(1);
        }
        callbackCount.fetch_add(1);
    }
public:
    static std::vector<AudioObjectID> spotifyProcesses()
    {
        std::vector<AudioObjectID> processes;
        AudioObjectPropertyAddress property { kAudioHardwarePropertyProcessObjectList, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        UInt32 bytes = 0;
        if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &property, 0, nullptr, &bytes) != noErr) return processes;
        std::vector<AudioObjectID> all(bytes / sizeof(AudioObjectID));
        if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &property, 0, nullptr, &bytes, all.data()) != noErr) return processes;
        for (const auto object : all)
        {
            CFStringRef bundle = nullptr; UInt32 size = sizeof(bundle);
            property.mSelector = kAudioProcessPropertyBundleID;
            if (AudioObjectGetPropertyData(object, &property, 0, nullptr, &size, &bundle) == noErr && bundle != nullptr)
            {
                auto name = juce::String::fromUTF8([(__bridge NSString*) bundle UTF8String]);
                CFRelease(bundle);
                if (name == "com.spotify.client" || name.startsWith("com.spotify.client.")) processes.push_back(object);
            }
        }
        return processes;
    }
private:
    OSStatus startTap(const std::vector<AudioObjectID>& processes)
    {
        if (processes.empty()) return -10001;
        @autoreleasepool
        {
            auto* ids = [NSMutableArray array];
            for (auto id : processes) [ids addObject: @(id)];
            auto* description = [[CATapDescription alloc] initStereoMixdownOfProcesses: ids];
            description.name = @"Reference Check Spotify";
            description.privateTap = YES;
            description.muteBehavior = CATapMutedWhenTapped;
            if (@available(macOS 26.0, *)) description.processRestoreEnabled = YES;
            const auto error = AudioHardwareCreateProcessTap(description, &tap);
            if (error != noErr) { [description release]; return error; }
            AudioObjectPropertyAddress property { kAudioTapPropertyFormat, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
            UInt32 bytes = sizeof(format);
            auto result = AudioObjectGetPropertyData(tap, &property, 0, nullptr, &bytes, &format);
            if (result == noErr && (format.mFormatID != kAudioFormatLinearPCM || (format.mFormatFlags & kAudioFormatFlagIsFloat) == 0
                || format.mBitsPerChannel != 32 || format.mChannelsPerFrame != 2)) result = -10002;
            CFStringRef tapUID = nullptr;
            if (result == noErr)
            {
                property.mSelector = kAudioTapPropertyUID; bytes = sizeof(tapUID);
                result = AudioObjectGetPropertyData(tap, &property, 0, nullptr, &bytes, &tapUID);
                if (result == noErr && tapUID == nullptr) result = -10002;
            }
            if (result == noErr)
            {
                NSDictionary* dictionary = @{
                    @kAudioAggregateDeviceNameKey: @"Reference Check Capture",
                    @kAudioAggregateDeviceUIDKey: [[NSUUID UUID] UUIDString],
                    @kAudioAggregateDeviceIsPrivateKey: @YES,
                    @kAudioAggregateDeviceIsStackedKey: @YES,
                    @kAudioAggregateDeviceTapAutoStartKey: @YES,
                    @kAudioAggregateDeviceTapListKey: @[@{ @kAudioSubTapUIDKey: (__bridge NSString*) tapUID, @kAudioSubTapDriftCompensationKey: @YES }]
                };
                result = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef) dictionary, &device);
            }
            if (tapUID != nullptr) CFRelease(tapUID);
            [description release];
            if (result == noErr) result = AudioDeviceCreateIOProcID(device, callback, this, &ioProc);
            if (result == noErr) result = AudioDeviceStart(device, ioProc);
            if (result != noErr) stopTap();
            return result;
        }
    }
    void stopTap()
    {
        if (device != kAudioObjectUnknown)
        {
            if (ioProc != nullptr) { AudioDeviceStop(device, ioProc); AudioDeviceDestroyIOProcID(device, ioProc); }
            ioProc = nullptr;
            AudioHardwareDestroyAggregateDevice(device); device = kAudioObjectUnknown;
        }
        if (tap != kAudioObjectUnknown) { AudioHardwareDestroyProcessTap(tap); tap = kAudioObjectUnknown; }
        // The producer has stopped before resetting this queue.
        fifo.reset(); sequence.store(0); callbackCount.store(0);
    }
    void run() override
    {
        if (@available(macOS 14.2, *))
        {
            juce::StreamingSocket listener;
            if (!listener.createListener(CaptureProtocol::port, "127.0.0.1"))
            { setStatus("Another capture app is already running, or routing port 43822 is busy."); return; }
            setStatus("Ready. Enable routing in Reference Check, then press play in Logic. Only one plugin instance can route Spotify at a time.");
            while (!threadShouldExit())
            {
                if (listener.waitUntilReady(true, 100) != 1) continue;
                std::unique_ptr<juce::StreamingSocket> client(listener.waitForNextConnection());
                if (!client) continue;
                CaptureProtocol::timeouts(*client);
                char supplied[64] {};
                if (!CaptureProtocol::read(*client, supplied, 64, *this, 500)
                    || juce::String::fromUTF8(supplied, 64) != CaptureProtocol::token(false)) continue;
                uint32_t lease = 0;
                if (!CaptureProtocol::read(*client, &lease, sizeof(lease), *this, 500) || lease != CaptureProtocol::magic) continue;
                auto processes = spotifyProcesses();
                const auto error = startTap(processes);
                if (error != noErr)
                {
                    CaptureProtocol::Header failure; failure.status = error;
                    CaptureProtocol::write(*client, &failure, sizeof(failure));
                    setStatus(error == -10001 ? "Open Spotify on this Mac and start a song, then retry routing."
                        : "Capture failed (" + juce::String(error) + "). Allow Reference Check Capture in System Settings > Privacy & Security > Screen & System Audio Recording.");
                    stopTap(); continue;
                }
                setStatus("Routing Spotify into Reference Check. Direct Spotify speaker output is suppressed while connected. Disable routing in the plugin to release it. Closing this panel keeps routing running.");
                auto lastLease = CaptureProtocol::now(), lastSend = lastLease, lastProcessCheck = lastLease;
                const auto started = lastLease;
                bool healthy = true;
                while (!threadShouldExit() && healthy && CaptureProtocol::now() - lastLease < 800)
                {
                    if (client->waitUntilReady(true, 0) == 1)
                    {
                        uint32_t value = 0;
                        if (!CaptureProtocol::read(*client, &value, sizeof(value), *this, 100) || value != CaptureProtocol::magic) break;
                        lastLease = CaptureProtocol::now();
                    }
                    for (int n = 0; n < 16; ++n)
                    {
                        int start1, count1, start2, count2;
                        fifo.prepareToRead(1, start1, count1, start2, count2);
                        if (count1 == 0) break;
                        const auto& packet = packets[static_cast<size_t>(start1)];
                        healthy = CaptureProtocol::write(*client, &packet.header, sizeof(packet.header))
                            && CaptureProtocol::write(*client, packet.audio.data(), static_cast<int>(packet.header.frames * 2 * sizeof(float)));
                        fifo.finishedRead(1);
                        lastSend = CaptureProtocol::now();
                        if (!healthy) break;
                    }
                    if (CaptureProtocol::now() - lastSend > 100)
                    {
                        CaptureProtocol::Header idle; idle.sampleRate = format.mSampleRate;
                        healthy = CaptureProtocol::write(*client, &idle, sizeof(idle)); lastSend = CaptureProtocol::now();
                    }
                    if (CaptureProtocol::now() - lastProcessCheck > 1000)
                    {
                        if (spotifyProcesses() != processes) break;
                        lastProcessCheck = CaptureProtocol::now();
                    }
                    if (callbackCount.load() == 0 && CaptureProtocol::now() - started > 5000)
                    {
                        CaptureProtocol::Header failure; failure.status = -10003;
                        CaptureProtocol::write(*client, &failure, sizeof(failure));
                        setStatus("No captured audio. Check macOS audio-recording permission and start playback in Spotify.");
                        break;
                    }
                    wait(2);
                }
                stopTap();
                setStatus("Routing released. Spotify uses its normal output. Reconnect from Reference Check to route again.");
            }
            stopTap();
        }
        else setStatus("Spotify capture requires macOS 14.2 or later.");
    }
    mutable juce::CriticalSection statusLock;
    juce::String state = "Starting capture service...";
    AudioObjectID tap = kAudioObjectUnknown, device = kAudioObjectUnknown;
    AudioDeviceIOProcID ioProc = nullptr;
    AudioStreamBasicDescription format {};
    juce::AbstractFifo fifo { 64 };
    std::array<CaptureProtocol::Packet, 64> packets;
    std::atomic<uint32_t> sequence { 0 }, callbackCount { 0 };
};

class CaptureWindow final : public juce::DocumentWindow, private juce::Timer
{
public:
    explicit CaptureWindow(CaptureService& input) : DocumentWindow("Reference Check Capture", juce::Colour(0xff100d16), DocumentWindow::closeButton), service(input)
    {
        setUsingNativeTitleBar(true);
        content.setSize(520, 230);
        content.addAndMakeVisible(title); content.addAndMakeVisible(status); content.addAndMakeVisible(stop);
        title.setText("SPOTIFY AUDIO ROUTING", juce::dontSendNotification);
        title.setFont(juce::FontOptions(20.0f, juce::Font::bold)); title.setColour(juce::Label::textColourId, juce::Colour(0xffff5fa2));
        title.setBounds(22, 18, 480, 40); status.setBounds(22, 66, 476, 112);
        stop.setBounds(22, 184, 210, 30);
        stop.setTooltip("Disable routing in the plugin first to keep the helper stopped. Active routing can start it again.");
        stop.onClick = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
        status.setColour(juce::Label::textColourId, juce::Colour(0xfff5effa));
        setContentNonOwned(&content, true); centreWithSize(520, 230); setVisible(true); startTimerHz(5);
    }
    void closeButtonPressed() override { setVisible(false); }
private:
    void timerCallback() override { status.setText(service.status(), juce::dontSendNotification); }
    CaptureService& service;
    juce::TextButton stop { "Quit helper" };
    juce::Component content;
    juce::Label title, status;
};
class CaptureApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Reference Check Capture"; }
    const juce::String getApplicationVersion() override { return REFERENCE_CHECK_CAPTURE_VERSION; }
    bool moreThanOneInstanceAllowed() override { return false; }
    void initialise(const juce::String& commandLine) override
    {
        if (commandLine == "--probe")
        {
            if (@available(macOS 14.2, *))
                std::cout << "Spotify audio process count: " << CaptureService::spotifyProcesses().size() << std::endl;
            else std::cout << "Requires macOS 14.2 or later" << std::endl;
            quit(); return; // Read-only diagnostic: no tap, routing key, or permission request.
        }
        service = std::make_unique<CaptureService>();
        if (!commandLine.contains("--background")) showStatus();
    }
    void shutdown() override { window.reset(); service.reset(); }
    void systemRequestedQuit() override { quit(); }
    void anotherInstanceStarted(const juce::String& commandLine) override
    {
        if (!commandLine.contains("--background")) showStatus();
    }
private:
    void showStatus()
    {
        if (!service) return;
        if (!window) window = std::make_unique<CaptureWindow>(*service);
        window->setVisible(true); window->toFront(true);
    }
    std::unique_ptr<CaptureService> service;
    std::unique_ptr<CaptureWindow> window;
};
START_JUCE_APPLICATION(CaptureApplication)
