#include <audio_fx_api_v2.h>
#include "Engine.h"

#include <atomic>
#include <limits>
#include <charconv>
#include <cstring>
#include <string_view>

namespace
{
using namespace orbit;
const host_api_v1_t* clockHost = nullptr;
using Text = std::string_view;
static_assert(MOVE_SAMPLE_RATE == 44100, "Check delay storage before changing the Move sample rate");

struct Writer
{
    char* data;
    std::size_t capacity, length = 0;
    bool ok = true;

    void put(Text text) noexcept
    {
        if (!ok || text.size() >= capacity - length)
        {
            ok = false;
            return;
        }
        std::memcpy(data + length, text.data(), text.size());
        length += text.size();
    }

    void quoted(Text text) noexcept { put("\""); put(text); put("\""); }

    void integer(int value) noexcept
    {
        char token[16];
        const auto result = std::to_chars(token, token + sizeof(token), value);
        if (result.ec != std::errc{}) ok = false;
        else put(Text(token, static_cast<std::size_t>(result.ptr - token)));
    }

    void number(float value, int decimals) noexcept
    {
        const auto scale = decimals == 2 ? 100 : decimals == 1 ? 10 : 1;
        auto scaled = static_cast<int>(std::lround(value * static_cast<float>(scale)));
        if (scaled < 0)
        {
            put("-");
            scaled = -scaled;
        }
        integer(scaled / scale);
        if (decimals > 0)
        {
            put(".");
            if (scale == 100 && scaled % scale < 10) put("0");
            integer(scaled % scale);
        }
    }

