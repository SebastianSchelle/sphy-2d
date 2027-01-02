#include <task-nodes.hpp>

namespace ai
{

using taskpath::Kind;
using taskpath::Node;

namespace
{

/** One overload for each task which has something to show */
struct NodeCollector
{
    std::vector<Node>& nodes;
    const def::SectorPos& coords;

    void addPos(Kind kind, const def::SectorCoords& pos)
    {
        nodes.push_back({.kind = kind, .pos = pos});
    }
    void addTarget(Kind kind, const ecs::EntityId& target)
    {
        if (target != ecs::EntityId::Invalid())
        {
            nodes.push_back({.kind = kind, .target = target});
        }
    }

    void operator()(const taskdata::Goto& task)
    {
        addPos(Kind::Goto, task.config.target.pos);
    }
    void operator()(const taskdata::UniversePatrol& task)
    {
        if (task.state.initialized)
        {
            addPos(Kind::Patrol, task.state.randomPos);
        }
    }
    void operator()(const taskdata::SectorPatrol& task)
    {
        if (task.state.initialized)
        {
            addPos(Kind::Patrol, task.state.randomPos);
        }
    }
    void operator()(const taskdata::Patrol& task)
    {
        const auto& points = task.config.wayPoints;
        const size_t current = task.state.currentWayPointIndex;
        for (size_t i = current; i < points.size(); ++i)
        {
            addPos(Kind::Patrol, points[i].pos);
        }
        if (task.config.loop && points.size() > 1)
        {
            // Back to the current one, this closes the loop
            for (size_t i = 0; i <= current && i < points.size(); ++i)
            {
                addPos(Kind::Patrol, points[i].pos);
            }
        }
    }
    void operator()(const taskdata::CollectItem& task)
    {
        addPos(Kind::Collect, task.config.pos);
    }
    void operator()(const taskdata::SectorCollect& task)
    {
        if (task.state.collect)
        {
            (*this)(*task.state.collect);
        }
    }
    void operator()(const taskdata::SectorMine& task)
    {
        addTarget(Kind::Mine, task.state.asteroid);
    }
    void operator()(const taskdata::Mine& task)
    {
        addTarget(Kind::Mine,
                  task.state.initialized ? task.state.current
                                         : task.config.asteroid);
    }
    void operator()(const taskdata::SectorSalvage& task)
    {
        addTarget(Kind::Salvage, task.state.wreck);
    }
    void operator()(const taskdata::Salvage& task)
    {
        addTarget(Kind::Salvage, task.config.wreck);
    }
    void operator()(const taskdata::SectorRepair& task)
    {
        addTarget(Kind::Repair, task.state.target);
    }
    void operator()(const taskdata::Repair& task)
    {
        addTarget(Kind::Repair, task.config.target);
    }
    void operator()(const taskdata::SectorResupply& task)
    {
        addTarget(Kind::Resupply, task.state.target);
    }
    void operator()(const taskdata::Resupply& task)
    {
        addTarget(Kind::Resupply, task.config.target);
    }
    void operator()(const taskdata::Follow& task)
    {
        addTarget(Kind::Follow, task.config.target);
    }
    void operator()(const taskdata::Attack& task)
    {
        addTarget(Kind::Attack, task.config.target);
    }
    void operator()(const taskdata::Defend& task)
    {
        addTarget(Kind::Attack, task.config.target);
    }
    void operator()(const taskdata::Hunt& task)
    {
        if (task.state.attack)
        {
            (*this)(*task.state.attack);
        }
    }
    void operator()(const taskdata::Escort& task)
    {
        if (task.state.hunt)
        {
            (*this)(*task.state.hunt);
            return;  // the superior does not exist anymore
        }
        if (task.state.attack)
        {
            (*this)(*task.state.attack);
        }
        if (task.state.support)
        {
            addTarget(task.state.support->job.kind == support::Kind::Repair
                          ? Kind::Repair
                          : Kind::Resupply,
                      task.state.support->state.target);
        }
        addTarget(Kind::Escort, task.config.superior);
    }
    void operator()(const taskdata::Idle&) {}
    void operator()(const taskdata::Flee&) {}
    void operator()(const taskdata::DebugLog&) {}
    void operator()(const taskdata::Turret&) {}
};

}  // namespace

std::vector<Node> collectTaskNodes(const TaskStack& stack,
                                   const def::SectorPos& coords)
{
    std::vector<Node> nodes;
    NodeCollector collector{.nodes = nodes, .coords = coords};
    stack.forEachTask([&collector](const taskdata::TaskData& task)
                      { std::visit(collector, task); });
    if (nodes.size() > taskpath::kMaxNodes)
    {
        nodes.resize(taskpath::kMaxNodes);
    }
    return nodes;
}

}  // namespace ai
