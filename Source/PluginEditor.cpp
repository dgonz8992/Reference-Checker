#include "PluginEditor.h"

namespace
{
const juce::Colour ink(0xfff5effa), muted(0xffaaa1b8), paper(0xff08070c), line(0xff2a2235);
const juce::Colour pink(0xffff5fa2), violet(0xffa78bfa), sunset(0xffffa578);
void label(juce::Label& item, const juce::String& text, float size, juce::Colour colour = ink, bool bold = false)
{
    item.setText(text, juce::dontSendNotification);
    item.setFont(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
    item.setColour(juce::Label::textColourId, colour);
    item.setBorderSize(juce::BorderSize<int>(0));
}
bool isProblem(const juce::String& text)
{
    for (const auto* word : { "failed", "error", "denied", "unsupported", "could not", "not installed", "not support", "unavailable", "missing" })
        if (text.containsIgnoreCase(word)) return true;
    return false;
}
void parameter(SpotifyABProcessor& processor, const char* id, float value)
{
    auto* p = processor.parameters.getParameter(id);
    p->beginChangeGesture();
    p->setValueNotifyingHost(p->convertTo0to1(value));
    p->endChangeGesture();
}
}

MonitorSideButton::MonitorSideButton(const juce::String& letter, const juce::String& text, juce::Colour colour)
    : Button(letter), caption(text), accent(colour)
{
    setTitle(letter + " / " + text);
    
}
void MonitorSideButton::setCaption(const juce::String& text)
{
    if (caption == text) return;
    caption = text;
    setTitle(getName() + " / " + caption);
    repaint();
}
void MonitorSideButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    auto bounds = getLocalBounds().toFloat().reduced(2);
    const bool selected = getToggleState();
    const auto base = juce::Colour(0xff100d16);
    g.setGradientFill(juce::ColourGradient(base.interpolatedWith(accent, selected ? 0.13f : (over ? 0.06f : 0.025f)),
        bounds.getTopLeft(), base, bounds.getBottomRight(), false));
    g.fillRoundedRectangle(bounds, 20);
    if (selected)
    {
        for (int glow = 3; glow > 0; --glow)
        {
            g.setColour(accent.withAlpha(0.035f * static_cast<float>(4 - glow)));
            g.drawRoundedRectangle(bounds.reduced(1), 20, static_cast<float>(glow * 3));
        }
    }
    g.setColour(accent.withAlpha(selected ? (down ? 0.65f : 0.9f) : (over ? 0.45f : 0.18f)));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 20, selected ? 1.7f : 1.0f);
    g.setGradientFill(juce::ColourGradient(accent, 0, 40, violet, static_cast<float>(getWidth()),
        static_cast<float>(getHeight()), false));
    g.setFont(juce::FontOptions(juce::jmin(116.0f, static_cast<float>(getHeight()) * 0.52f), juce::Font::bold));
    g.drawText(getName(), getLocalBounds().withTrimmedBottom(48), juce::Justification::centred);
    g.setColour(selected ? ink : muted);
    g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    g.drawText(caption, 0, getHeight() - 58, getWidth(), 22, juce::Justification::centred);
    if (selected)
    {
        g.setColour(accent);
        g.fillEllipse(static_cast<float>(getWidth()) - 26, 20, 7, 7);
    }
}

TransportIconButton::TransportIconButton(const juce::String& name, Icon kind) : Button(name), icon(kind)
{
    setTitle(name); 
}
void TransportIconButton::setIcon(Icon kind) { if (icon != kind) { icon = kind; repaint(); } }
void TransportIconButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    auto bounds = getLocalBounds().toFloat().reduced(2);
    const bool primary = icon == play || icon == pause;
    if (primary)
        g.setGradientFill(juce::ColourGradient(pink, bounds.getTopLeft(), sunset, bounds.getBottomRight(), false));
    else g.setColour(getToggleState() ? juce::Colour(0xff4b295e) : over ? line : paper);
    g.fillRoundedRectangle(bounds, bounds.getHeight() / 2);
    g.setColour((primary ? paper : violet).withAlpha(isEnabled() ? (down ? 0.6f : 1.0f) : 0.25f));
    const auto cx = bounds.getCentreX(), cy = bounds.getCentreY();
    if (icon == search)
    {
        g.drawEllipse(cx - 8, cy - 8, 11, 11, 1.7f);
        g.drawLine(cx + 1.5f, cy + 1.5f, cx + 7, cy + 7, 1.7f);
    }
    else if (icon == pause)
    {
        g.fillRoundedRectangle(cx - 7, cy - 9, 5, 18, 1);
        g.fillRoundedRectangle(cx + 2, cy - 9, 5, 18, 1);
    }
    else
    {
        juce::Path path;
        if (icon == previous)
        {
            path.addTriangle(cx + 7, cy - 8, cx + 7, cy + 8, cx - 4, cy);
            g.fillRect(cx - 8, cy - 8, 3.0f, 16.0f);
        }
        else
        {
            path.addTriangle(cx - 5, cy - 9, cx - 5, cy + 9, cx + 8, cy);
            if (icon == next) g.fillRect(cx + 9, cy - 9, 3.0f, 18.0f);
        }
        g.fillPath(path);
    }
}

