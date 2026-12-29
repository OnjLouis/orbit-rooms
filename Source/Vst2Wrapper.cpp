#include <juce_audio_utils/juce_audio_utils.h>
#include <vst.h>
#include <array>
#include <cmath>
#include "Model.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
constexpr int channels = 2;
constexpr int transferFrames = 512;
constexpr int maxChunk = 512 * 1024;
constexpr int indexedProgramName = 0x1d;

// Layout of the host's VstTimeInfo. The compatibility headers leave opcode 7 unnamed.
struct HostTime
{
    double samples, sampleRate, nanos, ppq, tempo, barStart, loopStart, loopEnd;
    std::int32_t numerator, denominator, smpte, frameRate, nextClock, flags;
};
static_assert(sizeof(HostTime) == 88);
constexpr int playing = 1 << 1, positionValid = 1 << 9, tempoValid = 1 << 10;

class Adapter : private juce::AudioPlayHead
{
public:
    explicit Adapter(vst_host_callback_t callback) : host(callback), processor(createPluginFilter())
    {
        processor->setPlayHead(this);
        effect.magic_number = VST_MAGICNUMBER;
        effect.control = dispatch;
        effect.process = accumulate;
        effect.process_float = replace;
        effect.get_parameter = read;
        effect.set_parameter = write;
        effect.num_params = processor->getParameters().size();
        effect.num_programs = processor->getNumPrograms();
        effect.num_inputs = effect.num_outputs = channels;
        effect.flags = VST_EFFECT_FLAG_SUPPORTS_FLOAT | VST_EFFECT_FLAG_CHUNKS | VST_EFFECT_FLAG_EDITOR;
        effect.input_output_ratio = 1.0f;
        effect.unique_id = VST_FOURCC('O', 'r', 'R', 'm');
        effect.version = ORBIT_ROOMS_VST2_VERSION;
        effect.effect_internal = this;
    }

