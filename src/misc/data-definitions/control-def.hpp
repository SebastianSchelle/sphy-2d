#ifndef CONTROL_DEF_HPP
#define CONTROL_DEF_HPP

#include <std-inc.hpp>

namespace def
{

struct ThirdPersonControl
{
    using ControlFlags = uint32_t;
    static constexpr ControlFlags FLG_FIRE_WEAPONS = 1 << 0;
    static constexpr ControlFlags FLG_DRIVE_MANUAL = 1 << 1;
    static constexpr ControlFlags FLG_TURN_MANUAL = 1 << 2;
    // Use turnRate instead of torque, only together with FLG_TURN_MANUAL
    static constexpr ControlFlags FLG_TURN_RATE = 1 << 3;

    vec2 thrust = vec2(0.0f, 0.0f);
    vec2 ptrPos = vec2(0.0f, 0.0f);
    float torque = 0.0f;    // -1..1
    float turnRate = 0.0f;  // [rad/s]
    ControlFlags flags = 0;
    // Number of the last release by the server. Older controls, which were
    // still on their way, are ignored.
    uint8_t releaseId = 0;

    /** A task controls the ship, until the player steers again */
    void release(uint8_t id)
    {
        *this = {.ptrPos = ptrPos, .releaseId = id};
    }

    void acc()
    {
        thrust.y = 1.0f;
        flags |= FLG_DRIVE_MANUAL;
    }

    void stopAcc()
    {
        if (thrust.y > 0.0f)
        {
            thrust.y = 0.0f;
        }
    }

    void dec()
    {
        thrust.y = -1.0f;
        flags |= FLG_DRIVE_MANUAL;
    }

    void stopDec()
    {
        if (thrust.y < 0.0f)
        {
            thrust.y = 0.0f;
        }
    }

    void rotateCCW()
    {
        torque = -1.0f;
        flags |= FLG_TURN_MANUAL;
        flags &= ~FLG_TURN_RATE;
    }

    void stopRotateCCW()
    {
        if (torque < 0.0f)
        {
            torque = 0.0f;
        }
    }

    void rotateCW()
    {
        torque = 1.0f;
        flags |= FLG_TURN_MANUAL;
        flags &= ~FLG_TURN_RATE;
    }

    void stopRotateCW()
    {
        if (torque > 0.0f)
        {
            torque = 0.0f;
        }
    }

    void strafeLeft()
    {
        thrust.x = 1.0f;
        flags |= FLG_DRIVE_MANUAL;
    }

    void stopStrafeLeft()
    {
        if (thrust.x > 0.0f)
        {
            thrust.x = 0.0f;
        }
    }

    void strafeRight()
    {
        thrust.x = -1.0f;
        flags |= FLG_DRIVE_MANUAL;
    }

    void stopStrafeRight()
    {
        if (thrust.x < 0.0f)
        {
            thrust.x = 0.0f;
        }
    }

    void fire()
    {
        flags |= FLG_FIRE_WEAPONS;
    }

    void stopFire()
    {
        flags &= ~FLG_FIRE_WEAPONS;
    }
};

/** Flies a ship with one stick: forward and turn, or strafe instead of turn */
class DriveStick
{
  public:
    explicit DriveStick(ThirdPersonControl& ctrl) : ctrl(ctrl) {}

    /** @param rate  with the full stick [rad/s] */
    void setMaxTurnRate(float rate)
    {
        maxTurnRate = rate;
    }

    /** @param value  -1..1, right is positive */
    void setX(float value)
    {
        if (value == x)
        {
            return;  // not used, the keys may be in control
        }
        checkRelease();
        x = value;
        if (isBlocked())
        {
            return;
        }
        // Same directions as rotateCW() and strafeRight()
        if (strafe)
        {
            ctrl.thrust.x = -x;
            ctrl.flags |= ThirdPersonControl::FLG_DRIVE_MANUAL;
        }
        else
        {
            // Torque would accelerate the rotation for as long as the stick is
            // held, even if it is only moved a bit
            ctrl.turnRate = x * maxTurnRate;
            ctrl.flags |= ThirdPersonControl::FLG_TURN_MANUAL
                          | ThirdPersonControl::FLG_TURN_RATE;
        }
    }

    /** @param value  -1..1, forward is positive */
    void setY(float value)
    {
        if (value == y)
        {
            return;
        }
        checkRelease();
        y = value;
        if (isBlocked())
        {
            return;
        }
        ctrl.thrust.y = value;
        ctrl.flags |= ThirdPersonControl::FLG_DRIVE_MANUAL;
    }

    /** Moves the current position of the stick from turn to strafe or back */
    void setStrafe(bool enable)
    {
        if (enable == strafe)
        {
            return;
        }
        const float value = x;
        setX(0.0f);
        strafe = enable;
        setX(value);
    }

  private:
    /**
     * If the stick is held during a release of the control, it has to be
     * centered once. Else it would take the control back at once.
     */
    void checkRelease()
    {
        if (releaseId != ctrl.releaseId)
        {
            releaseId = ctrl.releaseId;
            blocked = x != 0.0f || y != 0.0f;
        }
    }
    bool isBlocked()
    {
        const bool result = blocked;
        blocked = blocked && (x != 0.0f || y != 0.0f);
        return result;
    }

    ThirdPersonControl& ctrl;
    uint8_t releaseId = 0;
    bool blocked = false;
    float maxTurnRate = 1.8f;
    bool strafe = false;
    float x = 0.0f;
    float y = 0.0f;
};

#define SER_THIRD_PERSON_CONTROL                                               \
    s.value4b(o.flags);                                                        \
    s.value1b(o.releaseId);                                                    \
    SOBJ(o.thrust);                                                            \
    s.value4b(o.turnRate);                                                     \
    s.value4b(o.torque);                                                       \
    s.object(o.ptrPos);
EXT_SER(ThirdPersonControl, SER_THIRD_PERSON_CONTROL)
EXT_DES(ThirdPersonControl, SER_THIRD_PERSON_CONTROL)

}  // namespace def

EXT_FMT(def::ThirdPersonControl, "thrust: {}, torque: {}, ptrPos: {}", o.thrust, o.torque, o.ptrPos);

#endif