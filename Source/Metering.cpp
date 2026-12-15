#include "Metering.h"

namespace
{
const juce::Colour ink(0xfff5effa), muted(0xffaaa1b8), pink(0xffff5fa2), orange(0xffffa578), violet(0xffa78bfa);
double clockMs() { return juce::Time::getMillisecondCounterHiRes(); }
double powerDb(double power) { return power > 1.0e-12 ? 10 * std::log10(power) : -INFINITY; }
juce::String level(double value) { return std::isfinite(value) ? juce::String(value, 1) : "--"; }
bool external(const MeterReadings& values) { return values.context >= 0 && (values.context & 3) == 3; }
juce::String source(const MeterReadings& values)
{
    if (values.context < 0) return "--";
    if (external(values)) return "B / Spotify";
    if ((values.context & 33) == 33) return "B / Spotify audio";
    return (values.context & 1) != 0 ? "B / Reference " + juce::String(((values.context >> 2) & 3) + 1) : "A / Mix";
}
void card(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& title)
{
    g.setColour(juce::Colour(0xff100d16)); g.fillRoundedRectangle(bounds.toFloat().reduced(1), 12);
    g.setColour(juce::Colour(0xff2a2235)); g.drawRoundedRectangle(bounds.toFloat().reduced(1), 12, 1);
    g.setColour(ink); g.setFont(juce::FontOptions(16.0f, juce::Font::bold));
    g.drawText(title, bounds.reduced(20).withHeight(30), juce::Justification::centredLeft);
}
}

LoudnessStereoAnalysis::~LoudnessStereoAnalysis() { if (meter != nullptr) ebur128_destroy(&meter); }
bool LoudnessStereoAnalysis::prepare(double sampleRate, int channels)
{
    if (meter != nullptr) ebur128_destroy(&meter);
    rate = sampleRate; samples = 0; scopePosition = scopeCount = scopeStride = 0;
    leftPower = rightPower = crossPower = midPower = sidePower = 0;
    if (rate < 8000 || rate > 384000 || channels < 1 || channels > 2) return false;
    meter = ebur128_init(static_cast<unsigned>(channels), static_cast<unsigned long>(std::llround(rate)),
        EBUR128_MODE_I | EBUR128_MODE_S | EBUR128_MODE_LRA | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_HISTOGRAM);
    return meter != nullptr;
}
bool LoudnessStereoAnalysis::process(const float* input, int frames)
{
    if (meter == nullptr || frames <= 0) return false;
    if (ebur128_add_frames_float(meter, input, static_cast<size_t>(frames)) != EBUR128_SUCCESS) return false;
    double ll = 0, rr = 0, lr = 0, mm = 0, ss = 0;
    for (int i = 0; i < frames; ++i)
    {
        const double l = input[i * static_cast<int>(meter->channels)];
        const double r = meter->channels == 2 ? input[i * 2 + 1] : l;
        if (++scopeStride >= 4)
        {
            scopeStride = 0; scope[static_cast<size_t>(scopePosition)] = scopePoint(static_cast<float>(l), static_cast<float>(r));
            scopePosition = (scopePosition + 1) % static_cast<int>(scope.size());
            scopeCount = juce::jmin(scopeCount + 1, static_cast<int>(scope.size()));
        }
        ll += l * l; rr += r * r; lr += l * r;
        const auto m = (l + r) * 0.5, s = (l - r) * 0.5;
        mm += m * m; ss += s * s;
    }
    const auto decay = std::exp(-frames / (rate * 0.3));
    const auto smooth = [decay, frames](double old, double sum) { return decay * old + (1 - decay) * sum / frames; };
    leftPower = smooth(leftPower, ll); rightPower = smooth(rightPower, rr); crossPower = smooth(crossPower, lr);
    midPower = smooth(midPower, mm); sidePower = smooth(sidePower, ss);
    samples += static_cast<uint64_t>(frames);
    return true;
}
MeterReadings LoudnessStereoAnalysis::readings() const
{
    MeterReadings result;
    if (meter == nullptr) return result;
    result.scopeCount = scopeCount;
    for (int i = 0; i < scopeCount; ++i)
        result.scope[static_cast<size_t>(i)] = scope[static_cast<size_t>((scopePosition - scopeCount + i + static_cast<int>(scope.size())) % static_cast<int>(scope.size()))];
    result.valid = true; result.channels = static_cast<int>(meter->channels); result.seconds = static_cast<double>(samples) / rate;
    if (result.seconds >= 0.4) ebur128_loudness_momentary(meter, &result.momentary);
    if (result.seconds >= 3) ebur128_loudness_shortterm(meter, &result.shortTerm);
    if (result.seconds >= 0.4) ebur128_loudness_global(meter, &result.integrated);
    if (result.seconds >= 60) ebur128_loudness_range(meter, &result.loudnessRange);
    double peak = 0;
    for (unsigned channel = 0; channel < meter->channels; ++channel)
    {
        double value = 0; ebur128_true_peak(meter, channel, &value); peak = juce::jmax(peak, value);
    }
    result.truePeak = peak > 0 ? 20 * std::log10(peak) : -INFINITY;
    const auto divisor = std::sqrt(leftPower * rightPower);
    result.correlationValid = divisor > 1.0e-12;
    result.correlation = result.correlationValid ? juce::jlimit(-1.0, 1.0, crossPower / divisor) : 0;
    result.midRms = powerDb(midPower); result.sideRms = powerDb(sidePower);
    return result;
}

