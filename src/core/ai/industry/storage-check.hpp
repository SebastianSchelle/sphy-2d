#ifndef STORAGE_CHECK_HPP
#define STORAGE_CHECK_HPP

#include <comp-storage.hpp>

namespace ai
{

/** Never full without this type of storage, such ships can always work */
inline bool isStorageFull(const ecs::Storage* storage,
                          gobj::ItemStorageType type)
{
    constexpr float kMinFree = 0.01f;  // part of the capacity
    if (!storage || type >= gobj::ItemStorageType::NumStorageTypes)
    {
        return false;
    }
    const auto& cargo = storage->cargo[static_cast<size_t>(type)];
    return cargo.capacity > 0.0f
           && cargo.capacity - cargo.used < kMinFree * cargo.capacity;
}

}  // namespace ai

#endif