    int finish() noexcept
    {
        if (!ok || capacity == 0) return -1;
        data[length] = '\0';
        return static_cast<int>(length);
    }
};

struct Options { const char* const* labels = nullptr; std::size_t count = 0; };

Options options(std::size_t index) noexcept
{
    switch (index)
    {
        case motion: return {motionNames.data(), motionNames.size()};
        case listening: return {listeningNames.data(), listeningNames.size()};
        case room: return {roomNames.data(), roomNames.size()};
        case placement: return {placementNames.data(), placementNames.size()};
        case timing: return {timingNames.data(), timingNames.size()};
        case cycle: return {cycleNames.data(), cycleNames.size()};
        case extraCurve: return {extraCurveNames.data(), extraCurveNames.size()};
        default: return {};
    }
}

inline constexpr std::array<const char*, controlCount> shortNames {{
    "Path", "Speed", "Depth", "Doppl", "Mode", "Width", "Mix", "Level",
    "Room", "Verb", "Size", "Decay", "Early", "Tail", "Damp", "Dist",
    "Place", "Angle", "Range", "Elev", "Curve", "Timing", "Cycle", "BPM"
}};

struct Metadata
{
    char knobs[6144] {}, hierarchy[4096] {};
    int knobBytes = -1, hierarchyBytes = -1;
    Metadata()
    {
        Writer list {knobs, sizeof(knobs)};
        list.put("[");
        for (std::size_t i = 0; i < parameters.size(); ++i)
        {
            const auto& p = parameters[i];
            const auto choices = options(i);
            if (i > 0) list.put(",");
            list.put("{\"key\":"); list.quoted(p.id);
            list.put(",\"name\":"); list.quoted(p.name);
            list.put(",\"short_name\":"); list.quoted(shortNames[i]);
            if (choices.count != 0)
            {
                list.put(",\"type\":\"enum\",\"options\":[");
                for (std::size_t j = 0; j < choices.count; ++j)
                {
                    if (j != 0) list.put(",");
                    list.quoted(choices.labels[j]);
                }
                list.put("]");
            }
            else
            {
                list.put(",\"type\":\"float\",\"min\":"); list.number(p.minimum, p.decimals);
                list.put(",\"max\":"); list.number(p.maximum, p.decimals);
                list.put(",\"step\":"); list.number(p.step, p.decimals);
                list.put(",\"unit\":"); list.quoted(p.unit);
            }
            list.put(",\"default\":"); list.number(p.initial, p.decimals);
            list.put("}");
        }
        list.put("]");
        knobBytes = list.finish();

        Writer view {hierarchy, sizeof(hierarchy)};
        view.put("{\"levels\":{");
        const auto page = [&](Text key, Text title, std::size_t first, std::size_t end, bool root) {
            view.quoted(key); view.put(":{\"label\":"); view.quoted(title);
            view.put(",\"knobs\":[");
            for (auto i = first; i < end; ++i)
            {
                if (i > first) view.put(",");
                view.quoted(parameters[i].id);
            }
            view.put("],\"params\":[");
            for (auto i = first; i < end; ++i)
            {
                if (i > first) view.put(",");
                view.quoted(parameters[i].id);
            }
            if (root)
                view.put(",{\"level\":\"placement\",\"label\":\"Placement\"},{\"level\":\"room\",\"label\":\"Room\"},"
                         "{\"level\":\"presets\",\"label\":\"Factory presets\"}");
            view.put("]},");
        };
        page("root", "Orbit Rooms motion", 0, 8, true);
        page("room", "Room", 8, legacyControlCount, false);
        page("placement", "Placement", legacyControlCount, controlCount, false);
        view.put("\"presets\":{\"label\":\"Factory presets\",\"list_param\":\"preset\",\"count_param\":\"preset_count\","
                 "\"name_param\":\"preset_name\",\"navigate_to\":\"root\",\"params\":[]}}}");
        hierarchyBytes = view.finish();
    }
};

const Metadata metadata;

struct Slot
{
    std::atomic<bool> used {false};
    Engine engine;
    Engine::MoveStorage storage;
    Values values = defaults();
    int program = 0;
};

// Instances are bounded by the number of slots and inserts. Each allocation
// reserves an existing slot and invalidates its delay cursors without clearing buffers.
std::array<Slot, 40> pool;

bool parseNumber(Text input, float& result) noexcept
{
    if (input.empty() || input.size() > 15) return false;
    bool negative = false;
    if (input.front() == '-' || input.front() == '+')
    {
        negative = input.front() == '-';
        input.remove_prefix(1);
    }
    float value = 0, fraction = 1;
    bool dot = false, digit = false;
    for (const auto ch : input)
    {
        if (ch == '.' && !dot)
        {
            dot = true;
            continue;
        }
        if (ch < '0' || ch > '9') return false;
        digit = true;
        if (dot)
        {
            fraction *= .1f;
            value += static_cast<float>(ch - '0') * fraction;
        }
        else
        {
            value = 10 * value + static_cast<float>(ch - '0');
        }
    }
    result = negative ? -value : value;
    return digit;
}

bool assign(Values& values, Text key, Text input) noexcept
{
    for (std::size_t i = 0; i < parameters.size(); ++i)
    {
        const auto& p = parameters[i];
        if (key != p.id) continue;
        float value = 0;
        if (!parseNumber(input, value))
        {
            const auto choices = options(i);
            for (std::size_t j = 0; j < choices.count; ++j)
                if (input == choices.labels[j])
                {
                    values[i] = static_cast<float>(j);
                    return true;
                }
            return false;
        }
        value = std::clamp(value, p.minimum, p.maximum);
        values[i] = std::clamp(p.minimum + p.step * std::round((value - p.minimum) / p.step), p.minimum, p.maximum);
        return true;
    }
    return false;
}

void restore(Slot& slot, Text data) noexcept
{
    auto next = defaults();
    auto program = 0;
    bool hasMotionRevision = false;
    const auto whitespace = [&] {
        const auto first = data.find_first_not_of(" \n\r\t");
        data.remove_prefix(first == Text::npos ? data.size() : first);
    };
    const auto expect = [&](char token) {
        whitespace();
        if (data.empty() || data.front() != token) return false;
        data.remove_prefix(1);
        return true;
    };
    const auto string = [&](Text& out) {
        if (!expect('"')) return false;
        const auto end = data.find('"');
        if (end == Text::npos) return false;
        out = data.substr(0, end);
        data.remove_prefix(end + 1);
        return true;
    };

    if (!expect('{')) return;
    for (std::size_t fields = 0; fields <= controlCount + 1; ++fields)
    {
        Text key, value;
        if (!string(key) || !expect(':') || !string(value)) return;
        if (key == "preset")
        {
            float index = 0;
            if (!parseNumber(value, index) || index < 0 || index >= presets.size()) return;
            program = static_cast<int>(index);
        }
        else if (key == "motion_revision")
        {
            if (value != "1") return;
            hasMotionRevision = true;
        }
        else if (!assign(next, key, value)) return;
        if (expect('}'))
        {
            whitespace();
            if (data.empty())
            {
                if (!hasMotionRevision && next[placement] == extraCurvePlacement && next[motion] == stillMotion)
                    next[motion] = circularMotion;
                slot.values = next;
                slot.program = program;
            }
            return;
        }
        if (!expect(',')) return;
    }
}

void* create(const char*, const char*) noexcept
{
    for (auto& slot : pool)
    {
        bool free = false;
        if (!slot.used.compare_exchange_strong(free, true, std::memory_order_acquire)) continue;
        slot.engine.prepareMove(slot.storage);
        slot.values = presets.front().values;
        slot.program = 0;
        return &slot;
    }
    return nullptr;
}

void destroy(void* instance) noexcept
{
    if (auto* slot = static_cast<Slot*>(instance))
        slot->used.store(false, std::memory_order_release);
}

void set(void* instance, const char* id, const char* input) noexcept
{
    if (instance == nullptr || id == nullptr || input == nullptr) return;
    const auto size = ::strnlen(input, 4096);
    if (size == 4096) return;
    const Text key(id), value(input, size);
    auto& slot = *static_cast<Slot*>(instance);
    if (key == "state")
    {
        restore(slot, value);
        return;
    }
    if (key == "preset")
    {
        float number = 0;
        if (parseNumber(value, number) && number >= 0 && number < presets.size() && number == std::floor(number))
        {
            slot.program = static_cast<int>(number);
            slot.values = presets[static_cast<std::size_t>(slot.program)].values;
        }
    }
    else
    {
        assign(slot.values, key, value);
    }
}

int get(void* instance, const char* id, char* target, int bytes) noexcept
{
    if (instance == nullptr || id == nullptr || target == nullptr || bytes <= 0) return -1;
    const Text key(id);
    const auto& slot = *static_cast<Slot*>(instance);
    Writer result {target, static_cast<std::size_t>(bytes)};
    if (key == "chain_params" && metadata.knobBytes >= 0)
        result.put(Text(metadata.knobs, static_cast<std::size_t>(metadata.knobBytes)));
    else if (key == "ui_hierarchy" && metadata.hierarchyBytes >= 0)
        result.put(Text(metadata.hierarchy, static_cast<std::size_t>(metadata.hierarchyBytes)));
    else if (key == "preset_count") result.integer(static_cast<int>(presets.size()));
    else if (key == "preset") result.integer(slot.program);
    else if (key == "preset_name" || key == "name") result.put(presets[slot.program].name);
    else if (key.substr(0, 12) == "preset_name:")
    {
        float index = 0;
        if (!parseNumber(key.substr(12), index) || index < 0 || index >= presets.size()) return -1;
        result.put(presets[static_cast<std::size_t>(index)].name);
    }
    else if (key == "state")
    {
        result.put("{\"preset\":\"");
        result.integer(slot.program);
        result.put("\",\"motion_revision\":\"1\"");
        for (std::size_t i = 0; i < parameters.size(); ++i)
        {
            result.put(",");
            result.quoted(parameters[i].id);
            result.put(":\"");
            result.number(slot.values[i], parameters[i].decimals);
            result.put("\"");
        }
        result.put("}");
    }
    else
    {
        for (std::size_t i = 0; i < parameters.size(); ++i)
            if (key == parameters[i].id)
            {
                result.number(slot.values[i], parameters[i].decimals);
                return result.finish();
            }
        return -1;
    }
    return result.finish();
}

void process(void* instance, int16_t* audio, int frames) noexcept
{
    if (instance == nullptr || audio == nullptr || frames <= 0) return;
    auto& slot = *static_cast<Slot*>(instance);
    slot.engine.set(slot.values);
    if (clockHost != nullptr && slot.values[timing] == hostMode)
    {
        const auto bpm = clockHost->get_bpm ? clockHost->get_bpm() : 0.f;
        const auto beat = clockHost->get_beat_position ? clockHost->get_beat_position() : -1.;
        slot.engine.setTransport(bpm, beat >= 0 ? beat : std::numeric_limits<double>::quiet_NaN());
    }
    constexpr auto scale = 32768.f;
    for (int i = 0; i < frames; ++i)
    {
        const auto result = slot.engine.process(audio[2*i] / scale, audio[2*i+1] / scale);
        audio[2*i] = static_cast<int16_t>(std::lround(std::clamp(result.left * scale, -32768.f, 32767.f)));
        audio[2*i+1] = static_cast<int16_t>(std::lround(std::clamp(result.right * scale, -32768.f, 32767.f)));
    }
}

audio_fx_api_v2_t api {AUDIO_FX_API_VERSION_2, create, destroy, process, set, get, nullptr};
} // namespace

extern "C" __attribute__((visibility("default"))) audio_fx_api_v2_t*
move_audio_fx_init_v2(const host_api_v1_t* host) noexcept
{
    clockHost = host;
    return &api;
}
