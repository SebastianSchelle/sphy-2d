#ifndef LIB_SFX_HPP
#define LIB_SFX_HPP

#include <item-lib.hpp>
#include <yaml-cpp/yaml.h>
#ifdef CLIENT
#include <sound.hpp>
#endif

namespace gobj
{

/**
 * Sound from assets/sfx of a mod, the name is the file name without extension.
 * Files with a number (hit.1.wav, hit.2.wav, ...) are takes of the same sound
 * (hit), a random one is played each time. The server only knows the names, so the handles are valid on
 * both sides.
 */
struct Sfx
{
#ifdef CLIENT
    std::vector<audio::SoundPtr> takes;
    size_t lastTake = 0;
#endif
};
using SfxHandle = typename con::ItemLib<Sfx>::Handle;

/** Usage of a sound by a game object */
struct SfxRef
{
    SfxHandle sfx = SfxHandle::Invalid();
    float volume = 1.0f;
    // Strength of the random pitch and volume changes, 0: always the same
    float variation = 1.0f;

    /**
     * Either only the name of the sound or a map:
     *
     *   sfx-fire: laser1
     *   sfx-fire: {name: laser1, volume: 0.5, variation: 1.0}
     *
     * Sounds are optional, so a missing key is no error.
     */
    static SfxRef fromYaml(const YAML::Node& node,
                           const char* key,
                           const con::ItemLib<Sfx>& sfxLib);
};

}  // namespace gobj

#endif
