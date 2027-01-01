#ifndef MIXER_HPP
#define MIXER_HPP

#include "sound.hpp"
#include "spatial.hpp"
#include <array>
#include <atomic>
#include <concurrentqueue.h>
#include <optional>
#include <variant>
#include <vector>

namespace audio
{

/** Group of sounds with a common volume */
enum class Bus : uint8_t
{
    Sfx,
    Ui,
    Ambience,
    Music,
    Voice,
    NumBuses
};
constexpr size_t kNumBuses = static_cast<size_t>(Bus::NumBuses);

/** 0 is never used for a voice */
using VoiceId = uint64_t;

struct PlayParams
{
    SoundPtr sound;
    Bus bus = Bus::Sfx;
    float volume = 1.0f;
    float level = 1.0f;  // factor for the volume, see setLevel()
    bool loop = false;
    float fadeInSec = 0.0f;
    float pitch = 1.0f;  // playback speed, 2: one octave higher
    float start = 0.0f;  // relative start position in the sound, [0, 1)
    // World position, see Listener. Played unchanged in stereo if not set.
    std::optional<glm::dvec2> pos;
};

/**
 * Mixes all playing sounds to interleaved stereo. Knows nothing about the
 * output device.
 *
 * render() runs in the audio thread, all other functions may be called from
 * any thread. They never block, changes are applied with the next render().
 */
class Mixer
{
  public:
    struct Config
    {
        size_t maxVoices = 64;
        SpatialConfig spatial;
    };

    Mixer(const Config& config);

    VoiceId play(const PlayParams& params);
    /** Does nothing if the voice has already ended */
    void stop(VoiceId voice, float fadeSec = 0.05f);
    /** Moves a playing positional sound */
    void setPosition(VoiceId voice, const glm::dvec2& pos);
    /** Changes the loudness of a playing sound, relative to its volume */
    void setLevel(VoiceId voice, float level);
    void stopBus(Bus bus, float fadeSec = 0.05f);
    void setListener(const Listener& listener);
    void setMasterVolume(float volume);
    void setBusVolume(Bus bus, float volume);

    /** Overwrites out with frames * 2 samples in the range [-1, 1] */
    void render(float* out, size_t frames);

    /** Playing voices after the last render() */
    size_t getVoiceCount() const
    {
        return voiceCount.load(std::memory_order_relaxed);
    }

  private:
    struct Voice
    {
        VoiceId id;
        PlayParams params;
        double frame = 0.0;  // next position in the sound
        StereoGain gain;     // reached at the end of the last block
        bool started = false;
        float fade = 1.0f;
        float fadePerFrame = 0.0f;  // < 0: is stopping
    };
    struct CmdPlay
    {
        VoiceId id;
        PlayParams params;
    };
    struct CmdStop
    {
        VoiceId id;
        float fadeSec;
    };
    struct CmdPosition
    {
        VoiceId id;
        glm::dvec2 pos;
    };
    struct CmdLevel
    {
        VoiceId id;
        float level;
    };
    struct CmdStopBus
    {
        Bus bus;
        float fadeSec;
    };
    struct CmdMasterVolume
    {
        float volume;
    };
    struct CmdBusVolume
    {
        Bus bus;
        float volume;
    };
    using Command = std::variant<CmdPlay,
                                 CmdStop,
                                 CmdPosition,
                                 CmdLevel,
                                 CmdStopBus,
                                 Listener,
                                 CmdMasterVolume,
                                 CmdBusVolume>;

    void push(Command&& cmd);
    void processCommands();
    void startVoice(CmdPlay&& cmd);
    void stopVoice(Voice& voice, float fadeSec);
    StereoGain calcGain(const Voice& voice) const;
    void renderBlock(float* out, size_t frames);
    /** Returns false if the voice has ended */
    bool renderVoice(Voice& voice, float* out, size_t frames);

    const Config config;
    std::atomic<VoiceId> nextId = 1;
    std::atomic<size_t> voiceCount = 0;
    moodycamel::ConcurrentQueue<Command> commands;

    // Only used by the audio thread
    std::vector<Voice> voices;
    Listener listener;
    float masterVolume = 1.0f;
    std::array<float, kNumBuses> busVolume;
};

}  // namespace audio

#endif
