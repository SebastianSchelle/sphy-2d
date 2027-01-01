#include "mixer.hpp"
#include <algorithm>
#include <cmath>

namespace audio
{

namespace
{

// Gains change linearly within a block
constexpr size_t kBlockFrames = 256;
// More are only waiting if the output device has stopped
constexpr size_t kMaxCommands = 4096;

/** Many loud sounds must not exceed [-1, 1]. Quiet samples are unchanged. */
inline float softClip(float x)
{
    constexpr float thr = 0.7f;
    const float a = std::fabs(x);
    if (a <= thr)
    {
        return x;
    }
    return std::copysign(
        thr + (1.0f - thr) * std::tanh((a - thr) / (1.0f - thr)), x);
}

}  // namespace

Mixer::Mixer(const Config& config) : config(config)
{
    busVolume.fill(1.0f);
    voices.reserve(config.maxVoices);
}

void Mixer::push(Command&& cmd)
{
    if (commands.size_approx() < kMaxCommands)
    {
        commands.enqueue(std::move(cmd));
    }
}

VoiceId Mixer::play(const PlayParams& params)
{
    if (!params.sound || params.sound->samples.empty())
    {
        return 0;
    }
    const VoiceId id = nextId.fetch_add(1);
    push(CmdPlay{id, params});
    return id;
}

void Mixer::stop(VoiceId voice, float fadeSec)
{
    push(CmdStop{voice, fadeSec});
}

void Mixer::setPosition(VoiceId voice, const glm::dvec2& pos)
{
    push(CmdPosition{voice, pos});
}

void Mixer::setLevel(VoiceId voice, float level)
{
    push(CmdLevel{voice, std::max(0.0f, level)});
}

void Mixer::stopBus(Bus bus, float fadeSec)
{
    push(CmdStopBus{bus, fadeSec});
}

void Mixer::setListener(const Listener& listener)
{
    push(Listener(listener));
}

void Mixer::setMasterVolume(float volume)
{
    push(CmdMasterVolume{std::max(0.0f, volume)});
}

void Mixer::setBusVolume(Bus bus, float volume)
{
    push(CmdBusVolume{bus, std::max(0.0f, volume)});
}

void Mixer::processCommands()
{
    Command cmd;
    while (commands.try_dequeue(cmd))
    {
        if (auto* play = std::get_if<CmdPlay>(&cmd))
        {
            startVoice(std::move(*play));
        }
        else if (const auto* stop = std::get_if<CmdStop>(&cmd))
        {
            for (auto& voice : voices)
            {
                if (voice.id == stop->id)
                {
                    stopVoice(voice, stop->fadeSec);
                }
            }
        }
        else if (const auto* move = std::get_if<CmdPosition>(&cmd))
        {
            for (auto& voice : voices)
            {
                if (voice.id == move->id && voice.params.pos)
                {
                    voice.params.pos = move->pos;
                }
            }
        }
        else if (const auto* change = std::get_if<CmdLevel>(&cmd))
        {
            for (auto& voice : voices)
            {
                if (voice.id == change->id)
                {
                    voice.params.level = change->level;
                }
            }
        }
        else if (const auto* stop = std::get_if<CmdStopBus>(&cmd))
        {
            for (auto& voice : voices)
            {
                if (voice.params.bus == stop->bus)
                {
                    stopVoice(voice, stop->fadeSec);
                }
            }
        }
        else if (const auto* lis = std::get_if<Listener>(&cmd))
        {
            listener = *lis;
        }
        else if (const auto* vol = std::get_if<CmdMasterVolume>(&cmd))
        {
            masterVolume = vol->volume;
        }
        else if (const auto* vol = std::get_if<CmdBusVolume>(&cmd))
        {
            busVolume[static_cast<size_t>(vol->bus)] = vol->volume;
        }
    }
}

void Mixer::startVoice(CmdPlay&& cmd)
{
    Voice voice{.id = cmd.id, .params = std::move(cmd.params)};
    voice.params.pitch = std::clamp(voice.params.pitch, 0.1f, 10.0f);
    voice.frame = std::clamp(voice.params.start, 0.0f, 0.999f)
                  * (double)voice.params.sound->frames();
    if (voice.params.fadeInSec > 0.0f)
    {
        voice.fade = 0.0f;
        voice.fadePerFrame =
            1.0f / (voice.params.fadeInSec * (float)kSampleRate);
    }
    if (voices.size() < config.maxVoices)
    {
        voices.push_back(std::move(voice));
        return;
    }
    // Replace the quietest sfx. The other groups are never interrupted.
    auto loudness = [this](const Voice& v)
    {
        const StereoGain g = calcGain(v);
        // Sounds which are fading in are as important as playing ones
        const float fade = v.fadePerFrame > 0.0f ? 1.0f : v.fade;
        return std::max(g.left, g.right) * fade;
    };
    Voice* quietest = nullptr;
    float minLoudness = 0.0f;
    for (auto& v : voices)
    {
        if (v.params.bus != Bus::Sfx)
        {
            continue;
        }
        const float l = loudness(v);
        if (!quietest || l < minLoudness)
        {
            quietest = &v;
            minLoudness = l;
        }
    }
    if (quietest
        && (voice.params.bus != Bus::Sfx || loudness(voice) > minLoudness))
    {
        *quietest = std::move(voice);
    }
}

void Mixer::stopVoice(Voice& voice, float fadeSec)
{
    const float frames = std::max(1.0f, fadeSec * (float)kSampleRate);
    voice.fadePerFrame = std::min(voice.fadePerFrame, -1.0f / frames);
}

StereoGain Mixer::calcGain(const Voice& voice) const
{
    const auto& p = voice.params;
    const float vol =
        p.volume * p.level * masterVolume * busVolume[static_cast<size_t>(p.bus)];
    if (!p.pos)
    {
        return {vol, vol};
    }
    const StereoGain g = calcStereoGain(listener, *p.pos, config.spatial);
    return {vol * g.left, vol * g.right};
}

bool Mixer::renderVoice(Voice& voice, float* out, size_t frames)
{
    const StereoGain target = calcGain(voice);
    if (!voice.started)
    {
        voice.started = true;
        voice.gain = target;
    }
    const StereoGain start = voice.gain;
    const float stepL = (target.left - start.left) / (float)frames;
    const float stepR = (target.right - start.right) / (float)frames;
    voice.gain = target;

    const Sound& sound = *voice.params.sound;
    const size_t len = sound.frames();
    const bool stereo = sound.channels == 2;
    const float* samples = sound.samples.data();
    for (size_t i = 0; i < frames; ++i)
    {
        if (voice.frame >= (double)len)
        {
            if (!voice.params.loop)
            {
                return false;
            }
            voice.frame = std::fmod(voice.frame, (double)len);
        }
        if (voice.fadePerFrame != 0.0f)
        {
            voice.fade += voice.fadePerFrame;
            if (voice.fade <= 0.0f)
            {
                return false;
            }
            if (voice.fade >= 1.0f)
            {
                voice.fade = 1.0f;
                voice.fadePerFrame = 0.0f;
            }
        }
        // Linear interpolation, a loop continues with its first sample
        const size_t f0 = (size_t)voice.frame;
        const size_t f1 =
            f0 + 1 < len ? f0 + 1 : (voice.params.loop ? 0 : f0);
        const float alpha = (float)(voice.frame - (double)f0);
        auto sample = [&](size_t channel)
        {
            const float a = samples[f0 * sound.channels + channel];
            const float b = samples[f1 * sound.channels + channel];
            return a + alpha * (b - a);
        };
        float l = sample(0);
        float r = stereo ? sample(1) : l;
        if (stereo && voice.params.pos)
        {
            // Positional sounds have to be mono
            l = r = 0.5f * (l + r);
        }
        out[2 * i] += l * voice.fade * (start.left + stepL * (float)i);
        out[2 * i + 1] += r * voice.fade * (start.right + stepR * (float)i);
        voice.frame += voice.params.pitch;
    }
    return voice.params.loop || voice.frame < (double)len;
}

void Mixer::renderBlock(float* out, size_t frames)
{
    for (size_t i = 0; i < voices.size();)
    {
        if (renderVoice(voices[i], out, frames))
        {
            ++i;
            continue;
        }
        if (i + 1 < voices.size())
        {
            voices[i] = std::move(voices.back());
        }
        voices.pop_back();
    }
    for (size_t i = 0; i < 2 * frames; ++i)
    {
        out[i] = softClip(out[i]);
    }
}

void Mixer::render(float* out, size_t frames)
{
    processCommands();
    std::fill(out, out + 2 * frames, 0.0f);
    while (frames > 0)
    {
        const size_t n = std::min(frames, kBlockFrames);
        renderBlock(out, n);
        out += 2 * n;
        frames -= n;
    }
    voiceCount.store(voices.size(), std::memory_order_relaxed);
}

}  // namespace audio
