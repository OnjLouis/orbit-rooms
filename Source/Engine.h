#pragma once

#include "Model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#ifndef ORBIT_ROOMS_MOVE
#include <vector>
#endif

namespace orbit
{
struct Space
{
    float decaySeconds, earlyMs, lateMs, earlyMb, lateMb, roomMb, trebleMb, trebleDecay;
    float density, diffusion;
};

inline constexpr std::array spaces {
    Space {.50f, 3, 4, -1376, -1104, -1000, -6000, .10f, 1, 1}, // Also used as the silent Off target.
    Space {.50f, 3, 4, -1376, -1104, -1000, -6000, .10f, 1, 1}, // Living room.
    Space {2.91f, 15, 22, -602, -302, -1000, 0, 1.30f, 1, 1}, // Cave.
    Space {3.92f, 20, 29, -1230, -2, -1000, -500, .70f, 1, 1}, // Railway Station uses the concert hall data.
    Space {1.49f, 50, 10, -2560, -613, -1000, -3300, .54f, 1, .79f}, // Forest.
    Space {2.81f, 14, 21, 429, 648, -1000, -1000, .14f, .60f, .80f}, // Duct uses the sewerpipe data.
    Space {1.49f, 7, 11, -449, 1700, -1000, -4000, .10f, 1, 1}, // Underwater.
};

class Delay
{
public:
#ifndef ORBIT_ROOMS_MOVE
    void prepare(double rate, double seconds)
    {
        auto size = std::size_t { 8 };
        while (size < rate * seconds + 4)
            size *= 2;
        owned.resize(size);
        prepare(owned.data(), size);
    }
#endif

    void prepare(float* buffer, std::size_t size) noexcept
    {
        data = buffer;
        mask = size - 1;
        reset();
    }

    void reset() noexcept
    {
        cursor = filled = 0;
    }

    void push(float value) noexcept
    {
        cursor = (cursor + 1) & mask;
        data[cursor] = value;
        filled += filled <= mask ? 1 : 0;
    }

    float tap(float samples) const noexcept
    {
        auto advance = static_cast<std::size_t>(samples);
        const auto fraction = samples - static_cast<float>(advance);
        const auto a = advance < filled ? data[(cursor - advance) & mask] : 0;
        const auto b = advance + 1 < filled ? data[(cursor - advance - 1) & mask] : 0;
        return a + fraction * (b - a);
    }

private:
#ifndef ORBIT_ROOMS_MOVE
    std::vector<float> owned;
#endif
    float* data = nullptr;
    std::size_t cursor = 0, mask = 0, filled = 0;
};

class Engine
{
public:
    struct Stereo { float left, right; };

#ifndef ORBIT_ROOMS_MOVE
    void prepare(double sampleRate)
    {
        setRate(sampleRate);
        movement.prepare(rate, .04);
        reflections.prepare(rate, .25);
        for (auto& line : diffusion)
            line.prepare(rate, .12);
        reset();
    }
#endif

    // Fixed storage for a 44.1 kHz Schwung instance. No delay buffer is cleared
    // at slot creation. Each line returns silence until a position is written.
    struct MoveStorage
    {
        std::array<float, 2048> motionLine;
        std::array<float, 16384> roomLine;
        std::array<std::array<float, 4096>, 4> feedbackLines;
    };

    void prepareMove(MoveStorage& storage) noexcept
    {
        setRate(44100);
        movement.prepare(storage.motionLine.data(), storage.motionLine.size());
        reflections.prepare(storage.roomLine.data(), storage.roomLine.size());
        for (std::size_t i = 0; i < diffusion.size(); ++i)
            diffusion[i].prepare(storage.feedbackLines[i].data(), storage.feedbackLines[i].size());
        reset();
    }

    void reset() noexcept
    {
        movement.reset();
        reflections.reset();
        for (auto& line : diffusion)
            line.reset();
        shadows = {};
        low = {};
        beatRate = 0;
        phase = 0;
        leg = 0;
        updates = 0;
        hasTargets = false;
    }

    void set(const Values& values) noexcept
    {
        const auto previous = targets;
        for (std::size_t i = 0; i < values.size(); ++i)
        {
            const auto& definition = parameters[i];
            const auto value = std::isfinite(values[i]) ? values[i] : definition.initial;
            targets[i] = std::clamp(value, definition.minimum, definition.maximum);
        }
        if (! hasTargets)
            controls = targets;
        if (! hasTargets || previous != targets)
            configureRoom(! hasTargets);
        hasTargets = true;
        beatRate = targets[timing] < .5f ? 0 : targets[tempo] / (60 * beatsPerCycle());
    }