MeterEngine::MeterEngine() : Thread("Reference Check meters") { startThread(); }
MeterEngine::~MeterEngine() { stopThread(3000); }
void MeterEngine::prepare(double rate)
{
    sampleRate = rate; position = 0;
    generation.fetch_add(1);
}
void MeterEngine::reset() { generation.fetch_add(1); notify(); }
void MeterEngine::push(float left, float right, int channels, int context)
{
    const auto currentGeneration = generation.load(std::memory_order_relaxed);
    if (position == 0 || staging.context != context || staging.channels != channels || staging.generation != currentGeneration)
    {
        if (position != 0 && (staging.context != context || staging.channels != channels || staging.generation != currentGeneration)) position = 0;
        staging.rate = sampleRate; staging.channels = channels; staging.context = context; staging.generation = currentGeneration;
    }
    staging.samples[static_cast<size_t>(position * channels)] = left;
    if (channels == 2) staging.samples[static_cast<size_t>(position * channels + 1)] = right;
    if (++position != blockSize) return;
    int start1, count1, start2, count2;
    fifo.prepareToWrite(1, start1, count1, start2, count2);
    if (count1 > 0) { blocks[static_cast<size_t>(start1)] = staging; fifo.finishedWrite(1); }
    else { generation.fetch_add(1); dropped.store(true); }
    position = 0;
}
MeterReadings MeterEngine::snapshot() const { juce::ScopedLock lock(resultLock); return result; }
void MeterEngine::run()
{
    LoudnessStereoAnalysis analysis;
    int context = -1, channels = 0, sinceUpdate = 0;
    double rate = 0;
    auto currentGeneration = generation.load();
    bool interrupted = false;
    while (!threadShouldExit())
    {
        if (currentGeneration != generation.load())
        {
            currentGeneration = generation.load(); context = -1;
            interrupted = dropped.exchange(false);
            juce::ScopedLock lock(resultLock); result = {}; result.interrupted = interrupted;
        }
        bool processed = false;
        for (int n = 0; n < capacity && !threadShouldExit(); ++n)
        {
            int start1, count1, start2, count2;
            fifo.prepareToRead(1, start1, count1, start2, count2);
            if (count1 == 0) break;
            const auto& block = blocks[static_cast<size_t>(start1)];
            if (block.generation == currentGeneration)
            {
                if (block.context != context || block.channels != channels || std::abs(block.rate - rate) > 0.001)
                {
                    context = block.context; channels = block.channels; rate = block.rate; sinceUpdate = 0;
                    analysis.prepare(rate, channels);
                    juce::ScopedLock lock(resultLock); result = {}; result.context = context; result.channels = channels;
                }
                if ((context & 3) != 3 && analysis.process(block.samples.data(), blockSize))
                {
                    processed = true; sinceUpdate += blockSize;
                    if (sinceUpdate >= static_cast<int>(rate / 30.0))
                    {
                        auto next = analysis.readings(); next.context = context; next.updatedAt = clockMs(); next.interrupted = interrupted;
                        { juce::ScopedLock lock(resultLock); result = next; }
                        sinceUpdate = 0;
                    }
                }
            }
            fifo.finishedRead(1);
        }
        if (!processed) wait(5);
    }
}

