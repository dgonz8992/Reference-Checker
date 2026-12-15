#include "PluginProcessor.h"
#include "PluginEditor.h"

juce::AudioProcessorValueTreeState::ParameterLayout SpotifyABProcessor::makeParameters()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"reference", 1}, "Listen to reference", false));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"spotifyMode", 1}, "Reference source", juce::StringArray{"Local file", "Spotify controls"}, 1));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"spotifyVolume", 1}, "Spotify volume", juce::NormalisableRange<float>(0, 100, 1), 50));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"spotifyFollow", 1}, "Follow Logic play/stop", true));
    for (const auto& id : { "mixGain", "referenceGain" })
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id, 1},
            juce::String(id) == "mixGain" ? "Mix level" : "Reference level",
            juce::NormalisableRange<float>(-36.0f, 12.0f, 0.1f), 0.0f));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"mixBand", 1}, "Mix listening band", ListeningBands::names(), 0));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"referenceBand", 1}, "Reference listening band", ListeningBands::names(), 0));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"referenceSlot", 1}, "Reference slot", juce::StringArray{"Reference 1", "Reference 2", "Reference 3", "Reference 4"}, 0));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"monoMonitor", 1}, "Mono monitoring", false));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"stereoListen", 1}, "Stereo listening mode", juce::StringArray{"Stereo", "Mid", "Side"}, 0));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"spotifyCapture", 1}, "Route Spotify audio through plugin", false));
    for (int i = 0; i < 5; ++i)
    {
        const auto suffix = juce::String(i);
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"matchTrim" + suffix, 1}, "Loudness match trim " + suffix, juce::NormalisableRange<float>(-24, 24, 0.1f), 0));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"matchLocked" + suffix, 1}, "Loudness match locked " + suffix, false));
    }
    layout.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"mixBandMask", 1}, "Mix combined frequency solos", -1, 31, -1));
    layout.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"referenceBandMask", 1}, "Reference combined frequency solos", -1, 31, -1));
    return layout;
}

SpotifyABProcessor::SpotifyABProcessor()
    : AudioProcessor(BusesProperties().withInput("Mix", juce::AudioChannelSet::stereo(), true)
                                      .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      parameters(*this, nullptr, "SpotifyABState", makeParameters()),
      spotify(*parameters.getRawParameterValue("spotifyMode"), *parameters.getRawParameterValue("reference"),
              *parameters.getRawParameterValue("spotifyVolume"), *parameters.getRawParameterValue("spotifyFollow")),
      spotifyAudio(*parameters.getRawParameterValue("spotifyCapture"), *parameters.getRawParameterValue("spotifyMode"))
{
    formats.registerBasicFormats();
    for (int i = 0; i < 5; ++i)
    {
        matchTrims[static_cast<size_t>(i)] = parameters.getRawParameterValue("matchTrim" + juce::String(i));
        matchLocks[static_cast<size_t>(i)] = parameters.getRawParameterValue("matchLocked" + juce::String(i));
    }
}

bool SpotifyABProcessor::isBusesLayoutSupported(const BusesLayout& layout) const
{
    const auto input = layout.getMainInputChannelSet();
    return (input == juce::AudioChannelSet::mono() || input == juce::AudioChannelSet::stereo())
        && layout.getMainOutputChannelSet() == input;
}

void SpotifyABProcessor::prepareToPlay(double rate, int)
{
    hostRate = rate;
    spotifyAudio.prepare(rate);
    spectrumFeed.prepare(rate);
    meters.prepare(rate);
    comparison.prepare(rate);
    activeSlot = selectedReference(); previousSlot = -1;
    slotFade.reset(rate, 0.015);
    slotFade.setCurrentAndTargetValue(1);
    mixBands.prepareMask(rate, ListeningBands::effectiveMask(static_cast<int>(parameters.getRawParameterValue("mixBand")->load()), static_cast<int>(parameters.getRawParameterValue("mixBandMask")->load())));
    referenceBands.prepareMask(rate, ListeningBands::effectiveMask(static_cast<int>(parameters.getRawParameterValue("referenceBand")->load()), static_cast<int>(parameters.getRawParameterValue("referenceBandMask")->load())));
    monoBlend.reset(rate, 0.015); sideBlend.reset(rate, 0.015);
    const bool mono = parameters.getRawParameterValue("monoMonitor")->load() > 0.5f;
    const auto mode = static_cast<int>(parameters.getRawParameterValue("stereoListen")->load());
    monoBlend.setCurrentAndTargetValue(mono || mode == 1 ? 1.0f : 0.0f);
    sideBlend.setCurrentAndTargetValue(!mono && mode == 2 ? 1.0f : 0.0f);
    blend.reset(rate, 0.01);
    mixGain.reset(rate, 0.02);
    referenceGain.reset(rate, 0.02);
    blend.setCurrentAndTargetValue(0);
    mixGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(parameters.getRawParameterValue("mixGain")->load()));
    referenceGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(parameters.getRawParameterValue("referenceGain")->load()));
}

void SpotifyABProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    // Bounces must contain the original mix, even when the monitor is set to B.
    const bool captureRequested = parameters.getRawParameterValue("spotifyCapture")->load() > 0.5f;
    spotify.routeCaptureRequested.store(captureRequested);
    spotify.routeCaptureAvailable.store(spotifyAudio.routed());
    spotifyAudio.tick(isNonRealtime());
    spotify.offline.store(isNonRealtime());
    if (isNonRealtime()) return;
    bool playing = true;
    int transport = -1;
    if (auto* playhead = getPlayHead())
        if (auto position = playhead->getPosition())
        {
            playing = position->getIsPlaying();
            transport = playing ? 1 : 0;
        }
    spotify.hostPlaying.store(transport);
    spotify.audioHeartbeat.fetch_add(1);
    const bool spotifyMode = parameters.getRawParameterValue("spotifyMode")->load() > 0.5f;

    juce::ScopedTryLock lock(referenceLock);
    const auto selected = selectedReference();
    if (selected != activeSlot)
    {
        previousSlot = activeSlot; activeSlot = selected;
        slotFade.setCurrentAndTargetValue(0); slotFade.setTargetValue(1);
        referenceRms.store(0);
    }
    auto* current = lock.isLocked() ? &references[static_cast<size_t>(activeSlot)] : nullptr;
    auto* previous = lock.isLocked() && previousSlot >= 0 ? &references[static_cast<size_t>(previousSlot)] : nullptr;
    const auto playable = [](const ReferenceSlot* slot) { return slot != nullptr && slot->audio.getNumSamples() > 1; };
    const bool ready = playable(current);
    if (ready && restart.exchange(false)) current->cursor = 0;
    const bool listen = parameters.getRawParameterValue("reference")->load() > 0.5f;
    const bool captureEnabled = spotifyMode && captureRequested;
    const bool captureReady = captureEnabled && spotifyAudio.beginBlock(buffer.getNumSamples());
    const bool monitoringReference = spotifyMode ? (captureEnabled ? captureReady && listen : spotify.monitorBActive.load()) : ready && listen;
    blend.setTargetValue(monitoringReference ? 1.0f : 0.0f);
    mixGain.setTargetValue(juce::Decibels::decibelsToGain(parameters.getRawParameterValue("mixGain")->load()));
    const auto comparisonMixGain = juce::Decibels::decibelsToGain(parameters.getRawParameterValue("mixGain")->load());
    const auto comparisonReferenceGain = captureEnabled ? parameters.getRawParameterValue("spotifyVolume")->load() / 100.0f
        : juce::Decibels::decibelsToGain(parameters.getRawParameterValue("referenceGain")->load());
    const auto lockedMatchDb = loudnessMatchDb();
    referenceGain.setTargetValue(comparisonReferenceGain * juce::Decibels::decibelsToGain(lockedMatchDb));
    mixBands.selectMask(ListeningBands::effectiveMask(static_cast<int>(parameters.getRawParameterValue("mixBand")->load()), static_cast<int>(parameters.getRawParameterValue("mixBandMask")->load())));
    referenceBands.selectMask(ListeningBands::effectiveMask(static_cast<int>(parameters.getRawParameterValue("referenceBand")->load()), static_cast<int>(parameters.getRawParameterValue("referenceBandMask")->load())));
    const auto stereoMode = static_cast<int>(parameters.getRawParameterValue("stereoListen")->load());
    const bool mono = parameters.getRawParameterValue("monoMonitor")->load() > 0.5f;
    monoBlend.setTargetValue(mono || stereoMode == 1 ? 1.0f : 0.0f);
    sideBlend.setTargetValue(!mono && stereoMode == 2 ? 1.0f : 0.0f);
    double mixEnergy = 0, referenceEnergy = 0;
    const bool monoBus = buffer.getNumChannels() == 1;
    const int meterContext = (monitoringReference ? 1 : 0) | (spotifyMode && !captureEnabled ? 2 : 0)
        | (monitoringReference && !spotifyMode ? activeSlot << 2 : 0) | (monoBus ? 16 : 0) | (captureEnabled ? 32 : 0);
    const auto readSample = [&playable, monoBus](const ReferenceSlot* slot, int channel)
    {
        if (!playable(slot)) return 0.0f;
        const auto index = static_cast<int>(slot->cursor);
        const auto fraction = static_cast<float>(slot->cursor - index);
        const auto interpolate = [&](int sourceChannel)
        {
            const auto* data = slot->audio.getReadPointer(sourceChannel);
            return data[index] + fraction * (data[(index + 1) % slot->audio.getNumSamples()] - data[index]);
        };
        if (monoBus && slot->audio.getNumChannels() == 2)
            return 0.5f * interpolate(0) + 0.5f * interpolate(1);
        return interpolate(juce::jmin(channel, slot->audio.getNumChannels() - 1));
    };
    const auto advance = [this, &playable](ReferenceSlot* slot)
    {
        if (!playable(slot)) return;
        slot->cursor += slot->sampleRate / hostRate;
        if (slot->cursor >= slot->audio.getNumSamples())
            slot->cursor = std::fmod(slot->cursor, static_cast<double>(slot->audio.getNumSamples()));
    };
    for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
    {
        mixBands.nextSample();
        referenceBands.nextSample();
        const auto b = blend.getNextValue();
        const auto aGain = mixGain.getNextValue();
        const auto bGain = referenceGain.getNextValue();
        const auto slotBlend = slotFade.getNextValue();
        const auto captured = captureReady ? spotifyAudio.nextSample() : std::array<float, 2>{};
        float meterSamples[2] {}, comparisonA[2] {}, comparisonB[2] {};
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto a = buffer.getSample(channel, sample);
            float ref = captureEnabled ? (monoBus ? 0.5f * captured[0] + 0.5f * captured[1] : captured[static_cast<size_t>(channel)]) : 0;
            if (!spotifyMode && ready && playing)
            {
                ref = readSample(current, channel) * slotBlend;
                if (slotBlend < 1) ref += readSample(previous, channel) * (1 - slotBlend);
            }
            comparisonA[channel] = a; comparisonB[channel] = ref;
            meterSamples[channel] = a * aGain * (1 - b) + ref * bGain * b;
            mixEnergy += a * a;
            referenceEnergy += ref * ref;
            const auto monitoredMix = mixBands.process(channel, a);
            const auto monitoredReference = referenceBands.process(channel, ref);
            buffer.setSample(channel, sample, monitoredMix * aGain * (1.0f - b) + monitoredReference * bGain * b);
        }
        comparison.push(comparisonA[0], monoBus ? comparisonA[0] : comparisonA[1], comparisonB[0], monoBus ? comparisonB[0] : comparisonB[1],
                        buffer.getNumChannels(), spotifyMode ? 4 : activeSlot,
                        (captureEnabled ? captureReady : !spotifyMode && ready && playing) && slotBlend >= 0.999f,
                        comparisonMixGain, comparisonReferenceGain, lockedMatchDb);
        meters.push(meterSamples[0], monoBus ? meterSamples[0] : meterSamples[1], buffer.getNumChannels(), meterContext);
        const auto monoAmount = monoBlend.getNextValue();
        const auto sideAmount = sideBlend.getNextValue();
        if (!monoBus && buffer.getNumChannels() == 2)
        {
            const auto left = buffer.getSample(0, sample), right = buffer.getSample(1, sample);
            const auto mid = 0.5f * left + 0.5f * right;
            const auto side = 0.5f * left - 0.5f * right;
            buffer.setSample(0, sample, left + monoAmount * (mid - left) + sideAmount * (side - left));
            buffer.setSample(1, sample, right + monoAmount * (mid - right) + sideAmount * (side - right));
        }
        else if (monoBus) buffer.setSample(0, sample, buffer.getSample(0, sample) * (1 - sideAmount));
        if (!spotifyMode && playing)
        {
            advance(current);
            if (slotBlend < 1 && previousSlot != activeSlot) advance(previous);
        }
    }
    const auto count = buffer.getNumSamples() * buffer.getNumChannels();
    if (count > 0)
    {
        const auto decay = static_cast<float>(std::exp(-buffer.getNumSamples() / (hostRate * 0.4)));
        const auto update = [decay, count](std::atomic<float>& value, double energy)
        {
            const auto previousRms = value.load();
            value.store(std::sqrt(decay * previousRms * previousRms + (1 - decay) * static_cast<float>(energy / count)));
        };
        update(mixRms, mixEnergy);
        update(referenceRms, referenceEnergy);
    }
    progress.store(ready ? static_cast<float>(current->cursor / current->audio.getNumSamples()) : 0.0f);
    const int spectrumContext = (monitoringReference ? 1 : 0) | (spotifyMode && !captureEnabled ? 2 : 0) | (activeSlot << 2)
        | (static_cast<int>(parameters.getRawParameterValue("mixBand")->load()) << 4)
        | (static_cast<int>(parameters.getRawParameterValue("referenceBand")->load()) << 7)
        | (parameters.getRawParameterValue("monoMonitor")->load() > 0.5f ? 1024 : 0) | (stereoMode << 11) | (captureEnabled ? 8192 : 0)
        | (ListeningBands::effectiveMask(static_cast<int>(parameters.getRawParameterValue("mixBand")->load()), static_cast<int>(parameters.getRawParameterValue("mixBandMask")->load())) << 14)
        | (ListeningBands::effectiveMask(static_cast<int>(parameters.getRawParameterValue("referenceBand")->load()), static_cast<int>(parameters.getRawParameterValue("referenceBandMask")->load())) << 19);
    spectrumFeed.push(buffer, spectrumContext);
}

