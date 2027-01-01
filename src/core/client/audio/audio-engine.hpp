#ifndef AUDIO_ENGINE_HPP
#define AUDIO_ENGINE_HPP

#include "mixer.hpp"
#include <config-manager.hpp>
#include <item-lib.hpp>
#include <lib-sfx.hpp>
#include <memory>
#include <random>

struct ma_device;

namespace audio
{

/**
 * Sound output of the client.
 *
 * Sounds are addressed by their handle in the sfx library of the mod manager
 * and may be started in any number, see Mixer. Without a working output device
 * all functions do nothing.
 */
class AudioEngine
{
  public:
    AudioEngine(cfg::ConfigManager& config, con::ItemLib<gobj::Sfx>& sfxLib);
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    /** Opens the default output device */
    bool init();
    void shutdown();

    /**
     * Mono sound in the world, see Listener for the coordinates of pos. Not
     * started outside of the hearing distance. Pitch and volume are slightly
     * different each time.
     */
    VoiceId playSfx(const gobj::SfxRef& sfx, const glm::dvec2& pos);
    /**
     * As playSfx, but repeated until it is stopped. Starts at a random
     * position, so parallel loops do not sound like a single one.
     * The end of the sound has to fit to its start, see
     * scripts/loop-crossfade.sh.
     */
    VoiceId playSfxLoop(const gobj::SfxRef& sfx,
                        const glm::dvec2& pos,
                        float level = 1.0f);
    /** Changes the loudness of a playing sound, relative to its volume */
    void setLevel(VoiceId voice, float level);
    /** Moves a sound of playSfx or playSfxLoop */
    void setPosition(VoiceId voice, const glm::dvec2& pos);
    /** Stereo sound without position */
    VoiceId playUi(gobj::SfxHandle sfx, float volume = 1.0f);
    /** Stereo sound without position, repeated until it is stopped */
    VoiceId
    playAmbience(gobj::SfxHandle sfx, float volume = 1.0f, bool loop = true);
    /** Stereo, e.g. radio messages */
    VoiceId playVoice(gobj::SfxHandle sfx, float volume = 1.0f);
    /** One time, see MusicPlayer */
    VoiceId playMusic(const SoundPtr& sound, float fadeInSec);
    /** Fades out, does nothing if the sound has already ended */
    void stop(VoiceId voice, float fadeSec = 0.05f);
    void stopBus(Bus bus, float fadeSec = 0.05f);

    /** True within the hearing distance around the camera */
    bool isAudible(const glm::dvec2& pos) const;
    /** Loudness of sounds at this position, 0: not audible */
    float getLoudness(const glm::dvec2& pos) const;
    /** Has to be called every frame. halfViewWidth: in world units */
    void setCamera(const glm::dvec2& pos, float halfViewWidth);
    /** False without an output device */
    bool isRunning() const
    {
        return device != nullptr;
    }
    void setMasterVolume(float volume);
    void setBusVolume(Bus bus, float volume);

  private:
    VoiceId play(gobj::SfxHandle sfx, PlayParams params);
    /** Random pitch and volume for a sound */
    PlayParams varied(const gobj::SfxRef& sfx, const glm::dvec2& pos);
    static Mixer::Config loadMixerConfig(cfg::ConfigManager& config);

    con::ItemLib<gobj::Sfx>& sfxLib;
    const Mixer::Config mixerConfig;
    Mixer mixer;
    Listener listener;  // same as in the mixer
    float pitchVariation;
    float volumeVariation;
    std::minstd_rand rng{std::random_device{}()};
    std::unique_ptr<ma_device> device;  // nullptr: no output
};

}  // namespace audio

#endif
