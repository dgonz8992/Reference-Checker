#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "SpotifyClient.h"

class SpotifySearchPanel final : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit SpotifySearchPanel(SpotifyClient&);
    void setActive(bool);
    std::function<void()> onClose, onPlayed;
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    int getNumRows() override;
    void paintListBoxItem(int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged(int) override;
    void listBoxItemClicked(int, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked(int, const juce::MouseEvent&) override;
    void returnKeyPressed(int) override;
    void timerCallback() override;
    void submit();
    void playRow(int);
    void dismiss();
    SpotifyClient& client;
    SpotifyClient::SearchSnapshot values;
    juce::TextEditor query;
    juce::TextButton search { "Search" }, close { "X" }, play { "Play" };
    juce::Label status;
    juce::ListBox results { "Spotify results", this };
    unsigned pendingPlay = 0, displayedRequest = 0;
    bool haveResults = false;
};
