#ifndef FORMATION_DEF_HPP
#define FORMATION_DEF_HPP

#include <magic_enum/magic_enum.hpp>
#include <std-inc.hpp>

namespace def
{

/** Arrangement of ships around a parent, which looks into the direction +y */
enum class FormationType : uint8_t
{
    Wedge,   // V behind the parent, alternating right and left
    Column,  // one after another behind the parent
    Line,    // side by side with the parent, alternating right and left
    NumFormationTypes,
};

/** All distances are between the centers [m] */
struct Formation
{
    FormationType type = FormationType::Wedge;
    float leadDist = 50.0f;  // from the parent to the first ship of a row
    float spacing = 50.0f;   // between the following ones

    /**
     * Large enough for all ships.
     * @param parentSize, maxSize  radius of the parent and of the largest ship
     * @param margin               free space between two ships
     */
    static Formation
    fromSizes(FormationType type, float parentSize, float maxSize, float margin)
    {
        return {.type = type,
                .leadDist = parentSize + maxSize + margin,
                .spacing = 2.0f * maxSize + margin};
    }
};

/** Position of the slot k = 0, 1, ... relative to the parent, in its space */
inline vec2 calcFormationOffset(const Formation& formation, uint32_t k)
{
    const auto rowDist = [&](uint32_t row)
    { return formation.leadDist + float(row) * formation.spacing; };
    const float side = k % 2 == 0 ? 1.0f : -1.0f;
    switch (formation.type)
    {
        case FormationType::Column:
            return vec2(0.0f, -rowDist(k));
        case FormationType::Line:
            return vec2(side * rowDist(k / 2), 0.0f);
        case FormationType::Wedge:
        default:
        {
            constexpr float kDiag = 0.70710678f;  // 45 deg
            return kDiag * rowDist(k / 2) * vec2(side, -1.0f);
        }
    }
}

/** Position of the slot k in the world */
inline vec2 calcFormationSlot(const Formation& formation,
                              uint32_t k,
                              const vec2& parentPos,
                              float parentRot)
{
    return parentPos
           + smath::rotateVec2(calcFormationOffset(formation, k), parentRot);
}

}  // namespace def

EXT_FMT(def::FormationType, "{}", magic_enum::enum_name(o));

#endif  // FORMATION_DEF_HPP
