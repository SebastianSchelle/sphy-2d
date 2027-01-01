#ifndef TASK_PATHS_HPP
#define TASK_PATHS_HPP

#include <functional>
#include <optional>
#include <render-engine.hpp>
#include <std-inc.hpp>
#include <task-path.hpp>
#include <unordered_map>
#include <world.hpp>

namespace sphyc
{

/** Receives and draws the tasks of the selected ships, see task-path.hpp */
class TaskPaths
{
  public:
    /**
     * Current position of an entity.
     * @param time  of the last position from the server, older ones are useless
     * @return empty if it is not known
     */
    using FindPos =
        std::function<std::optional<def::SectorCoords>(const ecs::EntityId& id,
                                                       long time)>;

    void receive(bitsery::Deserializer<InputAdapter>& cmddes,
                 size_t dataEndPos);
    /** Lines through all nodes, starting at the ship */
    void draw(gfx::RenderEngine& renderer,
              const world::World& world,
              const std::vector<ecs::EntityId>& ships,
              const FindPos& findPos) const;
    /** Forgets all ships which are not in the list */
    void keepOnly(const std::vector<ecs::EntityId>& ships);
    void clear();

  private:
    struct Entry
    {
        long time = 0;      // server time
        long received = 0;  // client time
        taskpath::Path path;
    };
    std::unordered_map<ecs::EntityId, Entry, ecs::EntityIdHash> entries;
};

}  // namespace sphyc

#endif
