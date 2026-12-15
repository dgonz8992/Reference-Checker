#include "SpotifySearch.h"

namespace
{
const juce::Colour ink(0xfff5effa), muted(0xffaaa1b8), pink(0xffff5fa2), orange(0xffffa578);
}
SpotifySearchPanel::SpotifySearchPanel(SpotifyClient& input) : client(input)
{
    setTitle("Spotify search"); setOpaque(false);
    for (auto* c : std::initializer_list<juce::Component*>{ &query, &search, &close, &play, &status, &results }) addAndMakeVisible(c);
    query.setTextToShowWhenEmpty("Search Spotify", muted); query.setInputRestrictions(250);
    query.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff100d16));
    query.setColour(juce::TextEditor::textColourId, ink);
    query.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff4b295e));
    query.onReturnKey = [this] { submit(); };
    query.onEscapeKey = [this] { dismiss(); };
    query.onTextChange = [this]
    {
        client.searchTracks({}); values = client.searchSnapshot(); haveResults = false;
        results.deselectAllRows(); results.updateContent(); status.setText({}, juce::dontSendNotification); play.setEnabled(false);
    };
    search.onClick = [this] { submit(); };
    close.onClick = [this] { dismiss(); };
    play.onClick = [this] { playRow(results.getSelectedRow()); };
    play.setEnabled(false);
    status.setColour(juce::Label::textColourId, muted); status.setFont(juce::FontOptions(11));
    results.setRowHeight(48); results.setMultipleSelectionEnabled(false);
    results.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff100d16));
    results.setOutlineThickness(0);
    results.setWantsKeyboardFocus(true);
    setVisible(false);
}
void SpotifySearchPanel::setActive(bool active)
{
    setVisible(active);
    if (active) { toFront(false); startTimerHz(10); timerCallback(); query.grabKeyboardFocus(); }
    else if (pendingPlay == 0) stopTimer();
}
void SpotifySearchPanel::dismiss() { setActive(false); if (onClose) onClose(); }
void SpotifySearchPanel::submit()
{
    if (pendingPlay != 0) return;
    haveResults = true; results.deselectAllRows();
    client.searchTracks(query.getText()); startTimerHz(10); timerCallback();
}
void SpotifySearchPanel::playRow(int row)
{
    if (pendingPlay != 0 || row < 0 || row >= values.tracks.size()) return;
    pendingPlay = client.playSearchTrack(values.tracks[row]); startTimerHz(10); timerCallback();
}
int SpotifySearchPanel::getNumRows() { return values.tracks.size(); }
void SpotifySearchPanel::selectedRowsChanged(int row) { play.setEnabled(row >= 0 && row < values.tracks.size() && pendingPlay == 0); }
void SpotifySearchPanel::listBoxItemClicked(int row, const juce::MouseEvent& event)
{
    if (event.position.x >= static_cast<float>(results.getWidth() - 44)) playRow(row);
}
void SpotifySearchPanel::listBoxItemDoubleClicked(int row, const juce::MouseEvent&) { playRow(row); }
void SpotifySearchPanel::returnKeyPressed(int row) { playRow(row); }
void SpotifySearchPanel::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= values.tracks.size()) return;
    const auto& track = values.tracks.getReference(row);
    if (selected) { g.setColour(juce::Colour(0xff35203f)); g.fillRoundedRectangle(2, 1, static_cast<float>(width - 4), static_cast<float>(height - 2), 6); }
    g.setColour(ink); g.setFont(juce::FontOptions(13, juce::Font::bold));
    g.drawText(track.title, 10, 4, width - 60, 20, juce::Justification::centredLeft);
    g.setColour(muted); g.setFont(juce::FontOptions(11));
    g.drawText(track.artist, 10, 25, width - 106, 18, juce::Justification::centredLeft);
    const int seconds = track.durationMs / 1000;
    g.drawText(juce::String(seconds / 60) + ":" + juce::String(seconds % 60).paddedLeft('0', 2), width - 91, 25, 43, 18, juce::Justification::centredRight);
    juce::Path triangle; const auto x = static_cast<float>(width - 28), y = static_cast<float>(height / 2);
    triangle.addTriangle(x - 4, y - 6, x - 4, y + 6, x + 6, y);
    g.setColour(orange); g.fillPath(triangle);
}
void SpotifySearchPanel::timerCallback()
{
    if (!isVisible() && pendingPlay == 0) { stopTimer(); return; }
    const auto next = client.searchSnapshot();
    if (pendingPlay != 0 && !next.playPending && next.completedPlay != pendingPlay) pendingPlay = 0;
    if (next.request != displayedRequest) { displayedRequest = next.request; results.deselectAllRows(); }
    values = next; results.updateContent(); results.repaint();
    const bool busy = values.searching || pendingPlay != 0;
    search.setEnabled(!busy && query.getText().trim().isNotEmpty());
    query.setEnabled(pendingPlay == 0); results.setEnabled(pendingPlay == 0);
    play.setEnabled(!busy && results.getSelectedRow() >= 0 && results.getSelectedRow() < values.tracks.size());
    status.setText(values.error.isNotEmpty() ? values.error : pendingPlay != 0 ? "Loading" : values.searching ? "Searching"
        : haveResults && query.getText().trim().isNotEmpty() && values.tracks.isEmpty() ? "No results" : "", juce::dontSendNotification);
    if (pendingPlay != 0 && values.completedPlay == pendingPlay)
    {
        pendingPlay = 0;
        if (values.playSucceeded) { if (onPlayed) onPlayed(); dismiss(); }
        else { query.setEnabled(true); results.setEnabled(true); play.setEnabled(results.getSelectedRow() >= 0); }
    }
}
void SpotifySearchPanel::resized()
{
    close.setBounds(getWidth() - 42, 12, 28, 28);
    query.setBounds(14, 52, getWidth() - 103, 34); search.setBounds(getWidth() - 81, 52, 67, 34);
    results.setBounds(10, 98, getWidth() - 20, getHeight() - 164);
    status.setBounds(14, getHeight() - 55, getWidth() - 112, 34);
    play.setBounds(getWidth() - 91, getHeight() - 55, 77, 34);
}
void SpotifySearchPanel::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff08070c)); g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1), 12);
    g.setColour(juce::Colour(0xff74518b)); g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1), 12, 1);
    g.setColour(pink); g.setFont(juce::FontOptions(17, juce::Font::bold));
    g.drawText("Spotify", 16, 12, getWidth() - 76, 28, juce::Justification::centredLeft);
}
