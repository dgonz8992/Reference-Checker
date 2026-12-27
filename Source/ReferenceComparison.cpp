#include "ReferenceComparison.h"

namespace
{
float smoothedLevel(const std::array<float, SpectrumAnalysis::bins>& db, double rate, double hz)
{
    // Integrate FFT power over a one-octave window, weighted at fractional bin edges.
    const auto width = rate / SpectrumFeed::size;
    const auto low = hz / std::pow(2.0, 0.5), high = hz * std::pow(2.0, 0.5);
    if (low >= rate * 0.5) return -100;
    double power = 0, weight = 0;
    const int first = juce::jmax(1, static_cast<int>(low / width - 0.5));
    const int last = juce::jmin(SpectrumAnalysis::bins - 1, static_cast<int>(high / width + 0.5));
    for (int bin = first; bin <= last; ++bin)
    {
        const auto overlap = juce::jmax(0.0, juce::jmin(high, (bin + 0.5) * width) - juce::jmax(low, (bin - 0.5) * width));
        power += std::pow(10.0, db[static_cast<size_t>(bin)] / 10.0) * overlap;
        weight += overlap;
    }
    return weight > 0 ? static_cast<float>(10 * std::log10(juce::jmax(1e-10, power / weight))) : -100.0f;
}
}
ComparisonAnalysis::ComparisonAnalysis() { mixFeed.enabled.store(true); referenceFeed.enabled.store(true); }
ComparisonAnalysis::~ComparisonAnalysis()
{
    if (mixMeter) ebur128_destroy(&mixMeter);
    if (referenceMeter) ebur128_destroy(&referenceMeter);
}
void ComparisonAnalysis::prepare(double rate, int channels)
{
    if (mixMeter) ebur128_destroy(&mixMeter);
    if (referenceMeter) ebur128_destroy(&referenceMeter);
    sampleRate = rate; channelCount = channels; samples = 0; haveSpectrum = false;
    mixMeter = ebur128_init(static_cast<unsigned>(channels), static_cast<unsigned long>(std::llround(rate)), EBUR128_MODE_I | EBUR128_MODE_S | EBUR128_MODE_HISTOGRAM | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_LRA);
    referenceMeter = ebur128_init(static_cast<unsigned>(channels), static_cast<unsigned long>(std::llround(rate)), EBUR128_MODE_I | EBUR128_MODE_S | EBUR128_MODE_HISTOGRAM | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_LRA);
    resetSpectra();
    mixBuffer.setSize(channels, 512); referenceBuffer.setSize(channels, 512);
}
void ComparisonAnalysis::resetSpectra()
{
    mixFeed.prepare(sampleRate); referenceFeed.prepare(sampleRate);
    while (mixFeed.pop(frame)) {} while (referenceFeed.pop(frame)) {}
    mixSpectrum.reset(); referenceSpectrum.reset(); haveSpectrum = false;
}
void ComparisonAnalysis::process(const float* a, const float* b, int frames)
{
    if (frames <= 0 || frames > 512 || !mixMeter || !referenceMeter) return;
    ebur128_add_frames_float(mixMeter, a, static_cast<size_t>(frames));
    ebur128_add_frames_float(referenceMeter, b, static_cast<size_t>(frames));
    for (int ch = 0; ch < channelCount; ++ch)
        for (int i = 0; i < frames; ++i)
        {
            mixBuffer.setSample(ch, i, a[i * channelCount + ch]);
            referenceBuffer.setSample(ch, i, b[i * channelCount + ch]);
        }
    // Worker blocks are fixed at 512 samples (tests also use full blocks).
    if (frames == 512)
    {
        mixFeed.push(mixBuffer, 0); referenceFeed.push(referenceBuffer, 0);
        while (mixFeed.pop(frame)) { mixSpectrum.process(frame); haveSpectrum = true; }
        while (referenceFeed.pop(frame)) referenceSpectrum.process(frame);
    }
    samples += static_cast<uint64_t>(frames);
}
double ComparisonAnalysis::frequency(int band) { return 20 * std::pow(1000.0, band / static_cast<double>(ComparisonReadings::bands - 1)); }
ComparisonReadings ComparisonAnalysis::readings() const
{
    ComparisonReadings out;
    out.seconds = static_cast<double>(samples) / sampleRate; out.spectrumReady = haveSpectrum;
    if (mixMeter && referenceMeter)
    {
        if (out.seconds >= 0.4)
        {
            ebur128_loudness_momentary(mixMeter, &out.mixMomentary);
            ebur128_loudness_momentary(referenceMeter, &out.referenceMomentary);
        }
        double aPeak = 0, bPeak = 0;
        for (int ch = 0; ch < channelCount; ++ch)
        {
            double a = 0, b = 0;
            ebur128_true_peak(mixMeter, static_cast<unsigned>(ch), &a);
            ebur128_true_peak(referenceMeter, static_cast<unsigned>(ch), &b);
            aPeak = juce::jmax(aPeak, a); bPeak = juce::jmax(bPeak, b);
        }
        out.mixPeak = aPeak > 0 ? 20 * std::log10(aPeak) : -INFINITY;
        out.referencePeak = bPeak > 0 ? 20 * std::log10(bPeak) : -INFINITY;
        if (out.seconds >= 60)
        {
            ebur128_loudness_range(mixMeter, &out.mixRange); ebur128_loudness_range(referenceMeter, &out.referenceRange);
        }
    }
    if (mixMeter && referenceMeter && out.seconds >= 3)
    {
        ebur128_loudness_shortterm(mixMeter, &out.mixLufs);
        ebur128_loudness_shortterm(referenceMeter, &out.referenceLufs);
        out.loudnessReady = std::isfinite(out.mixLufs) && std::isfinite(out.referenceLufs)
            && out.mixLufs > -60 && out.referenceLufs > -60;
    }
    for (int i = 0; i < ComparisonReadings::bands; ++i)
    {
        const auto index = static_cast<size_t>(i);
        const auto hz = frequency(i);
        out.mix[index] = smoothedLevel(mixSpectrum.averageDb, sampleRate, hz);
        out.reference[index] = smoothedLevel(referenceSpectrum.averageDb, sampleRate, hz);

    }
    return out;
}
IntegratedMeasurement::~IntegratedMeasurement()
{
    if (aMeter) ebur128_destroy(&aMeter);
    if (bMeter) ebur128_destroy(&bMeter);
}
void IntegratedMeasurement::prepare(double rate, int channels)
{
    if (aMeter) ebur128_destroy(&aMeter);
    if (bMeter) ebur128_destroy(&bMeter);
    sampleRate = rate; channelCount = channels; aSamples = bSamples = 0;
    aMeter = ebur128_init(static_cast<unsigned>(channels), static_cast<unsigned long>(std::llround(rate)), EBUR128_MODE_I | EBUR128_MODE_HISTOGRAM);
    bMeter = ebur128_init(static_cast<unsigned>(channels), static_cast<unsigned long>(std::llround(rate)), EBUR128_MODE_I | EBUR128_MODE_HISTOGRAM);
}
void IntegratedMeasurement::process(const float* a, const float* b, int frames, bool referenceAvailable, float matchDb)
{
    if (!aMeter || !bMeter || frames <= 0 || frames > 512) return;
    if (ebur128_add_frames_float(aMeter, a, static_cast<size_t>(frames)) == EBUR128_SUCCESS) aSamples += static_cast<uint64_t>(frames);
    if (!referenceAvailable) return;
    const auto scale = juce::Decibels::decibelsToGain(matchDb);
    for (int i = 0; i < frames * channelCount; ++i) matchedReference[static_cast<size_t>(i)] = b[i] * scale;
    if (ebur128_add_frames_float(bMeter, matchedReference.data(), static_cast<size_t>(frames)) == EBUR128_SUCCESS) bSamples += static_cast<uint64_t>(frames);
}
void IntegratedMeasurement::appendTo(ComparisonReadings& out) const
{
    out.mixMeasuredSeconds = static_cast<double>(aSamples) / sampleRate;
    out.referenceMeasuredSeconds = static_cast<double>(bSamples) / sampleRate;
    if (aMeter && out.mixMeasuredSeconds >= 0.4) ebur128_loudness_global(aMeter, &out.mixIntegrated);
    if (bMeter && out.referenceMeasuredSeconds >= 0.4) ebur128_loudness_global(bMeter, &out.referenceIntegrated);
}

