#ifndef COMP_COLLAVOID
#define COMP_COLLAVOID

#include <memory>
#include <std-inc.hpp>

namespace ecs
{

namespace tight
{
struct Route;  // see sys-safety.cpp
}

struct CollAvoid
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "coll-avoid";

    bool active = true;
    uint32_t nextRunFrame = 0;
    // Result of the last run, not saved
    uint32_t lastRunFrame = 0;
    uint32_t numPredictions = 0;
    bool canEvade = true;  // false: no safe maneuver was found

    // Way out of a tight space. Not saved, it is calculated again.
    std::shared_ptr<tight::Route> route;
    uint32_t nextPlanFrame = 0;
    // To find out that the evading leads to nothing
    vec2 lastTarget = vec2(0.0f);
    float bestDist = 1e9f;  // to lastTarget [m]
    uint32_t bestFrame = 0;
    uint32_t routeFrames = 0;  // on routes to lastTarget
};

#define SER_COLL_AVOID                                                         \
    S1b(o.active);                                                             \
    S4b(o.nextRunFrame);
EXT_SER(CollAvoid, SER_COLL_AVOID)
EXT_DES(CollAvoid, SER_COLL_AVOID)

}  // namespace ecs

#endif