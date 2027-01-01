#include "work-distributor.hpp"

namespace sthread
{

WorkDistributor::WorkDistributor() {};

WorkDistributor::~WorkDistributor()
{
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        stopRequested = true;
        awake = true;
    }
    stateCv.notify_all();
    for (auto& t : threads)
    {
        if (t.joinable())
        {
            t.join();
        }
    }
}

void WorkDistributor::init(int numThreads)
{
    // All of them first, the threads must not see a vector which still grows
    for (int i = 0; i < numThreads; i++)
    {
        workQueues.push_back(ConcurrentQueue<WorkFunction>());
    }
    for (int i = 0; i < numThreads; i++)
    {
        threads.push_back(std::thread(&WorkDistributor::run, this, i));
    }
}

void WorkDistributor::awaken()
{
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        awake = true;
    }
    stateCv.notify_all();
}

void WorkDistributor::suspend()
{
    std::lock_guard<std::mutex> lock(stateMutex);
    awake = false;
}

void WorkDistributor::addWork(WorkFunction work, int preferredThreadId)
{
    if (workQueues.empty())
    {
        return;
    }

    int queueIdx = preferredThreadId;
    if (queueIdx < 0 || queueIdx >= static_cast<int>(workQueues.size()))
    {
        queueIdx = static_cast<int>(nextQueueIdx % workQueues.size());
        nextQueueIdx++;
    }

    pendingTasks.fetch_add(1, std::memory_order_release);
    workQueues[queueIdx].enqueue(std::move(work));
    bool notify;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        notify = awake;  // else awaken() does it
    }
    if (notify)
    {
        // All, as only the thread of the queue can do it
        stateCv.notify_all();
    }
}

void WorkDistributor::run(int threadId)
{
    while (true)
    {
        WorkFunction work;
        if (workQueues[threadId].try_dequeue(work))
        {
            work();
            const size_t before =
                pendingTasks.fetch_sub(1, std::memory_order_acq_rel);
            if (before == 1)
            {
                std::lock_guard<std::mutex> g(stateMutex);
                stateCv.notify_all();
            }
            continue;
        }

        std::unique_lock<std::mutex> lock(stateMutex);
        stateCv.wait(lock,
                     [this, threadId]()
                     {
                         // Not pendingTasks: threads without work would run in
                         // circles and slow down the others until all of them
                         // are ready
                         return stopRequested
                                || (awake
                                    && workQueues[threadId].size_approx() > 0);
                     });
        if (stopRequested)
        {
            return;
        }
    }
}

void WorkDistributor::waitForEmptyQueues()
{
    std::unique_lock<std::mutex> lock(stateMutex);
    stateCv.wait(lock,
                 [this]()
                 { return pendingTasks.load(std::memory_order_acquire) == 0; });
}

size_t WorkDistributor::getThreadCount() const
{
    return threads.size();
}

}  // namespace sthread