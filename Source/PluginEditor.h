#pragma once
#include "PluginProcessor.h"
#include "SpotifySearch.h"

class MonitorSideButton final : public juce::Button
{
public:
    MonitorSideButton(const juce::String& letter, const juce::String& caption, juce::Colour accent);
    void paintButton(juce::Graphics&, bool over, bool down) override;
    void setCaption(const juce::String&);
private:
    juce::String caption;
    juce::Colour accent;
};

class TransportIconButton final : public juce::Button
{
public:
    enum Icon { previous, play, pause, next, search };
    TransportIconButton(const juce::String& name, Icon);
    void setIcon(Icon);
    void paintButton(juce::Graphics&, bool over, bool down) override;
private:
    Icon icon;
};

class FrequencyBandButton final : public juce::Button
{
public:
    FrequencyBandButton(const juce::String&, juce::Colour);
    void paintButton(juce::Graphics&, bool over, bool down) override;
private:
    juce::Colour accent;
};

class FrequencySoloControls final : public juce::Component
{
public:
    FrequencySoloControls(juce::AudioProcessorValueTreeState&, const char* parameterID, juce::Colour);
    void resized() override;
    void refresh();
private:
    void select(int mask);
    int selectedMask() const;
    juce::RangedAudioParameter& bandParameter;
    juce::RangedAudioParameter& maskParameter;
    juce::Label heading;
    juce::TextButton clear { "Clear" };
    std::array<std::unique_ptr<FrequencyBandButton>, 5> bands;
};

class SpectrumDrawerButton final : public juce::Button
{
public:
    explicit SpectrumDrawerButton(const juce::String& name = "Spectral Analysis") : Button(name) { setTitle(name); }
    void paintButton(juce::Graphics&, bool over, bool down) override;
};

class SpotifyABEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SpotifyABEditor(SpotifyABProcessor&);
    ~SpotifyABEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    void showSettings(bool);
    void showSpectrum(bool);
    void showAnalysis(int tab);
    void selectSide(bool reference);
    void startSpotifyRouting();
    void seekFromSlider();
    static juce::String timeText(double milliseconds);
    SpotifyABProcessor& audioProcessor;
    juce::LookAndFeel_V4 theme;
    ComparisonDisplay spectrum;
    SpectrumDrawerButton analysisTab, loudnessTab { "Loudness" }, stereoTab { "Stereo Analysis" };
    DualLoudnessDisplay loudness;
    StereoDisplay stereoAnalysis;
    int activeAnalysis = 0;
    juce::Component spectrumDrawer;
    juce::Component mainPage, settingsPage;
    bool settingsVisible = false, draggingPosition = false, spectrumOpen = false;
    double pendingSeekUntil = 0, lastSeekSubmittedAt = 0;
    int lastSeekSubmitted = -1;
    juce::TooltipWindow tooltips { this, 500 };
    juce::Label matchStatus;
    juce::Label title, subtitle, mixLabel, referenceLabel, track, elapsed, duration, status, mixMeter;
    MonitorSideButton a { "A", "YOUR MIX", juce::Colour(0xffff5fa2) };
    MonitorSideButton b { "B", "SPOTIFY", juce::Colour(0xffffa578) };
    juce::TextButton mono { "Mono" };
    TransportIconButton searchSpotify { "Search Spotify", TransportIconButton::search };
    std::unique_ptr<SpotifySearchPanel> searchPanel;
    juce::TextButton settings { "Connect Spotify" }, back { "Back to A/B" };
    juce::TextButton uploadSource { "Local reference" }, spotifySource { "Spotify" };
    juce::Slider mixLevel, referenceLevel, spotifyVolume, songPosition;
    FrequencySoloControls mixBand, referenceBand;
    TransportIconButton previous { "Previous track", TransportIconButton::previous },
        playPause { "Play Spotify", TransportIconButton::play },
        next { "Next track", TransportIconButton::next };
    juce::Label settingsHeading, settingsIntro, clientLabel, redirectLabel, connectionStatus, sourceLabel;
    juce::TextEditor clientID;
    juce::TextButton connect { "Connect Spotify" }, disconnect { "Disconnect" },
        openSpotify { "Open Spotify" }, developerSetup { "Developer dashboard" };
    juce::ToggleButton captureAudio { "Route Spotify audio through plugin" };
    juce::TextButton openCapture { "Routing status" };
    juce::Label captureStatus;
    juce::String captureLaunchError;
    juce::ToggleButton follow { "Follow Logic play / stop" };
    juce::ComboBox source, referenceSlots;
    juce::String localLoadError;
    double localLoadErrorUntil = 0;
    juce::TextButton load { "Load references" }, restart { "Restart" }, match { juce::String::fromUTF8("Match B → A") };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> mixAttachment, referenceAttachment, spotifyVolumeAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> followAttachment, monoAttachment, captureAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> sourceAttachment, referenceSlotAttachment;
    std::unique_ptr<juce::FileChooser> chooser;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpotifyABEditor)
};
