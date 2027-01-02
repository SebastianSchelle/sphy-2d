#ifndef COMP_HANGAR_HPP
#define COMP_HANGAR_HPP

#include <algorithm>
#include <array>
#include <comp-ident.hpp>
#include <drone-def.hpp>
#include <std-inc.hpp>

namespace ecs
{

/**
 * Drones of a ship with hangar bays or drone launchers. Docked drones are only
 * a number. The ones in space are objects in the drone pool of a sector, which
 * have a reference to this ship, see opool::Drone and sysDrone.
 */
struct Hangar
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "hangar";
    static constexpr size_t kMaxBays = 128;

    /** A module with one launch slot */
    struct Bay
    {
        uint8_t slot = 0;  // index in Hull::modules and in the slots of a hull
        GenericHandle module = GenericHandle::Invalid();  // in the library
    };
    struct Stock
    {
        GenericHandle type = GenericHandle::Invalid();  // in the library
        uint16_t docked = 0;  // also the ones which are charging
    };
    /** Docked, but it can not start before the battery is full */
    struct Charging
    {
        GenericHandle type = GenericHandle::Invalid();
        float time = 0.0f;  // remaining [s]
    };
    struct ActiveDrone
    {
        uint32_t sectorId = 0;
        GenericHandle32 drone = GenericHandle32::Invalid();  // in the pool
        GenericHandle type = GenericHandle::Invalid();
    };

    float capacity = 0.0f;  // of all bays [m^3]
    vector<Bay> bays;
    vector<Stock> stock;
    vector<Charging> charging;
    vector<ActiveDrone> active;
    std::array<def::DroneBehaviour, (size_t)def::DroneType::NumDroneTypes>
        behaviour{};
    // Target of the current task of the ship, chosen first if it is in range
    EntityId preferred = EntityId::Invalid();
    uint32_t preferredUntil = 0;  // [frame]

    def::DroneBehaviour getBehaviour(def::DroneType type) const
    {
        return behaviour[(size_t)type];
    }
    uint32_t countDocked(const GenericHandle& type) const
    {
        const auto it = std::ranges::find(stock, type, &Stock::type);
        return it != stock.end() ? it->docked : 0;
    }
    uint32_t countCharging(const GenericHandle& type) const
    {
        return (uint32_t)std::ranges::count(charging, type, &Charging::type);
    }
    /** Docked ones which can start */
    uint32_t countReady(const GenericHandle& type) const
    {
        const uint32_t docked = countDocked(type);
        return docked - std::min(docked, countCharging(type));
    }
    void charge(float dt)
    {
        std::erase_if(charging,
                      [dt](Charging& entry)
                      {
                          entry.time -= dt;
                          return entry.time <= 0.0f;
                      });
    }
    uint32_t countActive(const GenericHandle& type) const
    {
        return (uint32_t)std::ranges::count(active, type, &ActiveDrone::type);
    }
    /**
     * Occupied space [m^3]. Drones in space keep their place, else they could
     * not return.
     * @param getVolume  float(const GenericHandle& type)
     */
    template <typename F> float calcUsed(F&& getVolume) const
    {
        float used = 0.0f;
        for (const auto& entry : stock)
        {
            used += float(entry.docked) * getVolume(entry.type);
        }
        for (const auto& drone : active)
        {
            used += getVolume(drone.type);
        }
        return used;
    }
    /** New drones, @return how many of them fit into the hangar */
    template <typename F>
    uint32_t tryAdd(const GenericHandle& type, uint32_t quantity, F&& getVolume)
    {
        constexpr float kTolerance = 1e-3f;
        const float volume = getVolume(type);
        const float free = capacity - calcUsed(getVolume);
        if (volume <= 0.0f || free + kTolerance < volume)
        {
            return 0;
        }
        const auto added =
            std::min(quantity, (uint32_t)((free + kTolerance) / volume));
        getStock(type).docked += (uint16_t)added;
        return added;
    }
    /** A docked drone leaves the ship, @return false if none is ready */
    bool launch(const GenericHandle& type,
                uint32_t sectorId,
                const GenericHandle32& drone)
    {
        if (countReady(type) == 0)
        {
            return false;
        }
        --getStock(type).docked;
        active.push_back({sectorId, drone, type});
        return true;
    }
    /**
     * A drone in space is inside of the ship again
     * @param chargeTime  it can not start before [s]
     */
    bool dock(uint32_t sectorId, const GenericHandle32& drone, float chargeTime)
    {
        const auto it = findActive(sectorId, drone);
        if (it == active.end())
        {
            return false;
        }
        ++getStock(it->type).docked;
        if (chargeTime > 0.0f)
        {
            charging.push_back({it->type, chargeTime});
        }
        active.erase(it);
        return true;
    }
    /** To the pool of another sector */
    bool move(uint32_t sectorId,
              const GenericHandle32& drone,
              uint32_t newSectorId,
              const GenericHandle32& newDrone)
    {
        const auto it = findActive(sectorId, drone);
        if (it == active.end())
        {
            return false;
        }
        it->sectorId = newSectorId;
        it->drone = newDrone;
        return true;
    }

  private:
    vector<ActiveDrone>::iterator findActive(uint32_t sectorId,
                                             const GenericHandle32& drone)
    {
        return std::ranges::find_if(
            active,
            [&](const ActiveDrone& entry)
            { return entry.sectorId == sectorId && entry.drone == drone; });
    }
    Stock& getStock(const GenericHandle& type)
    {
        const auto it = std::ranges::find(stock, type, &Stock::type);
        return it != stock.end() ? *it : stock.emplace_back(Stock{type, 0});
    }
};

#define SER_HANGAR_BAY                                                         \
    S1b(o.slot);                                                               \
    SOBJ(o.module);
EXT_SER(Hangar::Bay, SER_HANGAR_BAY)
EXT_DES(Hangar::Bay, SER_HANGAR_BAY)

#define SER_HANGAR_STOCK                                                       \
    SOBJ(o.type);                                                              \
    S2b(o.docked);
EXT_SER(Hangar::Stock, SER_HANGAR_STOCK)
EXT_DES(Hangar::Stock, SER_HANGAR_STOCK)

#define SER_HANGAR_CHARGING                                                    \
    SOBJ(o.type);                                                              \
    S4b(o.time);
EXT_SER(Hangar::Charging, SER_HANGAR_CHARGING)
EXT_DES(Hangar::Charging, SER_HANGAR_CHARGING)

#define SER_HANGAR_ACTIVE                                                      \
    S4b(o.sectorId);                                                           \
    SOBJ(o.drone);                                                             \
    SOBJ(o.type);
EXT_SER(Hangar::ActiveDrone, SER_HANGAR_ACTIVE)
EXT_DES(Hangar::ActiveDrone, SER_HANGAR_ACTIVE)

#define SER_HANGAR                                                             \
    S4b(o.capacity);                                                           \
    SOBJ(o.bays);                                                              \
    SOBJ(o.stock);                                                             \
    SOBJ(o.charging);                                                          \
    SOBJ(o.active);                                                            \
    for (auto& entry : o.behaviour)                                            \
    {                                                                          \
        S1b(entry);                                                            \
    }
EXT_SER(Hangar, SER_HANGAR)
EXT_DES(Hangar, SER_HANGAR)

}  // namespace ecs

#endif
