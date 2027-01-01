#ifndef UI_RIGHT_STICK_HPP
#define UI_RIGHT_STICK_HPP

#include <std-inc.hpp>

namespace ui
{

/** Moves the crosshair, or zooms while the button of the zoom is held */
class RightStick
{
  public:
    void setX(float value)
    {
        pos.x = value;
        update();
    }
    /** Up is positive */
    void setY(float value)
    {
        pos.y = value;
        update();
    }
    void setZoomMode(bool active)
    {
        zoomMode = active;
        aimLocked = true;
        update();
    }

    /** Like the stick, up is positive */
    vec2 getAim() const
    {
        return aimLocked ? vec2(0.0f, 0.0f) : pos;
    }
    /** -1..1, positive: closer */
    float getZoom() const
    {
        return zoomMode ? pos.y : 0.0f;
    }

  private:
    void update()
    {
        if (!zoomMode && pos == vec2(0.0f, 0.0f))
        {
            aimLocked = false;
        }
    }

    vec2 pos = vec2(0.0f, 0.0f);
    bool zoomMode = false;
    // After the zoom until the stick is centered, so the crosshair stays still
    // if the button is released first
    bool aimLocked = false;
};

}  // namespace ui

#endif