    // Call once after set() at the beginning of a block. Without a play position
    // keep the phase running, so live input also moves with transport stopped.
    void setTransport(double bpm, double quarterNotes) noexcept
    {
        if (std::lround(targets[timing]) != hostMode)
            return;
        const double length = beatsPerCycle();
        if (std::isfinite(bpm) && bpm > 0 && bpm <= 1000)
            beatRate = bpm / (60 * length);
        if (std::isfinite(quarterNotes) && std::abs(quarterNotes) < 1.0e12)
        {
            const auto position = quarterNotes / length;
            const auto whole = std::floor(position);
            phase = position - whole;
            leg = static_cast<std::uint32_t>(static_cast<std::int64_t>(whole));
        }
    }

    Stereo process(float left, float right) noexcept
    {
        for (std::size_t i = 0; i < controls.size(); ++i)
            approach(controls[i], targets[i], smooth);

        if (updates == 0)
            updateMotion();
        updates = (updates + 1) % motionInterval;
        phase += (beatRate > 0 ? beatRate : controls[speed]) / rate;
        if (phase >= 1)
        {
            phase -= 1;
            ++leg;
        }

        approach(pan, targetPan, smooth);
        approach(proximity, targetProximity, smooth);
        approach(pitchDelay, targetPitchDelay, smooth);
        approach(rear, targetRear, smooth);
        approach(height, targetHeight, smooth);
        approach(roomAmount, roomGain, smooth);
        approach(outputLinear, outputTarget, smooth);

        const auto mid = .5f * (left + right);
        const auto side = .5f * (left - right);
        movement.push(mid);
        const float headphones = controls[listening];
        const float interaural = .00062f * static_cast<float>(rate) * headphones;
        const float leftTap = movement.tap(pitchDelay + std::max(0.0f, pan) * interaural);
        const float rightTap = movement.tap(pitchDelay + std::max(0.0f, -pan) * interaural);
        approach(shadows.left, leftTap, shadowStep);
        approach(shadows.right, rightTap, shadowStep);
        const auto farLeft = headphones * std::max(pan, 0.0f);
        const auto farRight = headphones * std::max(-pan, 0.0f);
        const auto air = proximity * controls[distance] * .01f;
        const auto directionTone = headphones * (.18f * rear - .12f * height);
        const auto l = mixBetween(leftTap, shadows.left, .78f * farLeft + .20f * air + directionTone);
        const auto r = mixBetween(rightTap, shadows.right, .78f * farRight + .20f * air + directionTone);
        const auto motionGain = 1 - .34f * air;
        const auto widthGain = controls[width] * .01f * (1 - .42f * std::abs(pan));
        const auto movedLeft = motionGain * (l * std::sqrt(1 - pan) + side * widthGain);
        const auto movedRight = motionGain * (r * std::sqrt(1 + pan) - side * widthGain);
        const auto wet = diffuse(mid, side);
        const auto blend = controls[mix] * .01f;
        return { outputLinear * mixBetween(left, movedLeft + roomAmount * wet.left, blend),
                 outputLinear * mixBetween(right, movedRight + roomAmount * wet.right, blend) };
    }

private:
    static constexpr double twoPi = 6.283185307179586;
    static constexpr int motionInterval = 16;

    void setRate(double sampleRate) noexcept
    {
        rate = std::clamp(sampleRate, 8000.0, 384000.0);
        smooth = static_cast<float>(1 - std::exp(-1 / (rate * .015)));
        shadowStep = static_cast<float>(1 - std::exp(-twoPi * 1750 / rate));
        reverbFilterStep = static_cast<float>(1 - std::exp(-twoPi * 2950 / rate));
    }

    static void approach(float& state, float target, float step) noexcept
    {
        state += (target - state) * step;
    }

    static float mixBetween(float a, float b, float amount) noexcept
    {
        return a + (b - a) * amount;
    }

    static float positionFor(std::uint32_t segment) noexcept
    {
        // Integer hashing gives repeatable preset recalls without mutable RNG state.
        auto value = segment + 0x9e3779b9u;
        value = (value ^ (value >> 16)) * 0x7feb352du;
        value = (value ^ (value >> 15)) * 0x846ca68bu;
        return static_cast<float>((value ^ (value >> 16)) >> 8) / 8388607.5f - 1;
    }

