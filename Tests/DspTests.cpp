#include "Engine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace
{
void check(bool ok, const char* reason)
{
    if (! ok) throw std::runtime_error(reason);
}

using Stereo = orbit::Engine::Stereo;

std::vector<Stereo> render(orbit::Values values, int rate, int samples, bool impulse)
{
    orbit::Engine engine;
    engine.prepare(rate);
    std::vector<Stereo> rendered;
    rendered.reserve(static_cast<std::size_t>(samples));
    for (int i = 0; i < samples; ++i)
    {
        if (i % 79 == 0) engine.set(values);
        const auto input = impulse ? (i == 0 ? .5f : 0.f) :
            .22f * std::sin(float(6.283185307179586 * 523 * i / rate));
        auto frame = engine.process(input, input);
        check(std::isfinite(frame.left) && std::isfinite(frame.right), "Invalid audio");
        check(std::abs(frame.left) < 2 && std::abs(frame.right) < 2, "Unexpected peak");
        rendered.push_back(frame);
    }
    return rendered;
}

double energy(const std::vector<Stereo>& frames, std::size_t first, std::size_t end, int channel)
{
    double sum = 0;
    for (auto i = first; i < end; ++i)
    {
        const auto& frame = frames[i];
        const auto x = channel == 0 ? frame.left : frame.right;
        sum += x * x;
    }
    return sum;
}

double difference(const std::vector<Stereo>& a, const std::vector<Stereo>& b)
{
    double sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        sum += std::abs(a[i].left - b[i].left) + std::abs(a[i].right - b[i].right);
    return sum;
}
} // namespace

