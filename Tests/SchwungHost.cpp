#include <audio_fx_api_v2.h>
#include <dlfcn.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace
{
void check(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

std::array<double, 2> run(const audio_fx_api_v2_t& api, void* slot)
{
    std::array<double, 2> summed {};
    std::array<int16_t, MOVE_FRAMES_PER_BLOCK * 2> input {};
    for (int block = 0; block < 256; ++block)
    {
        for (int i = 0; i < MOVE_FRAMES_PER_BLOCK; ++i)
        {
            const auto frame = block * MOVE_FRAMES_PER_BLOCK + i;
            const auto sample = static_cast<int16_t>(3800 * std::sin(6.283185307179586 * 310 * frame / MOVE_SAMPLE_RATE));
            input[2 * i] = input[2 * i + 1] = sample;
        }
        api.process_block(slot, input.data(), MOVE_FRAMES_PER_BLOCK);
        for (int i = 0; i < MOVE_FRAMES_PER_BLOCK; ++i)
            for (int c = 0; c < 2; ++c)
                summed[c] += static_cast<double>(input[2 * i + c]) * input[2 * i + c];
    }
    return summed;
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        check(argc == 2, "Pass the ARM64 plugin");
        auto* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (module == nullptr) throw std::runtime_error(dlerror());
        auto init = reinterpret_cast<audio_fx_init_v2_fn>(dlsym(module, AUDIO_FX_INIT_V2_SYMBOL));
        check(init != nullptr, "Missing Schwung entry point");
        host_api_v1_t host {};
        host.get_bpm = [] { return 120.f; };
        host.get_beat_position = [] { return 1.; };
        const auto* api = init(&host);
        check(api != nullptr && api->api_version == 2, "Wrong host ABI");
        auto* leftSlot = api->create_instance(nullptr, nullptr);
        auto* rightSlot = api->create_instance(nullptr, nullptr);
        check(leftSlot != nullptr && rightSlot != nullptr && leftSlot != rightSlot, "Independent FX instances");
        char text[8192] {};
        check(api->get_param(leftSlot, "preset_count", text, sizeof(text)) > 0 && std::atoi(text) == 25, "Factory presets");
        check(api->get_param(leftSlot, "chain_params", text, sizeof(text)) > 0, "Missing knob metadata");
        std::printf("Knobs %s\n", text);
        check(api->get_param(leftSlot, "ui_hierarchy", text, sizeof(text)) > 0, "Missing hierarchy");
        std::printf("Pages %s\n", text);
        auto* syncSlot = api->create_instance(nullptr, nullptr);
        check(syncSlot != nullptr, "Sync instance");
        api->set_param(syncSlot, "timing", "Host");
        api->set_param(syncSlot, "cycle", "4 beats");
        const auto locked = run(*api, syncSlot);
        check(locked[1] > locked[0] * 3, "Move beat position was ignored");
        api->set_param(syncSlot, "state", R"({"preset":"0","motion":"1"})");
        check(api->get_param(syncSlot, "timing", text, sizeof(text)) > 0 && std::atoi(text) == 0,
              "Legacy Set should restore Hz");
        api->destroy_instance(syncSlot);
        api->set_param(leftSlot, "preset", "18");
        api->set_param(rightSlot, "preset", "19");
        check(api->get_param(leftSlot, "state", text, sizeof(text)) > 0, "Save effect state");
        const std::string state = text;
        api->set_param(leftSlot, "azimuth", "25");
        api->set_param(leftSlot, "state", state.c_str());
        check(api->get_param(leftSlot, "azimuth", text, sizeof(text)) > 0 && std::atoi(text) == -65, "State recall");
        const auto start = std::chrono::steady_clock::now();
        const auto left = run(*api, leftSlot);
        const auto right = run(*api, rightSlot);
        const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        check(left[0] > 3 * left[1] && right[1] > 3 * right[0], "Fixed placements do not pan correctly");
        api->set_param(leftSlot, "placement", "Extra curve");
        api->set_param(leftSlot, "extra_curve", "Pendulum");
        check(api->get_param(leftSlot, "placement", text, sizeof(text)) > 0 && std::atoi(text) == 2, "Extra placement");
        const auto moved = run(*api, leftSlot);
        check(moved[0] > 1e8 && moved[1] > 1e8, "Motion produces stereo audio");
        api->set_param(leftSlot, "state", R"({"placement":"2","motion":"0","extra_curve":"1"})");
        check(api->get_param(leftSlot, "motion", text, sizeof(text)) > 0 && std::atoi(text) == 1,
              "Older extra curve keeps moving on recall");
        api->set_param(leftSlot, "motion", "Still");
        check(api->get_param(leftSlot, "state", text, sizeof(text)) > 0, "Save stopped extra curve");
        const std::string stopped = text;
        api->set_param(leftSlot, "motion", "Circular");
        api->set_param(leftSlot, "state", stopped.c_str());
        check(api->get_param(leftSlot, "motion", text, sizeof(text)) > 0 && std::atoi(text) == 0,
              "Saved Still setting survives recall");
        api->destroy_instance(leftSlot);
        auto* recycled = api->create_instance(nullptr, nullptr);
        check(recycled == leftSlot, "Pool slot recycled");
        std::array<int16_t, MOVE_FRAMES_PER_BLOCK * 2> silence {};
        api->process_block(recycled, silence.data(), MOVE_FRAMES_PER_BLOCK);
        check(std::all_of(silence.begin(), silence.end(), [](auto x) { return x == 0; }), "Reused instance leaked sound");
        api->destroy_instance(recycled);
        api->destroy_instance(rightSlot);
        dlclose(module);
        std::printf("Passed ABI, 25 presets, independent instances, state, fixed placement and curves. "
                    "Rendered 65536 frames in %.5f seconds.\n", elapsed);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
