#define NOMINMAX
#include <windows.h>
#include <vst.h>
#include "Model.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace
{
void check(bool condition, const char* error)
{
    if (!condition) throw std::runtime_error(error);
}

struct Clock
{
    double samples, rate, nanos, ppq, bpm, bar, loopStart, loopEnd;
    int numerator, denominator, smpte, frameRate, nextClock, flags;
};
Clock clockData {0, 48000, 0, 0, 120, 0, 0, 0, 4, 4, 0, 0, 0, 0x602};
int requests = 0;

intptr_t VST_FUNCTION_INTERFACE host(vst_effect_t*, int32_t op, int32_t, int64_t, const char*, float)
{
    if (op == VST_HOST_OPCODE_07)
    {
        clockData.ppq = requests++ * 128.0 / 24000;
        return reinterpret_cast<intptr_t>(&clockData);
    }
    return op == VST_HOST_OPCODE_VST_VERSION ? 2400 : 0;
}

std::array<double, 2> render(vst_effect_t& effect)
{
    constexpr int block = 128;
    std::array<float, block> in {}, left {}, right {};
    const float* input[] {in.data(), in.data()};
    float* output[] {left.data(), right.data()};
    std::array<double, 2> energy {};
    for (int chunk = 0; chunk < 260; ++chunk)
    {
        for (int i = 0; i < block; ++i)
            in[i] = static_cast<float>(.22 * std::sin((chunk * block + i) * 6.283185307179586 * 353 / 48000));
        effect.process_float(&effect, input, output, block);
        for (int i = 0; i < block; ++i)
        {
            check(std::isfinite(left[i]) && std::isfinite(right[i]), "Non-finite samples");
            energy[0] += left[i] * left[i];
            energy[1] += right[i] * right[i];
        }
    }
    return energy;
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try
    {
        check(argc == 2, "Pass the VST2-compatible DLL");
        const auto dll = LoadLibraryW(argv[1]);
        check(dll != nullptr, "LoadLibrary failed");
        using Entry = vst_effect_t* (VST_FUNCTION_INTERFACE*)(vst_host_callback_t);
        const auto main = reinterpret_cast<Entry>(GetProcAddress(dll, "VSTPluginMain"));
        check(main != nullptr, "VSTPluginMain is missing");
        auto* effect = main(host);
        check(effect != nullptr && effect->magic_number == VST_MAGICNUMBER, "Invalid effect");
        check(effect->num_inputs == 2 && effect->num_outputs == 2, "Expected a stereo effect");
        check(effect->num_params == orbit::controlCount && effect->num_programs == orbit::presets.size(),
              "Unexpected parameter or program count");
        const auto call = [&](int op, int index = 0, intptr_t value = 0, void* data = nullptr, float number = 0) {
            return effect->control(effect, op, index, value, data, number);
        };
        check(call(VST_EFFECT_OPCODE_CATEGORY) == VST_EFFECT_CATEGORY_EFFECT, "Wrong plug-in category");
        call(VST_EFFECT_OPCODE_INITIALIZE);
        call(VST_EFFECT_OPCODE_SET_SAMPLE_RATE, 0, 0, nullptr, 48000.0f);
        call(VST_EFFECT_OPCODE_SET_BLOCK_SIZE, 0, 128);
        call(VST_EFFECT_OPCODE_SUSPEND_RESUME, 0, 1);
        call(VST_EFFECT_OPCODE_PROGRAM_SET, 0, 18);
        char text[VST_BUFFER_SIZE_PARAM_VALUE] {};
        call(VST_EFFECT_OPCODE_PARAM_GET_VALUE, orbit::azimuth, 0, text);
        check(std::strcmp(text, "-65") == 0, "Signed azimuth did not fit the VST2 display field");
        auto left = render(*effect);
        check(left[0] > left[1] * 3, "VST2 Left position");
        void* pointer = nullptr;
        const auto length = call(VST_EFFECT_OPCODE_GET_CHUNK_DATA, 0, 0, &pointer);
        check(length > 100 && pointer != nullptr, "Missing VST2 chunk");
        const auto* first = static_cast<const char*>(pointer);
        std::vector<char> saved(first, first + length);
        call(VST_EFFECT_OPCODE_PROGRAM_SET, 0, 19);
        const auto right = render(*effect);
        check(right[1] > right[0] * 3, "VST2 Right position");
        call(VST_EFFECT_OPCODE_SET_CHUNK_DATA, 0, length, saved.data());
        check(call(VST_EFFECT_OPCODE_PROGRAM_GET) == 18, "VST2 preset state recall");
        const auto again = render(*effect);
        check(again[0] > again[1] * 3, "VST2 rendered recalled state");
        call(VST_EFFECT_OPCODE_PROGRAM_SET, 0, 0);
        effect->set_parameter(effect, orbit::timing, .5f);
        render(*effect);
        check(requests == 260, "Host sync did not request VST2 timing");
        call(VST_EFFECT_OPCODE_BYPASS, 0, 1);
        const auto bypass = render(*effect);
        check(bypass[0] == bypass[1] && bypass[0] > 100, "VST2 stereo bypass");
        call(VST_EFFECT_OPCODE_SUSPEND_RESUME);
        call(VST_EFFECT_OPCODE_DESTROY);
        FreeLibrary(dll);
        std::puts("Passed VST2 stereo IO, signed display, fixed placement, native state and bypass.");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