int main()
{
    try
    {
        using namespace orbit;
        auto manual = defaults();
        manual[timing] = manualMode;
        manual[tempo] = 120;
        auto free = defaults();
        free[speed] = .5f;
        check(difference(render(manual, 48000, 96000, false), render(free, 48000, 96000, false)) < .01,
              "120 BPM over four beats should match 0.5 Hz");
        auto clocked = manual;
        clocked[timing] = hostMode;
        check(difference(render(manual, 44100, 44100, false), render(clocked, 44100, 44100, false)) < .01,
              "Missing clock should use manual BPM");
        Engine sync, reference;
        sync.prepare(48000);
        reference.prepare(48000);
        sync.set(clocked);
        manual[tempo] = 90;
        reference.set(manual);
        for (int i = 0; i < 96000; ++i)
        {
            if (i % 128 == 0)
                sync.setTransport(90, i * 1.5 / 48000);
            const auto a = sync.process(.2f, .2f);
            const auto b = reference.process(.2f, .2f);
            check(std::abs(a.left - b.left) < .001f, "Beat lock drift");
        }
        sync.setTransport(120, -3);
        reference.set(clocked);
        reference.setTransport(120, 1);
        for (int i = 0; i < 4800; ++i)
            check(std::abs(sync.process(.2f, .2f).left - reference.process(.2f, .2f).left) < .001f,
                  "Negative preroll or seek phase");
        Engine bypass;
        bypass.prepare(48000);
        auto patch = presets[13].values;
        patch[mix] = 0;
        bypass.set(patch);
        const auto dry = bypass.process(.125f, -.25f);
        // Set output gain back to unity before checking the exact dry path.
        bypass.reset();
        patch[output] = 0;
        bypass.set(patch);
        const auto unity = bypass.process(.125f, -.25f);
        check(unity.left == .125f && unity.right == -.25f && std::abs(dry.left) < unity.left, "Dry mix or output gain");

        const int sampleRate = 48000;
        const auto orbitOutput = render(presets[0].values, sampleRate, 3 * sampleRate, false);
        check(energy(orbitOutput, 8000, 48000, 1) > 1.4 * energy(orbitOutput, 8000, 48000, 0), "Motion never travels right");
        check(energy(orbitOutput, 97000, 125000, 0) > 1.4 * energy(orbitOutput, 97000, 125000, 1), "Motion never travels left");
        auto noPitch = presets[1].values;
        noPitch[doppler] = 0;
        check(difference(render(noPitch, sampleRate, sampleRate, false),
                         render(presets[1].values, sampleRate, sampleRate, false)) > 500, "Doppler is inaudible");
        patch = presets[8].values;
        const auto cave = render(patch, sampleRate, 2 * sampleRate, true);
        patch[room] = 0;
        const auto off = render(patch, sampleRate, 2 * sampleRate, true);
        check(energy(cave, 7500, 85000, 0) > .000001 && energy(off, 10, 85000, 0) == 0, "No isolated room tail");
        for (int rate : {44100, 96000, 192000})
        {
            patch = presets[12].values;
            patch[decay] = patch[roomSize] = 200;
            patch[tail] = patch[early] = 150;
            patch[roomMix] = 100;
            check(energy(render(patch, rate, rate, true), rate / 20, rate, 0) > .0000001, "Room at alternate sample rate");
        }
        for (const auto& sound : presets)
            check(energy(render(sound.values, sampleRate, sampleRate, false), 0, sampleRate, 0) > .01, sound.name);

        const auto closeLeft = render(presets[18].values, sampleRate, sampleRate, false);
        const auto closeRight = render(presets[19].values, sampleRate, sampleRate, false);
        check(energy(closeLeft, 8000, 48000, 0) > 4 * energy(closeLeft, 8000, 48000, 1), "Fixed left direction");
        check(energy(closeRight, 8000, 48000, 1) > 4 * energy(closeRight, 8000, 48000, 0), "Fixed right direction");
        patch = presets[18].values;
        patch[sourceDistance] = 100;
        const auto farLeft = render(patch, sampleRate, sampleRate, false);
        check(energy(farLeft, 8000, 48000, 0) < .72 * energy(closeLeft, 8000, 48000, 0), "Fixed distance");
        patch = presets[21].values;
        patch[elevation] = 0;
        check(difference(render(patch, sampleRate, sampleRate, false),
                         render(presets[21].values, sampleRate, sampleRate, false)) > 4, "Headphone elevation changes audio");
        patch = presets[22].values;
        const auto eight = render(patch, sampleRate, 2 * sampleRate, false);
        patch[extraCurve] = 1;
        const auto pendulum = render(patch, sampleRate, 2 * sampleRate, false);
        patch[extraCurve] = 2;
        const auto breathing = render(patch, sampleRate, 2 * sampleRate, false);
        check(difference(eight, pendulum) > 400 && difference(pendulum, breathing) > 400 &&
              difference(eight, breathing) > 400, "Three distinct additional curves");

        for (int curve = 0; curve < 3; ++curve)
        {
            Engine stopped;
            stopped.prepare(sampleRate);
            patch = presets[22 + curve].values;
            patch[room] = 0;
            stopped.set(patch);
            for (int i = 0; i < sampleRate; ++i)
                stopped.process(.18f, .18f);
            patch[motion] = 0;
            stopped.set(patch);
            for (int i = 0; i < sampleRate; ++i)
            {
                const auto frame = stopped.process(.18f, .18f);
                if (i >= sampleRate / 4)
                    check(std::abs(frame.left - frame.right) < .00002f, "Still leaves an extra curve moving");
            }
        }

        Engine desktop, portable;
        Engine::MoveStorage storage;
        desktop.prepare(44100);
        portable.prepareMove(storage);
        desktop.set(presets[24].values);
        portable.set(presets[24].values);
        for (int i = 0; i < 44100; ++i)
        {
            const auto l = float(i % 57) / 1000;
            const auto a = desktop.process(l, .06f);
            const auto b = portable.process(l, .06f);
            check(a.left == b.left && a.right == b.right, "Schwung buffer parity");
        }

        const auto begin = std::chrono::steady_clock::now();
        Engine bench;
        bench.prepare(sampleRate);
        bench.set(presets[14].values);
        float last = 0;
        for (int i = 0; i < 480000; ++i)
            last += bench.process(float(i & 1) * .08f, .01f).left;
        const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        check(std::isfinite(last), "Continuous audio is unstable");
        std::cout << "Passed motion, fixed positioning, Doppler, reverb, 25 presets and Move buffer parity. "
                  << "10 seconds DSP in " << elapsed << " seconds." << std::endl;
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << std::endl;
        return 1;
    }
}