int SpotifyABProcessor::selectedReference() const
{
    return juce::jlimit(0, 3, static_cast<int>(parameters.getRawParameterValue("referenceSlot")->load()));
}

juce::String SpotifyABProcessor::decodeReference(const juce::File& file, ReferenceSlot& slot)
{
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader) return "Could not open " + file.getFileName() + ". Choose WAV, AIFF, FLAC or MP3.";
    const auto channels = juce::jmin(2, static_cast<int>(reader->numChannels));
    if (channels < 1 || reader->lengthInSamples < 2 || reader->sampleRate <= 0)
        return file.getFileName() + " contains no playable audio.";
    if (reader->lengthInSamples > 256 * 1024 * 1024 / (channels * static_cast<int>(sizeof(float))))
        return file.getFileName() + " is too large (maximum decoded audio: 256 MB per reference).";
    slot.audio.setSize(channels, static_cast<int>(reader->lengthInSamples));
    if (!reader->read(&slot.audio, 0, slot.audio.getNumSamples(), 0, true, true))
        return "Could not read " + file.getFileName() + ".";
    slot.sampleRate = reader->sampleRate;
    slot.path = file.getFullPathName();
    slot.cursor = 0;
    return {};
}

juce::String SpotifyABProcessor::loadReference(const juce::File& file, int slot)
{
    if (slot < 0) slot = selectedReference();
    if (slot > 3) return "Choose reference slot 1 to 4.";
    ReferenceSlot loaded;
    const auto error = decodeReference(file, loaded);
    if (error.isNotEmpty()) return error;
    { juce::ScopedLock lock(referenceLock); std::swap(references[static_cast<size_t>(slot)], loaded); }
    if (!restoringReferences) clearLoudnessMatch(slot);
    if (slot == selectedReference()) { progress.store(0); referenceRms.store(0); meters.reset(); comparison.reset(); }
    return {};
}