    void updateMotion() noexcept
    {
        const auto angle = static_cast<float>(twoPi * phase);
        const auto amount = controls[depth] * .0094f;
        const auto wetDistance = controls[doppler] * .01f;
        const auto placementMode = static_cast<int>(std::lround(targets[placement]));
        const auto motionPath = static_cast<int>(std::lround(targets[motion]));
        float x = 0;
        float away = 0;
        targetRear = targetHeight = 0;
        if (placementMode == fixedPlacement)
        {
            const auto direction = controls[azimuth] * static_cast<float>(twoPi / 360);
            const auto vertical = controls[elevation] * static_cast<float>(twoPi / 360);
            targetPan = .94f * std::sin(direction) * std::cos(vertical);
            targetProximity = controls[sourceDistance] * .01f;
            targetRear = std::max(0.0f, -std::cos(direction));
            targetHeight = std::sin(vertical);
            targetPitchDelay = 0;
            return;
        }
        if (motionPath == stillMotion)
        {
            targetPan = targetProximity = targetPitchDelay = 0;
            return;
        }
        if (placementMode == extraCurvePlacement)
        {
            switch (static_cast<int>(std::lround(targets[extraCurve])))
            {
                case 0:
                    x = .9f * std::sin(2 * angle);
                    away = .5f - .48f * std::cos(angle);
                    break;
                case 1:
                    x = std::sin(angle);
                    away = .12f + .72f * x * x;
                    break;
                case 2:
                {
                    const auto breath = .67f + .30f * std::cos(.5f * angle + (leg % 2) * 3.14159265f);
                    x = breath * std::sin(angle);
                    away = .5f - .5f * breath * std::cos(angle);
                    break;
                }
                default: break;
            }
            targetPan = x * amount;
            targetProximity = away * amount;
            targetPitchDelay = targetProximity * wetDistance * static_cast<float>(.019 * rate);
            return;
        }
        switch (motionPath)
        {
            case 1: x = std::sin(angle); away = .5f - .5f * std::cos(angle); break;
            case 2:
                x = .72f * std::sin(angle) - .27f * std::sin(2 * angle);
                away = .5f + .5f * std::cos(angle);
                break;
            case 3:
                x = .88f * (1 - 4 * std::abs(static_cast<float>(phase) - .5f));
                away = .5f + .5f * std::cos(2 * angle);
                break;
            case 4:
                x = .65f * std::sin(angle * .5f + (leg % 2) * 3.14159265f) + .28f * std::sin(2 * angle);
                away = .45f + .22f * std::cos(angle);
                break;
            case 5:
            {
                const auto t = static_cast<float>(phase);
                const auto glide = t * t * (3 - 2 * t);
                x = mixBetween(positionFor(leg), positionFor(leg + 1), glide);
                away = .5f + .35f * mixBetween(positionFor(leg + 129u), positionFor(leg + 130u), glide);
                break;
            }
            default: break;
        }
        targetPan = x * amount;
        targetProximity = away * amount;
        targetPitchDelay = targetProximity * wetDistance * static_cast<float>(.019 * rate);
    }

    void configureRoom(bool immediate) noexcept
    {
        const auto choice = static_cast<std::size_t>(std::lround(targets[room]));
        const auto& space = spaces[choice];
        const auto scale = targets[roomSize] * .01f;
        const auto decayTime = space.decaySeconds * targets[decay] * .01f;
        const auto absorb = targets[damping] * .01f;
        const auto sampleRate = static_cast<float>(rate);
        const auto fixedDelays = std::array { .0297f, .0371f, .0411f, .0437f };
        for (std::size_t i = 0; i < fixedDelays.size(); ++i)
        {
            const auto seconds = fixedDelays[i] * scale * (.72f + .28f * space.density);
            const auto samples = seconds * sampleRate;
            const auto bass = std::pow(.001f, seconds / decayTime);
            const auto treble = std::pow(.001f, seconds / (decayTime * std::max(.06f, space.trebleDecay * (1 - .68f * absorb))));
            if (immediate)
            {
                lineTime[i] = samples;
                feedback[i] = bass;
                trebleFeedback[i] = treble;
            }
            lineTarget[i] = samples;
            bassTarget[i] = bass;
            trebleTarget[i] = treble;
        }
        const auto level = [](float millibels) { return std::pow(10.0f, millibels / 2000); };
        firstTarget = sampleRate * scale * space.earlyMs * .001f;
        lateTarget = sampleRate * scale * space.lateMs * .001f;
        earlyTarget = .33f * level(space.roomMb + space.earlyMb) * targets[early] * .01f;
        tailTarget = .43f * std::sqrt(level(space.roomMb + space.lateMb)) * targets[tail] * .01f;
        toneTarget = std::clamp(std::sqrt(level(space.trebleMb)) * (1 - .65f * absorb), .07f, 1.0f);
        diffusionTarget = space.diffusion;
        outputTarget = level(targets[output] * 100);
        roomGain = choice == 0 ? 0 : targets[roomMix] * .01f;
        if (immediate)
        {
            firstTap = firstTarget;
            lateTap = lateTarget;
            earlyGain = earlyTarget;
            tailGain = tailTarget;
            wetTone = toneTarget;
            spread = diffusionTarget;
            roomAmount = roomGain;
            outputLinear = outputTarget;
            pan = proximity = pitchDelay = rear = height = 0;
            reflectionsLow = 0;
        }
    }

