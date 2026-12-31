#include "sound.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <miniaudio.h>

namespace audio
{

namespace
{

struct Biquad
{
    double b0, b1, b2, a1, a2;
    double z1 = 0.0;
    double z2 = 0.0;

    double process(double in)
    {
        const double out = b0 * in + z1;
        z1 = b1 * in - a1 * out + z2;
        z2 = b2 * in - a2 * out;
        return out;
    }
};

}  // namespace

float measureLoudness(const Sound& sound)
{
    // The coefficients of the standard are given for this rate
    static_assert(kSampleRate == 48000);
    constexpr size_t window = kSampleRate / 10;
    const size_t frames = sound.frames();
    std::vector<double> power(frames, 0.0);
    for (uint32_t c = 0; c < sound.channels; ++c)
    {
        Biquad shelf{1.53512485958697,
                     -2.69169618940638,
                     1.19839281085285,
                     -1.69065929318241,
                     0.73248077421585};
        Biquad highPass{1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621};
        for (size_t i = 0; i < frames; ++i)
        {
            const double v = highPass.process(
                shelf.process(sound.samples[i * sound.channels + c]));
            power[i] += v * v / sound.channels;
        }
    }
    double sum = 0.0;
    double loudest = 0.0;
    for (size_t i = 0; i < frames; ++i)
    {
        sum += power[i] - (i >= window ? power[i - window] : 0.0);
        loudest = std::max(loudest, sum);
    }
    return loudest > 0.0
               ? static_cast<float>(10.0 * std::log10(loudest / window))
               : -std::numeric_limits<float>::infinity();
}

void normalizeLoudness(Sound& sound)
{
    // Do not turn the noise of an almost silent file into a loud sound
    constexpr float maxGain = 24.0f;
    const float loudness = measureLoudness(sound);
    if (!std::isfinite(loudness))
    {
        return;
    }
    const float gain = std::min(kTargetLoudness - loudness, maxGain);
    const float factor = std::pow(10.0f, gain / 20.0f);
    for (float& s : sound.samples)
    {
        s *= factor;
    }
}

SoundPtr loadSound(const std::string& name,
                   const std::string& path,
                   bool normalize)
{
    ma_decoder decoder;
    // 0 channels: as in the file
    ma_decoder_config cfg =
        ma_decoder_config_init(ma_format_f32, 0, kSampleRate);
    if (ma_decoder_init_file(path.c_str(), &cfg, &decoder) != MA_SUCCESS)
    {
        return nullptr;
    }
    if (decoder.outputChannels > 2)
    {
        ma_decoder_uninit(&decoder);
        cfg.channels = 2;
        if (ma_decoder_init_file(path.c_str(), &cfg, &decoder) != MA_SUCCESS)
        {
            return nullptr;
        }
    }

    auto sound = std::make_shared<Sound>();
    sound->name = name;
    sound->channels = decoder.outputChannels;
    // The length is not known for all formats, so read until the end
    constexpr size_t chunkFrames = 16384;
    ma_uint64 read = 0;
    do
    {
        const size_t old = sound->samples.size();
        sound->samples.resize(old + chunkFrames * sound->channels);
        read = 0;
        ma_decoder_read_pcm_frames(
            &decoder, sound->samples.data() + old, chunkFrames, &read);
        sound->samples.resize(old + read * sound->channels);
    } while (read == chunkFrames);
    sound->samples.shrink_to_fit();
    ma_decoder_uninit(&decoder);
    if (sound->samples.empty())
    {
        return nullptr;
    }
    if (normalize)
    {
        normalizeLoudness(*sound);
    }
    return sound;
}

}  // namespace audio