FrequencyBandButton::FrequencyBandButton(const juce::String& text, juce::Colour colour)
    : Button(text), accent(colour)
{
    setTitle(text);
}
void FrequencyBandButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced(1.5f);
    const bool selected = getToggleState();
    const auto base = juce::Colour(0xff100d16);
    g.setGradientFill(juce::ColourGradient(base.interpolatedWith(accent, selected ? 0.22f : (over ? 0.1f : 0.025f)),
        bounds.getTopLeft(), base, bounds.getBottomRight(), false));
    g.fillRoundedRectangle(bounds, 9);
    if (selected)
    {
        g.setColour(accent.withAlpha(0.13f));
        g.drawRoundedRectangle(bounds.reduced(1), 9, 4);
    }
    g.setColour(accent.withAlpha(selected ? 0.95f : (over ? 0.6f : 0.25f)));
    g.drawRoundedRectangle(bounds, 9, selected ? 1.5f : 1.0f);
    g.setColour(selected ? accent : ink.withAlpha(down ? 0.65f : 0.9f));
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.drawFittedText(getName() == "High Highs" ? "High\nHighs" : getName(), getLocalBounds().reduced(3), juce::Justification::centred, 2);
}

FrequencySoloControls::FrequencySoloControls(juce::AudioProcessorValueTreeState& state, const char* id, juce::Colour accent)
    : bandParameter(*state.getParameter(id)), maskParameter(*state.getParameter(juce::String(id) + "Mask"))
{
    addAndMakeVisible(heading);
    addAndMakeVisible(clear);
    clear.onClick = [this] { select(0); refresh(); };
    label(heading, "SOLO FREQUENCY RANGE", 11, accent, true);
    const juce::StringArray names { "Subs", "Lows", "Mids", "Highs", "High Highs" };
    for (size_t i = 0; i < bands.size(); ++i)
    {
        bands[i] = std::make_unique<FrequencyBandButton>(names[static_cast<int>(i)], accent);
        addAndMakeVisible(*bands[i]);
        bands[i]->setTooltip(ListeningBands::names()[static_cast<int>(i) + 1]);
        
        bands[i]->onClick = [this, i]
        {
            select(ListeningBands::clickedMask(selectedMask(), static_cast<int>(i), juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown()));
            refresh();
        };
    }
    refresh();
}
int FrequencySoloControls::selectedMask() const
{
    return ListeningBands::effectiveMask(juce::roundToInt(bandParameter.convertFrom0to1(bandParameter.getValue())),
        juce::roundToInt(maskParameter.convertFrom0to1(maskParameter.getValue())));
}
void FrequencySoloControls::select(int mask)
{
    const auto set = [](juce::RangedAudioParameter& parameter, int value)
    {
        parameter.beginChangeGesture(); parameter.setValueNotifyingHost(parameter.convertTo0to1(static_cast<float>(value))); parameter.endChangeGesture();
    };
    int single = 0;
    for (int i = 0; i < 5; ++i) if (mask == (1 << i)) single = i + 1;
    if (mask == 0 || single != 0)
    {
        set(bandParameter, single); set(maskParameter, -1); // Preserve legacy single-band automation.
    }
    else { set(maskParameter, mask); set(bandParameter, 0); }
}
void FrequencySoloControls::refresh()
{
    const auto selected = selectedMask();
    clear.setEnabled(selected != 0);
    for (size_t i = 0; i < bands.size(); ++i)
        bands[i]->setToggleState((selected & (1 << i)) != 0, juce::dontSendNotification);
}
void FrequencySoloControls::resized()
{
    heading.setBounds(0, 0, getWidth() - 56, 24);
    clear.setBounds(getWidth() - 48, 2, 48, 20);
    const float width = (static_cast<float>(getWidth()) - 16) / 5;
    for (size_t i = 0; i < bands.size(); ++i)
    {
        const auto x = juce::roundToInt(static_cast<float>(i) * (width + 4));
        const auto right = juce::roundToInt(static_cast<float>(i) * (width + 4) + width);
        bands[i]->setBounds(x, 34, right - x, 52);
    }
}

void SpectrumDrawerButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced(1);
    g.setColour(getToggleState() ? juce::Colour(0xff302039) : juce::Colour(0xff17111f));
    g.fillRoundedRectangle(bounds, 10);
    g.setColour(violet.withAlpha(over || getToggleState() ? 0.8f : 0.35f));
    g.drawRoundedRectangle(bounds, 10, 1);
    g.setColour((getToggleState() ? pink : violet).withAlpha(down ? 0.6f : 1.0f));
    const auto cx = bounds.getCentreX();
    const float direction = getToggleState() ? -1.0f : 1.0f;
    juce::Path arrow;
    arrow.startNewSubPath(cx - direction * 3, 16);
    arrow.lineTo(cx + direction * 3, 22);
    arrow.lineTo(cx - direction * 3, 28);
    g.strokePath(arrow, juce::PathStrokeType(1.8f));
    g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi, cx, bounds.getCentreY() + 8));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    const auto textWidth = static_cast<float>(getHeight() - 58);
    g.drawText(getName(), juce::Rectangle<float>(cx - textWidth / 2, bounds.getCentreY() - 5, textWidth, 26), juce::Justification::centred);
}

SpotifyABEditor::SpotifyABEditor(SpotifyABProcessor& p) : AudioProcessorEditor(p), audioProcessor(p), spectrum(p.comparison, [&p] { return p.loudnessMatchDb(); }), loudness(p.comparison, [&p] { return p.loudnessMatchDb(); }), stereoAnalysis(p.meters, p.parameters),
    mixBand(p.parameters, "mixBand", pink), referenceBand(p.parameters, "referenceBand", sunset)
{
    theme.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff201629));
    theme.setColour(juce::TextButton::textColourOffId, ink);
    theme.setColour(juce::Slider::thumbColourId, pink);
    theme.setColour(juce::Slider::trackColourId, pink);
    theme.setColour(juce::Slider::backgroundColourId, line);
    theme.setColour(juce::Slider::textBoxTextColourId, ink);
    theme.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    theme.setColour(juce::ToggleButton::textColourId, ink);
    theme.setColour(juce::ToggleButton::tickColourId, pink);
    theme.setColour(juce::ComboBox::backgroundColourId, paper);
    theme.setColour(juce::ComboBox::textColourId, ink);
    theme.setColour(juce::ComboBox::outlineColourId, line);
    theme.setColour(juce::ComboBox::arrowColourId, ink);
    theme.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff15101c));
    theme.setColour(juce::TextEditor::textColourId, ink);
    theme.setColour(juce::TextEditor::outlineColourId, line);
    theme.setColour(juce::TextEditor::focusedOutlineColourId, pink);
    theme.setColour(juce::TextEditor::highlightColourId, pink.withAlpha(0.3f));
    theme.setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff15101c));
    theme.setColour(juce::PopupMenu::textColourId, ink);
    theme.setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xff382041));
    theme.setColour(juce::PopupMenu::highlightedTextColourId, ink);
    theme.setColour(juce::TooltipWindow::backgroundColourId, juce::Colour(0xff201629));
    theme.setColour(juce::TooltipWindow::textColourId, ink);
    theme.setColour(juce::TooltipWindow::outlineColourId, line);
    for (auto* slider : { &referenceLevel, &spotifyVolume })
    {
        slider->setColour(juce::Slider::thumbColourId, sunset);
        slider->setColour(juce::Slider::trackColourId, sunset);
    }
    songPosition.setColour(juce::Slider::thumbColourId, violet);
    songPosition.setColour(juce::Slider::trackColourId, violet);
    setLookAndFeel(&theme);
    for (auto* c : std::initializer_list<juce::Component*> { &title, &subtitle, &settings, &back, &mainPage, &settingsPage, &spectrumDrawer, &analysisTab, &loudnessTab, &stereoTab })
        addAndMakeVisible(c);
    for (auto* c : std::initializer_list<juce::Component*> { &a, &b, &mixLabel, &referenceLabel, &mixLevel,
            &referenceLevel, &spotifyVolume, &track, &songPosition, &elapsed, &duration, &previous, &playPause,
            &next, &status, &mixMeter, &matchStatus, &searchSpotify, &load, &restart, &match, &uploadSource, &spotifySource, &mixBand, &referenceBand, &referenceSlots, &mono })
        mainPage.addAndMakeVisible(c);
    for (auto* c : std::initializer_list<juce::Component*> { &settingsHeading, &settingsIntro, &clientLabel,
            &clientID, &redirectLabel, &connect, &disconnect, &openSpotify, &developerSetup, &follow,
            &connectionStatus, &sourceLabel, &source, &captureAudio, &openCapture, &captureStatus })
        settingsPage.addAndMakeVisible(c);
    spectrumDrawer.addAndMakeVisible(spectrum);
    spectrumDrawer.addChildComponent(loudness); spectrumDrawer.addChildComponent(stereoAnalysis);
    spectrumDrawer.setVisible(false);
    spectrum.setActive(false);
    
    analysisTab.onClick = [this] { showAnalysis(0); };
    loudnessTab.onClick = [this] { showAnalysis(1); };
    stereoTab.onClick = [this] { showAnalysis(2); };
    label(title, "Reference Check", 28, ink, true);
    label(subtitle, "v" + juce::String(JucePlugin_VersionString), 11, violet, true);
    label(mixLabel, "MIX LEVEL", 11, pink, true);
    label(referenceLabel, "SPOTIFY VOLUME", 11, sunset, true);
    label(track, "Spotify", 14, ink, true);
    label(elapsed, "0:00", 11, muted);
    label(duration, "0:00", 11, muted);
    duration.setJustificationType(juce::Justification::centredRight);
    label(status, "", 12, muted);
    label(mixMeter, "", 12, muted);
    label(matchStatus, "", 12, muted);
    label(settingsHeading, "Connect Spotify", 32, ink, true);
    label(settingsIntro, "", 14, muted);
    label(clientLabel, "SPOTIFY DEVELOPER CLIENT ID", 11, muted, true);
    label(redirectLabel, "Redirect URI: " + juce::String(SpotifyClient::redirectURI), 13, muted);
    label(connectionStatus, "", 13, ink);
    label(sourceLabel, "REFERENCE SOURCE", 11, muted, true);

    mono.setClickingTogglesState(true);
    mono.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff4b295e));
    mono.setColour(juce::TextButton::textColourOnId, pink);
    
    mono.onClick = [this]
    {
        if (mono.getToggleState()) parameter(audioProcessor, "stereoListen", 0);
    };
    monoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(p.parameters, "monoMonitor", mono);
    searchSpotify.setTooltip("Search Spotify");
    searchPanel = std::make_unique<SpotifySearchPanel>(p.spotify);
    addChildComponent(*searchPanel);
    searchPanel->onClose = [this] { searchSpotify.setToggleState(false, juce::dontSendNotification); };
    searchPanel->onPlayed = [this]
    {
        audioProcessor.clearLoudnessMatch(4);
        if (audioProcessor.comparisonSource() == 4) audioProcessor.comparison.reset();
        timerCallback();
    };
    searchSpotify.onClick = [this]
    {
        if (!audioProcessor.spotify.snapshot().connected) { showSettings(true); return; }
        const bool open = !searchPanel->isVisible();
        searchPanel->setActive(open); searchSpotify.setToggleState(open, juce::dontSendNotification);
    };
    settings.onClick = [this] { showSettings(true); };
    back.onClick = [this] { showSettings(false); };
    uploadSource.setConnectedEdges(juce::Button::ConnectedOnRight);
    spotifySource.setConnectedEdges(juce::Button::ConnectedOnLeft);
    for (auto* button : { &uploadSource, &spotifySource })
    {
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff4b295e));
        button->setColour(juce::TextButton::textColourOnId, ink);
    }
    
    
    uploadSource.onClick = [this]
    {
        parameter(audioProcessor, "spotifyMode", 0);
        timerCallback();
    };
    spotifySource.onClick = [this]
    {
        parameter(audioProcessor, "spotifyMode", 1);
        timerCallback();
    };
    a.onClick = [this] { selectSide(false); };
    b.onClick = [this] { selectSide(true); };
    for (auto* slider : { &mixLevel, &referenceLevel, &spotifyVolume })
    {
        slider->setSliderStyle(juce::Slider::LinearHorizontal);
        slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, 72, 24);
    }
    mixLevel.setTextValueSuffix(" dB");
    referenceLevel.setTextValueSuffix(" dB");
    spotifyVolume.setTextValueSuffix(" %");
    mixAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.parameters, "mixGain", mixLevel);
    referenceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.parameters, "referenceGain", referenceLevel);
    spotifyVolumeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.parameters, "spotifyVolume", spotifyVolume);
    songPosition.setSliderStyle(juce::Slider::LinearHorizontal);
    songPosition.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    songPosition.setRange(0, 1, 0.001);
    
    songPosition.onDragStart = [this] { draggingPosition = true; };
    songPosition.onDragEnd = [this]
    {
        draggingPosition = false;
        seekFromSlider();
    };
    songPosition.onValueChange = [this]
    {
        elapsed.setText(timeText(songPosition.getValue()), juce::dontSendNotification);
        // Keyboard/accessibility changes also seek; mouse drags send one request on release.
        if (!draggingPosition)
        {
            seekFromSlider();
        }
    };
    previous.onClick = [this] { audioProcessor.spotify.skip(false); };
    next.onClick = [this] { audioProcessor.spotify.skip(true); };
    playPause.onClick = [this] { audioProcessor.spotify.togglePlayback(); };
    // Parameter IDs remain unchanged for existing Logic sessions.
    source.addItem("Local reference file", 1);
    source.addItem("Spotify", 2);
    sourceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.parameters, "spotifyMode", source);
    referenceSlots.addItemList(p.referenceNames(), 1);
    
    referenceSlotAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.parameters, "referenceSlot", referenceSlots);
    followAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(p.parameters, "spotifyFollow", follow);
    const auto rememberedClientID = p.spotifyClientID();
    clientID.setText(rememberedClientID);
    // Migrate valid IDs from previously saved projects without requiring another paste.
    const auto rememberClientID = [this]
    {
        if (!audioProcessor.setSpotifyClientID(clientID.getText()))
            settingsIntro.setText("Client ID save failed.", juce::dontSendNotification);
    };
    if (rememberedClientID.isNotEmpty()) rememberClientID();
    captureAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(p.parameters, "spotifyCapture", captureAudio);
    label(captureStatus, "", 12, muted);
    openCapture.onClick = [this]
    {
        if (!SpotifyAudioInput::launchCompanion(false)) captureLaunchError = "Capture app is not installed in ~/Applications.";
        else { captureLaunchError.clear(); parameter(audioProcessor, "spotifyCapture", 1); }
    };
    clientID.setTextToShowWhenEmpty("Client ID", muted);
    clientID.onTextChange = rememberClientID;
    connect.onClick = [this]
    {
        parameter(audioProcessor, "reference", 0);
        parameter(audioProcessor, "spotifyMode", 1);
        startSpotifyRouting();
        audioProcessor.spotify.connect(clientID.getText());
    };
    disconnect.onClick = [this] { audioProcessor.spotify.disconnect(); };
    openSpotify.onClick = [] { juce::URL("spotify:").launchInDefaultBrowser(); };
    developerSetup.onClick = [] { juce::URL("https://developer.spotify.com/dashboard").launchInDefaultBrowser(); };
    load.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser>("Choose up to four reference tracks", juce::File{}, "*.wav;*.aif;*.aiff;*.flac;*.mp3");
        const auto targetSlot = static_cast<int>(audioProcessor.parameters.getRawParameterValue("referenceSlot")->load());
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::canSelectMultipleItems,
            [safe = juce::Component::SafePointer<SpotifyABEditor>(this), targetSlot](const juce::FileChooser& selection)
            {
                if (!safe || selection.getResults().isEmpty()) return;
                const auto files = selection.getResults();
                const auto error = files.size() == 1 ? safe->audioProcessor.loadReference(files[0], targetSlot)
                                                     : safe->audioProcessor.loadReferences(files);
                safe->localLoadError = error;
                safe->localLoadErrorUntil = juce::Time::getMillisecondCounterHiRes() + 8000;
                safe->timerCallback();
            });
    };
    restart.onClick = [this] { audioProcessor.restart.store(true); };
    match.onClick = [this]
    {
        if (audioProcessor.loudnessMatchLocked()) audioProcessor.clearLoudnessMatch();
        else audioProcessor.matchLoudness();
        timerCallback();
    };
    match.setTooltip("Click to match B to A; click again to remove the match.");
    match.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff4b295e));
    match.setColour(juce::TextButton::textColourOnId, pink);
    
    
    setSize(808, 680);
    showSettings(false);
    timerCallback();
    startTimerHz(20);
}

