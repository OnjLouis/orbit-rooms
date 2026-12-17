#include <AudioToolbox/AudioToolbox.h>
#include <dlfcn.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include "Model.h"

namespace
{
void check(bool passed, const char* what)
{
    if (! passed) throw std::runtime_error(what);
}

std::string stringValue(AudioUnit unit, AudioUnitParameterID id, const AudioUnitParameterValue* value)
{
    AudioUnitParameterStringFromValue text { id, value, nullptr };
    UInt32 length = sizeof(text);
    check(AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterStringFromValue,
        kAudioUnitScope_Global, 0, &text, &length) == noErr && text.outString != nullptr, "AU value string failed");
    char result[128] {};
    CFStringGetCString(text.outString, result, sizeof(result), kCFStringEncodingUTF8);
    CFRelease(text.outString);
    return result;
}

OSStatus input(void*, AudioUnitRenderActionFlags*, const AudioTimeStamp* timestamp, UInt32, UInt32 frames,
               AudioBufferList* data)
{
    for (UInt32 channel = 0; channel < data->mNumberBuffers; ++channel)
    {
        auto* wave = static_cast<float*>(data->mBuffers[channel].mData);
        if (wave == nullptr) return kAudio_ParamError;
        for (UInt32 i = 0; i < frames; ++i)
            wave[i] = .21f * std::sin(float((timestamp->mSampleTime + i) * (6.283185307179586 * 227 / 48000)));
    }
    return noErr;
}

void renderStereo(AudioUnit unit)
{
    const AudioStreamBasicDescription stereo {
        48000, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved,
        4, 1, 4, 2, 32, 0
    };
    check(AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0,
                               &stereo, sizeof(stereo)) == noErr, "AU stereo input");
    check(AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0,
                               &stereo, sizeof(stereo)) == noErr, "AU stereo output");
    const AURenderCallbackStruct callback { input, nullptr };
    check(AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0,
                               &callback, sizeof(callback)) == noErr, "AU input callback");
    check(AudioUnitInitialize(unit) == noErr, "AU initialize");
    constexpr UInt32 frames = 128;
    std::array<float, frames> left {}, right {};
    struct Buffers
    {
        UInt32 count;
        AudioBuffer channels[2];
    } data { 2, {{1, sizeof(left), left.data()}, {1, sizeof(right), right.data()}} };
    AudioTimeStamp timestamp {};
    timestamp.mFlags = kAudioTimeStampSampleTimeValid;
    double spread = 0;
    for (int block = 0; block < 620; ++block)
    {
        AudioUnitRenderActionFlags flags {};
        check(AudioUnitRender(unit, &flags, &timestamp, 0, frames,
                              reinterpret_cast<AudioBufferList*>(&data)) == noErr, "AU render");
        const auto* l = static_cast<const float*>(data.channels[0].mData);
        const auto* r = static_cast<const float*>(data.channels[1].mData);
        for (UInt32 i = 0; i < frames; ++i)
        {
            check(std::isfinite(l[i]) && std::isfinite(r[i]), "Invalid AU audio");
            spread += std::abs(l[i] - r[i]);
        }
        timestamp.mSampleTime += frames;
    }
    check(spread > 100, "AU motion is silent");
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        check(argc == 2, "Pass the native AU executable");
        auto* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) throw std::runtime_error(dlerror());
        auto factory = reinterpret_cast<AudioComponentFactoryFunction>(dlsym(library, "Orbit_RoomsAUFactory"));
        check(factory != nullptr, "Missing AU factory");
        AudioComponentDescription identity { kAudioUnitType_Effect, 'OrFb', 'OnjM', 0, 0 };
        const auto registration = AudioComponentRegister(&identity, CFSTR("Orbit Rooms native audio test"), 1, factory);
        AudioUnit unit {};
        check(registration != nullptr && AudioComponentInstanceNew(registration, &unit) == noErr, "AU instance");
        UInt32 bytes {};
        check(AudioUnitGetPropertyInfo(unit, kAudioUnitProperty_ParameterList,
            kAudioUnitScope_Global, 0, &bytes, nullptr) == noErr, "AU automation list");
        std::array<AudioUnitParameterID, orbit::controlCount> ids {};
        check(bytes == sizeof(ids) && AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterList,
            kAudioUnitScope_Global, 0, ids.data(), &bytes) == noErr, "Expected 16 AU controls");
        for (const auto id : ids)
        {
            AudioUnitParameterInfo info {};
            bytes = sizeof(info);
            check(AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, id,
                                       &info, &bytes) == noErr, "Missing AU parameter metadata");
            if (info.cfNameString != nullptr && (info.flags & kAudioUnitParameterFlag_CFNameRelease))
                CFRelease(info.cfNameString);
            check(AudioUnitSetParameter(unit, id, kAudioUnitScope_Global, 0, info.minValue, 0) == noErr, "AU parameter write");
            const auto lower = stringValue(unit, id, nullptr);
            check(AudioUnitSetParameter(unit, id, kAudioUnitScope_Global, 0, info.maxValue, 0) == noErr, "AU parameter write");
            float value {};
            check(AudioUnitGetParameter(unit, id, kAudioUnitScope_Global, 0, &value) == noErr &&
                  std::abs(value - info.maxValue) < .002f, "AU value did not follow write");
            const auto upper = stringValue(unit, id, nullptr);
            check(! lower.empty() && lower != upper && upper == stringValue(unit, id, &value), "Stale AU value text");
            check(AudioUnitSetParameter(unit, id, kAudioUnitScope_Global, 0, info.defaultValue, 0) == noErr, "AU default restore");
        }
        renderStereo(unit);
        AudioComponentInstanceDispose(unit);
        std::cout << "Native AU rendered stereo motion and all " << ids.size() << " controls reported changing text.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
