#include "task-turret.hpp"
#include <asteroid-check.hpp>
#include <comp-ai.hpp>
#include <comp-struct.hpp>
#include <comp-turret.hpp>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <support.hpp>
#include <sys-turret.hpp>
#include <target-tracker.hpp>
#include <turret-tool.hpp>
#include <wreck.hpp>

namespace ai
{
namespace taskdata
{

TaskFunResult Turret::function(TaskFunArgs* args)
{
    switch (config.mode)
    {
        case Mode::None:
            return funNone(args);
        case Mode::Player:
            return funPlayer(args);
        case Mode::Mine:
        case Mode::Salvage:
            return funMine(args);
        case Mode::Repair:
            return funRepair(args);
        case Mode::Attack:
            return funAttack(args);
        case Mode::AttackAll:
            return funAttackAll(args);
        default:
            return TaskFunResult::Failed;
    }
}

bool Turret::findBestTarget(TaskFunArgs* args,
                            BestTarget& bestTarget,
                            ScoreFunction scoreFunction,
                            float rangePart)
{
    if (!args->sector)
    {
        return false;
    }
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* turret = reg->try_get<ecs::Turret>(args->entity);
    auto* module = reg->try_get<ecs::Module>(args->entity);
    if (!transform || !turret || !module)
    {
        return false;
    }
    auto* moduleData = args->ptrHandle->modManager->getModuleLib().getItem(
        module->moduleHandle);
    if (!moduleData)
    {
        return false;
    }
    auto& turretData = std::get<gobj::mdata::Turret>(moduleData->data);
    const float range = turretData.range * rangePart;

    bool hit = false;
    bestTarget.score = std::numeric_limits<float>::max();
    args->sector->queryBroadphase(
        {transform->pos - range, transform->pos + range},
        [&, this](const world::BpUserData& data)
        {
            if (data.type == world::BpUserType::Ecs)
            {
                auto entity = data.data.ent;
                if (!reg->valid(entity) || !reg->all_of<ecs::EntityId>(entity))
                {
                    return;
                }
                // todo: don't use transform pos, use nearest collision point
                ScoreArgs scoreArgs = {
                    entity,
                    range,
                    *transform,
                    *turret,
                    turretData,
                };
                float score = scoreFunction(scoreArgs);
                if (score > 0.0f && score < bestTarget.score)
                {
                    // Skip targets the turret can not rotate to
                    const auto aimAngle =
                        ecs::calcTurretAimAngle(args->ptrHandle,
                                                reg,
                                                turretData,
                                                *transform,
                                                module->parent,
                                                entity);
                    if (!aimAngle
                        || !smath::angleInLimits(
                            *aimAngle, turret->minAngle, turret->maxAngle))
                    {
                        return;
                    }
                    // Do not hit something else instead, e.g. other ships
                    if (!ecs::isLineOfFireFree(args->ptrHandle,
                                               args->sector,
                                               turretData,
                                               *transform,
                                               *aimAngle,
                                               module->parent,
                                               entity))
                    {
                        return;
                    }
                    bestTarget.entityId = reg->get<ecs::EntityId>(entity);
                    bestTarget.score = score;
                    hit = true;
                }
            }
        });
    return hit;
}

TaskFunResult Turret::funNone(TaskFunArgs* args)
{
    return TaskFunResult::Done;
}

bool Turret::isOrder() const
{
    const auto* mine = std::get_if<ConfigMine>(&config.configData);
    return config.mode == Mode::Attack || (mine && mine->endFrame > 0);
}

bool Turret::checkOrder(TaskFunArgs* args, uint32_t endFrame)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* module = reg->try_get<ecs::Module>(args->entity);
    const auto* parent =
        module ? args->ptrHandle->registryMapping->getEntity(module->parent)
               : nullptr;
    // The player may have taken over the ship
    const auto* parentAi = parent && parent->sectorId == args->sector->getId()
                               ? reg->try_get<ecs::Ai>(parent->entity)
                               : nullptr;
    if (parentAi && parentAi->active && args->ptrHandle->frameCnt <= endFrame)
    {
        return true;
    }
    if (auto* turret = reg->try_get<ecs::Turret>(args->entity))
    {
        turret->switchOff();
    }
    return false;
}

TaskFunResult Turret::funMine(TaskFunArgs* args)
{
    if (isOrder()
        && !checkOrder(args, std::get<ConfigMine>(config.configData).endFrame))
    {
        SCHED_NEXT(1);
        return TaskFunResult::Done;
    }
    BestTarget bestTarget;
    const auto* mine = std::get_if<ConfigMine>(&config.configData);
    const bool salvage = config.mode == Mode::Salvage;
    ScoreFunction scoreFunction =
        [args, mine, salvage](ScoreArgs& scoreArgs) -> float
    {
        auto* reg = args->sector->getRegistry()->getRegistry();
        const auto* wreck = reg->try_get<ecs::Wreck>(scoreArgs.tgt);
        if (salvage ? !wreck || wreck->hp <= 0.0f
                    : !reg->all_of<ecs::Asteroid>(scoreArgs.tgt))
        {
            return -1.0f;
        }
        auto* trTarget = reg->try_get<ecs::Transform>(scoreArgs.tgt);
        if (!trTarget)
        {
            return -1.0f;
        }
        float distance = glm::distance(scoreArgs.trSelf.pos, trTarget->pos);
        if (distance > scoreArgs.maxRange)
        {
            return -1.0f;
        }
        if (mine && mine->preferred != ecs::EntityId::Invalid()
            && reg->get<ecs::EntityId>(scoreArgs.tgt) == mine->preferred)
        {
            return 1e-9f;
        }
        // All fragments in range first, they contain the ore
        const auto* asteroid = reg->try_get<ecs::Asteroid>(scoreArgs.tgt);
        return asteroid
                       && isParentAsteroid(*asteroid,
                                           *args->ptrHandle->modManager)
                   ? distance + scoreArgs.maxRange
                   : distance;
    };
    if (findBestTarget(
            args, bestTarget, scoreFunction, mine ? mine->range : 1.0f))
    {
        auto* reg = args->sector->getRegistry()->getRegistry();
        auto* turret = reg->try_get<ecs::Turret>(args->entity);
        if (!turret)
        {
            LG_E("No turret component");
            return TaskFunResult::Failed;
        }
        turret->fireMode = ecs::Turret::FireMode::AutoAngle;
        turret->aimMode = ecs::Turret::AimMode::Entity;
        turret->aimData = ecs::Turret::EntityData{bestTarget.entityId};

        SCHED_NEXT(DEFAULT_INTERVAL);
        return TaskFunResult::Continue;
    }
    else
    {
        auto* reg = args->sector->getRegistry()->getRegistry();
        auto* turret = reg->try_get<ecs::Turret>(args->entity);
        if (!turret)
        {
            LG_E("No turret component");
            return TaskFunResult::Failed;
        }
        turret->setAimMode(ecs::Turret::AimMode::None);
        turret->fireMode = ecs::Turret::FireMode::None;
        SCHED_NEXT(DEFAULT_INTERVAL);
        return TaskFunResult::Continue;
    }
}

TaskFunResult Turret::funRepair(TaskFunArgs* args)
{
    constexpr uint32_t kInterval = 30;
    const auto* settings = std::get_if<ConfigMine>(&config.configData);
    if (isOrder() && !checkOrder(args, settings->endFrame))
    {
        SCHED_NEXT(1);
        return TaskFunResult::Done;
    }
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* turret = reg->try_get<ecs::Turret>(args->entity);
    const auto* module = reg->try_get<ecs::Module>(args->entity);
    const auto* parent =
        module ? args->ptrHandle->registryMapping->getEntity(module->parent)
               : nullptr;
    SCHED_NEXT(kInterval);
    if (!turret || !parent || parent->sectorId != args->sector->getId())
    {
        return TaskFunResult::Continue;  // the ship changes its sector
    }
    const auto faction = ecs::getFaction(*reg, parent->entity);
    const auto score = [&](ScoreArgs& scoreArgs) -> float
    {
        const auto* hull = reg->try_get<ecs::Hull>(scoreArgs.tgt);
        const auto* transform = reg->try_get<ecs::Transform>(scoreArgs.tgt);
        const auto* data =
            hull ? args->ptrHandle->modManager->getHullLib().getItem(
                       gobj::HullHandle(hull->hullHandle))
                 : nullptr;
        if (!data || !transform || scoreArgs.tgt == parent->entity
            || hull->hp <= 0.0f || hull->hp >= data->hullpoints
            || !ecs::isFriendly(faction, ecs::getFaction(*reg, scoreArgs.tgt)))
        {
            return -1.0f;
        }
        const float dist = glm::distance(scoreArgs.trSelf.pos, transform->pos);
        if (dist
                - TargetTracker::readSize(
                    args->sector, scoreArgs.tgt, args->ptrHandle)
            > scoreArgs.maxRange)
        {
            return -1.0f;
        }
        if (settings && settings->preferred != ecs::EntityId::Invalid()
            && reg->get<ecs::EntityId>(scoreArgs.tgt) == settings->preferred)
        {
            return 1e-9f;
        }
        // Comrades first, then the most damaged one
        const bool comrade =
            support::isComrade(*reg, parent->entity, scoreArgs.tgt);
        return (comrade ? 0.0f : 10.0f) + 1e-3f + hull->hp / data->hullpoints;
    };
    BestTarget target;
    if (findBestTarget(args, target, score, settings ? settings->range : 1.0f))
    {
        turret->aimMode = ecs::Turret::AimMode::Entity;
        turret->aimData = ecs::Turret::EntityData{target.entityId};
        turret->fireMode = ecs::Turret::FireMode::AutoAngle;
    }
    else
    {
        turret->switchOff();
    }
    return TaskFunResult::Continue;
}

TaskFunResult Turret::funAttack(TaskFunArgs* args)
{
    constexpr uint32_t kInterval = 6;
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* mapping = args->ptrHandle->registryMapping;
    auto* turret = reg->try_get<ecs::Turret>(args->entity);
    const auto* module = reg->try_get<ecs::Module>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    SCHED_NEXT(kInterval);
    if (!turret || !module || !transform)
    {
        return TaskFunResult::EcsCompMissing;
    }
    const auto& order = std::get<ConfigAttack>(config.configData);
    const auto* item = args->ptrHandle->modManager->getModuleLib().getItem(
        gobj::ModuleHandle(module->moduleHandle));
    const auto* data =
        item ? std::get_if<gobj::mdata::Turret>(&item->data) : nullptr;
    if (!data || !checkOrder(args, order.endFrame))
    {
        turret->switchOff();
        return TaskFunResult::Done;
    }

    const auto* target = mapping->getEntity(order.target);
    const bool isLocal = target && target->sectorId == args->sector->getId();
    const auto* targetTr =
        isLocal ? reg->try_get<ecs::Transform>(target->entity) : nullptr;
    if (!targetTr)
    {
        turret->switchOff();
        return TaskFunResult::Continue;
    }
    // Already aims before the target is in range
    turret->aimMode = ecs::Turret::AimMode::Entity;
    turret->aimData = ecs::Turret::EntityData{order.target};
    const float dist = glm::distance(targetTr->pos, transform->pos)
                       - TargetTracker::readSize(
                           args->sector, target->entity, args->ptrHandle);
    const bool inRange = dist <= data->range;
    turret->fireMode = inRange ? ecs::Turret::FireMode::AutoAngle
                               : ecs::Turret::FireMode::None;
    turret->isFiring = turret->isFiring && inRange;
    return TaskFunResult::Continue;
}

TaskFunResult Turret::funAttackAll(TaskFunArgs* args)
{
    constexpr uint32_t kInterval = 20;
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* turret = reg->try_get<ecs::Turret>(args->entity);
    const auto* module = reg->try_get<ecs::Module>(args->entity);
    const auto* parent =
        module ? args->ptrHandle->registryMapping->getEntity(module->parent)
               : nullptr;
    SCHED_NEXT(kInterval);
    if (!turret || !parent || parent->sectorId != args->sector->getId())
    {
        return TaskFunResult::Continue;  // the ship changes its sector
    }
    const auto faction = ecs::getFaction(*reg, parent->entity);
    const auto& settings = std::get<ConfigAttackAll>(config.configData);
    const bool hasPreferred =
        args->ptrHandle->frameCnt <= settings.preferredUntil;
    auto& mods = *args->ptrHandle->modManager;
    const auto* item =
        mods.getModuleLib().getItem(gobj::ModuleHandle(module->moduleHandle));
    const auto* data =
        item ? std::get_if<gobj::mdata::Turret>(&item->data) : nullptr;
    const auto type = data ? mod::getDamageType(mods, *data) : std::nullopt;
    if (type == def::DamageType::Repair)
    {
        turret->switchOff();
        return TaskFunResult::Continue;
    }
    const auto factor = args->ptrHandle->damageFactors.at(
        type.value_or(def::DamageType::Thermal));
    const auto score = [&](ScoreArgs& scoreArgs) -> float
    {
        // Wrecks have no faction
        const auto* hull = reg->try_get<ecs::Hull>(scoreArgs.tgt);
        const auto* transform = reg->try_get<ecs::Transform>(scoreArgs.tgt);
        const auto other = ecs::getFaction(*reg, scoreArgs.tgt);
        if (!hull || !transform || hull->hp <= 0.0f || other == faction
            || other == GenericHandle::Invalid()
            || faction == GenericHandle::Invalid())
        {
            return -1.0f;
        }
        const float dist = glm::distance(scoreArgs.trSelf.pos, transform->pos);
        if (dist
                - TargetTracker::readSize(
                    args->sector, scoreArgs.tgt, args->ptrHandle)
            > scoreArgs.maxRange)
        {
            return -1.0f;
        }
        if (hasPreferred
            && reg->get<ecs::EntityId>(scoreArgs.tgt) == settings.preferred)
        {
            return 1e-9f;
        }
        // Depends on the weapon, only for the ones which do any damage
        constexpr float kMinFactor = 1e-3f;
        const float health =
            std::max(hull->hp / std::max(factor.hull, kMinFactor)
                         + hull->shield / std::max(factor.shield, kMinFactor),
                     1e-3f);
        switch (settings.priority)
        {
            case ecs::TargetPriority::Weakest:
                return health;
            case ecs::TargetPriority::Strongest:
                return 1.0f / health;
            default:
                return std::max(dist, 1e-3f);
        }
    };
    BestTarget target;
    if (findBestTarget(args, target, score, settings.range))
    {
        turret->aimMode = ecs::Turret::AimMode::Entity;
        turret->aimData = ecs::Turret::EntityData{target.entityId};
        turret->fireMode = ecs::Turret::FireMode::AutoAngle;
    }
    else
    {
        turret->switchOff();
    }
    return TaskFunResult::Continue;
}

TaskFunResult Turret::funPlayer(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* turret = reg->try_get<ecs::Turret>(args->entity);
    if (!turret)
    {
        LG_E("No turret component");
        return TaskFunResult::Failed;
    }
    // Would reset the position of the pointer
    if (turret->aimMode != ecs::Turret::AimMode::Player)
    {
        turret->setAimMode(ecs::Turret::AimMode::Player);
    }
    SCHED_NEXT(DEFAULT_INTERVAL * 10);
    return TaskFunResult::Done;
}

}  // namespace taskdata
}  // namespace ai