    Stereo diffuse(float mid, float side) noexcept
    {
        approach(firstTap, firstTarget, smooth);
        approach(lateTap, lateTarget, smooth);
        approach(earlyGain, earlyTarget, smooth);
        approach(tailGain, tailTarget, smooth);
        approach(wetTone, toneTarget, smooth);
        approach(spread, diffusionTarget, smooth);
        approach(reflectionsLow, mid, reverbFilterStep);
        reflections.push(mixBetween(reflectionsLow, mid, wetTone));

        const auto earlyLeft = reflections.tap(firstTap) + .39f * reflections.tap(firstTap * 1.63f);
        const auto earlyRight = .62f * reflections.tap(firstTap * 1.19f) + .53f * reflections.tap(firstTap * 2.11f);
        const auto pre = reflections.tap(lateTap);
        std::array<float, 4> delayed {}, damped {};
        for (std::size_t i = 0; i < delayed.size(); ++i)
        {
            approach(lineTime[i], lineTarget[i], smooth);
            approach(feedback[i], bassTarget[i], smooth);
            approach(trebleFeedback[i], trebleTarget[i], smooth);
            delayed[i] = diffusion[i].tap(lineTime[i]);
            approach(low[i], delayed[i], reverbFilterStep);
            damped[i] = feedback[i] * low[i] + trebleFeedback[i] * (delayed[i] - low[i]);
        }
        // Normalized Hadamard feedback keeps the gain bounded while spreading the echoes.
        const auto sumA = damped[0] + damped[1], diffA = damped[0] - damped[1];
        const auto sumB = damped[2] + damped[3], diffB = damped[2] - damped[3];
        const auto injection = .32f * pre;
        const auto decorrelation = .16f * side * spread;
        diffusion[0].push(injection + decorrelation + .5f * (sumA + sumB));
        diffusion[1].push(injection - decorrelation + .5f * (diffA + diffB));
        diffusion[2].push(-injection + decorrelation + .5f * (sumA - sumB));
        diffusion[3].push(injection + decorrelation + .5f * (diffA - diffB));
        return {earlyGain * earlyLeft + tailGain * .5f * (delayed[0] + delayed[1] - delayed[2] + delayed[3]),
                earlyGain * earlyRight + tailGain * .5f * (delayed[0] - delayed[1] - delayed[2] - delayed[3])};
    }

    Delay movement, reflections;
    std::array<Delay, 4> diffusion;
    Values targets = defaults(), controls = defaults();
    Stereo shadows {};
    std::array<float, 4> low {}, lineTime {}, feedback {}, trebleFeedback {};
    std::array<float, 4> lineTarget {}, bassTarget {}, trebleTarget {};
    double beatsPerCycle() const noexcept
    {
        return cycleBeats[static_cast<std::size_t>(std::lround(targets[cycle]))];
    }

    double rate = 48000, phase = 0, beatRate = 0;
    std::uint32_t leg = 0;
    float smooth = 0, shadowStep = 0, reverbFilterStep = 0;
    float pan = 0, proximity = 0, pitchDelay = 0;
    float targetPan = 0, targetProximity = 0, targetPitchDelay = 0;
    float rear = 0, height = 0, targetRear = 0, targetHeight = 0;
    float roomAmount = 0, roomGain = 0, outputLinear = 1, outputTarget = 1;
    float firstTap = 0, lateTap = 0, earlyGain = 0, tailGain = 0, wetTone = 1, spread = 1;
    float firstTarget = 0, lateTarget = 0, earlyTarget = 0, tailTarget = 0, toneTarget = 1, diffusionTarget = 1;
    float reflectionsLow = 0;
    int updates = 0;
    bool hasTargets = false;
};
}
