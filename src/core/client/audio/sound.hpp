#ifndef SOUND_HPP
#define SOUND_HPP

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace audio
{

/** All sounds are converted to this rate when they are loaded */
constexpr uint32_t kSampleRate = 48000;

/** Completely decoded sound */
struct Sound
{
    std::string name;
    std::vector<float> samples;  // interleaved
    uint32_t channels = 1;       // 1 or 2

    size_t frames() const
    {
        return samples.size() / channels;
    }
};

/** Shared with the audio thread, so the sound data must never change */
using SoundPtr = std::shared_ptr<const Sound>;

/** Loudness of all sounds at volume 1, see measureLoudness() */
constexpr float kTargetLoudness = -16.0f;

/**
 * Perceived loudness [dB] of the loudest 100 ms, weighted by frequency like
 * the ear does (K-weighting of ITU-R BS.1770). Silence: -infinity.
 */
float measureLoudness(const Sound& sound);

/**
 * Brings the sound to kTargetLoudness. The whole sound is multiplied with one
 * factor, so its character does not change.
 */
void normalizeLoudness(Sound& sound);

/**
 * Reads .wav, .flac, .mp3 and .ogg. Returns nullptr if that fails.
 * @param normalize  see normalizeLoudness()
 */
SoundPtr loadSound(const std::string& name,
                   const std::string& path,
                   bool normalize = true);

}  // namespace audio

#endif
