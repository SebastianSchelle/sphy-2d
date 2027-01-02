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
                      const typename T::Params& p,
                      bool destroyed = false);
    /** All existing objects were sent with this time */
    void setSnapshotTime(long time)
    {
        // Much older: the clock of the server was changed
        if (time > snapshotTime || snapshotTime - time > TIM_1S * 10)
        {
            snapshotTime = time;
        }
    }
    /**
     * False if there is nothing to draw at this time. When the server or the
     * network is slow, existing objects continue for a short time. Destroyed
     * ones never do.
     */
    template <class Mix>
    bool interpolate(const T& item, long time, Mix& mix) const
    {
        const long newest = item.newestTime();
        if (time > newest && (item.destroyed || snapshotTime > newest))
        {
            return false;
        }
        return item.history().interpolate(time, mix, {});
    }
    /** Visits all objects without changing them. Return false to stop. */
    void visit(
        std::function<bool(const GenericHandle32& handle, const T& item)> clb)
        const;
    /** nullptr if it does not exist, only valid until the next change */
    const T* find(const GenericHandle32& handle) const
    {
        const auto it = objects.find(toKey(handle));
        return it != objects.end() ? &it->second : nullptr;
    }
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
    long snapshotTime = 0;  // server time [us]
};

template <class T>
void OpoolClient<T>::updateObject(const GenericHandle32& handle,
                                  const typename T::Params& p,
                                  bool destroyed)
{
    const auto [it, isNew] = objects.try_emplace(toKey(handle), p);
    if (!isNew)
    {
        it->second.update(p);
    }
    // Reordered older samples do not bring it back
    it->second.destroyed |= destroyed;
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