ReferenceComparison::ReferenceComparison() : Thread("Reference comparison"), blocks(std::make_unique<std::array<Block, capacity>>()) { startThread(); }
ReferenceComparison::~ReferenceComparison() { stopThread(3000); }
void ReferenceComparison::prepare(double rate) { sampleRate = rate; position = 0; reset(); }
void ReferenceComparison::reset() { revision.fetch_add(1); integrationRevision.fetch_add(1); notify(); }
ComparisonReadings ReferenceComparison::snapshot() const { juce::ScopedLock lock(resultLock); return result; }
void ReferenceComparison::push(float aL, float aR, float bL, float bR, int channels, int identity, bool available, float aGain, float bGain, float matchDb)
{
    const auto integratedSerial = integrationRevision.load(std::memory_order_relaxed);
    const auto running = integrationRunning.load(std::memory_order_relaxed);
    if (staging.integrationRevision != integratedSerial || staging.integrating != running || std::abs(staging.matchDb - matchDb) > 1e-5f) position = 0;
    auto serial = revision.load(std::memory_order_relaxed);
    const bool changed = staging.identity != identity || staging.channels != channels || staging.available != available
        || std::abs(staging.aGain - aGain) > 1e-6f || std::abs(staging.bGain - bGain) > 1e-6f;
    if (staging.revision != serial || changed)
    {
        position = 0;
        if (changed && staging.identity >= 0 && staging.revision == serial) serial = revision.fetch_add(1) + 1;
    }
    if (position == 0)
    { staging.rate = sampleRate; staging.channels = channels; staging.identity = identity; staging.available = available; staging.revision = serial; staging.aGain = aGain; staging.bGain = bGain; staging.integrationRevision = integratedSerial; staging.integrating = running; staging.matchDb = matchDb; }
    const auto index = static_cast<size_t>(position * channels);
    staging.a[index] = aL * aGain; staging.b[index] = bL * bGain;
    if (channels == 2) { staging.a[index + 1] = aR * aGain; staging.b[index + 1] = bR * bGain; }
    if (++position != blockSize) return;
    int start1, count1, start2, count2;
    fifo.prepareToWrite(1, start1, count1, start2, count2);
    if (count1 > 0) { (*blocks)[static_cast<size_t>(start1)] = staging; fifo.finishedWrite(1); }
    else { revision.fetch_add(1); integrationRevision.fetch_add(1); } // Never combine discontinuous audio into a loudness match.
    position = 0;
}
void ReferenceComparison::run()
{
    auto analysis = std::make_unique<ComparisonAnalysis>();
    IntegratedMeasurement integrated;
    Block previous; bool prepared = false;
    unsigned integratedSerial = 0, spectralSerial = 0;
    int sincePublish = 0;
    while (!threadShouldExit())
    {
        if (prepared && integratedSerial != integrationRevision.load())
        {
            integratedSerial = integrationRevision.load(); integrated.prepare(previous.rate, previous.channels);
            juce::ScopedLock lock(resultLock);
            result.mixIntegrated = result.referenceIntegrated = -INFINITY;
            result.mixMeasuredSeconds = result.referenceMeasuredSeconds = 0; result.integrationRevision = integratedSerial;
        }
        if (prepared && spectralSerial != spectraRevision.load())
        {
            spectralSerial = spectraRevision.load(); analysis->resetSpectra();
            juce::ScopedLock lock(resultLock); result.spectrumReady = false;
        }
        int start1, count1, start2, count2;
        fifo.prepareToRead(1, start1, count1, start2, count2);
        if (count1 == 0) { wait(4); continue; }
        const auto block = (*blocks)[static_cast<size_t>(start1)]; fifo.finishedRead(1);
        if (block.revision != revision.load()) continue;
        const bool newSource = !prepared || block.identity != previous.identity || block.channels != previous.channels || std::abs(block.rate - previous.rate) > 0.001;
        if (newSource)
        {
            integratedSerial = integrationRevision.load(); integrated.prepare(block.rate, block.channels);
        }
        if (newSource || block.revision != previous.revision || block.available != previous.available
            || std::abs(block.aGain - previous.aGain) > 1e-6f || std::abs(block.bGain - previous.bGain) > 1e-6f)
        {
            analysis->prepare(block.rate, block.channels); prepared = true; sincePublish = 0;
            juce::ScopedLock lock(resultLock); result = {}; result.identity = block.identity; result.revision = block.revision;
            integrated.appendTo(result); result.integrationRevision = integratedSerial;
        }
        previous = block;
        analysis->process(block.a.data(), block.b.data(), blockSize);
        if (block.integrationRevision == integratedSerial && block.integrating)
            integrated.process(block.a.data(), block.b.data(), blockSize, block.available, block.matchDb);
        if ((sincePublish += blockSize) < block.rate / 20) continue;
        sincePublish = 0;
        auto value = analysis->readings(); value.identity = block.identity; value.revision = block.revision;
        value.mixGain = block.aGain; value.referenceGain = block.bGain;
        value.referenceAvailable = block.available; value.loudnessReady = value.loudnessReady && block.available;
        integrated.appendTo(value); value.integrationRevision = integratedSerial;
        value.updatedAt = juce::Time::getMillisecondCounterHiRes();
        juce::ScopedLock lock(resultLock); result = value;
    }
}

