#include "SpectrumAnalyzer.h"

void SpectrumFeed::prepare(double rate)
{
    sampleRate = rate;
    writePosition = collected = sinceFrame = 0;
    previousContext = -1;
}
void SpectrumFeed::push(const juce::AudioBuffer<float>& audio, int sourceContext)
{
    context.store(sourceContext);
    if (!enabled.load(std::memory_order_relaxed))
    {
        writePosition = collected = sinceFrame = 0;
        return;
    }
    if (sourceContext != previousContext)
    {
        writePosition = collected = sinceFrame = 0;
        previousContext = sourceContext;
    }
    if (audio.getNumChannels() == 0) return;
    const auto* l = audio.getReadPointer(0);
    const auto* r = audio.getReadPointer(audio.getNumChannels() > 1 ? 1 : 0);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
    {
        left[static_cast<size_t>(writePosition)] = l[sample];
        right[static_cast<size_t>(writePosition)] = r[sample];
        writePosition = (writePosition + 1) % size;
        collected = juce::jmin(size, collected + 1);
        ++sinceFrame;
        if (collected < size || sinceFrame < hop) continue;
        sinceFrame = 0;
        int start1, count1, start2, count2;
        fifo.prepareToWrite(1, start1, count1, start2, count2);
        if (count1 == 0) continue; // If the editor is behind, drop a visual frame rather than wait.
        auto& output = frames[static_cast<size_t>(start1)];
        for (int i = 0; i < size; ++i)
        {
            const auto index = static_cast<size_t>((writePosition + i) % size);
            output.left[static_cast<size_t>(i)] = left[index];
            output.right[static_cast<size_t>(i)] = right[index];
        }
        output.sampleRate = sampleRate;
        output.context = sourceContext;
        fifo.finishedWrite(1);
    }
}
bool SpectrumFeed::pop(Frame& output)
{
    int start1, count1, start2, count2;
    fifo.prepareToRead(1, start1, count1, start2, count2);
    if (count1 == 0) return false;
    output = frames[static_cast<size_t>(start1)];
    fifo.finishedRead(1);
    return true;
}

SpectrumAnalysis::SpectrumAnalysis()
{
    double sum = 0;
    for (size_t i = 0; i < window.size(); ++i)
    {
        window[i] = static_cast<float>(0.5 * (1 - std::cos(juce::MathConstants<double>::twoPi * static_cast<double>(i) / (SpectrumFeed::size - 1))));
        sum += window[i];
    }
    normalisation = static_cast<float>(2.0 / sum);
    reset();
}
void SpectrumAnalysis::reset()
{
    livePower.fill(0); averagePower.fill(0);
    liveDb.fill(-100); averageDb.fill(-100);
    initialised = false;
}
void SpectrumAnalysis::process(const SpectrumFeed::Frame& frame)
{
    if (frame.sampleRate <= 0) return;
    if (context != frame.context || std::abs(sampleRate - frame.sampleRate) > 0.001)
    {
        context = frame.context;
        reset();
    }
    sampleRate = frame.sampleRate;
    left.fill(0); right.fill(0);
    for (size_t i = 0; i < window.size(); ++i)
    {
        left[i] = frame.left[i] * window[i];
        right[i] = frame.right[i] * window[i];
    }
    fft.performFrequencyOnlyForwardTransform(left.data(), true);
    fft.performFrequencyOnlyForwardTransform(right.data(), true);
    const auto liveDecay = static_cast<float>(std::exp(-SpectrumFeed::hop / (sampleRate * 0.12)));
    const auto averageDecay = static_cast<float>(std::exp(-SpectrumFeed::hop / (sampleRate * 3.0)));
    for (size_t i = 0; i < livePower.size(); ++i)
    {
        const auto scale = (i == 0 || i == livePower.size() - 1) ? normalisation * 0.5f : normalisation;
        const auto a = left[i] * scale, b = right[i] * scale;
        const auto power = 0.5f * (a * a + b * b);
        livePower[i] = initialised ? liveDecay * livePower[i] + (1 - liveDecay) * power : power;
        averagePower[i] = initialised ? averageDecay * averagePower[i] + (1 - averageDecay) * power : power;
        liveDb[i] = juce::jmax(-100.0f, 10.0f * std::log10(juce::jmax(1.0e-10f, livePower[i])));
        averageDb[i] = juce::jmax(-100.0f, 10.0f * std::log10(juce::jmax(1.0e-10f, averagePower[i])));
    }
    initialised = true;
}

