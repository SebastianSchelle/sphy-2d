#ifndef FACTION_HPP
#define FACTION_HPP

#include <item-lib.hpp>
#include <lib-race.hpp>
#include <std-inc.hpp>

namespace dipl
{

class Faction
{
  public:
    struct FactionInfo
    {
        string name;
        string description;
        gobj::RaceHandle race = gobj::RaceHandle::Invalid();
    };

    Faction(const FactionInfo& info) : info(info) {}

    const FactionInfo& getInfo() const
    {
        return info;
    }

  private:
    FactionInfo info;
};

using FactionHandle = typename con::ItemLib<Faction>::Handle;


}  // namespace dipl


#endif