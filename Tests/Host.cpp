#include <juce_audio_processors/juce_audio_processors.h>
#include "../Source/Model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace
{
constexpr int rate = 48000, block = 128;

void require(bool predicate, const std::string& message)
{
    if (! predicate)
        throw std::runtime_error(message);
}

juce::MemoryBlock extractPreset(const juce::File& file)
{
    juce::MemoryBlock bytes;
    require(file.loadFileAsData(bytes) && bytes.getSize() >= 12, "Missing NKS preset");
    const auto* data = static_cast<const char*>(bytes.getData());
    const auto end = bytes.getSize();
    require(std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "NIKS", 4) == 0 &&
            end == juce::ByteOrder::littleEndianInt(data + 4) + std::size_t {8}, "Invalid NKS header");
    for (std::size_t offset = 12; offset + 8 <= end;)
    {
        const auto size = std::size_t(juce::ByteOrder::littleEndianInt(data + offset + 4));
        require(size >= 4 && size + (size & 1) <= end - offset - 8, "Invalid NKS chunk");
        if (std::memcmp(data + offset, "PCHK", 4) == 0)
        {
            require(size >= 52 && juce::ByteOrder::littleEndianInt(data + offset + 8) == 1 &&
                    std::memcmp(data + offset + 12, "VST3", 4) == 0, "Invalid NKS state");
            return { data + offset + 12, size - 4 };
        }
        offset += 8 + size + (size & 1);
    }
    throw std::runtime_error("No PCHK chunk");
}

juce::String render(juce::AudioPluginInstance& plugin)
{
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    std::uint64_t hash = 14695981039346656037ull;
    double max = 0.0;
    for (int offset = 0; offset < 4 * rate; offset += block)
    {
        for (int i = 0; i < block; ++i)
        {
            const auto frame = offset + i;
            const auto time = frame / double(rate);
            const auto envelope = frame < 2 * rate ? std::min(1.0, time * 50) * std::min(1.0, (2 - time) * 50) : 0;
            audio.setSample(0, i, float(envelope * (.16 * std::sin(2 * juce::MathConstants<double>::pi * 311 * time)
                                                    + .08 * std::sin(2 * juce::MathConstants<double>::pi * 784 * time))));
            audio.setSample(1, i, float(envelope * (.12 * std::sin(2 * juce::MathConstants<double>::pi * 311 * time)
                                                    + .09 * std::cos(2 * juce::MathConstants<double>::pi * 997 * time))));
        }
        plugin.processBlock(audio, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < block; ++i)
            {
                const auto sample = audio.getSample(c, i);
                require(std::isfinite(sample), "Non-finite audio");
                max = std::max(max, std::abs(double(sample)));
                hash ^= static_cast<std::uint32_t>(std::lround(sample * 1.0e6));
                hash *= 1099511628211ull;
            }
    }
    require(max > .03 && max < 1, "Unexpected sound level");
    return juce::String::toHexString(static_cast<juce::int64>(hash));
}

