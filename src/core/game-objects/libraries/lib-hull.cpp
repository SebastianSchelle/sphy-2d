#include <lib-hull.hpp>

namespace gobj
{

namespace
{

constexpr const char* kHullVolumeYamlKeys[static_cast<size_t>(
    ItemStorageType::NumStorageTypes)] = {
    "volume-container-s",
    "volume-container-l",
    "volume-tank",
    "volume-bulk",
};

}  // namespace

def::ShipClass inferShipClassFromColliderExtents(float width, float length)
{
    for (size_t i = 0; i < static_cast<size_t>(def::ShipClass::NumShipClasses); ++i)
    {
        if (width <= def::ShipClassMaxWidth[i] && length <= def::ShipClassMaxLength[i])
        {
            return static_cast<def::ShipClass>(i);
        }
    }
    return def::ShipClass::Titan;
}

def::ShipClass inferShipClassFromColliderVertices(const vector<vec2>& vertices)
{
    const vec2 ext = smath::colliderLocalExtents(vertices);
    return inferShipClassFromColliderExtents(ext.x, ext.y);
}

def::ShipClass inferShipClassFromCollider(const Collider* collider)
{
    if (collider == nullptr)
    {
        return def::ShipClass::Titan;
    }
    return inferShipClassFromColliderVertices(collider->vertices);
}

void applyColliderDerivedHullStats(Hull& hull, const Collider* collider)
{
    const vec2 ext =
        collider != nullptr ? smath::colliderLocalExtents(collider->vertices)
                            : vec2(0.5f, 0.5f);
    hull.size = ext;
    hull.shipClass = inferShipClassFromCollider(collider);
    hull.inertiaMassFactor =
        smath::approximateInertiaMassFactor(hull.size.x, hull.size.y);
    hull.inertia = smath::approximateInertia(hull.mass, hull.size.x, hull.size.y);
}

Hull Hull::fromYaml(const YAML::Node& node,
                    const con::ItemLib<gobj::Textures>& texturesLib,
                    con::ItemLib<gobj::Collider>& colliderLib,
                    const con::ItemLib<gobj::Race>& raceLib)
{
    Hull hull;
    TRY_YAML_DICT(hull.name, node["name"], "");
    TRY_YAML_DICT(hull.description, node["description"], "");
    hull.race = readRace(node, raceLib);
    TRY_YAML_DICT(hull.hullpoints, node["hullpoints"], 100.0f);
    TRY_YAML_DICT(hull.shieldpoints, node["shieldpoints"], 0.0f);
    TRY_YAML_DICT(hull.mass, node["mass"], 1.0f);
    TRY_YAML_DICT(hull.internalGyroTorque, node["internal-gyro-torque"], 10000.0f);
    TRY_YAML_DICT(hull.internalVolume, node["internal-volume"], 0.0f);
    for (const auto& exhaustNode : node["reverse-exhausts"])
    {
        hull.reverseExhausts.push_back(exhaustNode.as<vec2>());
    }
    for (const auto& logoNode : node["faction-logos"])
    {
        LogoSpot spot;
        TRY_YAML_DICT(spot.pos, logoNode["pos"], spot.pos);
        TRY_YAML_DICT(spot.size, logoNode["size"], spot.size);
        float rotDeg = 0.0f;
        TRY_YAML_DICT(rotDeg, logoNode["rot"], 0.0f);
        spot.rot = smath::degToRad(rotDeg);
        hull.logoSpots.push_back(spot);
    }
    string texturesName = "";
    TRY_YAML_DICT(texturesName, node["textures"], "");
    if (texturesName != "")
    {
        hull.textures = texturesLib.getHandle(texturesName);
    }
    string colliderName = "";
    TRY_YAML_DICT(colliderName, node["collider"], "");
    if (colliderName != "")
    {
        hull.collider = colliderLib.getHandle(colliderName);
    }
    applyColliderDerivedHullStats(
        hull,
        hull.collider.isValid() ? colliderLib.getItem(hull.collider) : nullptr);
    for (size_t i = 0; i < static_cast<size_t>(ItemStorageType::NumStorageTypes); ++i)
    {
        if (node[kHullVolumeYamlKeys[i]])
        {
            float parsed = 0.0f;
            TRY_YAML_DICT(parsed, node[kHullVolumeYamlKeys[i]], 0.0f);
            hull.volume[i] = parsed;
        }
    }
    // For the fuel, without it a ship can not move
    constexpr float kMinTank = 5.0f;
    auto& tank = hull.volume[static_cast<size_t>(ItemStorageType::Tank)];
    tank = std::max(tank, kMinTank);
    if (node["slots"])
    {
        for (const auto& slotNode : node["slots"])
        {
            ModuleSlot slot;
            std::string modTypeStr;
            TRY_YAML_DICT(
                modTypeStr, slotNode["mod-type"], "ThrusterMainS_Common");
            slot.type =
                magic_enum::enum_cast<ModuleSlotType>(modTypeStr).value();
            TRY_YAML_DICT(slot.pos, slotNode["pos"], vec2(0.0f, 0.0f));
            float rotDeg = 0.0f;
            TRY_YAML_DICT(rotDeg, slotNode["rot"], 0.0f);
            slot.rot = smath::degToRad(rotDeg);
            if (moduleSlotTypeHasAngleLimits(slot.type))
            {
                float minAngleDeg = -180.0f;
                float maxAngleDeg = 180.0f;
                TRY_YAML_DICT(minAngleDeg, slotNode["min-angle"], minAngleDeg);
                TRY_YAML_DICT(maxAngleDeg, slotNode["max-angle"], maxAngleDeg);
                if (minAngleDeg < -180.0f || minAngleDeg > 0.0f
                    || maxAngleDeg < 0.0f || maxAngleDeg > 180.0f)
                {
                    LG_W(
                        "Angle limits [{}, {}] of slot {} invalid, expected "
                        "-180 <= min-angle <= 0 <= max-angle <= 180; clamping",
                        minAngleDeg,
                        maxAngleDeg,
                        hull.slots.size());
                    minAngleDeg = std::clamp(minAngleDeg, -180.0f, 0.0f);
                    maxAngleDeg = std::clamp(maxAngleDeg, 0.0f, 180.0f);
                }
                slot.minAngle = smath::degToRad(minAngleDeg);
                slot.maxAngle = smath::degToRad(maxAngleDeg);
            }
            hull.slots.push_back(slot);
        }
    }
    return hull;
}

}  // namespace gobj
