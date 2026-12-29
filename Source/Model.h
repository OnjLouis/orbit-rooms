#pragma once

#include <array>
#include <cstddef>

namespace orbit
{
enum Control : std::size_t
{
    motion, speed, depth, doppler, listening, width, mix, output,
    room, roomMix, roomSize, decay, early, tail, damping, distance,
    placement, azimuth, sourceDistance, elevation, extraCurve,
    timing, cycle, tempo,
    controlCount
};

inline constexpr std::size_t legacyControlCount = placement;
inline constexpr int stillMotion = 0;
inline constexpr int circularMotion = 1;
inline constexpr int fixedPlacement = 1;
inline constexpr int extraCurvePlacement = 2;
inline constexpr int hostMode = 1;
inline constexpr int manualMode = 2;
inline constexpr std::array<const char*, 3> timingNames {"Hz", "Host", "Manual"};
inline constexpr std::array<const char*, 12> cycleNames {
    "1/4 beat", "1/3 beat", "1/2 beat", "2/3 beat", "1 beat", "1.5 beats",
    "2 beats", "3 beats", "4 beats", "8 beats", "16 beats", "32 beats"};
inline constexpr std::array<double, cycleNames.size()> cycleBeats {
    .25, 1.0 / 3, .5, 2.0 / 3, 1, 1.5, 2, 3, 4, 8, 16, 32};
struct Parameter
{
    const char* id;
    const char* name;
    float minimum, maximum, step, initial;
    const char* unit;
    int decimals;
    const char* help;
};

inline constexpr std::array<Parameter, controlCount> parameters {{
    {"motion", "Motion", 0, 5, 1, 1, "", 0, "Still stops all movement and centres the moving source. Every other choice enables movement. With Placement set to Extra curve, the Extra curve control picks the path. Fixed placement keeps its chosen position."},
    {"speed", "Speed", 0.03f, 2.0f, 0.01f, 0.29f, "Hz", 2, "In Hz mode only. Change Timing on page three to sync to beats. How many times per second the movement cycles. At 0.25 Hz an orbit takes four seconds. Random picks another position each cycle."},
    {"depth", "Motion depth", 0, 100, 1, 90, "%", 0, "Controls how far the movement travels from the centre. At zero it stays in the centre."},
    {"doppler", "Doppler", 0, 100, 1, 0, "%", 0, "Adds pitch rise as the source approaches and pitch fall as it moves away. Fly-by and Zigzag vary the distance most clearly."},
    {"listening", "Listening mode", 0, 1, 1, 1, "", 0, "Speakers uses level panning. Headphones adds a short interaural delay and head shadow to suggest direction."},
    {"width", "Stereo width", 0, 200, 1, 55, "%", 0, "Retains or expands the stereo difference in the input. Raising it above 100 percent widens a static stereo input."},
    {"mix", "Effect mix", 0, 100, 1, 100, "%", 0, "Blends the input with the motion and room together. Zero passes the input through."},
    {"output", "Output gain", -18, 6, 0.1f, 0, "dB", 1, "Adjusts the gain after the dry and processed signals have been blended."},
    {"room", "Room", 0, 6, 1, 0, "", 0, "Choose the reverb environment. Off removes the room sound while leaving motion active."},
    {"room_mix", "Room mix", 0, 100, 1, 40, "%", 0, "Controls the amount of reverb added beneath the moving sound. Set Room to an environment for this control to take effect."},
    {"size", "Room size", 50, 200, 1, 100, "%", 0, "Scales the time to the first reflections and the spacing between echoes. 100 percent uses the selected room's starting size."},
    {"decay", "Decay scale", 25, 200, 1, 100, "%", 0, "Shortens or lengthens the selected room's reverb tail. The starting decay depends on the room."},
    {"early", "Early reflections", 0, 150, 1, 100, "%", 0, "Sets the level of the first reflections relative to the selected room's starting level."},
    {"tail", "Reverb tail", 0, 150, 1, 100, "%", 0, "Sets the level of the diffuse tail relative to the selected room's starting level."},
    {"damping", "High damping", 0, 100, 1, 20, "%", 0, "Adds more high-frequency absorption to the room. Most noticeable on cymbals, bright keyboards and spoken consonants."},
    {"distance", "Distance effect", 0, 100, 1, 45, "%", 0, "Controls how much the moving sound changes in brightness and level as it moves farther away, independently of Doppler pitch."},
    {"placement", "Placement", 0, 2, 1, 0, "", 0, "Motion follows the original Motion control. Fixed uses Azimuth, Source distance and Elevation. Extra curve uses the selected trajectory when Motion is set to anything other than Still."},
    {"azimuth", "Azimuth", -180, 180, 1, 0, "degrees", 0, "Fixed horizontal direction. Zero is directly ahead. Minus 90 is left, plus 90 is right, and either 180 position is behind you. Headphones add directional timing and shadow."},
    {"source_distance", "Source distance", 0, 100, 1, 0, "%", 0, "Fixed distance, from close at zero to far at 100 percent. Distance effect on the Room page sets how strongly this changes the direct sound."},
    {"elevation", "Elevation", -60, 60, 1, 0, "degrees", 0, "Fixed vertical angle. Positive is above and negative is below. Headphone mode adds subtle tonal cues. Stereo speakers have limited vertical localisation."},
    {"extra_curve", "Extra curve", 0, 2, 1, 0, "", 0, "With Placement set to Extra curve, choose a Figure Eight, Pendulum or Breathing Orbit."},
    {"timing", "Timing", 0, 2, 1, 0, "", 0, "Hz uses Speed on page one. Host follows the song tempo and beat position where available. Manual uses your BPM. Choose a moving path first. Still and Fixed never move."},
    {"cycle", "Cycle length", 0, float(cycleNames.size() - 1), 1, 8, "", 0, "Length of one spin in quarter-note beats for Host and Manual. Four beats is one bar in 4/4. Two beats spins twice as fast."},
    {"tempo", "Manual BPM", 20, 400, .1f, 120, "BPM", 1, "Tempo in beats per minute for Manual and the fallback when Host supplies no tempo. At 120 BPM and four beats a spin takes two seconds."},
}};

inline constexpr std::array<const char*, 6> motionNames {"Still", "Circular", "Fly-by", "Zigzag", "Meander", "Random"};
inline constexpr std::array<const char*, 2> listeningNames {"Speakers", "Headphones"};
inline constexpr std::array<const char*, 7> roomNames {"Off", "Living Room", "Cave", "Railway Station", "Forest", "Duct", "Underwater"};
inline constexpr std::array<const char*, 3> placementNames {"Motion", "Fixed", "Extra curve"};
inline constexpr std::array<const char*, 3> extraCurveNames {"Figure Eight", "Pendulum", "Breathing Orbit"};

using Values = std::array<float, controlCount>;
constexpr Values defaults()
{
    Values values {};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = parameters[i].initial;
    return values;
}

struct Preset
{
    const char* name;
    bool roomPreset;
    Values values;
};

constexpr Preset preset(const char* name, int path, float rate, int space, float ambiance,
                        float pitch = 0, float spread = 90, int phones = 1,
                        float blend = 100, float stereo = 55, float gain = 0)
{
    auto values = defaults();
    values[motion] = static_cast<float>(path);
    values[speed] = rate;
    values[room] = static_cast<float>(space);
    values[roomMix] = ambiance;
    values[doppler] = pitch;
    values[depth] = spread;
    values[listening] = static_cast<float>(phones);
    values[mix] = blend;
    values[width] = stereo;
    values[output] = gain;
    return {name, path == 0 && space != 0, values};
}

constexpr Preset fixedPreset(const char* name, float bearing, float range, float height, int space = 0)
{
    auto result = preset(name, 0, .29f, space, 55, 0, 0, 1, 100, 60, 0);
    result.values[placement] = fixedPlacement;
    result.values[azimuth] = bearing;
    result.values[sourceDistance] = range;
    result.values[elevation] = height;
    result.values[distance] = 80;
    return result;
}

constexpr Preset curvePreset(const char* name, int curve, float rate, int space, float blend)
{
    auto result = preset(name, stillMotion, rate, space, 49, 25, 95, 1, blend, 60, -1);
    result.values[motion] = circularMotion;
    result.values[placement] = extraCurvePlacement;
    result.values[extraCurve] = static_cast<float>(curve);
    return result;
}

inline constexpr std::array presets {
    preset("Circular", 1, .29f, 0, 40),
    preset("Fly-by Doppler", 2, .21f, 0, 0, 85, 100),
    preset("Zigzag", 3, .47f, 0, 0, 25),
    preset("Meander", 4, .16f, 0, 0, 10, 75),
    preset("Random Drift", 5, .55f, 0, 0, 10, 85),
    preset("Speaker Orbit", 1, .29f, 0, 0, 0, 80, 0),
    preset("Static Stereo Width", 0, .29f, 0, 0, 0, 0, 0, 100, 155, -2),
    preset("Living Room", 0, .29f, 1, 55, 0, 0, 0, 100, 100),
    preset("Cave", 0, .29f, 2, 68, 0, 0, 0, 100, 100, -1),
    preset("Railway Station", 0, .29f, 3, 68, 0, 0, 0, 100, 100, -1),
    preset("Forest", 0, .29f, 4, 72, 0, 0, 0, 100, 100),
    preset("Duct", 0, .29f, 5, 65, 0, 0, 0, 100, 100, -1),
    preset("Underwater", 0, .29f, 6, 68, 0, 0, 0, 100, 100, -1),
    preset("Circular Cave", 1, .29f, 2, 64, 0, 100, 1, 100, 60, -1),
    preset("Railway Fly-by", 2, .18f, 3, 62, 85, 100, 1, 100, 60, -2),
    preset("Forest Meander", 4, .15f, 4, 64, 15, 90),
    preset("Underwater Orbit", 1, .18f, 6, 67, 20, 95, 1, 100, 45, -1),
    preset("Slow Stereo Drift", 5, .14f, 1, 25, 0, 55, 0, 52, 110),
    fixedPreset("Close Left", -65, 15, 0),
    fixedPreset("Close Right", 65, 15, 0),
    fixedPreset("Distant Behind", 155, 85, 0, 2),
    fixedPreset("High Front", 15, 35, 50),
    curvePreset("Figure Eight", 0, .24f, 0, 100),
    curvePreset("Cave Pendulum", 1, .22f, 2, 100),
    curvePreset("Breathing Orbit", 2, .18f, 1, 100),
};
}
