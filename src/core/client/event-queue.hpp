#ifndef EVENT_QUEUE_HPP
#define EVENT_QUEUE_HPP

#include <functional>
#include <game-event.hpp>
#include <map>

namespace sphyc
{

/**
 * Holds received events until their server time is rendered. Events may be
 * received in any order. Events with the same time keep the received order.
 */
class EventQueue
{
  public:
    void push(const event::Event& ev)
    {
        events.emplace(ev.time, ev);
    }
    /** Removes all events up to time and passes them to clb, oldest first */
    void popUntil(long time, const std::function<void(const event::Event&)>& clb)
    {
        while (!events.empty() && events.begin()->first <= time)
        {
            const auto node = events.extract(events.begin());
            clb(node.mapped());
        }
    }
    void clear()
    {
        events.clear();
    }
    size_t size() const
    {
        return events.size();
    }

  private:
    std::multimap<long, event::Event> events;
};

}  // namespace sphyc

#endif