juce::String SpotifyABProcessor::loadReferences(const juce::Array<juce::File>& files)
{
    if (files.isEmpty()) return {};
    if (files.size() > 4) return "Choose up to four reference files at a time.";
    if (files.size() == 1) return loadReference(files[0]);
    std::array<ReferenceSlot, 4> loaded;
    for (int i = 0; i < files.size(); ++i)
    {
        const auto error = decodeReference(files[i], loaded[static_cast<size_t>(i)]);
        if (error.isNotEmpty()) return error; // Preserve every current slot on a failed batch.
    }
    {
        juce::ScopedLock lock(referenceLock);
        for (int i = 0; i < files.size(); ++i)
            std::swap(references[static_cast<size_t>(i)], loaded[static_cast<size_t>(i)]);
    }
    if (!restoringReferences) for (int i = 0; i < files.size(); ++i) clearLoudnessMatch(i);
    auto* choice = parameters.getParameter("referenceSlot");
    choice->beginChangeGesture(); choice->setValueNotifyingHost(0); choice->endChangeGesture();
    progress.store(0); referenceRms.store(0); meters.reset(); comparison.reset();
    return {};
}

juce::String SpotifyABProcessor::referenceName(int slot) const
{
    if (slot < 0) slot = selectedReference();
    juce::ScopedLock lock(referenceLock);
    if (slot > 3) return {};
    const auto& ref = references[static_cast<size_t>(slot)];
    if (ref.path.isEmpty()) return "Empty";
    return juce::File(ref.path).getFileName() + (ref.audio.getNumSamples() > 1 ? "" : " (missing)");
}

