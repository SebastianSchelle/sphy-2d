#ifndef FREE_VECTOR_HPP
#define FREE_VECTOR_HPP

#include <std-inc.hpp>

namespace con
{

template <class T> struct FreeVecItemWrapper
{
    T item;
    bool alive;
    uint16_t generation;
};

enum class FreeVecForeachRet
{
    OK,
    DESTROY,
};

template <class T> class FreeVec
{
  public:
    class __attribute__((packed)) Handle
    {
      public:
        static Handle Invalid()
        {
            return Handle(0, 0);
        }
        Handle(GenericHandle32 genericHandle)
            : idx(genericHandle.idx), generation(genericHandle.gen)
        {
        }
        GenericHandle32 toGenericHandle() const
        {
            return {idx, generation};
        }
        const std::string toString() const
        {
            return fmt::format("({}, {})", idx, generation);
        }
        Handle(uint32_t idx, uint16_t generation)
            : idx(idx), generation(generation)
        {
        }
        Handle(uint64_t value)
            : idx(value & 0xffffffff), generation(value >> 32)
        {
        }
        uint64_t value() const
        {
            return ((uint64_t)generation << 32) | (uint64_t)idx;
        }
        bool isValid() const
        {
            return generation != 0;
        }
        uint32_t getIdx() const
        {
            return idx;
        }
        uint16_t getGeneration() const
        {
            return generation;
        }
        bool operator==(const Handle& other) const
        {
            return idx == other.idx && generation == other.generation;
        }
        bool operator!=(const Handle& other) const
        {
            return !(*this == other);
        }

      private:
        uint32_t idx;
        uint16_t generation;
    };
    struct HandleUuid
    {
        Handle handle;
        std::string uuid;
    };


  public:
    FreeVec() {}
    virtual ~FreeVec() {}

    Handle addItem(const T& item);
    void removeItem(int idx);
    void clear();
    void removeItem(Handle handle);
    void foreach (std::function<FreeVecForeachRet(T&, Handle)> clb);

    T* getItem(int idx, bool getCorpse = false);
    T* getItem(Handle handle, bool getCorpse = false);
    FreeVecItemWrapper<T>* getWrappedItem(int idx);
    uint16_t getGeneration(int idx) const;
    Handle firstAliveHandle() const;

    int size() const
    {
        return items.size();
    }
    bool isEmpty() const
    {
        return items.empty();
    }
    int getFreeSlotCount() const
    {
        return freeSlots.size();
    }

    Handle getHandle(int idx) const
    {
        if (idx < items.size() && idx >= 0 && items[idx].alive)
        {
            return Handle(idx, items[idx].generation);
        }
        else
        {
            return Handle::Invalid();
        }
    }
    void setDestroyFunction(
        std::function<void(T&, typename con::FreeVec<T>::Handle)> clb)
    {
        onDestroy = clb;
    }

    // const std::unordered_map<std::string, int> &getIdMap() const { return
    // idMap; };

  protected:
  private:
    std::vector<FreeVecItemWrapper<T>> items;
    std::vector<int> freeSlots;
    std::function<void(T&, typename con::FreeVec<T>::Handle)> onDestroy;
};

template <class T> FreeVec<T>::Handle FreeVec<T>::addItem(const T& item)
{
    int idx;
    if (freeSlots.empty())
    {
        FreeVecItemWrapper<T> wrapper = {item, true, 1};
        items.push_back(wrapper);
        idx = items.size() - 1;
    }
    else
    {
        idx = freeSlots.back();
        freeSlots.pop_back();
        items[idx].item = item;
        items[idx].alive = true;
        items[idx].generation++;
    }

    return Handle(idx, items[idx].generation);
}

template <class T> FreeVec<T>::Handle FreeVec<T>::firstAliveHandle() const
{
    for (int i = 0; i < items.size(); ++i)
    {
        if (items[i].alive)
        {
            return Handle(i, items[i].generation);
        }
    }
    return Handle::Invalid();
}

template <class T>
void FreeVec<T>::foreach (std::function<FreeVecForeachRet(T&, Handle)> clb)
{
    for (uint32_t i = 0; i < items.size(); ++i)
    {
        auto& item = items[i];
        if (item.alive)
        {
            auto ret = clb(item.item, Handle{i, item.generation});
            switch (ret)
            {
                case FreeVecForeachRet::DESTROY:
                    removeItem(i);
                    break;
                default:
                    break;
            }
        }
    }
}

template <class T> FreeVecItemWrapper<T>* FreeVec<T>::getWrappedItem(int idx)
{
    if (idx < items.size() && idx >= 0 && items[idx].alive)
    {
        return &items[idx];
    }
    else
    {
        return nullptr;
    }
}

template <class T> T* FreeVec<T>::getItem(int idx, bool getCorpse)
{
    FreeVecItemWrapper<T>* wrapper = getWrappedItem(idx);
    if (wrapper && (wrapper->alive || getCorpse))
    {
        return &wrapper->item;
    }
    else
    {
        return nullptr;
    }
}

template <class T> T* FreeVec<T>::getItem(Handle handle, bool getCorpse)
{
    if (handle.isValid())
    {
        FreeVecItemWrapper<T>* wrapper = getWrappedItem(handle.getIdx());
        if (wrapper && (wrapper->alive || getCorpse)
            && wrapper->generation == handle.getGeneration())
        {
            return getItem(handle.getIdx(), getCorpse);
        }
        else
        {
            return nullptr;
        }
    }
    else
    {
        return nullptr;
    }
}

template <class T> uint16_t FreeVec<T>::getGeneration(int idx) const
{
    if (idx < items.size() && idx >= 0 && items[idx].alive)
    {
        return items[idx].generation;
    }
    else
    {
        return 0;
    }
}

template <class T> void FreeVec<T>::removeItem(int idx)
{
    if (idx < items.size() && idx >= 0 && items[idx].alive)
    {
        FreeVecItemWrapper<T>& item = items[idx];
        if (onDestroy)
        {
            onDestroy(item.item, Handle{(uint32_t)idx, item.generation});
        }
        item.alive = false;
        freeSlots.push_back(idx);
    }
}

template <class T> void FreeVec<T>::clear()
{
    freeSlots.clear();
    items.clear();
}

template <class T> void FreeVec<T>::removeItem(Handle handle)
{
    // Do not remove a new item in the same slot with an outdated handle
    if (handle.isValid()
        && getGeneration(handle.getIdx()) == handle.getGeneration())
    {
        removeItem(handle.getIdx());
    }
}

}  // namespace con

#endif