    vst_effect_t effect {};

private:
    vst_host_callback_t host;
    int frameOffset = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        const auto address = host(const_cast<vst_effect_t*>(&effect), VST_HOST_OPCODE_07, 0,
                                  positionValid | tempoValid, nullptr, 0);
        if (address == 0) return {};
        const auto& time = *reinterpret_cast<const HostTime*>(address);
        PositionInfo result;
        result.setIsPlaying((time.flags & playing) != 0);
        const bool validTempo = (time.flags & tempoValid) && std::isfinite(time.tempo) && time.tempo > 0;
        if (validTempo) result.setBpm(time.tempo);
        if ((time.flags & positionValid) && (frameOffset == 0 || validTempo))
            result.setPpqPosition(time.ppq + (validTempo ? frameOffset * time.tempo / (60 * rate) : 0));
        return result;
    }

    juce::ScopedJuceInitialiser_GUI gui;
    std::unique_ptr<juce::AudioProcessor> processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::MidiBuffer noMidi;
    juce::MemoryBlock chunk;
    vst_rect_t rect {};
    double rate = 44100;
    int block = 512;
    bool active = false;
    std::atomic<bool> bypassed {false};

    static Adapter& get(vst_effect_t* instance)
    {
        return *static_cast<Adapter*>(instance->effect_internal);
    }

    juce::AudioProcessorParameter* parameter(uint32_t index) const
    {
        const auto& all = processor->getParameters();
        return index < static_cast<uint32_t>(all.size()) ? all[static_cast<int>(index)] : nullptr;
    }

    static float VST_FUNCTION_INTERFACE read(vst_effect_t* instance, uint32_t index)
    {
        if (const auto* p = get(instance).parameter(index))
            return p->getValue();
        return 0;
    }

    static void VST_FUNCTION_INTERFACE write(vst_effect_t* instance, uint32_t index, float value)
    {
        if (auto* p = get(instance).parameter(index); p != nullptr && std::isfinite(value))
            p->setValueNotifyingHost(juce::jlimit(0.f, 1.f, value));
    }

    void setActive(bool next)
    {
        if (active == next)
            return;
        if (next)
            processor->prepareToPlay(rate, block);
        else
            processor->releaseResources();
        active = next;
    }

    void process(const float* const* in, float** out, int frames, bool additive)
    {
        if (out == nullptr || out[0] == nullptr || out[1] == nullptr)
            return;
        std::array<float, transferFrames> left, right;
        float* pointers[] { left.data(), right.data() };
        for (int offset = 0; offset < frames; offset += transferFrames)
        {
            const auto count = std::min(transferFrames, frames - offset);
            for (int c = 0; c < channels; ++c)
            {
                if (in != nullptr && in[c] != nullptr)
                    std::copy_n(in[c] + offset, count, pointers[c]);
                else
                    std::fill_n(pointers[c], count, 0.0f);
            }
            if (active && ! bypassed.load(std::memory_order_relaxed))
            {
                juce::AudioBuffer<float> audio(pointers, channels, count);
                frameOffset = offset;
                processor->processBlock(audio, noMidi);
            }
            for (int c = 0; c < channels; ++c)
            {
                if (additive)
                    for (int i = 0; i < count; ++i)
                        out[c][offset + i] += pointers[c][i];
                else
                    std::copy_n(pointers[c], count, out[c] + offset);
            }
        }
    }

    static void VST_FUNCTION_INTERFACE replace(vst_effect_t* instance, const float* const* in, float** out, int32_t frames)
    {
        get(instance).process(in, out, frames, false);
    }

    static void VST_FUNCTION_INTERFACE accumulate(vst_effect_t* instance, const float* const* in, float** out, int32_t frames)
    {
        get(instance).process(in, out, frames, true);
    }

    void openEditor()
    {
        if (editor == nullptr)
            editor.reset(processor->createEditorAndMakeActive());
        if (editor != nullptr)
        {
            rect.bottom = static_cast<int16_t>(editor->getHeight());
            rect.right = static_cast<int16_t>(editor->getWidth());
        }
    }

    static intptr_t copyText(void* dest, const juce::String& text, size_t bytes)
    {
        if (dest == nullptr)
            return 0;
        text.copyToUTF8(static_cast<char*>(dest), bytes);
        return 1;
    }

    static intptr_t VST_FUNCTION_INTERFACE dispatch(vst_effect_t* instance, int32_t op, int32_t index,
                                                      intptr_t value, void* data, float number)
    {
        auto& self = get(instance);
        switch (op)
        {
            case VST_EFFECT_OPCODE_INITIALIZE: return 1;
            case VST_EFFECT_OPCODE_DESTROY: self.setActive(false); delete &self; return 1;
            case VST_EFFECT_OPCODE_SET_SAMPLE_RATE:
                if (std::isfinite(number) && juce::isPositiveAndNotGreaterThan(number, 384000.f) && number >= 8000)
                    self.rate = number;
                return 1;
            case VST_EFFECT_OPCODE_SET_BLOCK_SIZE:
                if (value > 0 && value <= 1048576) self.block = static_cast<int>(value);
                return 1;
            case VST_EFFECT_OPCODE_SUSPEND_RESUME: self.setActive(value != 0); return 1;
            case VST_EFFECT_OPCODE_PROCESS_BEGIN: self.setActive(true); return 1;
            case VST_EFFECT_OPCODE_PROCESS_END: self.setActive(false); return 1;
            case VST_EFFECT_OPCODE_BYPASS: self.bypassed.store(value != 0, std::memory_order_relaxed); return 1;
            case VST_EFFECT_OPCODE_CATEGORY: return VST_EFFECT_CATEGORY_EFFECT;
            case VST_EFFECT_OPCODE_VST_VERSION: return 2400;
            case VST_EFFECT_OPCODE_VENDOR_VERSION: return instance->version;
            case VST_EFFECT_OPCODE_TAIL_SAMPLES:
                return static_cast<intptr_t>(self.rate * self.processor->getTailLengthSeconds());
            case VST_EFFECT_OPCODE_NAME: return copyText(data, "Orbit Rooms", VST_BUFFER_SIZE_EFFECT_NAME);
            case VST_EFFECT_OPCODE_PRODUCT_NAME: return copyText(data, "Orbit Rooms", VST_BUFFER_SIZE_PRODUCT_NAME);
            case VST_EFFECT_OPCODE_VENDOR_NAME: return copyText(data, "OnjMusic", VST_BUFFER_SIZE_VENDOR_NAME);
            case VST_EFFECT_OPCODE_PROGRAM_SET:
                if (value < 0 || value >= instance->num_programs) return 0;
                self.processor->setCurrentProgram(static_cast<int>(value));
                return 1;
            case VST_EFFECT_OPCODE_PROGRAM_GET: return self.processor->getCurrentProgram();
            case VST_EFFECT_OPCODE_PROGRAM_GET_NAME:
                return copyText(data, self.processor->getProgramName(self.processor->getCurrentProgram()), VST_BUFFER_SIZE_PROGRAM_NAME);
            case indexedProgramName:
                if (index < 0 || index >= instance->num_programs) return 0;
                return copyText(data, self.processor->getProgramName(index), VST_BUFFER_SIZE_PROGRAM_NAME);
            case VST_EFFECT_OPCODE_PARAM_GET_NAME:
            case VST_EFFECT_OPCODE_PARAM_GET_LABEL:
            case VST_EFFECT_OPCODE_PARAM_GET_VALUE:
            case VST_EFFECT_OPCODE_PARAM_IS_AUTOMATABLE:
                if (auto* p = self.parameter(static_cast<uint32_t>(index)))
                {
                    if (op == VST_EFFECT_OPCODE_PARAM_GET_NAME)
                        return copyText(data, p->getName(VST_BUFFER_SIZE_PARAM_NAME - 1), VST_BUFFER_SIZE_PARAM_NAME);
                    if (op == VST_EFFECT_OPCODE_PARAM_GET_LABEL)
                        return copyText(data, p->getLabel(), VST_BUFFER_SIZE_PARAM_LABEL);
                    if (op == VST_EFFECT_OPCODE_PARAM_GET_VALUE)
                    {
                        const auto* range = dynamic_cast<const juce::RangedAudioParameter*>(p);
                        if (range != nullptr && !p->isDiscrete() && juce::isPositiveAndBelow(index, static_cast<int>(orbit::controlCount)))
                        {
                            const auto& definition = orbit::parameters[static_cast<std::size_t>(index)];
                            auto text = juce::String(range->convertFrom0to1(p->getValue()), definition.decimals);
                            if (text.startsWith("-0") && text.getFloatValue() == 0) text = text.substring(1);
                            return copyText(data, text, VST_BUFFER_SIZE_PARAM_VALUE);
                        }
                        return copyText(data, p->getText(p->getValue(), VST_BUFFER_SIZE_PARAM_VALUE - 1), VST_BUFFER_SIZE_PARAM_VALUE);
                    }
                    return p->isAutomatable();
                }
                return 0;
            case VST_EFFECT_OPCODE_GET_CHUNK_DATA:
                if (data == nullptr) return 0;
                self.processor->getStateInformation(self.chunk);
                *static_cast<void**>(data) = self.chunk.getData();
                return static_cast<intptr_t>(self.chunk.getSize());
            case VST_EFFECT_OPCODE_SET_CHUNK_DATA:
                if (data == nullptr || value <= 0 || value > maxChunk) return 0;
                self.processor->setStateInformation(data, static_cast<int>(value));
                return 1;
            case VST_EFFECT_OPCODE_EDITOR_GET_RECT:
                if (data == nullptr) return 0;
                self.openEditor();
                if (self.editor == nullptr) return 0;
                *static_cast<vst_rect_t**>(data) = &self.rect;
                return 1;
            case VST_EFFECT_OPCODE_EDITOR_OPEN:
                if (data == nullptr) return 0;
                self.openEditor();
                if (self.editor == nullptr) return 0;
                self.editor->addToDesktop(0, data);
                self.editor->setVisible(true);
                return 1;
            case VST_EFFECT_OPCODE_EDITOR_CLOSE: self.editor.reset(); return 1;
            default: return 0;
        }
    }
};
} // namespace

extern "C" __declspec(dllexport) vst_effect_t* VST_FUNCTION_INTERFACE VSTPluginMain(vst_host_callback_t host)
{
    if (host == nullptr || host(nullptr, VST_HOST_OPCODE_VST_VERSION, 0, 0, nullptr, 0) == 0)
        return nullptr;
    try
    {
        return &(new Adapter(host))->effect;
    }
    catch (...)
    {
        return nullptr;
    }
}
