#ifndef TASK_SYSTEM_HPP
#define TASK_SYSTEM_HPP

#include <free-vector.hpp>
#include <ptr-handle.hpp>
#include <std-inc.hpp>
#include <task-attack.hpp>
#include <task-basic.hpp>
#include <task-hunt.hpp>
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
                              Hunt,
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
    /** nullptr if there is only the default task, which is not started yet */
    taskdata::TaskData* getCurrentTask()
    {
        return tasks.empty() ? nullptr : &tasks.back();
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

  private:
    con::FreeVec<TaskStack> taskStacks;
};


}  // namespace ai

#endif
