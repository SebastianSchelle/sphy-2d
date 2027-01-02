#ifndef COMP_AI_HPP
#define COMP_AI_HPP

#include <std-inc.hpp>

namespace ecs
{

struct Ai
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "ai";

    GenericHandle32 stackHandle = GenericHandle32::Invalid();
    uint32_t nextRunFrame = 0;  // 0: not scheduled yet
    bool active = true;
    uint32_t nextReaction = 0;  // frame, see ai::react(). Not saved
};

#define SER_AI                                                                   \
    SOBJ(o.stackHandle);                                                         \
    S4b(o.nextRunFrame);
EXT_SER(Ai, SER_AI)
EXT_DES(Ai, SER_AI)

}  // namespace ecs

EXT_FMT(ecs::Ai, "stackHandle: {}, nextRunFrame: {}", o.stackHandle, o.nextRunFrame);

#endif