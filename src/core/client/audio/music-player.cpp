#include "music-player.hpp"
#include <logging.hpp>

namespace audio
{

MusicPlayer::MusicPlayer(cfg::ConfigManager& config, AudioEngine& audio)
    : audio(audio)
{
    // The last track must have ended before the next one is loaded
    constexpr float shortestPause = 1.0f;
    enabled = CFG_UINT(config, 1.0f, "audio", "music", "enabled") != 0;
    minPause = std::max(shortestPause,
                        CFG_FLOAT(config, 5.0f, "audio", "music", "pause-min"));
    maxPause = std::max(
        minPause, CFG_FLOAT(config, 30.0f, "audio", "music", "pause-max"));
    fadeIn = CFG_FLOAT(config, 3.0f, "audio", "music", "fade-in");
}

void MusicPlayer::setTracks(const std::vector<std::string>& files)
{
    LG_I("{} music tracks", files.size());
    playlist.setTracks(files);
}

void MusicPlayer::startLoading()
{
    file = playlist.next(rng);
    // The last track is also deleted there, it is not used by the mixer anymore
    loading = std::async(std::launch::async,
                         [path = file, old = std::move(sound)]() mutable
                         {
                             old.reset();
                             return loadSound(path, path);
                         });
}

void MusicPlayer::update(long now)
{
    if (!enabled || !audio.isRunning())
    {
        return;
    }
    if (!loading.valid())
    {
        if (now >= nextStart && !playlist.empty())
        {
            startLoading();
        }
        return;
    }
    if (loading.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }
    sound = loading.get();
    if (!sound)
    {
        LG_E("Failed to load music: {}", file);
        playlist.remove(file);
        return;
    }
    audio.playMusic(sound, fadeIn);
    const float duration = float(sound->frames()) / float(kSampleRate);
    const float pause =
        std::uniform_real_distribution<float>(minPause, maxPause)(rng);
    nextStart = now + long((duration + pause) * 1e6f);
    LG_I("Play music: {} ({:.0f} s)", file, duration);
}

}  // namespace audio