StereoDisplay::StereoDisplay(MeterEngine& meter, juce::AudioProcessorValueTreeState& state) : engine(meter), parameters(state)
{
    int index = 0;
    for (auto* button : { &stereo, &mid, &side })
    {
        addAndMakeVisible(button);
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff4b295e));
        button->setColour(juce::TextButton::textColourOnId, pink);
        const auto choice = index++;
        button->onClick = [this, choice]
        {
            auto* parameter = parameters.getParameter("stereoListen");
            parameter->beginChangeGesture(); parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(choice))); parameter->endChangeGesture();
            auto* mono = parameters.getParameter("monoMonitor");
            mono->beginChangeGesture(); mono->setValueNotifyingHost(0); mono->endChangeGesture();
        };
    }
}
void StereoDisplay::resized()
{
    const int width = (getWidth() - 56) / 3;
    stereo.setBounds(20, 413, width, 32); mid.setBounds(28 + width, 413, width, 32); side.setBounds(36 + width * 2, 413, width, 32);
}
void StereoDisplay::update()
{
    values = engine.snapshot();
    if (trailContext != values.context || trailChannels != values.channels)
    {
        for (auto& frame : trail) frame = {};
        trailContext = values.context; trailChannels = values.channels; lastTrailAt = 0;
    }
    if (values.valid && values.scopeCount > 0 && values.updatedAt > lastTrailAt && clockMs() - values.updatedAt < 500)
    {
        auto& frame = trail[trailPosition]; frame.points = values.scope;
        frame.count = values.scopeCount; frame.at = values.updatedAt;
        trailPosition = (trailPosition + 1) % trail.size(); lastTrailAt = values.updatedAt;
    }

    const auto choice = parameters.getRawParameterValue("monoMonitor")->load() > 0.5f ? 1
        : static_cast<int>(parameters.getRawParameterValue("stereoListen")->load());
    stereo.setToggleState(choice == 0, juce::dontSendNotification); mid.setToggleState(choice == 1, juce::dontSendNotification); side.setToggleState(choice == 2, juce::dontSendNotification);
    side.setEnabled(values.channels == 2 && !external(values));
    mid.setEnabled(!external(values)); stereo.setEnabled(true);
    repaint();
}
void StereoDisplay::paint(juce::Graphics& g)
{
    card(g, getLocalBounds(), "GONIOMETER");
    g.setColour(muted); g.setFont(juce::FontOptions(12.0f));
    g.drawFittedText(source(values), 20, 60, getWidth() - 40, 38, juce::Justification::centredLeft, 2);
    if (external(values)) return;
    const bool fresh = values.valid && clockMs() - values.updatedAt < 500;
    const juce::Rectangle<float> plot(static_cast<float>(getWidth()) * 0.5f - 104, 105, 208, 208);
    const auto centre = plot.getCentre();
    const juce::Colour cyan(0xff48f4e1), magenta(0xffff4eb8), amber(0xffffaa70);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff15152c), centre.x, centre.y,
        juce::Colour(0xff080a13), centre.x, plot.getY(), true));
    g.fillEllipse(plot);
    // Fixed, symmetric geometry keeps the scope readable; the audio supplies the motion.
    juce::Path rim;
    rim.addEllipse(plot.expanded(1));
    const auto rimColour = fresh && values.correlationValid && values.correlation < 0 ? amber : magenta;
    for (const auto thickness : { 13.0f, 7.0f, 2.5f })
    {
        g.setColour(rimColour.withAlpha(thickness > 10 ? 0.025f : thickness > 4 ? 0.055f : 0.16f));
        g.strokePath(rim, juce::PathStrokeType(thickness));
    }
    g.setGradientFill(juce::ColourGradient(cyan.withAlpha(0.65f), plot.getBottomLeft(), magenta.withAlpha(0.65f), plot.getTopRight(), false));
    g.strokePath(rim, juce::PathStrokeType(0.8f));
    for (const auto inset : { 26.0f, 52.0f, 78.0f })
    {
        g.setColour(violet.withAlpha(0.1f)); g.drawEllipse(plot.reduced(inset), 0.7f);
    }
    for (int tick = 0; tick < 48; ++tick)
    {
        const auto angle = static_cast<float>(tick) * juce::MathConstants<float>::twoPi / 48;
        const auto x = std::sin(angle), y = -std::cos(angle);
        const auto inner = tick % 6 == 0 ? 94.0f : 100.0f;
        g.setColour((tick % 6 == 0 ? cyan : violet).withAlpha(tick % 6 == 0 ? 0.5f : 0.22f));
        g.drawLine(centre.x + x * inner, centre.y + y * inner, centre.x + x * 104, centre.y + y * 104, 0.7f);
    }
    g.setColour(cyan.withAlpha(0.22f)); g.drawLine(centre.x, plot.getY(), centre.x, plot.getBottom(), 0.8f);
    g.setColour(magenta.withAlpha(0.2f)); g.drawLine(plot.getX(), centre.y, plot.getRight(), centre.y, 0.8f);
    g.setColour(violet.withAlpha(0.15f));
    g.drawLine(plot.getX(), plot.getY(), plot.getRight(), plot.getBottom(), 0.6f);
    g.drawLine(plot.getRight(), plot.getY(), plot.getX(), plot.getBottom(), 0.6f);
    const auto now = clockMs();
    float peak = 0.1f;
    for (const auto& frame : trail)
    {
        if (frame.count == 0 || now - frame.at > 600) continue;
        for (int i = 0; i < frame.count; ++i)
        {
            const auto point = frame.points[static_cast<size_t>(i)];
            peak = juce::jmax(peak, std::sqrt(point.x * point.x + point.y * point.y));
        }
    }
    const auto scale = 96.0f / peak;
    // Cool mid energy, hot side energy. Colour never changes the measured coordinates.
    const auto phosphor = [&](juce::Point<float> point)
    {
        const auto width = std::abs(point.x) / (std::abs(point.x) + std::abs(point.y) + 1.0e-8f);
        return width < 0.5f ? cyan.interpolatedWith(violet, width * 2)
            : violet.interpolatedWith(magenta, (width - 0.5f) * 2);
    };
    for (size_t n = 0; n < trail.size(); ++n)
    {
        const auto& frame = trail[(trailPosition + n) % trail.size()];
        const auto age = juce::jmax(0.0, now - frame.at);
        if (frame.count == 0 || age > 600) continue;
        const auto fade = static_cast<float>(std::exp(-age / 220.0));
        juce::Point<float> previous;
        for (int i = 0; i < frame.count; ++i)
        {
            const auto sample = frame.points[static_cast<size_t>(i)];
            const juce::Point<float> point(centre.x + sample.x * scale, centre.y - sample.y * scale);
            const auto colour = phosphor(sample);
            const auto strength = (0.1f + 0.62f * static_cast<float>(i + 1) / static_cast<float>(frame.count)) * fade;
            if (age < 90)
            {
                g.setColour(colour.withAlpha(strength * 0.075f));
                g.fillEllipse(point.x - 4.5f, point.y - 4.5f, 9, 9);
                if (i > 0 && previous.getDistanceFrom(point) < 30)
                {
                    g.setColour(colour.withAlpha(strength * 0.4f));
                    g.drawLine(previous.x, previous.y, point.x, point.y, 0.9f);
                }
            }
            g.setColour(colour.withAlpha(strength));
            g.fillEllipse(point.x - 1, point.y - 1, 2, 2);
            if (age < 55 && i % 4 == 0)
            {
                g.setColour(ink.withAlpha(strength * 0.55f)); g.fillEllipse(point.x - 0.45f, point.y - 0.45f, 0.9f, 0.9f);
            }
            previous = point;
        }
    }
    g.setColour(cyan.withAlpha(0.65f)); g.fillEllipse(centre.x - 1.5f, centre.y - 1.5f, 3, 3);
    g.setColour(muted); g.setFont(juce::FontOptions(11.0f));
    g.drawText("L", juce::roundToInt(plot.getX()) - 18, 105, 20, 16, juce::Justification::centred);
    g.drawText("R", juce::roundToInt(plot.getRight()) - 2, 105, 20, 16, juce::Justification::centred);
    g.setColour(cyan.withAlpha(0.85f)); g.drawText("M", juce::roundToInt(centre.x) - 8, 90, 16, 14, juce::Justification::centred);
    g.setColour(magenta.withAlpha(0.85f));
    g.drawText("S", juce::roundToInt(plot.getX()) - 18, juce::roundToInt(centre.y) - 7, 16, 14, juce::Justification::centred);
    g.drawText("S", juce::roundToInt(plot.getRight()) + 2, juce::roundToInt(centre.y) - 7, 16, 14, juce::Justification::centred);
    g.setColour(muted); g.setFont(juce::FontOptions(10.0f));
    const float barX = 52, barWidth = static_cast<float>(getWidth() - 104);
    const bool validCorrelation = fresh && values.correlationValid;
    g.setFont(juce::FontOptions(10.0f)); g.setColour(muted);
    g.drawText("CORRELATION", 52, 336, 150, 18, juce::Justification::centredLeft);
    g.setColour(ink);
    g.drawText(validCorrelation ? juce::String(values.correlation, 2) : "--", getWidth() - 122, 336, 70, 18, juce::Justification::centredRight);
    g.setColour(pink.withAlpha(0.25f)); g.fillRoundedRectangle(barX, 358, barWidth * 0.5f, 7, 3);
    g.setColour(violet.withAlpha(0.4f)); g.fillRoundedRectangle(barX + barWidth * 0.5f, 358, barWidth * 0.5f, 7, 3);
    g.setColour(muted); g.drawVerticalLine(juce::roundToInt(barX + barWidth * 0.5f), 356, 367);
    if (validCorrelation)
    {
        const auto marker = barX + static_cast<float>((values.correlation + 1) * 0.5) * barWidth;
        g.setColour(ink); g.fillRoundedRectangle(marker - 1.5f, 355, 3, 13, 1.5f);
    }
    g.setColour(muted);
    g.drawText("-1", 43, 369, 22, 14, juce::Justification::centred);
    g.drawText("0", getWidth() / 2 - 11, 369, 22, 14, juce::Justification::centred);
    g.drawText("+1", getWidth() - 65, 369, 26, 14, juce::Justification::centred);
    g.setColour(ink); g.setFont(juce::FontOptions(14.0f));
    g.drawText("Mid RMS: " + (fresh ? level(values.midRms) : "--") + " dBFS", 24, 454, getWidth() - 48, 18, juce::Justification::centredLeft);
    g.drawText("Side RMS: " + (fresh ? level(values.sideRms) : "--") + " dBFS", 24, 477, getWidth() - 48, 18, juce::Justification::centredLeft);
    g.setColour(muted); g.setFont(juce::FontOptions(11.0f));
}