SpectrumDisplay::SpectrumDisplay(SpectrumFeed& input) : feed(input)
{
    while (feed.pop(frame)) {} // Discard frames from an earlier editor session.
    feed.enabled.store(true);
    addAndMakeVisible(resetAverage);
    resetAverage.onClick = [this] { analysis.reset(); repaint(); };
    resetAverage.setTooltip("Restart the three-second averaged spectrum");
}
SpectrumDisplay::~SpectrumDisplay() { feed.enabled.store(false); }
void SpectrumDisplay::setActive(bool active)
{
    if (feed.enabled.load() == active) return;
    feed.enabled.store(false);
    while (feed.pop(frame)) {}
    analysis.reset(); lastFrameAt = 0;
    feed.enabled.store(active);
}
void SpectrumDisplay::resized() { resetAverage.setBounds(getWidth() - 126, 8, 114, 26); }
void SpectrumDisplay::update()
{
    const auto context = feed.context.load();
    const bool spotifyAudible = context >= 0 && (context & 3) == 3;
    const auto source = context >= 0 && (context & 1) != 0
        ? ((context & 8192) != 0 ? juce::String("B / Spotify audio") : spotifyAudible ? juce::String("B / Spotify") : "B / Reference " + juce::String(((context >> 2) & 3) + 1))
        : juce::String("A / Mix");
    const auto time = juce::Time::getMillisecondCounterHiRes();
    externalAudio = spotifyAudible;
    resetAverage.setEnabled(!externalAudio);
    if (sourceLabel != source)
    {
        sourceLabel = source;
        analysis.reset();
    }
    bool received = false;
    while (feed.pop(frame))
    {
        if (!externalAudio && frame.context == context) analysis.process(frame);
        received = true;
    }
    if (received) lastFrameAt = time;
    // Allow the traces to decay after a host stops calling processBlock.
    if (!received && !externalAudio && lastFrameAt > 0 && time - lastFrameAt > 200 && time - lastTickAt > 45)
    {
        frame.left.fill(0); frame.right.fill(0);
        analysis.process(frame);
    }
    lastTickAt = time;
    repaint();
}
void SpectrumDisplay::paint(juce::Graphics& g)
{
    const juce::Colour ink(0xfff5effa), muted(0xffaaa1b8), pink(0xffff5fa2), orange(0xffffa578);
    auto bounds = getLocalBounds().toFloat().reduced(1);
    g.setColour(juce::Colour(0xff100d16)); g.fillRoundedRectangle(bounds, 12);
    g.setColour(juce::Colour(0xff2a2235)); g.drawRoundedRectangle(bounds, 12, 1);
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.setColour(ink); g.drawText("SPECTRUM", 14, 10, 90, 22, juce::Justification::centredLeft);
    g.setFont(juce::FontOptions(10.0f));
    g.setColour(muted); g.drawText(sourceLabel, 102, 10, juce::jmax(80, getWidth() - 240), 22, juce::Justification::centredLeft);
    const bool narrow = getWidth() < 560;
    g.setColour(pink); g.drawText("Live", narrow ? 44 : 294, narrow ? 34 : 10, 40, 22, juce::Justification::centredLeft);
    g.setColour(orange); g.drawText("Average / 3 s", narrow ? 94 : 344, narrow ? 34 : 10, 130, 22, juce::Justification::centredLeft);
    const auto plot = bounds.withTrimmedTop(narrow ? 64.0f : 40.0f).withTrimmedBottom(24).withTrimmedLeft(42).withTrimmedRight(14);
    const auto maximumHz = juce::jmin(20000.0, analysis.sampleRate * 0.49);
    const auto xFor = [&](double hz) { return plot.getX() + static_cast<float>(std::log(hz / 20) / std::log(maximumHz / 20)) * plot.getWidth(); };
    const auto yFor = [&](float db) { return plot.getBottom() - juce::jlimit(0.0f, 1.0f, (db + 96) / 96) * plot.getHeight(); };
    g.setColour(muted); g.drawText("dBFS", 5, narrow ? 52 : 29, 32, 12, juce::Justification::centredRight);
    for (const auto db : { 0, -24, -48, -72, -96 })
    {
        const auto y = yFor(static_cast<float>(db));
        g.setColour(juce::Colour(0xff272031)); g.drawHorizontalLine(juce::roundToInt(y), plot.getX(), plot.getRight());
        g.setColour(muted); g.drawText(juce::String(db), 3, juce::roundToInt(y) - 7, 32, 14, juce::Justification::centredRight);
    }
    for (const auto hz : { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 })
    {
        if (hz > maximumHz) continue;
        const auto x = xFor(hz);
        g.setColour(juce::Colour(0xff272031)); g.drawVerticalLine(juce::roundToInt(x), plot.getY(), plot.getBottom());
        g.setColour(muted); g.drawText(hz >= 1000 ? juce::String(hz / 1000) + "k" : juce::String(hz),
                                     juce::roundToInt(x) - 18, juce::roundToInt(plot.getBottom()) + 5, 36, 15, juce::Justification::centred);
    }
    if (externalAudio)
    {
        g.setColour(muted); g.setFont(juce::FontOptions(13.0f));
        g.drawText("Spotify audio is external - spectrum unavailable", plot, juce::Justification::centred);
        return;
    }
    const auto makePath = [&](const std::array<float, SpectrumAnalysis::bins>& levels)
    {
        juce::Path path;
        bool first = true;
        // Max-bin display pooling preserves narrow peaks on the logarithmic grid.
        int previousBin = 1;
        const auto width = juce::jmax(1, juce::roundToInt(plot.getWidth()));
        for (int pixel = 0; pixel <= width; ++pixel)
        {
            const auto hz = 20 * std::pow(maximumHz / 20, static_cast<double>(pixel) / width);
            const auto position = juce::jlimit(1.0, static_cast<double>(SpectrumAnalysis::bins - 1), hz * SpectrumFeed::size / analysis.sampleRate);
            const auto bin = static_cast<int>(position);
            const auto nextBin = juce::jmin(bin + 1, SpectrumAnalysis::bins - 1);
            const auto fraction = static_cast<float>(position - bin);
            auto db = levels[static_cast<size_t>(bin)] + fraction * (levels[static_cast<size_t>(nextBin)] - levels[static_cast<size_t>(bin)]);
            if (bin > previousBin + 1)
                for (int i = previousBin + 1; i <= bin; ++i) db = juce::jmax(db, levels[static_cast<size_t>(i)]);
            previousBin = bin;
            const auto x = plot.getX() + static_cast<float>(pixel) * plot.getWidth() / static_cast<float>(width);
            if (first) { path.startNewSubPath(x, yFor(db)); first = false; }
            else path.lineTo(x, yFor(db));
        }
        return path;
    };
    auto live = makePath(analysis.liveDb);
    auto fill = live; fill.lineTo(plot.getRight(), plot.getBottom()); fill.lineTo(plot.getX(), plot.getBottom()); fill.closeSubPath();
    g.setGradientFill(juce::ColourGradient(pink.withAlpha(0.16f), plot.getTopLeft(), pink.withAlpha(0.01f), plot.getBottomLeft(), false));
    g.fillPath(fill);
    g.setColour(pink.withAlpha(0.8f)); g.strokePath(live, juce::PathStrokeType(1.2f));
    g.setColour(orange); g.strokePath(makePath(analysis.averageDb), juce::PathStrokeType(1.8f));
}
