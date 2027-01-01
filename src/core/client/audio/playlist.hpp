#ifndef PLAYLIST_HPP
#define PLAYLIST_HPP

#include <algorithm>
#include <random>
#include <string>
#include <vector>

namespace audio
{

/**
 * Random order of tracks. All of them are played before one is repeated and
 * never the same one twice in a row.
 */
class Playlist
{
  public:
    void setTracks(const std::vector<std::string>& files)
    {
        tracks = files;
        queue.clear();
        last.clear();
    }
    bool empty() const
    {
        return tracks.empty();
    }
    /** Empty string if there are no tracks */
    template <typename Rng> std::string next(Rng& rng)
    {
        if (tracks.empty())
        {
            return "";
        }
        if (queue.empty())
        {
            queue = tracks;
            std::shuffle(queue.begin(), queue.end(), rng);
            if (queue.back() == last)
            {
                std::swap(queue.front(), queue.back());
            }
        }
        last = queue.back();
        queue.pop_back();
        return last;
    }
    /** E.g. a broken file */
    void remove(const std::string& file)
    {
        std::erase(tracks, file);
        std::erase(queue, file);
    }

  private:
    std::vector<std::string> tracks;
    std::vector<std::string> queue;  // the next one is at the end
    std::string last;
};

}  // namespace audio

#endif