ComparisonDisplay::ComparisonDisplay(ReferenceComparison& input, std::function<float()> matchedGain)
    : engine(input), gain(std::move(matchedGain))
{
    addAndMakeVisible(reset);
    reset.onClick = [this] { engine.resetSpectra(); values = {}; repaint(); };
}
juce::Rectangle<float> ComparisonDisplay::plotBounds() const
{
    return {43, 88, static_cast<float>(getWidth() - 61), static_cast<float>(getHeight() - 130)};
}
void ComparisonDisplay::setActive(bool active)
{
    if (active) update(); else clearHover();
}
void ComparisonDisplay::clearHover()
{
    hoverX = -1; setMouseCursor(juce::MouseCursor::NormalCursor); repaint();
}
void ComparisonDisplay::updateHover(juce::Point<float> position)
{
    if (!plotBounds().contains(position)) { clearHover(); return; }
    hoverX = position.x; setMouseCursor(juce::MouseCursor::CrosshairCursor); repaint();
}
void ComparisonDisplay::mouseMove(const juce::MouseEvent& event) { updateHover(event.position); }
void ComparisonDisplay::mouseDown(const juce::MouseEvent& event) { updateHover(event.position); }
void ComparisonDisplay::mouseDrag(const juce::MouseEvent& event) { updateHover(event.position); }
void ComparisonDisplay::mouseExit(const juce::MouseEvent&) { clearHover(); }
void ComparisonDisplay::resized()
{
    clearHover();
    reset.setBounds(getWidth() - 77, 12, 61, 26);
}
void ComparisonDisplay::update()
{
    values = engine.snapshot();
    if (values.revision != engine.revision.load()) values = {};
    repaint();
}
void ComparisonDisplay::paint(juce::Graphics& g)
{
    const juce::Colour ink(0xfff5effa), muted(0xffaaa1b8), pink(0xffff5fa2), orange(0xffffa578);
    const auto bounds = getLocalBounds().toFloat().reduced(1);
    g.setColour(juce::Colour(0xff100d16)); g.fillRoundedRectangle(bounds, 12);
    g.setColour(juce::Colour(0xff2a2235)); g.drawRoundedRectangle(bounds, 12, 1);
    g.setColour(ink); g.setFont(juce::FontOptions(16, juce::Font::bold));
    g.drawText("A/B OVERLAY", 16, 12, getWidth() - 100, 26, juce::Justification::centredLeft);
    const auto plot = plotBounds();
    if (plot.isEmpty()) return;
    const auto yFor = [&](float db) { return plot.getBottom() - juce::jlimit(0.0f, 1.0f, (db + 96) / 96) * plot.getHeight(); };
    g.setFont(juce::FontOptions(12, juce::Font::bold));
    g.setColour(pink); g.drawText("A", 43, 54, 150, 20, juce::Justification::centredLeft);
    g.setColour(orange); g.drawText("B", 226, 54, 166, 20, juce::Justification::centredRight);
    g.setFont(juce::FontOptions(10)); g.setColour(muted);
    g.drawText("dBFS", 4, 70, 32, 14, juce::Justification::centredRight);
    g.setFont(juce::FontOptions(11));
    for (const auto db : std::array<int, 3>{0, -48, -96})
    {
        const auto y = yFor(static_cast<float>(db));
        g.setColour(juce::Colour(0xff272031));
        g.drawHorizontalLine(juce::roundToInt(y), plot.getX(), plot.getRight());
        g.setColour(muted); g.drawText(juce::String(db), 3, juce::roundToInt(y) - 7, 33, 14, juce::Justification::centredRight);
    }
    for (const auto hz : { 100, 1000, 10000 })
    {
        const auto x = plot.getX() + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * plot.getWidth();
        g.setColour(juce::Colour(0xff221b2a)); g.drawVerticalLine(juce::roundToInt(x), plot.getY(), plot.getBottom());
        g.setColour(muted); g.drawText(hz >= 1000 ? juce::String(hz / 1000) + "k" : juce::String(hz), juce::roundToInt(x) - 18, juce::roundToInt(plot.getBottom()) + 7, 36, 16, juce::Justification::centred);
    }
    using Levels = std::array<float, ComparisonReadings::bands>;
    const auto anchor = [&](const Levels& levels, float offset, int index)
    {
        const auto bin = static_cast<size_t>(juce::roundToInt(index * (ComparisonReadings::bands - 1) / 23.0));
        return juce::Point<float>(plot.getX() + static_cast<float>(bin) * plot.getWidth() / (ComparisonReadings::bands - 1), yFor(levels[bin] + offset));
    };
    const auto trace = [&](const Levels& levels, float offset)
    {
        juce::Path path;
        auto previous = anchor(levels, offset, 0); path.startNewSubPath(previous);
        for (int i = 1; i < 24; ++i)
        {
            const auto point = anchor(levels, offset, i);
            const auto dx = (point.x - previous.x) / 3;
            path.cubicTo(previous.x + dx, previous.y, point.x - dx, point.y, point.x, point.y);
            previous = point;
        }
        return path;
    };
    const auto referenceTrim = gain();
    if (values.spectrumReady)
    {
        g.setColour(pink); g.strokePath(trace(values.mix, 0), juce::PathStrokeType(2.2f));
        if (values.referenceAvailable) { g.setColour(orange); g.strokePath(trace(values.reference, referenceTrim), juce::PathStrokeType(2.2f)); }
    }
    if (hoverX < plot.getX() || hoverX > plot.getRight()) return;
    g.setColour(ink.withAlpha(0.4f)); g.drawLine(hoverX, plot.getY(), hoverX, plot.getBottom(), 1);
    const auto pointOnCurve = [&](const Levels& levels, float offset)
    {
        auto previous = anchor(levels, offset, 0);
        for (int i = 1; i < 24; ++i)
        {
            const auto point = anchor(levels, offset, i);
            if (hoverX <= point.x)
            {
                const auto t = juce::jlimit(0.0f, 1.0f, (hoverX - previous.x) / (point.x - previous.x));
                // Bezier x is linear; evaluate its actual smoothstep y, including display clipping.
                return juce::Point<float>(hoverX, previous.y + t * t * (3 - 2 * t) * (point.y - previous.y));
            }
            previous = point;
        }
        return juce::Point<float>(hoverX, previous.y);
    };
    const auto marker = [&](juce::Point<float> point, juce::Colour colour, float diameter)
    {
        g.setColour(colour.withAlpha(0.12f)); g.fillEllipse(point.x - 8, point.y - 8, 16, 16);
        const juce::Rectangle<float> dot(point.x - diameter * 0.5f, point.y - diameter * 0.5f, diameter, diameter);
        g.setColour(juce::Colour(0xff100d16)); g.fillEllipse(dot);
        g.setColour(colour); g.drawEllipse(dot, 1.8f); g.fillEllipse(point.x - 1.25f, point.y - 1.25f, 2.5f, 2.5f);
    };
    if (values.spectrumReady)
    {
        marker(pointOnCurve(values.mix, 0), pink, 10);
        if (values.referenceAvailable) marker(pointOnCurve(values.reference, referenceTrim), orange, 6);
    }
    const auto hz = 20.0 * std::pow(1000.0, static_cast<double>((hoverX - plot.getX()) / plot.getWidth()));
    const auto frequency = juce::String(juce::roundToInt(hz)) + " Hz";
    const float tagWidth = juce::jmin(88.0f, plot.getWidth()), tagHeight = 24;
    const auto tagX = hoverX + 10 + tagWidth <= plot.getRight() ? hoverX + 10 : hoverX - tagWidth - 10;
    const juce::Rectangle<float> tag(juce::jlimit(plot.getX(), plot.getRight() - tagWidth, tagX), plot.getY() + 8, tagWidth, tagHeight);
    g.setColour(juce::Colour(0xf5100d16)); g.fillRoundedRectangle(tag, 5);
    g.setColour(ink.withAlpha(0.25f)); g.drawRoundedRectangle(tag, 5, 0.8f);
    g.setColour(ink); g.setFont(juce::FontOptions(12, juce::Font::bold));
    g.drawText(frequency, tag.toNearestInt(), juce::Justification::centred);

}