std::unique_ptr<juce::AudioPluginInstance> instanceFor(juce::VST3PluginFormat& format, const juce::PluginDescription& desc)
{
    juce::String error;
    auto plugin = format.createInstanceFromDescription(desc, rate, block, error);
    require(plugin != nullptr, error.toStdString());
    plugin->setPlayConfigDetails(2, 2, rate, block);
    plugin->setNonRealtime(true);
    plugin->setRateAndBufferSizeDetails(rate, block);
    plugin->prepareToPlay(rate, block);
    require(plugin->getVST3Client() != nullptr, "Plugin has no VST3 preset interface");
    return plugin;
}
void verifySync(juce::VST3PluginFormat& format, const juce::PluginDescription& desc)
{
    struct Transport : juce::AudioPlayHead
    {
        double bpm = 120, start = 0;
        int samples = 0;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo position;
            position.setIsPlaying(true);
            position.setBpm(bpm);
            position.setTimeInSamples(samples);
            position.setPpqPosition(start + samples * bpm / (60 * rate));
            return position;
        }
    };
    const auto spin = [&](double bpm, double start, int mode)
    {
        Transport clock;
        clock.bpm = bpm;
        clock.start = start;
        auto effect = instanceFor(format, desc);
        effect->setPlayHead(&clock);
        for (auto* param : effect->getParameters())
            if (param->getName(128) == "Timing")
                param->setValueNotifyingHost(mode / 2.f);
        juce::AudioBuffer<float> audio(2, block);
        juce::MidiBuffer midi;
        double pan = 0;
        for (; clock.samples < rate / 2; clock.samples += block)
        {
            for (int c = 0; c < 2; ++c)
                std::fill_n(audio.getWritePointer(c), block, .2f);
            effect->processBlock(audio, midi);
            for (int i = 0; i < block; ++i)
                pan += audio.getSample(1, i) - audio.getSample(0, i);
        }
        effect->setPlayHead(nullptr);
        return pan;
    };
    const auto original = spin(120, 0, orbit::hostMode);
    require(original > 100 && spin(120, 2, orbit::hostMode) < -100, "VST3 song position");
    require(std::abs(original - spin(60, 0, orbit::hostMode)) > 100, "VST3 tempo");
    require(std::abs(original - spin(60, 2, orbit::manualMode)) < 1, "Manual BPM followed transport");
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    try
    {
        require(argc == 4, "Use orbit-host PLUGIN CAPTURE_DIR capture|capture-legacy|NKS_DIRECTORY");
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> found;
        format.findAllTypesForFile(found, argv[1]);
        std::cout << "VST3 descriptions: " << found.size() << std::endl;
        for (const auto* description : found)
            std::cout << description->name << " | instrument " << description->isInstrument << " | input "
                      << description->numInputChannels << " | output " << description->numOutputChannels << std::endl;
        require(found.size() == 1 && ! found[0]->isInstrument,
                "Expected one stereo audio effect");
        const juce::File inventory(argv[2]);
        const auto mode = juce::String(argv[3]);
        const bool legacy = mode == "capture-legacy";
        const bool capture = legacy || mode == "capture";
        const auto expected = capture ? juce::var() : juce::JSON::parse(inventory.getChildFile("bank.json"));
        if (! capture)
            require(expected.getArray() != nullptr && (expected.size() == 18 || expected.size() == int(orbit::presets.size())),
                    "Invalid capture bank");
        if (!legacy && capture) verifySync(format, *found[0]);
        const auto presetCount = legacy ? std::size_t{18} : capture ? orbit::presets.size() : static_cast<std::size_t>(expected.size());
        juce::Array<juce::var> rows;
        for (std::size_t i = 0; i < presetCount; ++i)
        {
            const auto& patch = orbit::presets[i];
            auto plugin = instanceFor(format, *found[0]);
            if (capture)
            {
                require(plugin->getNumPrograms() == static_cast<int>(presetCount), "Missing factory programs");
                require(plugin->getProgramName(int(i)) == patch.name, "Unexpected factory program name");
                plugin->setCurrentProgram(int(i));
            }
            else
            {
                if (presetCount < orbit::presets.size())
                {
                    plugin->setCurrentProgram(18);
                    juce::AudioBuffer<float> before(2, block);
                    before.clear();
                    juce::MidiBuffer empty;
                    plugin->processBlock(before, empty);
                    // Keep the prior fixed mode in the processor, but start the
                    // baseline render at the same phase as a fresh instance.
                    plugin->releaseResources();
                    plugin->prepareToPlay(rate, block);
                }
                const auto preset = extractPreset(juce::File(argv[3]).getChildFile(juce::String(patch.name) + ".nksfx"));
                require(plugin->getVST3Client()->setPreset(preset), "VST3 refused NKS state");
            }

            // A short silent block applies pending VST3 changes before checking controller values.
            juce::AudioBuffer<float> audio(2, block);
            audio.clear();
            juce::MidiBuffer midi;
            plugin->processBlock(audio, midi);
            auto* row = new juce::DynamicObject;
            juce::var rowValue(row);
            row->setProperty("name", patch.name);
            row->setProperty("room", patch.roomPreset);
            juce::Array<juce::var> controls;
            const auto paramCount = legacy ? orbit::legacyControlCount : orbit::parameters.size();
            for (std::size_t paramIndex = 0; paramIndex < paramCount; ++paramIndex)
            {
                const auto& def = orbit::parameters[paramIndex];
                juce::HostedAudioProcessorParameter* selected = nullptr;
                for (auto* parameter : plugin->getParameters())
                    if (parameter->getName(128) == def.name)
                        selected = dynamic_cast<juce::HostedAudioProcessorParameter*>(parameter);
                require(selected != nullptr && selected->isAutomatable(), std::string("Missing control ") + def.name);
                const auto normalized = (patch.values[paramIndex] - def.minimum) / (def.maximum - def.minimum);
                require(std::abs(selected->getValue() - normalized) < .0015f,
                        std::string(patch.name) + ": wrong value for " + def.name + " (" +
                        selected->getCurrentValueAsText().toStdString() + ")");
                auto* record = new juce::DynamicObject;
                record->setProperty("name", def.name);
                record->setProperty("id", selected->getParameterID());
                record->setProperty("automatable", true);
                controls.add(juce::var(record));
            }
            row->setProperty("parameters", controls);
            const auto state = plugin->getVST3Client()->getPreset();
            if (capture)
            {
                const auto file = inventory.getChildFile(juce::String(patch.name) + ".vstpreset");
                require(state.getSize() >= 48 && file.replaceWithData(state.getData(), state.getSize()), "Native capture failed");
            }
            const auto hash = render(*plugin);
            if (! capture)
                require(hash == expected[int(i)]["render"].toString(), std::string(patch.name) + ": NKS recall audio differs");
            row->setProperty("render", hash);
            rows.add(rowValue);
            plugin->releaseResources();
            std::cout << patch.name << " " << hash << std::endl;
        }
        if (capture)
            require(inventory.getChildFile("bank.json").replaceWithText(juce::JSON::toString(rows)), "Could not save capture log");
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << std::endl;
        return 1;
    }
}
