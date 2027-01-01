#ifndef TARGET_TRACKER_HPP
#define TARGET_TRACKER_HPP

#include <memory>
#include <optional>
#include <task.hpp>

namespace ai
{

struct TargetInfo
{
    bool exists = false;
    bool alive = false;  // has a hull and is not a wreck
    def::SectorCoords pos;
    vec2 vel = vec2(0.0f, 0.0f);
    float size = 0.0f;  // maximum distance of the collider to the center [m]
    long time = 0;      // of the values [us]
};

/**
 * Data of another entity for a task. Other sectors can only be read between the
 * updates, so their data is requested and extrapolated.
 */
class TargetTracker
{
  public:
    /** Empty if the first answer is not there yet: try again in the next tick
     */
    std::optional<TargetInfo> update(TaskFunArgs* args, ecs::EntityId target);

    /** Without a collider: 0 */
    static float readSize(world::Sector* sector,
                          entt::entity entity,
                          ecs::PtrHandle* ptrHandle);

  private:
    static TargetInfo
    read(world::Sector* sector, entt::entity entity, ecs::PtrHandle* ptrHandle);

    std::shared_ptr<std::optional<TargetInfo>> request;
    std::optional<TargetInfo> last;
};

}  // namespace ai

#endif