juce::StringArray SpotifyABProcessor::referenceNames() const
{
    juce::StringArray names;
    for (int i = 0; i < 4; ++i) names.add(juce::String(i + 1) + " / " + referenceName(i));
    return names;
}

void SpotifyABProcessor::matchLevel()
{
    const auto a = mixRms.load(), b = referenceRms.load();
    if (a < 0.00001f || b < 0.00001f) return;
    auto* parameter = parameters.getParameter("referenceGain");
    const auto db = juce::jlimit(-36.0f, 12.0f, juce::Decibels::gainToDecibels(a / b)
        + parameters.getRawParameterValue("mixGain")->load());
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost(parameter->convertTo0to1(db));
    parameter->endChangeGesture();
}

int SpotifyABProcessor::comparisonSource() const
{
    return parameters.getRawParameterValue("spotifyMode")->load() > 0.5f ? 4 : selectedReference();
}
float SpotifyABProcessor::loudnessMatchDb() const
{
    if (!loudnessMatchLocked()) return 0;
    return matchTrims[static_cast<size_t>(comparisonSource())]->load();
}
bool SpotifyABProcessor::loudnessMatchLocked() const
{
    return matchLocks[static_cast<size_t>(comparisonSource())]->load() > 0.5f;
}
bool SpotifyABProcessor::comparisonReady(const ComparisonReadings& value) const
{
    const bool spotifyMode = comparisonSource() == 4;
    const auto a = juce::Decibels::decibelsToGain(parameters.getRawParameterValue("mixGain")->load());
    const auto b = spotifyMode ? parameters.getRawParameterValue("spotifyVolume")->load() / 100.0f
        : juce::Decibels::decibelsToGain(parameters.getRawParameterValue("referenceGain")->load());
    return value.loudnessReady && value.referenceAvailable && value.identity == comparisonSource()
        && value.revision == comparison.revision.load() && juce::Time::getMillisecondCounterHiRes() - value.updatedAt < 500
        && std::abs(value.mixGain - a) < 1e-5f && std::abs(value.referenceGain - b) < 1e-5f
        && (!spotifyMode || parameters.getRawParameterValue("spotifyCapture")->load() > 0.5f);
}
bool SpotifyABProcessor::matchLoudness()
{
    const auto value = comparison.snapshot();
    if (!comparisonReady(value)) return false;
    const auto apply = [this](const juce::String& id, float v)
    {
        auto* p = parameters.getParameter(id); p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(v)); p->endChangeGesture();
    };
    const auto suffix = juce::String(comparisonSource());
    apply("matchTrim" + suffix, juce::jlimit(-24.0f, 24.0f, static_cast<float>(value.mixLufs - value.referenceLufs)));
    apply("matchLocked" + suffix, 1);
    return true;
}
void SpotifyABProcessor::clearLoudnessMatch(int source)
{
    auto* p = parameters.getParameter("matchLocked" + juce::String(source < 0 ? comparisonSource() : source));
    p->beginChangeGesture(); p->setValueNotifyingHost(0); p->endChangeGesture();
}

