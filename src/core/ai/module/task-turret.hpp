#ifndef TASK_TURRET_HPP
#define TASK_TURRET_HPP

#include <comp-turret-groups.hpp>
#include <task.hpp>

namespace ecs
{
struct Transform;
struct Turret;
}

namespace gobj
{
namespace mdata
{
struct Turret;
}
}

namespace ai
{
namespace taskdata
{

struct Turret
{
    enum class Mode : uint8_t
    {
        None,
        Player,
        Mine,
        Attack,     // ordered by the ship, see task-attack.hpp
        AttackAll,  // on its own, see ecs::TurretBehaviour::Attack
        Salvage,    // as Mine, for wrecks
        Repair,     // friendly ships
        NumModes,
    };

    struct BestTarget
    {
        ecs::EntityId entityId;
        float score;
    };

    TASK_HEADER("turret", 60);

    struct ScoreArgs
    {
        entt::entity tgt;
        float maxRange;
        ecs::Transform& trSelf;
        ecs::Turret& turret;
        gobj::mdata::Turret& turretData;
    };
    using ScoreFunction = std::function<float(ScoreArgs& scoreArgs)>;
    bool findBestTarget(TaskFunArgs* args,
                        BestTarget& bestTarget,
                        ScoreFunction scoreFunction,
                        float rangePart = 1.0f);
    TaskFunResult function(TaskFunArgs* args);
    TaskFunResult funNone(TaskFunArgs* args);
    TaskFunResult funPlayer(TaskFunArgs* args);
    /** Asteroids or wrecks */
    TaskFunResult funMine(TaskFunArgs* args);
    TaskFunResult funRepair(TaskFunArgs* args);
    TaskFunResult funAttack(TaskFunArgs* args);
    TaskFunResult funAttackAll(TaskFunArgs* args);
    /** False if the order is over, then the turret is switched off */
    static bool checkOrder(TaskFunArgs* args, uint32_t endFrame);

    struct ConfigNone
    {
    };
    struct ConfigPlayer
    {
    };
    struct ConfigMine  // also for Salvage and Repair
    {
        uint32_t endFrame = 0;  // as ConfigAttack, 0: no order, mines forever
        float range = 1.0f;     // part of the range which is used
        // Chosen first if it is in range
        ecs::EntityId preferred = ecs::EntityId::Invalid();
    };
    struct ConfigAttack
    {
        ecs::EntityId target;
        uint32_t endFrame;  // the ship has to renew the order before
    };
    struct ConfigAttackAll
    {
        ecs::TargetPriority priority = ecs::TargetPriority::Nearest;
        float range = 1.0f;  // part of the range which is used
        // Target of the ship, chosen first if it is in range
        ecs::EntityId preferred = ecs::EntityId::Invalid();
        uint32_t preferredUntil = 0;  // [frame]
    };
    using ConfigData = std::variant<ConfigNone,
                                    ConfigPlayer,
                                    ConfigMine,
                                    ConfigAttack,
                                    ConfigAttackAll>;
    struct Config
    {
        Mode mode = Mode::None;
        ConfigData configData;
    };
    Config config = Config{
        Mode::None,
        ConfigNone{},
    };
    /** Ordered by the ship, else the turret acts on its own */
    bool isOrder() const;

    struct StateNone
    {
    };
    struct StatePlayer
    {
    };
    struct StateMine
    {
    };
    using StateData = std::variant<StateNone, StatePlayer, StateMine>;
    struct State
    {
        StateData stateData;
    };
    State state = State{
        StateNone{},
    };
};

}  // namespace taskdata
}  // namespace ai

#endif