SpotifyABEditor::~SpotifyABEditor()
{
    juce::Desktop::getInstance().getAnimator().cancelAnimation(&spectrum, false);
    juce::Desktop::getInstance().getAnimator().cancelAnimation(&loudness, false);
    juce::Desktop::getInstance().getAnimator().cancelAnimation(&stereoAnalysis, false);
    setLookAndFeel(nullptr);
}
void SpotifyABEditor::startSpotifyRouting()
{
    parameter(audioProcessor, "spotifyCapture", 1);
    captureLaunchError = SpotifyAudioInput::launchCompanion() ? juce::String{}
        : "Capture helper is not installed in ~/Applications.";
}
void SpotifyABEditor::showSettings(bool visible)
{
    settingsVisible = visible;
    if (visible && searchPanel) { searchPanel->setActive(false); searchSpotify.setToggleState(false, juce::dontSendNotification); }
    juce::Desktop::getInstance().getAnimator().cancelAnimation(&spectrum, false);
    juce::Desktop::getInstance().getAnimator().cancelAnimation(&loudness, false);
    juce::Desktop::getInstance().getAnimator().cancelAnimation(&stereoAnalysis, false);
    spectrum.setActive(spectrumOpen && activeAnalysis == 0 && !visible);
    spectrumDrawer.setVisible(spectrumOpen && !visible);
    analysisTab.setVisible(!visible); loudnessTab.setVisible(!visible); stereoTab.setVisible(!visible);
    mainPage.setVisible(!visible); settingsPage.setVisible(visible);
    settings.setVisible(!visible); back.setVisible(visible);
    searchSpotify.setVisible(!visible && audioProcessor.parameters.getRawParameterValue("spotifyMode")->load() > 0.5f);
    setSize(spectrumOpen && !visible ? 1228 : 808, 680);
    resized();
    repaint();
}
void SpotifyABEditor::showSpectrum(bool open)
{
    spectrumOpen = open;
    analysisTab.setToggleState(open && activeAnalysis == 0, juce::dontSendNotification);
    loudnessTab.setToggleState(open && activeAnalysis == 1, juce::dontSendNotification);
    stereoTab.setToggleState(open && activeAnalysis == 2, juce::dontSendNotification);
    auto& animator = juce::Desktop::getInstance().getAnimator();
    animator.cancelAnimation(&spectrum, false);
    spectrum.setActive(open && activeAnalysis == 0 && !settingsVisible);
    if (open)
    {
        setSize(1228, 680);
        spectrumDrawer.setVisible(!settingsVisible);
        auto* card = activeAnalysis == 0 ? static_cast<juce::Component*>(&spectrum) : activeAnalysis == 1 ? static_cast<juce::Component*>(&loudness) : static_cast<juce::Component*>(&stereoAnalysis);
        card->setBounds(-408, 0, 408, spectrumDrawer.getHeight());
        animator.animateComponent(card, { 0, 0, 408, spectrumDrawer.getHeight() }, 1, 180, false, 0.2, 0.2);
    }
    else
    {
        auto* card = activeAnalysis == 0 ? static_cast<juce::Component*>(&spectrum) : activeAnalysis == 1 ? static_cast<juce::Component*>(&loudness) : static_cast<juce::Component*>(&stereoAnalysis);
        animator.animateComponent(card, { -408, 0, 408, spectrumDrawer.getHeight() }, 1, 180, false, 0.2, 0.2);
        juce::Timer::callAfterDelay(190, [safe = juce::Component::SafePointer<SpotifyABEditor>(this)]
        {
            if (safe != nullptr && !safe->spectrumOpen)
            {
                safe->spectrumDrawer.setVisible(false);
                safe->setSize(808, 680);
            }
        });
    }
}
void SpotifyABEditor::showAnalysis(int tab)
{
    const bool close = spectrumOpen && activeAnalysis == tab;
    auto& animator = juce::Desktop::getInstance().getAnimator();
    animator.cancelAnimation(&spectrum, false); animator.cancelAnimation(&loudness, false); animator.cancelAnimation(&stereoAnalysis, false);
    activeAnalysis = tab;
    spectrum.setVisible(tab == 0); loudness.setVisible(tab == 1); stereoAnalysis.setVisible(tab == 2);
    showSpectrum(!close);
}
void SpotifyABEditor::selectSide(bool reference)
{
    parameter(audioProcessor, "reference", reference ? 1.0f : 0.0f);
    if (audioProcessor.parameters.getRawParameterValue("spotifyMode")->load() > 0.5f)
        audioProcessor.spotify.takeControl();
    timerCallback();
}
void SpotifyABEditor::seekFromSlider()
{
    const auto target = static_cast<int>(songPosition.getValue());
    const auto time = juce::Time::getMillisecondCounterHiRes();
    if (target == lastSeekSubmitted && time - lastSeekSubmittedAt < 300) return;
    lastSeekSubmitted = target;
    lastSeekSubmittedAt = time;
    pendingSeekUntil = time + 1500;
    audioProcessor.spotify.seekTo(target);
}
juce::String SpotifyABEditor::timeText(double milliseconds)
{
    const auto seconds = juce::jmax(0, static_cast<int>(milliseconds / 1000));
    return juce::String(seconds / 60) + ":" + juce::String(seconds % 60).paddedLeft('0', 2);
}
void SpotifyABEditor::paint(juce::Graphics& g)
{
    g.fillAll(paper);
    g.setGradientFill(juce::ColourGradient(violet.withAlpha(0.09f), 680, 0,
        violet.withAlpha(0.0f), 400, 220, true));
    g.fillRect(getLocalBounds());
    g.setColour(line);
    g.setGradientFill(juce::ColourGradient(pink.withAlpha(0.75f), 28, 93,
        sunset.withAlpha(0.2f), static_cast<float>(getWidth() - 28), 93, false));
    g.fillRect(28, 93, getWidth() - 56, 1);
    g.setColour(line);
    if (!settingsVisible)
    {
        g.drawVerticalLine(380, 164, 602);
    }
}
void SpotifyABEditor::resized()
{
    title.setBounds(30, 20, 330, 38);
    subtitle.setBounds(32, 60, 330, 18);
    searchSpotify.setBounds(694, 254, 32, 32);
    if (searchPanel) searchPanel->setBounds(400, 110, 340, 514);
    settings.setBounds(564, 30, 166, 34); back.setBounds(564, 30, 166, 34);
    mainPage.setBounds(0, 100, 760, 580);
    settingsPage.setBounds(0, 100, 760, 580);
    mono.setBounds(32, 8, 100, 32);
    match.setBounds(146, 8, 140, 32);
    matchStatus.setBounds(38, 372, 304, 40);
    uploadSource.setBounds(412, 8, 158, 32); spotifySource.setBounds(570, 8, 158, 32);
    a.setBounds(30, 66, 320, 178); b.setBounds(410, 66, 320, 178);
    mixLabel.setBounds(38, 266, 300, 18); referenceLabel.setBounds(418, 266, 264, 18);
    mixLevel.setBounds(30, 290, 320, 32);
    referenceLevel.setBounds(410, 290, 320, 32); spotifyVolume.setBounds(410, 290, 320, 32);
    mixBand.setBounds(38, 420, 304, 94);
    referenceBand.setBounds(418, 420, 304, 94);
    mixMeter.setBounds(38, 342, 300, 24);
    track.setBounds(418, 338, 304, 26);
    referenceSlots.setBounds(418, 338, 304, 32);
    songPosition.setBounds(408, 376, 324, 24);
    elapsed.setBounds(418, 402, 100, 18); duration.setBounds(622, 402, 100, 18);
    previous.setBounds(480, 432, 46, 46); playPause.setBounds(544, 426, 58, 58); next.setBounds(620, 432, 46, 46);
    load.setBounds(410, 380, 188, 30); restart.setBounds(610, 380, 120, 30);
    analysisTab.setBounds(762, 110, 40, 174);
    loudnessTab.setBounds(762, 292, 40, 174);
    stereoTab.setBounds(762, 474, 40, 174);
    spectrumDrawer.setBounds(808, 110, 408, 540);
    for (auto* card : std::initializer_list<juce::Component*> { &spectrum, &loudness, &stereoAnalysis })
        card->setBounds(spectrumOpen && !settingsVisible ? 0 : -408, 0, 408, spectrumDrawer.getHeight());
    status.setBounds(32, 525, 696, 38);
    settingsHeading.setBounds(34, 26, 690, 46);
    settingsIntro.setBounds(36, 82, 684, 22);
    clientLabel.setBounds(36, 110, 600, 20); clientID.setBounds(36, 140, 688, 40);
    redirectLabel.setBounds(36, 190, 688, 24);
    connect.setBounds(36, 232, 170, 36); disconnect.setBounds(218, 232, 120, 36);
    developerSetup.setBounds(352, 232, 190, 36); openSpotify.setBounds(554, 232, 170, 36);
    follow.setBounds(34, 330, 350, 30);
    captureAudio.setBounds(34, 370, 480, 30); openCapture.setBounds(554, 370, 170, 30);
    captureStatus.setBounds(36, 404, 688, 44);
    sourceLabel.setBounds(36, 460, 300, 18); source.setBounds(36, 486, 300, 34);
    connectionStatus.setBounds(36, 528, 688, 44);
}
void SpotifyABEditor::timerCallback()
{
    if (spectrumOpen && !settingsVisible)
    {
        if (activeAnalysis == 0) spectrum.update();
        else if (activeAnalysis == 1) loudness.update();
        else stereoAnalysis.update();
    }
    const bool spotifyMode = audioProcessor.parameters.getRawParameterValue("spotifyMode")->load() > 0.5f;
    searchSpotify.setVisible(spotifyMode && !settingsVisible);
    if (!spotifyMode && searchPanel && searchPanel->isVisible()) { searchPanel->setActive(false); searchSpotify.setToggleState(false, juce::dontSendNotification); }

    uploadSource.setToggleState(!spotifyMode, juce::dontSendNotification);
    spotifySource.setToggleState(spotifyMode, juce::dontSendNotification);
    b.setCaption(spotifyMode ? "SPOTIFY" : "REFERENCE");
    const bool captured = audioProcessor.parameters.getRawParameterValue("spotifyCapture")->load() > 0.5f;
    const bool reference = audioProcessor.parameters.getRawParameterValue("reference")->load() > 0.5f;
    a.setToggleState(!reference, juce::dontSendNotification); b.setToggleState(reference, juce::dontSendNotification);
    const auto snapshot = audioProcessor.spotify.snapshot();
    const bool usable = spotifyMode && snapshot.connected && !snapshot.busy;
    referenceBand.setVisible(!spotifyMode || captured);
    if (spotifyMode && captured)
    {
        track.setBounds(418, 338, 194, 26);
        previous.setBounds(620, 336, 32, 32); playPause.setBounds(656, 336, 32, 32); next.setBounds(692, 336, 32, 32);
    }
    else
    {
        track.setBounds(418, 338, 304, 26);
        previous.setBounds(480, 432, 46, 46); playPause.setBounds(544, 426, 58, 58); next.setBounds(620, 432, 46, 46);
    }
    const auto routingStatus = audioProcessor.spotifyAudio.status();
    captureStatus.setText(captureLaunchError.isNotEmpty() ? captureLaunchError : isProblem(routingStatus) && captured ? routingStatus
        : captured ? (audioProcessor.spotifyAudio.routed() ? "Routed" : "Connecting") : "Off", juce::dontSendNotification);
    referenceSlots.setVisible(!spotifyMode); track.setVisible(spotifyMode);
    const auto slotNames = audioProcessor.referenceNames();
    for (int i = 0; i < slotNames.size(); ++i)
        if (referenceSlots.getItemText(i) != slotNames[i]) referenceSlots.changeItemText(i + 1, slotNames[i]);
    mixBand.refresh(); referenceBand.refresh();
    const auto comparison = audioProcessor.comparison.snapshot();
    const bool matchReady = audioProcessor.comparisonReady(comparison);
    const bool locked = audioProcessor.loudnessMatchLocked();
    const bool supported = !spotifyMode || captured;
    // This JUCE build only updates toggle state while a button is enabled.
    match.setEnabled(true);
    match.setToggleState(locked, juce::dontSendNotification);
    match.setEnabled(locked || matchReady);
    matchStatus.setColour(juce::Label::textColourId, locked ? sunset : muted);
    matchStatus.setText(supported && locked ? "B " + juce::String(audioProcessor.loudnessMatchDb(), 1) + " dB" : juce::String{}, juce::dontSendNotification);
    referenceLevel.setVisible(!spotifyMode); spotifyVolume.setVisible(spotifyMode);
    for (auto* c : std::initializer_list<juce::Component*> { &songPosition, &elapsed, &duration, &previous, &playPause, &next })
        c->setVisible(spotifyMode);
    for (auto* c : std::initializer_list<juce::Component*> { &load, &restart }) c->setVisible(!spotifyMode);
    for (auto* c : std::initializer_list<juce::Component*> { &previous, &playPause, &next }) c->setEnabled(usable);
    spotifyVolume.setEnabled(spotifyMode && (snapshot.connected || captured));
    connect.setEnabled(!snapshot.busy); disconnect.setEnabled(snapshot.connected && !snapshot.busy);
    connectionStatus.setText(isProblem(snapshot.status) ? snapshot.status : snapshot.busy ? "Connecting" : snapshot.connected ? "Connected" : "Disconnected", juce::dontSendNotification);
    referenceLabel.setText(spotifyMode ? "SPOTIFY VOLUME" : "REFERENCE LEVEL", juce::dontSendNotification);
    track.setText(spotifyMode ? (!snapshot.connected ? "Spotify" : snapshot.track) : audioProcessor.referenceName(), juce::dontSendNotification);
    mixMeter.setText("Mix RMS  " + juce::String(juce::Decibels::gainToDecibels(audioProcessor.mixRms.load(), -100.0f), 1) + " dBFS", juce::dontSendNotification);
    status.setText(spotifyMode && captured && isProblem(routingStatus) ? routingStatus
        : spotifyMode && isProblem(snapshot.status) ? snapshot.status : juce::String{}, juce::dontSendNotification);
    if (!spotifyMode && localLoadError.isNotEmpty() && juce::Time::getMillisecondCounterHiRes() < localLoadErrorUntil)
        status.setText(localLoadError, juce::dontSendNotification);
    const auto currentTime = juce::Time::getMillisecondCounterHiRes();
    const bool fresh = snapshot.sampledAt > 0 && currentTime - snapshot.sampledAt < 15000;
    songPosition.setEnabled(usable && snapshot.canSeek && snapshot.durationMs > 0 && fresh);
    if (!draggingPosition && currentTime > pendingSeekUntil)
    {
        const double estimate = snapshot.positionMs + (snapshot.playing && fresh ? currentTime - snapshot.sampledAt : 0);
        songPosition.setRange(0, juce::jmax(1, snapshot.durationMs - 1), 1);
        songPosition.setValue(juce::jlimit(0.0, static_cast<double>(juce::jmax(0, snapshot.durationMs - 1)), estimate), juce::dontSendNotification);
    }
    elapsed.setText(timeText(songPosition.getValue()), juce::dontSendNotification);
    duration.setText(timeText(snapshot.durationMs), juce::dontSendNotification);
    playPause.setIcon(snapshot.playing ? TransportIconButton::pause : TransportIconButton::play);
    
}
