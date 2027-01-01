#include "audio-engine.hpp"
#include <logging.hpp>
#include <miniaudio.h>

namespace audio
{

namespace
{

void deviceCallback(ma_device* device, void* out, const void*, ma_uint32 frames)
{
    static_cast<Mixer*>(device->pUserData)
        ->render(static_cast<float*>(out), frames);
}

}  // namespace

Mixer::Config AudioEngine::loadMixerConfig(cfg::ConfigManager& config)
{
    Mixer::Config c;
    auto& s = c.spatial;
    c.maxVoices = CFG_UINT(config, 64.0f, "audio", "max-voices");
    s.hearingDistance = CFG_FLOAT(
        config, s.hearingDistance, "audio", "spatial", "hearing-distance");
    s.fullDistance =
        CFG_FLOAT(config, s.fullDistance, "audio", "spatial", "full-distance");
    s.falloff = CFG_FLOAT(config, s.falloff, "audio", "spatial", "falloff");
    s.heightFactor =
        CFG_FLOAT(config, s.heightFactor, "audio", "spatial", "height-factor");
    s.panStrength =
        CFG_FLOAT(config, s.panStrength, "audio", "spatial", "pan-strength");
    return c;
}

AudioEngine::AudioEngine(cfg::ConfigManager& config,
                         con::ItemLib<gobj::Sfx>& sfxLib)
    : sfxLib(sfxLib), mixerConfig(loadMixerConfig(config)), mixer(mixerConfig)
{
    pitchVariation =
        CFG_FLOAT(config, 0.06f, "audio", "variation", "pitch");
    volumeVariation =
        CFG_FLOAT(config, 0.2f, "audio", "variation", "volume");
    const auto readVolume = [&config](const char* name)
    { return CFG_FLOAT(config, 1.0f, "audio", "volume", name); };
    mixer.setMasterVolume(readVolume("general"));
    mixer.setBusVolume(Bus::Music, readVolume("music"));
    mixer.setBusVolume(Bus::Sfx, readVolume("sfx"));
    mixer.setBusVolume(Bus::Voice, readVolume("voice"));
    mixer.setBusVolume(Bus::Ui, readVolume("ui"));
    mixer.setBusVolume(Bus::Ambience, readVolume("ambience"));
}

AudioEngine::~AudioEngine()
{
    shutdown();
}

bool AudioEngine::init()
{
    if (device)
    {
        return true;
    }
    auto dev = std::make_unique<ma_device>();
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = kSampleRate;
    cfg.dataCallback = deviceCallback;
    cfg.pUserData = &mixer;
    ma_result res = ma_device_init(nullptr, &cfg, dev.get());
    if (res != MA_SUCCESS)
    {
        LG_E("No audio output device: {}", ma_result_description(res));
        return false;
    }
    res = ma_device_start(dev.get());
    if (res != MA_SUCCESS)
    {
        LG_E("Could not start audio output: {}", ma_result_description(res));
        ma_device_uninit(dev.get());
        return false;
    }
    device = std::move(dev);
    LG_I("Audio output: {} ({})",
         device->playback.name,
         ma_get_backend_name(device->pContext->backend));
    return true;
}

void AudioEngine::shutdown()
{
    if (device)
    {
        // Waits for the audio thread
        ma_device_uninit(device.get());
        device.reset();
    }
}

VoiceId AudioEngine::play(gobj::SfxHandle sfx, PlayParams params)
{
    auto* item = device ? sfxLib.getItem(sfx) : nullptr;
    if (!item || item->takes.empty())
    {
        return 0;
    }
    // Never the same take twice in a row
    const size_t n = item->takes.size();
    if (n > 1)
    {
        item->lastTake = (item->lastTake + 1 + rng() % (n - 1)) % n;
    }
    params.sound = item->takes[item->lastTake];
    return mixer.play(params);
}

PlayParams AudioEngine::varied(const gobj::SfxRef& sfx, const glm::dvec2& pos)
{
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    const float pitch = pitchVariation * sfx.variation * dist(rng);
    // Only quieter, so the configured volume is never exceeded
    const float quieter =
        volumeVariation * sfx.variation * 0.5f * (1.0f + dist(rng));
    return {.bus = Bus::Sfx,
            .volume = sfx.volume * std::max(0.0f, 1.0f - quieter),
            .pitch = 1.0f + pitch,
            .pos = pos};
}

VoiceId AudioEngine::playSfx(const gobj::SfxRef& sfx, const glm::dvec2& pos)
{
    return isAudible(pos) ? play(sfx.sfx, varied(sfx, pos)) : 0;
}

VoiceId AudioEngine::playSfxLoop(const gobj::SfxRef& sfx,
                                 const glm::dvec2& pos,
                                 float level)
{
    PlayParams params = varied(sfx, pos);
    params.level = level;
    params.loop = true;
    params.fadeInSec = 0.02f;
    params.start = std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
    return play(sfx.sfx, params);
}

void AudioEngine::setPosition(VoiceId voice, const glm::dvec2& pos)
{
    if (device && voice != 0)
    {
        mixer.setPosition(voice, pos);
    }
}

void AudioEngine::setLevel(VoiceId voice, float level)
{
    if (device && voice != 0)
    {
        mixer.setLevel(voice, level);
    }
}

VoiceId AudioEngine::playUi(gobj::SfxHandle sfx, float volume)
{
    return play(sfx, {.bus = Bus::Ui, .volume = volume});
}

VoiceId
AudioEngine::playAmbience(gobj::SfxHandle sfx, float volume, bool loop)
{
    return play(sfx, {.bus = Bus::Ambience, .volume = volume, .loop = loop});
}

VoiceId AudioEngine::playVoice(gobj::SfxHandle sfx, float volume)
{
    return play(sfx, {.bus = Bus::Voice, .volume = volume});
}

VoiceId AudioEngine::playMusic(const SoundPtr& sound, float fadeInSec)
{
    return device ? mixer.play({.sound = sound,
                                .bus = Bus::Music,
                                .fadeInSec = fadeInSec})
                  : 0;
}

void AudioEngine::stop(VoiceId voice, float fadeSec)
{
    if (device && voice != 0)
    {
        mixer.stop(voice, fadeSec);
    }
}

void AudioEngine::stopBus(Bus bus, float fadeSec)
{
    if (device)
    {
        mixer.stopBus(bus, fadeSec);
    }
}

bool AudioEngine::isAudible(const glm::dvec2& pos) const
{
    return device
           && calcDistance(listener, pos) < mixerConfig.spatial.hearingDistance;
}

float AudioEngine::getLoudness(const glm::dvec2& pos) const
{
    if (!device)
    {
        return 0.0f;
    }
    const StereoGain g = calcStereoGain(listener, pos, mixerConfig.spatial);
    return std::max(g.left, g.right);
}

void AudioEngine::setCamera(const glm::dvec2& pos, float halfViewWidth)
{
    if (device)
    {
        listener = {.pos = pos,
                    .height =
                        halfViewWidth * mixerConfig.spatial.heightFactor};
        mixer.setListener(listener);
    }
}

void AudioEngine::setMasterVolume(float volume)
{
    mixer.setMasterVolume(volume);
}

void AudioEngine::setBusVolume(Bus bus, float volume)
{
    mixer.setBusVolume(bus, volume);
}

}  // namespace audio