DualLoudnessDisplay::DualLoudnessDisplay(ReferenceComparison& input, std::function<float()> matchedGain)
    : engine(input), gain(std::move(matchedGain))
{
    for (auto* button : { &start, &reset }) addAndMakeVisible(button);
    start.onClick = [this]
    {
        if (engine.integrationRunning.load()) engine.pauseIntegrated();
        else engine.startIntegrated();
        update();
    };
    start.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff4b295e));
    start.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffff5fa2));
    reset.onClick = [this] { engine.resetIntegrated(); update(); };
    
    
}
void DualLoudnessDisplay::resized()
{
    const auto w = (getWidth() - 48) / 2;
    start.setBounds(20, 395, w, 32); reset.setBounds(28 + w, 395, w, 32);
}
void DualLoudnessDisplay::update()
{
    values = engine.snapshot();
    if (values.integrationRevision != engine.integrationRevision.load())
    {
        values.mixIntegrated = values.referenceIntegrated = -INFINITY;
        values.mixMeasuredSeconds = values.referenceMeasuredSeconds = 0;
    }
    const bool running = engine.integrationRunning.load();
    start.setToggleState(running, juce::dontSendNotification);
    start.setButtonText(running ? "Pause" : values.mixMeasuredSeconds > 0 ? "Resume" : "Start");
    
    repaint();
}
void DualLoudnessDisplay::paint(juce::Graphics& g)
{
    const juce::Colour ink(0xfff5effa), muted(0xffaaa1b8), pink(0xffff5fa2), orange(0xffffa578);
    g.setColour(juce::Colour(0xff100d16)); g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1), 12);
    g.setColour(juce::Colour(0xff2a2235)); g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1), 12, 1);
    g.setColour(ink); g.setFont(juce::FontOptions(16, juce::Font::bold)); g.drawText("LUFS", 20, 20, getWidth() - 40, 28, juce::Justification::centredLeft);
    const auto column = (getWidth() - 48) / 2;
    g.setColour(pink); g.drawText("A", 20, 66, column, 24, juce::Justification::centred);
    g.setColour(orange); g.drawText("B", 28 + column, 66, column, 24, juce::Justification::centred);
    const auto fresh = values.updatedAt > 0 && juce::Time::getMillisecondCounterHiRes() - values.updatedAt < 500;
    const auto level = [](double value) { return std::isfinite(value) ? juce::String(value, 1) : juce::String("--"); };
    const auto trim = static_cast<double>(gain());
    const double a[] { fresh ? values.mixMomentary : -INFINITY, fresh ? values.mixLufs : -INFINITY, values.mixIntegrated };
    const double b[] { fresh && values.referenceAvailable ? values.referenceMomentary + trim : -INFINITY,
                      fresh && values.referenceAvailable ? values.referenceLufs + trim : -INFINITY, values.referenceIntegrated };
    const juce::StringArray labels { "MOMENTARY", "SHORT-TERM", "INTEGRATED" };
    for (int row = 0; row < 3; ++row)
    {
        const auto y = 102 + row * 86;
        g.setColour(muted); g.setFont(juce::FontOptions(10, juce::Font::bold));
        g.drawText(labels[row], 20, y, getWidth() - 40, 18, juce::Justification::centred);
        g.setFont(juce::FontOptions(34, juce::Font::bold));
        g.setColour(pink); g.drawText(level(a[row]), 20, y + 21, column, 44, juce::Justification::centred);
        g.setColour(orange); g.drawText(level(b[row]), 28 + column, y + 21, column, 44, juce::Justification::centred);
    }
    g.setFont(juce::FontOptions(11)); g.setColour(muted);
    const auto time = [](double seconds) { const auto s = static_cast<int>(seconds); return juce::String(s / 60) + ":" + juce::String(s % 60).paddedLeft('0', 2); };
    g.drawText(time(values.mixMeasuredSeconds), 20, 354, column, 18, juce::Justification::centred);
    g.drawText(time(values.referenceMeasuredSeconds), 28 + column, 354, column, 18, juce::Justification::centred);
    g.setColour(muted); g.setFont(juce::FontOptions(10));
    g.drawText("Peak " + level(values.mixPeak) + " dBTP", 20, 450, column, 20, juce::Justification::centred);
    g.drawText("Peak " + level(values.referencePeak + trim) + " dBTP", 28 + column, 450, column, 20, juce::Justification::centred);
    g.drawText("LRA " + (values.seconds >= 60 ? level(values.mixRange) : "--") + " LU", 20, 477, column, 18, juce::Justification::centred);
    g.drawText("LRA " + (values.seconds >= 60 && values.referenceAvailable ? level(values.referenceRange) : "--") + " LU", 28 + column, 477, column, 18, juce::Justification::centred);
}
