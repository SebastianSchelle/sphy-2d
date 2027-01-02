#ifndef TASK_SYSTEM_HPP
#define TASK_SYSTEM_HPP

#include <free-vector.hpp>
#include <ptr-handle.hpp>
#include <std-inc.hpp>
#include <target-list.hpp>
#include <task-attack.hpp>
#include <task-basic.hpp>
#include <task-collect.hpp>
#include <task-defend.hpp>
#include <task-escort.hpp>
#include <task-hunt.hpp>
#include <task-mine.hpp>
#include <task-salvage.hpp>
#include <task-support.hpp>
#include <task-turret.hpp>
#include <task.hpp>

namespace ai
{

namespace taskdata
{
using TaskData = std::variant<Idle,
                              UniversePatrol,
                              SectorPatrol,
                              Patrol,
                              Goto,
                              CollectItem,
                              Follow,
                              Attack,
                              Defend,
                              Flee,
                              Hunt,
                              Escort,
                              SectorMine,
                              Mine,
                              SectorSalvage,
                              Salvage,
                              SectorCollect,
                              SectorRepair,
                              Repair,
                              SectorResupply,
                              Resupply,
                              DebugLog,
                              Turret>;
}  // namespace taskdata

class TaskStack
{
  public:
    TaskStack(const taskdata::TaskData& defaultTask = taskdata::Idle());
    ~TaskStack();

    TaskFunResult runTask(TaskFunArgs* args);
    void addTaskFirst(const taskdata::TaskData& task);
    void addTaskLast(const taskdata::TaskData& task);
    void addTaskReplaceAll(const taskdata::TaskData& task);
    void setDefaultTask(const taskdata::TaskData& defaultTask);
    /** Also ends the last default task if it is already running */
    void replaceDefaultTask(const taskdata::TaskData& defaultTask);
    /** nullptr if there is only the default task, which is not started yet */
    taskdata::TaskData* getCurrentTask()
    {
        return tasks.empty() ? nullptr : &tasks.back();
    }
    /** Without the default task if it is not started yet. Last one: current */
    const vector<taskdata::TaskData>& getTasks() const
    {
        return tasks;
    }
    const taskdata::TaskData& getDefaultTask() const
    {
        return defaultTask;
    }
    /**
     * In the order of execution, the current one first. The default task is the
     * last one, except if it is already running.
     */
    template <typename F> void forEachTask(F&& function) const
    {
        bool defaultRuns = false;
        for (auto it = tasks.rbegin(); it != tasks.rend(); ++it)
        {
            defaultRuns |= it->index() == defaultTask.index();
            function(*it);
        }
        if (!defaultRuns)
        {
            function(defaultTask);
        }
    }

  private:
    taskdata::TaskData defaultTask;
    vector<taskdata::TaskData> tasks;
    TaskWatchdog watchdog;  // of the current task

    bool isTimedOut(TaskFunArgs* args);
    void popTask();
};
using TaskStackHandle = typename con::FreeVec<TaskStack>::Handle;

class TaskSystem
{
  public:
    TaskSystem();
    ~TaskSystem();

    TaskStackHandle
    createTaskStack(const taskdata::TaskData& defaultTask = taskdata::Idle());

    TaskStack* getTaskStack(TaskStackHandle handle);
    TaskFunResult runTask(TaskStackHandle stackHandle, TaskFunArgs* args);
    void addTaskFirst(TaskStackHandle stackHandle,
                      const taskdata::TaskData& task);
    void addTaskLast(TaskStackHandle stackHandle,
                     const taskdata::TaskData& task);
    void addTaskReplaceAll(TaskStackHandle stackHandle,
                           const taskdata::TaskData& task);
    TaskStackHandle moveTaskStackTo(TaskStackHandle stackHandle,
                                    TaskSystem& targetSystem);
    void destroyTaskStack(TaskStackHandle stackHandle);
    /** For findEnemy(), the tasks of a sector run one after another */
    TargetList& getTargets()
    {
        return targets;
    }

  private:
    con::FreeVec<TaskStack> taskStacks;
    TargetList targets;
};


}  // namespace ai

#endif
