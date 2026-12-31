#ifndef OBJ_POOL_CLIENT_HPP
#define OBJ_POOL_CLIENT_HPP

#include <std-inc.hpp>

namespace opool
{

/**
 * Client side copy of a server object pool.
 *
 * The client renders the past. So an object which is already destroyed on the
 * server still has to be drawn until its last sample, while a new object may
 * already use the same slot. Therefore objects are identified by index and
 * generation.
 */
template <class T> class OpoolClient
{
  public:
    void updateObject(const GenericHandle32& handle,
                      const typename T::Params& p);
    /** Visits all objects without changing them. Return false to stop. */
    void visit(
        std::function<bool(const GenericHandle32& handle, const T& item)> clb)
        const;
    /** Deletes objects without samples since time */
    void deleteOutdated(long time);
    void clear()
    {
        objects.clear();
    }
    size_t size() const
    {
        return objects.size();
    }

  private:
    static uint64_t toKey(const GenericHandle32& handle)
    {
        return ((uint64_t)handle.gen << 32) | handle.idx;
    }
    unordered_map<uint64_t, T> objects;
};

template <class T>
void OpoolClient<T>::updateObject(const GenericHandle32& handle,
                                  const typename T::Params& p)
{
    const auto [it, isNew] = objects.try_emplace(toKey(handle), p);
    if (!isNew)
    {
        it->second.update(p);
    }
}

template <class T>
void OpoolClient<T>::visit(
    std::function<bool(const GenericHandle32& handle, const T& item)> clb) const
{
    for (const auto& [key, item] : objects)
    {
        if (!clb({.idx = (uint32_t)key, .gen = (uint16_t)(key >> 32)}, item))
        {
            return;
        }
    }
}

template <class T> void OpoolClient<T>::deleteOutdated(long time)
{
    std::erase_if(objects,
                  [time](const auto& entry)
                  { return entry.second.newestTime() < time; });
}

}  // namespace opool

#endif