juce::String SpotifyABProcessor::spotifyClientID() const
{
    const auto projectID = parameters.state.getProperty("spotifyClientID").toString().trim();
    return SpotifyClient::isValidClientID(projectID) ? projectID : SpotifyPreferences::loadClientID();
}

bool SpotifyABProcessor::setSpotifyClientID(const juce::String& text)
{
    const auto id = text.trim();
    parameters.state.setProperty("spotifyClientID", id, nullptr);
    // Partial typing and clearing the field must not overwrite a working global default.
    return !SpotifyClient::isValidClientID(id) || SpotifyPreferences::saveClientID(id);
}

void SpotifyABProcessor::getStateInformation(juce::MemoryBlock& destination)
{
    auto state = parameters.copyState();
    {
        juce::ScopedLock lock(referenceLock);
        for (size_t i = 0; i < references.size(); ++i)
            state.setProperty("referencePath" + juce::String(static_cast<int>(i)), references[i].path, nullptr);
        state.setProperty("referencePath", references[0].path, nullptr); // Legacy single-reference sessions.
    }
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, destination);
}

void SpotifyABProcessor::setStateInformation(const void* data, int size)
{
    if (auto xml = getXmlFromBinary(data, size))
    {
        auto state = juce::ValueTree::fromXml(*xml);
        if (!state.hasType(parameters.state.getType())) return;
        const bool multiple = state.hasProperty("referencePath0");
        if (!multiple)
        {
            auto slotState = state.getChildWithProperty("id", "referenceSlot");
            if (!slotState.isValid())
            {
                slotState = juce::ValueTree("PARAM");
                slotState.setProperty("id", "referenceSlot", nullptr);
                state.appendChild(slotState, nullptr);
            }
            slotState.setProperty("value", 0, nullptr);
        }
        parameters.replaceState(state);
        const juce::ScopedValueSetter<bool> restoreScope(restoringReferences, true);
        meters.reset(); comparison.reset();
        {
            std::array<ReferenceSlot, 4> cleared;
            { juce::ScopedLock lock(referenceLock); std::swap(references, cleared); }
        }
        for (int i = 0; i < 4; ++i)
        {
            const auto path = state.getProperty(multiple ? "referencePath" + juce::String(i) : (i == 0 ? "referencePath" : "unusedReferencePath")).toString();
            if (path.isEmpty()) continue;
            if (loadReference(juce::File(path), i).isNotEmpty())
            {
                juce::ScopedLock lock(referenceLock);
                references[static_cast<size_t>(i)].path = path;
            }
        }
    }
}

juce::AudioProcessorEditor* SpotifyABProcessor::createEditor() { return new SpotifyABEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SpotifyABProcessor(); }
