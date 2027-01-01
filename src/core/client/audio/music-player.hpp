#ifndef MUSIC_PLAYER_HPP
#define MUSIC_PLAYER_HPP

#include "audio-engine.hpp"
#include "playlist.hpp"
#include <future>

namespace audio
{

/**
 * Plays random tracks in the background, with a pause between them. A track
 * has many megabytes, so only the current one is in memory. It is loaded in
 * another thread.
 */
class MusicPlayer
{
  public:
    MusicPlayer(cfg::ConfigManager& config, AudioEngine& audio);

    /** Paths of the files, the first one starts immediately */
    void setTracks(const std::vector<std::string>& files);
    /** Has to be called every frame. now: any time [us] */
    void update(long now);

  private:
    void startLoading();

    AudioEngine& audio;
    bool enabled;
    float minPause;  // between two tracks [s]
    float maxPause;
    float fadeIn;  // [s]
    Playlist playlist;
    std::string file;               // current or loading track
    SoundPtr sound;                 // current track
    std::future<SoundPtr> loading;  // next track
    long nextStart = 0;             // the next track is loaded at this time
    std::minstd_rand rng{std::random_device{}()};
};

}  // namespace audio

#endif
