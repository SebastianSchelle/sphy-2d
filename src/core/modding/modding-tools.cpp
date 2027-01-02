#include "modding-tools.hpp"
#include "texture.hpp"
#include <algorithm>
#include <bimg/bimg.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <cctype>
#include <cmath>
#include <fstream>
#include <magic_enum/magic_enum.hpp>
#include <optional>
#include <render-engine.hpp>
#include <save-file-dialog.hpp>
#include <std-inc.hpp>
#include <user-interface.hpp>
#include <yaml-cpp/yaml.h>

namespace modding
{
namespace
{

constexpr uint32_t kSelectionTintAbgr = 0xff50ff80u;
constexpr float kModdingPasteNudgeWorld = 0.5f;
/** Extra size on each axis: fractional + world add (matches ~0.25/zoom at
 * default zoom 2). */
constexpr float kModdingTexDrawOverlapFrac = 0.004f;
constexpr float kModdingTexDrawOverlapAddWorld = 0.125f;
/** Shift-snap: align selected rotation to nearest multiple of this (degrees).
 */
constexpr float kTextureShiftSnapAngleStepDeg = 90.f;
/** When true, texture bounds[2:4] in YAML include bleed; editor keeps logical
 * sizes. */
constexpr const char* kYamlTextureBoundsBleedKey = "texture-bounds-bleed";

/** Editor displays metric tons; game/libs store mass × this factor. */
constexpr float kModdingGameMassPerTon = 1000.0f;
/** Editor displays k(t·m²); game/libs store inertia × this factor. */
constexpr float kModdingGameInertiaPerK = 1000.0f;
/** Editor displays MN; game/libs store thrust (N) × this factor. */
constexpr float kModdingGameThrustPerMN = 1.0e6f;
/** Editor displays kN·m; game/libs store torque (N·m) × this factor. */
constexpr float kModdingGameTorquePerKNm = 1000.0f;

void parseModdingMassTonsString(const string& tonsStr, float& gameMassOut)
{
    float tons = 0.0f;
    tryParseFloat(tonsStr, tons);
    gameMassOut = tons * kModdingGameMassPerTon;
}

void formatModdingMassTonsString(float gameMass, string& tonsStr)
{
    floatToString(gameMass / kModdingGameMassPerTon, tonsStr, 2);
}

void parseModdingInertiaKString(const string& inertiaKStr,
                                float& gameInertiaOut)
{
    float inertiaK = 0.0f;
    tryParseFloat(inertiaKStr, inertiaK);
    gameInertiaOut = inertiaK * kModdingGameInertiaPerK;
}

void formatModdingInertiaKString(float gameInertia, string& inertiaKStr)
{
    floatToString(gameInertia / kModdingGameInertiaPerK, inertiaKStr, 2);
}

void parseModdingThrustMNString(const string& thrustMNStr, float& gameThrustOut)
{
    float thrustMN = 0.0f;
    tryParseFloat(thrustMNStr, thrustMN);
    gameThrustOut = thrustMN * kModdingGameThrustPerMN;
}

void formatModdingThrustMNString(float gameThrust, string& thrustMNStr)
{
    floatToString(gameThrust / kModdingGameThrustPerMN, thrustMNStr, 2);
}

void parseModdingTorqueKNmString(const string& torqueKNmStr,
                                 float& gameTorqueOut)
{
    float torqueKNm = 0.0f;
    tryParseFloat(torqueKNmStr, torqueKNm);
    gameTorqueOut = torqueKNm * kModdingGameTorquePerKNm;
}

void formatModdingTorqueKNmString(float gameTorque, string& torqueKNmStr)
{
    floatToString(gameTorque / kModdingGameTorquePerKNm, torqueKNmStr, 2);
}

constexpr const char* kModuleStorageVolumeYamlKeys[static_cast<size_t>(
    gobj::ItemStorageType::NumStorageTypes)] = {
    "volume-container-s",
    "volume-container-l",
    "volume-tank",
    "volume-bulk",
};

constexpr const char* kStationStorageCapYamlKeys[static_cast<size_t>(
    gobj::ItemStorageType::NumStorageTypes)] = {
    "cap-container-s",
    "cap-container-l",
    "cap-tank",
    "cap-bulk",
};

constexpr const char* kTurretTypeYamlKey = "turret-type";
constexpr const char* kTurretProjectileYamlKey = "projectile";
constexpr const char* kTurretMissileYamlKey = "missile";
constexpr const char* kTurretNumBarrelsYamlKey = "num-barrels";
constexpr const char* kTurretRotSpeedYamlKey = "rot-speed";
constexpr const char* kTurretBeamColorYamlKey = "beam-color";
constexpr const char* kTurretArcColorYamlKey = "arc-color";
constexpr const char* kModuleBaseTextureYamlKey = "base-texture";
constexpr const char* kModuleTopTextureYamlKey = "top-texture";
constexpr const char* kTurretExitsYamlKey = "barrel-exits";

bool moddingModeUsesTextures(modding::ModdingToolsMode mode)
{
    switch (mode)
    {
        case modding::ModdingToolsMode::Hull:
        case modding::ModdingToolsMode::Module:
        case modding::ModdingToolsMode::StationPart:
        case modding::ModdingToolsMode::Projectile:
        case modding::ModdingToolsMode::Missile:
        case modding::ModdingToolsMode::Asteroid:
            return true;
        default:
            return false;
    }
}

bool moddingModeUsesCollider(modding::ModdingToolsMode mode)
{
    switch (mode)
    {
        case modding::ModdingToolsMode::Hull:
        case modding::ModdingToolsMode::StationPart:
        case modding::ModdingToolsMode::Projectile:
        case modding::ModdingToolsMode::Missile:
        case modding::ModdingToolsMode::Asteroid:
            return true;
        default:
            return false;
    }
}

bool moddingModeUsesConnectors(modding::ModdingToolsMode mode)
{
    return mode == modding::ModdingToolsMode::StationPart;
}

bool moddingModeIsActive(modding::ModdingToolsMode mode)
{
    return mode != modding::ModdingToolsMode::None;
}

bool tryParseUint32Text(const string& s, uint32_t& out)
{
    try
    {
        size_t pos = 0;
        const unsigned long parsed = std::stoul(s, &pos, 0);
        if (pos != s.size())
        {
            return false;
        }
        out = static_cast<uint32_t>(parsed);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void parseStorageVolumesInfoStrings(StorageVolumesInfo& volumes)
{
    tryParseFloat(volumes.containerS, volumes.containerSVal);
    tryParseFloat(volumes.containerL, volumes.containerLVal);
    tryParseFloat(volumes.tank, volumes.tankVal);
    tryParseFloat(volumes.bulk, volumes.bulkVal);
    floatToString(volumes.containerSVal, volumes.containerS, 2);
    floatToString(volumes.containerLVal, volumes.containerL, 2);
    floatToString(volumes.tankVal, volumes.tank, 2);
    floatToString(volumes.bulkVal, volumes.bulk, 2);
}

void loadModuleStorageVolumesFromYaml(const YAML::Node& dataNode,
                                      StorageVolumesInfo& volumes)
{
    volumes = StorageVolumesInfo{};
    if (!dataNode || !dataNode.IsMap())
    {
        return;
    }

    float* vals[] = {&volumes.containerSVal,
                     &volumes.containerLVal,
                     &volumes.tankVal,
                     &volumes.bulkVal};
    string* strs[] = {
        &volumes.containerS, &volumes.containerL, &volumes.tank, &volumes.bulk};

    bool anyPerType = false;
    for (size_t i = 0;
         i < static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes);
         ++i)
    {
        if (dataNode[kModuleStorageVolumeYamlKeys[i]])
        {
            anyPerType = true;
            *vals[i] = dataNode[kModuleStorageVolumeYamlKeys[i]].as<float>();
            floatToString(*vals[i], *strs[i], 2);
        }
    }

    if (!anyPerType && dataNode["volume"])
    {
        const float legacy = dataNode["volume"].as<float>();
        for (size_t i = 0;
             i < static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes);
             ++i)
        {
            *vals[i] = legacy;
            floatToString(*vals[i], *strs[i], 2);
        }
    }
}

void writeModuleStorageVolumesToYaml(YAML::Node& dataNode,
                                     const StorageVolumesInfo& volumes)
{
    dataNode["volume-container-s"] = volumes.containerSVal;
    dataNode["volume-container-l"] = volumes.containerLVal;
    dataNode["volume-tank"] = volumes.tankVal;
    dataNode["volume-bulk"] = volumes.bulkVal;
}

void loadStationStorageVolumesFromYaml(const YAML::Node& dataNode,
                                       StorageVolumesInfo& volumes)
{
    volumes = StorageVolumesInfo{};
    if (!dataNode || !dataNode.IsMap())
    {
        return;
    }

    float* vals[] = {&volumes.containerSVal,
                     &volumes.containerLVal,
                     &volumes.tankVal,
                     &volumes.bulkVal};
    string* strs[] = {
        &volumes.containerS, &volumes.containerL, &volumes.tank, &volumes.bulk};

    bool anyPerType = false;
    for (size_t i = 0;
         i < static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes);
         ++i)
    {
        if (dataNode[kStationStorageCapYamlKeys[i]])
        {
            anyPerType = true;
            *vals[i] = dataNode[kStationStorageCapYamlKeys[i]].as<float>();
            floatToString(*vals[i], *strs[i], 2);
        }
    }

    if (!anyPerType && dataNode["volume"])
    {
        const float legacy = dataNode["volume"].as<float>();
        for (size_t i = 0;
             i < static_cast<size_t>(gobj::ItemStorageType::NumStorageTypes);
             ++i)
        {
            *vals[i] = legacy;
            floatToString(*vals[i], *strs[i], 2);
        }
    }
}

void writeStationStorageVolumesToYaml(YAML::Node& dataNode,
                                      const StorageVolumesInfo& volumes)
{
    dataNode["cap-container-s"] = volumes.containerSVal;
    dataNode["cap-container-l"] = volumes.containerLVal;
    dataNode["cap-tank"] = volumes.tankVal;
    dataNode["cap-bulk"] = volumes.bulkVal;
}

constexpr uint32_t kColliderDotSize = 3.0f;
constexpr uint32_t kColliderColor = 0xff40c0ffu;
constexpr float kColliderPickR = 4.0f;
constexpr float kConnectorPickR = 4.0f;

/** Quantize `targetDeg` to nearest `stepDeg` multiple, then pick the
 * 360°-equivalent closest to `selectedDeg`. */
float snapAlignedTextureRotationDeg(float targetDeg,
                                    float selectedDeg,
                                    float stepDeg)
{
    float selDeg = fmodf(selectedDeg, 360.f);
    float tarDeg = fmodf(targetDeg, 360.f);
    float angleError = smath::radToDeg(
        smath::angleError(smath::degToRad(tarDeg), smath::degToRad(selDeg)));
    float angleErr = fmodf(angleError, 90.0f);
    if (angleErr > 45.0f)
    {
        angleErr -= 90.0f;
    }
    else if (angleErr < -45.0f)
    {
        angleErr += 90.0f;
    }
    return selectedDeg + angleErr;
}
constexpr uint8_t kColliderAlphaThreshold = 128;
constexpr int kColliderImageSampleStride = 4;

bool pastDragDeadzone(glm::vec2 pressWorld,
                      glm::vec2 nowWorld,
                      float zoom,
                      float dragThresholdCfg,
                      bool mouseSaysDragActive)
{
    if (mouseSaysDragActive)
    {
        return true;
    }
    const float zz = zoom * zoom;
    if (zz < 1e-12f)
    {
        return true;
    }
    const glm::vec2 w = nowWorld - pressWorld;
    return glm::dot(w, w) >= dragThresholdCfg / zz;
}

int slotDrawZ(const SlotInfo& slot)
{
    const size_t i = static_cast<size_t>(slot.slotTypeVal);
    if (i >= static_cast<size_t>(gobj::ModuleSlotType::NumSlotTypes))
    {
        return 0;
    }
    return gfx::RenderEngine::zIdxShipHull + gobj::ModuleSlotZOffset[i];
}

uint32_t tintIfSelected(uint32_t baseAbgr, bool selected)
{
    if (!selected)
    {
        return baseAbgr;
    }
    const uint8_t a = static_cast<uint8_t>((baseAbgr >> 24) & 0xffu);
    return (static_cast<uint32_t>(a) << 24u)
           | (kSelectionTintAbgr & 0x00ffffffu);
}

glm::vec2 moddingTextureDrawSize(const TextureInfo& tex);

/** Radians passed to drawTexRect / texrect VS (negated editor degrees). */
float moddingTextureRotRad(const TextureInfo& tex)
{
    return -smath::degToRad(tex.rotVal);
}

bool hitRotatedRect(const glm::vec2& p,
                    const glm::vec2& center,
                    const glm::vec2& size,
                    float rotRad)
{
    const glm::vec2 d = p - center;
    const float c = std::cos(rotRad);
    const float s = std::sin(rotRad);
    const float lx = d.x * c + d.y * s;
    const float ly = -d.x * s + d.y * c;
    return std::fabs(lx) <= size.x * 0.5f && std::fabs(ly) <= size.y * 0.5f;
}

bool hitDisc(const glm::vec2& p, const glm::vec2& center, float radius)
{
    const glm::vec2 d = p - center;
    return glm::dot(d, d) <= radius * radius;
}

const char* exampleSlotTextureName(gobj::ModuleSlotType slotType)
{
    switch (slotType)
    {
        case gobj::ModuleSlotType::ThrusterMainS_Common:
            return "ex-thm-s";
        case gobj::ModuleSlotType::ThrusterMainM_Common:
            return "ex-thm-m";
        case gobj::ModuleSlotType::ThrusterMainL_Common:
            return "ex-thm-l";
        case gobj::ModuleSlotType::ThrusterManeuverS_Common:
            return "ex-ths-s";
        case gobj::ModuleSlotType::ThrusterManeuverM_Common:
            return "ex-ths-m";
        case gobj::ModuleSlotType::ThrusterManeuverL_Common:
            return "ex-ths-l";
        case gobj::ModuleSlotType::RoofS_Common:
            return "ex-roof-s";
        case gobj::ModuleSlotType::RoofM_Common:
            return "ex-roof-m";
        case gobj::ModuleSlotType::RoofL_Common:
            return "ex-roof-l";
        case gobj::ModuleSlotType::BayS_Common:
            return "ex-bay-s";
        case gobj::ModuleSlotType::BayM_Common:
            return "ex-bay-m";
        case gobj::ModuleSlotType::BayXL_Common:
        case gobj::ModuleSlotType::BayL_Common:
            return "ex-bay-l";
        default:
            return nullptr;
    }
}


bool exampleTextureWorldSize(gfx::RenderEngine& renderer,
                             const char* textureName,
                             glm::vec2& worldSizeOut)
{
    if (textureName == nullptr || textureName[0] == '\0')
    {
        return false;
    }
    glm::vec2 texSizePx;
    if (!renderer.getTexturePixelSize(textureName, texSizePx))
    {
        return false;
    }
    worldSizeOut = gfx::kTexturePixelToWorld * texSizePx;
    return true;
}

bool hitSlot(const glm::vec2& p,
             const SlotInfo& slot,
             gfx::RenderEngine* renderer)
{
    if (renderer == nullptr)
    {
        return false;
    }
    const char* texName = exampleSlotTextureName(slot.slotTypeVal);
    glm::vec2 size;
    if (!exampleTextureWorldSize(*renderer, texName, size))
    {
        return false;
    }
    return hitRotatedRect(p,
                          glm::vec2(slot.posXVal, slot.posYVal),
                          size,
                          smath::degToRad(slot.rotVal));
}

void drawExampleSlotTexture(gfx::RenderEngine& renderer,
                            const SlotInfo& slot,
                            const char* textureName,
                            uint32_t tintAbgr,
                            bool selected)
{
    const gfx::TextureHandle texHandle = renderer.getTextureHandle(textureName);
    if (!texHandle.isValid())
    {
        return;
    }
    glm::vec2 size;
    if (!exampleTextureWorldSize(renderer, textureName, size))
    {
        return;
    }
    renderer.queueTexRect(glm::vec2(slot.posXVal, slot.posYVal),
                          size,
                          texHandle,
                          smath::degToRad(slot.rotVal),
                          slotDrawZ(slot),
                          tintIfSelected(tintAbgr, selected),
                          0,
                          glm::vec2(0.0f, 0.0f),
                          glm::vec2(1.0f, 1.0f));
}

bool hitTexture(const glm::vec2& p, const TextureInfo& tex)
{
    return hitRotatedRect(p,
                          glm::vec2(tex.posXVal, tex.posYVal),
                          moddingTextureDrawSize(tex),
                          moddingTextureRotRad(tex));
}

/** Squared distance from p to texture OBB (0 when inside). Uses draw size +
 * shader rot. */
float distSqPointToModdingTexture(const glm::vec2& p, const TextureInfo& tex)
{
    const glm::vec2 drawSize = moddingTextureDrawSize(tex);
    const float theta = moddingTextureRotRad(tex);
    const float c = std::cos(theta);
    const float s = std::sin(theta);
    const glm::vec2 d(p.x - tex.posXVal, p.y - tex.posYVal);
    const float lx = d.x * c + d.y * s;
    const float ly = -d.x * s + d.y * c;
    const float hw = drawSize.x * 0.5f;
    const float hh = drawSize.y * 0.5f;
    const float dx = std::max(0.0f, std::fabs(lx) - hw);
    const float dy = std::max(0.0f, std::fabs(ly) - hh);
    return dx * dx + dy * dy;
}

enum class TextureRectEdge
{
    Right,
    Left,
    Top,
    Bottom,
};

/** Closest edge of anchor texture (in anchor local space) to worldPos; must be
 * inside rect. */
TextureRectEdge closestTextureEdgeLocal(const glm::vec2& worldPos,
                                        const TextureInfo& anchor)
{
    const glm::vec2 anchorDraw = moddingTextureDrawSize(anchor);
    const float theta = moddingTextureRotRad(anchor);
    const float c = std::cos(theta);
    const float s = std::sin(theta);
    const glm::vec2 d(worldPos.x - anchor.posXVal, worldPos.y - anchor.posYVal);
    const float lx = d.x * c + d.y * s;
    const float ly = -d.x * s + d.y * c;
    const float hw = anchorDraw.x * 0.5f;
    const float hh = anchorDraw.y * 0.5f;
    /** Clamp so clicks outside the rect still pick the nearest edge. */
    const float lxCl = std::clamp(lx, -hw, hw);
    const float lyCl = std::clamp(ly, -hh, hh);
    const float distLeft = lxCl + hw;
    const float distRight = hw - lxCl;
    const float distBottom = lyCl + hh;
    const float distTop = hh - lyCl;
    struct
    {
        float dist;
        TextureRectEdge edge;
    } cands[] = {{distRight, TextureRectEdge::Right},
                 {distLeft, TextureRectEdge::Left},
                 {distTop, TextureRectEdge::Top},
                 {distBottom, TextureRectEdge::Bottom}};
    size_t best = 0;
    for (size_t i = 1; i < 4; ++i)
    {
        if (cands[i].dist < cands[best].dist)
        {
            best = i;
        }
    }
    return cands[best].edge;
}

void shiftAlignSelectedTextureToAnchor(TextureInfo& selected,
                                       const TextureInfo& anchor,
                                       const glm::vec2& worldPos)
{
    const float prevRotDeg = selected.rotVal;
    const float snappedRotDeg = snapAlignedTextureRotationDeg(
        anchor.rotVal, prevRotDeg, kTextureShiftSnapAngleStepDeg);
    const TextureRectEdge edge = closestTextureEdgeLocal(worldPos, anchor);
    const float theta = moddingTextureRotRad(anchor);
    const float c = std::cos(theta);
    const float s = std::sin(theta);
    const glm::vec2 selectedDraw = moddingTextureDrawSize(selected);
    const glm::vec2 anchorDraw = moddingTextureDrawSize(anchor);
    const float w1 = selectedDraw.x;
    const float h1 = selectedDraw.y;
    const float w2 = anchorDraw.x;
    const float h2 = anchorDraw.y;
    /** Visual relative rotation (matches drawTexRect / texrect shader). */
    const float rotSel = -smath::degToRad(snappedRotDeg);
    const float rotAnc = moddingTextureRotRad(anchor);
    const float ds = rotSel - rotAnc;
    const float cRel = std::fabs(std::cos(ds));
    const float sRel = std::fabs(std::sin(ds));
    const float halfProjAlongAnchorX = 0.5f * (w1 * cRel + h1 * sRel);
    const float halfProjAlongAnchorY = 0.5f * (w1 * sRel + h1 * cRel);
    const float halfW2 = 0.5f * w2;
    const float halfH2 = 0.5f * h2;
    float olx = 0.0f;
    float oly = 0.0f;
    switch (edge)
    {
        case TextureRectEdge::Right:
            olx = halfW2 + halfProjAlongAnchorX;
            break;
        case TextureRectEdge::Left:
            olx = -(halfW2 + halfProjAlongAnchorX);
            break;
        case TextureRectEdge::Top:
            oly = halfH2 + halfProjAlongAnchorY;
            break;
        case TextureRectEdge::Bottom:
            oly = -(halfH2 + halfProjAlongAnchorY);
            break;
    }
    const glm::vec2 offsetWorld = smath::rotateVec2(glm::vec2(olx, oly), theta);
    selected.posXVal = anchor.posXVal + offsetWorld.x;
    selected.posYVal = anchor.posYVal + offsetWorld.y;
    selected.rotVal = snappedRotDeg;
    floatToString(selected.posXVal, selected.posX, 2);
    floatToString(selected.posYVal, selected.posY, 2);
    floatToString(selected.rotVal, selected.rot, 2);
}

string sanitizeHullKey(string s)
{
    string o;
    o.reserve(s.size());
    for (char c : s)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
        {
            o += c;
        }
        else if (!o.empty() && o.back() != '_')
        {
            o += '_';
        }
    }
    while (!o.empty() && o.front() == '_')
    {
        o.erase(o.begin());
    }
    if (o.empty())
    {
        return "hull";
    }
    return o;
}

string toLowerCopy(const string& input)
{
    string out = input;
    std::transform(out.begin(),
                   out.end(),
                   out.begin(),
                   [](unsigned char c)
                   { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool textureNameUsesBoundsBleed(const string& name)
{
    return toLowerCopy(name) != "station-connector";
}

glm::vec2 moddingTextureLogicalSizeToAsset(float sx, float sy, bool applyBleed)
{
    if (!applyBleed || sx <= 0.0f || sy <= 0.0f)
    {
        return {sx, sy};
    }
    return {sx * (1.0f + kModdingTexDrawOverlapFrac)
                + kModdingTexDrawOverlapAddWorld,
            sy * (1.0f + kModdingTexDrawOverlapFrac)
                + kModdingTexDrawOverlapAddWorld};
}

glm::vec2 moddingTextureAssetSizeToLogical(float sx, float sy, bool applyBleed)
{
    if (!applyBleed || sx <= 0.0f || sy <= 0.0f)
    {
        return {sx, sy};
    }
    const float denom = 1.0f + kModdingTexDrawOverlapFrac;
    const float lx = (sx - kModdingTexDrawOverlapAddWorld) / denom;
    const float ly = (sy - kModdingTexDrawOverlapAddWorld) / denom;
    return {std::max(lx, 1e-6f), std::max(ly, 1e-6f)};
}

/** World-space width/height used for draw, hit-test, and shift-align (includes
 * bleed). */
glm::vec2 moddingTextureDrawSize(const TextureInfo& tex)
{
    return moddingTextureLogicalSizeToAsset(
        tex.sizeXVal, tex.sizeYVal, textureNameUsesBoundsBleed(tex.name));
}

void readTextureTileFields(const YAML::Node& texNode, TextureInfo& t)
{
    t.tileCntXVal = 1.0f;
    t.tileCntYVal = 1.0f;
    t.tileOffXVal = 0.0f;
    t.tileOffYVal = 0.0f;
    if (texNode["tileCount"] && texNode["tileCount"].IsSequence()
        && texNode["tileCount"].size() >= 2)
    {
        t.tileCntXVal = texNode["tileCount"][0].as<float>();
        t.tileCntYVal = texNode["tileCount"][1].as<float>();
    }
    if (texNode["tileOffset"] && texNode["tileOffset"].IsSequence()
        && texNode["tileOffset"].size() >= 2)
    {
        t.tileOffXVal = texNode["tileOffset"][0].as<float>();
        t.tileOffYVal = texNode["tileOffset"][1].as<float>();
    }
}

void writeTextureTileFields(YAML::Node& entry, const TextureInfo& t)
{
    entry["tileCount"] = YAML::Node(YAML::NodeType::Sequence);
    entry["tileCount"].push_back(t.tileCntXVal);
    entry["tileCount"].push_back(t.tileCntYVal);
    entry["tileOffset"] = YAML::Node(YAML::NodeType::Sequence);
    entry["tileOffset"].push_back(t.tileOffXVal);
    entry["tileOffset"].push_back(t.tileOffYVal);
}

void syncTextureTileStrings(TextureInfo& t)
{
    floatToString(t.tileCntXVal, t.tileCntX, 2);
    floatToString(t.tileCntYVal, t.tileCntY, 2);
    floatToString(t.tileOffXVal, t.tileOffX, 2);
    floatToString(t.tileOffYVal, t.tileOffY, 2);
    const bool hasTile = std::abs(t.tileCntXVal - 1.0f) > 1.0e-4f
                         || std::abs(t.tileCntYVal - 1.0f) > 1.0e-4f
                         || std::abs(t.tileOffXVal) > 1.0e-4f
                         || std::abs(t.tileOffYVal) > 1.0e-4f;
    if (!hasTile)
    {
        t.tileModifiers.clear();
        return;
    }
    t.tileModifiers = "tiles " + t.tileCntX + "×" + t.tileCntY + " · off "
                      + t.tileOffX + "," + t.tileOffY;
}

struct TextureYamlLoadOptions
{
    bool yamlTextureBoundsBleed = false;
    bool skipStationConnector = false;
};

TextureInfo textureInfoFromYamlNode(const YAML::Node& texNode,
                                    const TextureYamlLoadOptions& opts)
{
    TextureInfo t;
    if (texNode["name"])
    {
        t.name = texNode["name"].as<string>();
    }
    float px = 0.0f;
    float py = 0.0f;
    float sx = 100.0f;
    float sy = 100.0f;
    const YAML::Node b = texNode["bounds"];
    if (b && b.IsSequence() && b.size() >= 4)
    {
        px = b[0].as<float>();
        py = b[1].as<float>();
        sx = b[2].as<float>();
        sy = b[3].as<float>();
    }
    t.posXVal = px;
    t.posYVal = py;
    const bool bleedThis =
        opts.yamlTextureBoundsBleed && textureNameUsesBoundsBleed(t.name);
    const glm::vec2 logical =
        moddingTextureAssetSizeToLogical(sx, sy, bleedThis);
    t.sizeXVal = logical.x;
    t.sizeYVal = logical.y;
    floatToString(t.posXVal, t.posX, 2);
    floatToString(t.posYVal, t.posY, 2);
    floatToString(t.sizeXVal, t.sizeX, 2);
    floatToString(t.sizeYVal, t.sizeY, 2);

    float rotDeg = 0.0f;
    if (texNode["rot"])
    {
        rotDeg = texNode["rot"].as<float>();
    }
    t.rotVal = rotDeg;
    floatToString(t.rotVal, t.rot, 2);

    int z = 0;
    if (texNode["zIndex"])
    {
        z = texNode["zIndex"].as<int>();
    }
    t.zIndexVal = static_cast<int8_t>(z);
    intToString(static_cast<int>(t.zIndexVal), t.zIndex);

    int flagsInt = 0;
    if (texNode["flags"])
    {
        flagsInt = texNode["flags"].as<int>();
    }
    t.flags = static_cast<gobj::TextureFlags>(flagsInt);

    readTextureTileFields(texNode, t);
    syncTextureTileStrings(t);
    return t;
}

void loadTexturesFromRootBundle(const YAML::Node& root,
                                const string& texKey,
                                std::vector<TextureInfo>& out,
                                const TextureYamlLoadOptions& opts)
{
    const YAML::Node texRoot = root["textures"];
    if (texKey.empty() || !texRoot || !texRoot[texKey]
        || !texRoot[texKey]["textures"])
    {
        return;
    }
    for (const auto& texNode : texRoot[texKey]["textures"])
    {
        TextureInfo t = textureInfoFromYamlNode(texNode, opts);
        if (opts.skipStationConnector
            && toLowerCopy(t.name) == "station-connector")
        {
            continue;
        }
        out.push_back(std::move(t));
    }
}

YAML::Node textureInfoToYamlNode(const TextureInfo& t)
{
    YAML::Node entry;
    entry["name"] = t.name;
    entry["bounds"] = YAML::Node(YAML::NodeType::Sequence);
    const glm::vec2 assetSize = moddingTextureLogicalSizeToAsset(
        t.sizeXVal, t.sizeYVal, textureNameUsesBoundsBleed(t.name));
    entry["bounds"].push_back(t.posXVal);
    entry["bounds"].push_back(t.posYVal);
    entry["bounds"].push_back(assetSize.x);
    entry["bounds"].push_back(assetSize.y);
    entry["zIndex"] = t.zIndexVal;
    entry["flags"] = static_cast<int>(t.flags);
    entry["rot"] = t.rotVal;
    writeTextureTileFields(entry, t);
    return entry;
}

YAML::Node buildTexturesYamlBundle(const std::vector<TextureInfo>& textures)
{
    YAML::Node texBundle;
    YAML::Node texList(YAML::NodeType::Sequence);
    for (const auto& t : textures)
    {
        texList.push_back(textureInfoToYamlNode(t));
    }
    texBundle["textures"] = texList;
    return texBundle;
}

void loadColliderVerticesFromEntry(const YAML::Node& colEntry,
                                   std::vector<ColliderVertex>& colliderOut,
                                   float& restitutionOut)
{
    if (colEntry["restitution"])
    {
        restitutionOut = colEntry["restitution"].as<float>();
    }
    if (const YAML::Node parts = colEntry["parts"])
    {
        // The points of all parts, see keepColliderParts
        for (const YAML::Node& part : parts)
        {
            YAML::Node entry;
            entry["vertices"] = part;
            loadColliderVerticesFromEntry(entry, colliderOut, restitutionOut);
        }
        return;
    }
    const YAML::Node vertNode = colEntry["vertices"];
    if (!vertNode || !vertNode.IsSequence())
    {
        return;
    }
    for (const YAML::Node& vn : vertNode)
    {
        if (!vn.IsSequence() || vn.size() < 2)
        {
            continue;
        }
        ColliderVertex v;
        v.xVal = vn[0].as<float>();
        v.yVal = vn[1].as<float>();
        floatToString(v.xVal, v.x, 2);
        floatToString(v.yVal, v.y, 2);
        colliderOut.push_back(std::move(v));
    }
}

void parseGeneralInfoNumericFields(GeneralInfo& info, float& hpOut)
{
    tryParseFloat(info.hp, hpOut);
    floatToString(hpOut, info.hp, 2);
    parseModdingMassTonsString(info.mass, info.massVal);
    formatModdingMassTonsString(info.massVal, info.mass);
    parseModdingTorqueKNmString(info.internalGyroTorque,
                                info.internalGyroTorqueVal);
    formatModdingTorqueKNmString(info.internalGyroTorqueVal,
                                 info.internalGyroTorque);
    parseStorageVolumesInfoStrings(info.storageVolumes);
}

void applyTurretNumBarrelsFromExits(ModuleInfo& info,
                                    const vector<TurretExitInfo>& exits)
{
    info.turretNumBarrelsVal = static_cast<int>(exits.size());
    intToString(info.turretNumBarrelsVal, info.turretNumBarrels);
}

void parseModuleInfoNumericFields(ModuleInfo& info)
{
    if (auto modType = magic_enum::enum_cast<gobj::ModuleType>(info.moduleType);
        modType.has_value())
    {
        info.moduleTypeVal = modType.value();
    }
    if (auto slotType =
            magic_enum::enum_cast<gobj::ModuleSlotType>(info.slotType);
        slotType.has_value())
    {
        info.slotTypeVal = slotType.value();
    }
    parseModdingMassTonsString(info.mass, info.massVal);
    formatModdingMassTonsString(info.massVal, info.mass);
    parseModdingThrustMNString(info.maxThrust, info.maxThrustVal);
    formatModdingThrustMNString(info.maxThrustVal, info.maxThrust);
    parseStorageVolumesInfoStrings(info.storageVolumes);
    if (auto shipClass =
            magic_enum::enum_cast<def::ShipClass>(info.hangarMaxShipClass);
        shipClass.has_value())
    {
        info.hangarMaxShipClassVal = shipClass.value();
    }
    tryParseFloat(info.hangarSpace, info.hangarSpaceVal);
    floatToString(info.hangarSpaceVal, info.hangarSpace, 2);
    if (auto turretType =
            magic_enum::enum_cast<def::TurretType>(info.turretType);
        turretType.has_value())
    {
        info.turretTypeVal = turretType.value();
    }
    else
    {
        info.turretTypeVal = def::TurretType::Projectile;
        info.turretType = string(magic_enum::enum_name(info.turretTypeVal));
    }
    tryParseFloat(info.turretRotSpeed, info.turretRotSpeedVal);
    tryParseFloat(info.turretOffsetX, info.turretOffsetVal.x);
    tryParseFloat(info.turretOffsetY, info.turretOffsetVal.y);
    tryParseFloat(info.turretRot, info.turretRotVal);
    tryParseFloat(info.turretExitSpeed, info.turretExitSpeedVal);
    tryParseFloat(info.turretReloadTime, info.turretReloadTimeVal);
    tryParseFloat(info.turretDps, info.turretDpsVal);
    tryParseFloat(info.turretBeamWidth, info.turretBeamWidthVal);
    tryParseFloat(info.turretBeamLength, info.turretBeamLengthVal);
    tryParseFloat(info.turretArcAngle, info.turretArcAngleVal);
    tryParseFloat(info.turretArcLength, info.turretArcLengthVal);
    tryParseUint32Text(info.turretBeamColor, info.turretBeamColorVal);
    tryParseUint32Text(info.turretArcColor, info.turretArcColorVal);
    floatToString(info.turretRotSpeedVal, info.turretRotSpeed, 2);
    floatToString(info.turretExitSpeedVal, info.turretExitSpeed, 2);
    floatToString(info.turretReloadTimeVal, info.turretReloadTime, 2);
    floatToString(info.turretDpsVal, info.turretDps, 2);
    floatToString(info.turretBeamWidthVal, info.turretBeamWidth, 2);
    floatToString(info.turretBeamLengthVal, info.turretBeamLength, 2);
    floatToString(info.turretArcAngleVal, info.turretArcAngle, 2);
    floatToString(info.turretArcLengthVal, info.turretArcLength, 2);
    info.turretBeamColor = std::to_string(info.turretBeamColorVal);
    info.turretArcColor = std::to_string(info.turretArcColorVal);
}

void parseProjectileInfoNumericFields(ProjectileInfo& info)
{
    tryParseFloat(info.dmg, info.dmgVal);
    tryParseFloat(info.lifetime, info.lifetimeVal);
    if (auto damageType = magic_enum::enum_cast<def::DamageType>(info.damageType);
        damageType.has_value())
    {
        info.damageTypeVal = damageType.value();
    }
    else
    {
        info.damageTypeVal = def::DamageType::Kinetic;
        info.damageType = string(magic_enum::enum_name(info.damageTypeVal));
    }
    floatToString(info.dmgVal, info.dmg, 2);
    floatToString(info.lifetimeVal, info.lifetime, 2);
}

void parseMissileInfoNumericFields(MissileInfo& info)
{
    tryParseFloat(info.dmg, info.dmgVal);
    tryParseFloat(info.detonationRadius, info.detonationRadiusVal);
    tryParseFloat(info.lifetime, info.lifetimeVal);
    if (auto damageType = magic_enum::enum_cast<def::DamageType>(info.damageType);
        damageType.has_value())
    {
        info.damageTypeVal = damageType.value();
    }
    else
    {
        info.damageTypeVal = def::DamageType::Explosive;
        info.damageType = string(magic_enum::enum_name(info.damageTypeVal));
    }
    floatToString(info.dmgVal, info.dmg, 2);
    floatToString(info.detonationRadiusVal, info.detonationRadius, 2);
    floatToString(info.lifetimeVal, info.lifetime, 2);
}

float compositionPercentFromYamlFraction(float yamlFraction)
{
    return yamlFraction <= 1.0f ? yamlFraction * 100.0f : yamlFraction;
}

float compositionFractionToYaml(float percent)
{
    return percent / 100.0f;
}

void parseCompositionEntryFields(CompositionEntryInfo& entry)
{
    tryParseFloat(entry.fraction, entry.fractionVal);
    floatToString(entry.fractionVal, entry.fraction, 2);
}

void parseChildEntryFields(ChildEntryInfo& entry)
{
    float count = 0.0f;
    try
    {
        size_t pos = 0;
        const float parsed = std::stof(entry.count, &pos);
        if (pos == entry.count.size() && std::isfinite(parsed))
        {
            count = parsed;
        }
    }
    catch (...)
    {
        count = 0.0f;
    }
    entry.countVal = std::clamp(count, 0.0f, 255.0f);
    entry.count = fmt::format("{:g}", entry.countVal);
}

YAML::Node buildCompositionYaml(const vector<CompositionEntryInfo>& entries)
{
    YAML::Node compositionNode(YAML::NodeType::Map);
    for (const CompositionEntryInfo& entry : entries)
    {
        if (entry.itemName.empty())
        {
            continue;
        }
        compositionNode[entry.itemName] =
            compositionFractionToYaml(entry.fractionVal);
    }
    return compositionNode;
}

YAML::Node buildChildrenYaml(const vector<ChildEntryInfo>& entries)
{
    YAML::Node childrenNode(YAML::NodeType::Map);
    for (const ChildEntryInfo& entry : entries)
    {
        if (entry.asteroidName.empty() || entry.countVal == 0)
        {
            continue;
        }
        childrenNode[entry.asteroidName] = entry.countVal;
    }
    return childrenNode;
}

void loadCompositionFromYaml(const YAML::Node& compositionNode,
                             vector<CompositionEntryInfo>& entries)
{
    entries.clear();
    if (!compositionNode || !compositionNode.IsMap())
    {
        return;
    }
    for (const auto& entry : compositionNode)
    {
        if (!entry.first.IsScalar())
        {
            continue;
        }
        CompositionEntryInfo row;
        row.itemName = entry.first.as<string>();
        float yamlFraction = 0.0f;
        TRY_YAML_DICT(yamlFraction, entry.second, yamlFraction);
        row.fractionVal = compositionPercentFromYamlFraction(yamlFraction);
        floatToString(row.fractionVal, row.fraction, 2);
        entries.push_back(row);
    }
}

void loadChildrenFromYaml(const YAML::Node& childrenNode,
                        vector<ChildEntryInfo>& entries)
{
    entries.clear();
    if (!childrenNode || !childrenNode.IsMap())
    {
        return;
    }
    for (const auto& entry : childrenNode)
    {
        if (!entry.first.IsScalar())
        {
            continue;
        }
        ChildEntryInfo row;
        row.asteroidName = entry.first.as<string>();
        float countRaw = 0.0f;
        TRY_YAML_DICT(countRaw, entry.second, countRaw);
        row.countVal = std::clamp(countRaw, 0.0f, 255.0f);
        row.count = fmt::format("{:g}", row.countVal);
        entries.push_back(row);
    }
}

float moddingAsteroidVolumeFromCollider(const vector<ColliderVertex>& vertices)
{
    if (vertices.empty())
    {
        return 0.0f;
    }
    vector<vec2> pts;
    pts.reserve(vertices.size());
    for (const auto& v : vertices)
    {
        pts.emplace_back(v.xVal, v.yVal);
    }
    const vec2 ext = smath::colliderLocalExtents(pts);
    const float r = 0.5f * (ext.x + ext.y);
    return (4.0f / 3.0f) * static_cast<float>(M_PI) * r * r * r;
}

std::map<string, YAML::Node> readSfxYaml(const YAML::Node& node)
{
    std::map<string, YAML::Node> sfx;
    for (const auto& entry : node)
    {
        const string key = entry.first.as<string>("");
        if (key.starts_with("sfx-") || key.starts_with("fire-")
            || key.starts_with("impact-") || key == "color" || key == "exhaust"
            || key == "muzzle")
        {
            sfx[key] = entry.second;
        }
    }
    return sfx;
}

void writeSfxYaml(YAML::Node& node, const std::map<string, YAML::Node>& sfx)
{
    for (const auto& [key, value] : sfx)
    {
        node[key] = value;
    }
}

void writeModuleDataYaml(YAML::Node& dataNode, const ModuleInfo& info)
{
    switch (info.moduleTypeVal)
    {
        case gobj::ModuleType::MainThruster:
        case gobj::ModuleType::ManeuverThruster:
            dataNode["max-thrust"] = info.maxThrustVal;
            writeSfxYaml(dataNode, info.sfx);
            break;
        case gobj::ModuleType::Storage:
            writeModuleStorageVolumesToYaml(dataNode, info.storageVolumes);
            break;
        case gobj::ModuleType::Hangar:
            dataNode["max-ship-class"] = info.hangarMaxShipClass;
            dataNode["hangar-space"] = info.hangarSpaceVal;
            dataNode["launch-from"] = info.hangarLaunchFrom;
            dataNode["launch-distance"] = info.hangarLaunchDistance;
            break;
        case gobj::ModuleType::DroneLauncher:
            dataNode["hangar-space"] = info.hangarSpaceVal;
            dataNode["launch-distance"] = info.hangarLaunchDistance;
            break;
        case gobj::ModuleType::Turret:
            if (info.turretPointDefense)
            {
                dataNode["point-defense"] = true;
            }
            dataNode[kTurretTypeYamlKey] = info.turretType;
            dataNode[kTurretNumBarrelsYamlKey] = info.turretNumBarrelsVal;
            dataNode[kTurretRotSpeedYamlKey] = info.turretRotSpeedVal;
            if (info.turretOffsetVal != vec2(0.0f) || info.turretRotVal != 0.0f)
            {
                dataNode["turret-offset"].push_back(info.turretOffsetVal.x);
                dataNode["turret-offset"].push_back(info.turretOffsetVal.y);
                dataNode["turret-rot"] = info.turretRotVal;
            }
            writeSfxYaml(dataNode, info.sfx);
            switch (info.turretTypeVal)
            {
                case def::TurretType::Laser:
                    dataNode["dps"] = info.turretDpsVal;
                    dataNode["beam-width"] = info.turretBeamWidthVal;
                    dataNode["beam-length"] = info.turretBeamLengthVal;
                    dataNode[kTurretBeamColorYamlKey] = info.turretBeamColorVal;
                    break;
                case def::TurretType::Arc:
                    dataNode["dps"] = info.turretDpsVal;
                    dataNode["arc-angle"] = info.turretArcAngleVal;
                    dataNode["arc-length"] = info.turretArcLengthVal;
                    dataNode[kTurretArcColorYamlKey] = info.turretArcColorVal;
                    break;
                case def::TurretType::Projectile:
                    dataNode["exit-speed"] = info.turretExitSpeedVal;
                    dataNode["reload-time"] = info.turretReloadTimeVal;
                    if (!info.turretProjectile.empty())
                    {
                        dataNode[kTurretProjectileYamlKey] = info.turretProjectile;
                    }
                    break;
                case def::TurretType::Railgun:
                    dataNode["exit-speed"] = info.turretExitSpeedVal;
                    if (!info.turretProjectile.empty())
                    {
                        dataNode[kTurretProjectileYamlKey] = info.turretProjectile;
                    }
                    break;
                case def::TurretType::Missile:
                    if (!info.turretMissile.empty())
                    {
                        dataNode[kTurretMissileYamlKey] = info.turretMissile;
                    }
                    break;
                default:
                    break;
            }
            break;
        case gobj::ModuleType::None:
        default:
            break;
    }
}

string makeTextureSizeSyncKey(const TextureInfo& t)
{
    string tileCntXStr;
    string tileCntYStr;
    floatToString(t.tileCntXVal, tileCntXStr, 2);
    floatToString(t.tileCntYVal, tileCntYStr, 2);
    return t.name + "|" + tileCntXStr + "x" + tileCntYStr;
}

bool parseTextureSizeSyncKeyTileCounts(const string& key,
                                       float& tileCntX,
                                       float& tileCntY)
{
    const size_t sep = key.find('|');
    if (sep == string::npos)
    {
        return false;
    }
    const string tilePart = key.substr(sep + 1);
    const size_t mid = tilePart.find('x');
    if (mid == string::npos)
    {
        return false;
    }
    try
    {
        tileCntX = std::stof(tilePart.substr(0, mid));
        tileCntY = std::stof(tilePart.substr(mid + 1));
    }
    catch (...)
    {
        return false;
    }
    return true;
}

bool tryTextureBaseTileSize(gfx::RenderEngine& renderer,
                            const TextureInfo& tex,
                            glm::vec2& baseOut)
{
    if (toLowerCopy(tex.name) == "station-connector")
    {
        baseOut = {gobj::kConnectorWidth, gobj::kConnectorHeight};
        return true;
    }
    if (!textureNameUsesBoundsBleed(tex.name))
    {
        return false;
    }
    glm::vec2 texSizePx;
    if (!renderer.getTexturePixelSize(tex.name, texSizePx))
    {
        return false;
    }
    baseOut = gfx::kTexturePixelToWorld * texSizePx;
    return true;
}

void setTextureSizeFromBaseTile(TextureInfo& tex, const glm::vec2& baseTile)
{
    tex.sizeXVal = baseTile.x * tex.tileCntXVal;
    tex.sizeYVal = baseTile.y * tex.tileCntYVal;
    floatToString(tex.sizeXVal, tex.sizeX, 2);
    floatToString(tex.sizeYVal, tex.sizeY, 2);
}

struct RgbaImage
{
    std::vector<uint8_t> pixels;
    int width = 0;
    int height = 0;
};

std::optional<RgbaImage> loadRgbaImageFromPath(const std::string& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        return std::nullopt;
    }
    const auto sizef = static_cast<uint32_t>(file.tellg());
    if (sizef == 0)
    {
        return std::nullopt;
    }
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(sizef);
    if (!file.read(reinterpret_cast<char*>(buffer.data()), sizef))
    {
        return std::nullopt;
    }

    bx::DefaultAllocator alloc;
    bx::Error err;
    bimg::ImageContainer* image = bimg::imageParse(
        &alloc, buffer.data(), sizef, bimg::TextureFormat::RGBA8, &err);
    if (!image || !err.isOk() || image->m_data == nullptr)
    {
        if (image)
        {
            bimg::imageFree(image);
        }
        return std::nullopt;
    }

    RgbaImage out;
    out.width = static_cast<int>(image->m_width);
    out.height = static_cast<int>(image->m_height);
    const size_t byteCount =
        static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4u;
    const uint8_t* src = static_cast<const uint8_t*>(image->m_data);
    out.pixels.assign(src, src + byteCount);
    bimg::imageFree(image);
    return out;
}

glm::vec2 rotateLocalToWorld(const glm::vec2& local, float rotRad)
{
    const float c = std::cos(rotRad);
    const float s = std::sin(rotRad);
    return {local.x * c - local.y * s, local.x * s + local.y * c};
}

void appendOpaqueTextureSamples(const TextureInfo& tex,
                                const RgbaImage& image,
                                std::vector<glm::vec2>& outWorldPts)
{
    if (image.width <= 0 || image.height <= 0 || image.pixels.empty())
    {
        return;
    }

    const glm::vec2 drawSize = moddingTextureDrawSize(tex);
    const float rotRad = moddingTextureRotRad(tex);
    const glm::vec2 center(tex.posXVal, tex.posYVal);
    const int tileCntX =
        std::max(1, static_cast<int>(std::round(tex.tileCntXVal)));
    const int tileCntY =
        std::max(1, static_cast<int>(std::round(tex.tileCntYVal)));
    const int tileOffX = static_cast<int>(std::round(tex.tileOffXVal));
    const int tileOffY = static_cast<int>(std::round(tex.tileOffYVal));
    const int stride = std::max(1, kColliderImageSampleStride);

    for (int py = 0; py < image.height; py += stride)
    {
        for (int px = 0; px < image.width; px += stride)
        {
            const size_t idx =
                (static_cast<size_t>(py) * static_cast<size_t>(image.width)
                 + static_cast<size_t>(px))
                * 4u;
            if (image.pixels[idx + 3] < kColliderAlphaThreshold)
            {
                continue;
            }
            const float u = (static_cast<float>(px) + 0.5f)
                            / static_cast<float>(image.width);
            const float v = (static_cast<float>(py) + 0.5f)
                            / static_cast<float>(image.height);
            for (int ty = 0; ty < tileCntY; ++ty)
            {
                for (int tx = 0; tx < tileCntX; ++tx)
                {
                    const float unitX = (static_cast<float>(tx) + u
                                         - static_cast<float>(tileOffX))
                                        / static_cast<float>(tileCntX);
                    const float unitY = (static_cast<float>(ty) + v
                                         - static_cast<float>(tileOffY))
                                        / static_cast<float>(tileCntY);
                    const glm::vec2 local((unitX - 0.5f) * drawSize.x,
                                          (unitY - 0.5f) * drawSize.y);
                    outWorldPts.push_back(center
                                          + rotateLocalToWorld(local, rotRad));
                }
            }
        }
    }
}

float cross2d(const glm::vec2& o, const glm::vec2& a, const glm::vec2& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

std::vector<glm::vec2> convexHull(std::vector<glm::vec2> pts)
{
    if (pts.size() < 3)
    {
        return pts;
    }
    std::sort(pts.begin(),
              pts.end(),
              [](const glm::vec2& a, const glm::vec2& b)
              {
                  if (a.x != b.x)
                  {
                      return a.x < b.x;
                  }
                  return a.y < b.y;
              });
    pts.erase(std::unique(pts.begin(),
                          pts.end(),
                          [](const glm::vec2& a, const glm::vec2& b)
                          { return glm::dot(a - b, a - b) < 1e-8f; }),
              pts.end());
    if (pts.size() < 3)
    {
        return pts;
    }

    std::vector<glm::vec2> lower;
    for (const glm::vec2& p : pts)
    {
        while (lower.size() >= 2
               && cross2d(lower[lower.size() - 2], lower.back(), p) <= 0.0f)
        {
            lower.pop_back();
        }
        lower.push_back(p);
    }
    std::vector<glm::vec2> upper;
    for (auto it = pts.rbegin(); it != pts.rend(); ++it)
    {
        while (upper.size() >= 2
               && cross2d(upper[upper.size() - 2], upper.back(), *it) <= 0.0f)
        {
            upper.pop_back();
        }
        upper.push_back(*it);
    }
    lower.pop_back();
    upper.pop_back();
    lower.insert(lower.end(), upper.begin(), upper.end());
    return lower;
}

}  // namespace

void ModdingTools::syncModeToRml()
{
    mode = std::string(magic_enum::enum_name(activeMode));
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("mode");
    }
}

void ModdingTools::syncListSelectionToRml()
{
    if (!rmlModel_)
    {
        return;
    }
    if (selectedObjectType == SelectableObjectType::None
        || selectedObjectIndex < 0)
    {
        selectedListKind = "None";
        selectedListIndex = -1;
        activeTextureIndex = -1;
    }
    else
    {
        selectedListKind =
            std::string(magic_enum::enum_name(selectedObjectType));
        selectedListIndex = selectedObjectIndex;
        activeTextureIndex = selectedObjectType == SelectableObjectType::Texture
                                 ? selectedObjectIndex
                                 : -1;
        switch (selectedObjectType)
        {
            case SelectableObjectType::Texture:
                extendTextures = true;
                break;
            case SelectableObjectType::Slot:
                extendSlots = true;
                break;
            case SelectableObjectType::ColliderVertex:
                extendCollider = true;
                break;
            case SelectableObjectType::Connector:
                extendConnectors = true;
                break;
            default:
                break;
        }
    }
    if (selectedObjectType != SelectableObjectType::Texture
        || selectedObjectIndex < 0)
    {
        textureRowNameFocusIndex = -1;
    }
    else if (textureRowNameFocusIndex >= 0
             && textureRowNameFocusIndex != selectedObjectIndex)
    {
        textureRowNameFocusIndex = -1;
    }
    rmlModel_.DirtyVariable("selectedListKind");
    rmlModel_.DirtyVariable("selectedListIndex");
    rmlModel_.DirtyVariable("activeTextureIndex");
    rmlModel_.DirtyVariable("textureRowNameFocusIndex");
    rmlModel_.DirtyVariable("extendTextures");
    rmlModel_.DirtyVariable("extendSlots");
    rmlModel_.DirtyVariable("extendCollider");
    rmlModel_.DirtyVariable("extendConnectors");
}

void ModdingTools::fixSelectionAfterErase(SelectableObjectType listKind,
                                          int erasedIndex)
{
    if (selectedObjectType != listKind)
    {
        return;
    }
    if (selectedObjectIndex == erasedIndex)
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
    }
    else if (selectedObjectIndex > erasedIndex)
    {
        selectedObjectIndex--;
    }
}

bool ModdingTools::canEditObjectType(SelectableObjectType type) const
{
    switch (type)
    {
        case SelectableObjectType::Texture:
            return moddingModeUsesTextures(activeMode);
        case SelectableObjectType::Slot:
            return activeMode == ModdingToolsMode::Hull;
        case SelectableObjectType::ColliderVertex:
            return moddingModeUsesCollider(activeMode);
        case SelectableObjectType::Connector:
            return activeMode == ModdingToolsMode::StationPart;
        case SelectableObjectType::TurretExit:
            return activeMode == ModdingToolsMode::Module
                   && moduleInfo.moduleTypeVal == gobj::ModuleType::Turret;
        default:
            return false;
    }
}

void ModdingTools::copySelectedToClipboard()
{
    if (!canEditObjectType(selectedObjectType) || selectedObjectIndex < 0)
    {
        return;
    }
    clipboard_.valid = false;
    clipboard_.type = selectedObjectType;
    switch (selectedObjectType)
    {
        case SelectableObjectType::Texture:
            if (selectedObjectIndex >= static_cast<int>(textures.size()))
            {
                return;
            }
            clipboard_.texture =
                textures[static_cast<size_t>(selectedObjectIndex)];
            clipboard_.texture.nameSuggestions.clear();
            clipboard_.texture.tileModifiers.clear();
            break;
        case SelectableObjectType::Slot:
            if (selectedObjectIndex >= static_cast<int>(slots.size()))
            {
                return;
            }
            clipboard_.slot = slots[static_cast<size_t>(selectedObjectIndex)];
            break;
        case SelectableObjectType::ColliderVertex:
            if (selectedObjectIndex >= static_cast<int>(collider.size()))
            {
                return;
            }
            clipboard_.colliderVertex =
                collider[static_cast<size_t>(selectedObjectIndex)];
            break;
        case SelectableObjectType::Connector:
            if (selectedObjectIndex >= static_cast<int>(connectors.size()))
            {
                return;
            }
            clipboard_.connector =
                connectors[static_cast<size_t>(selectedObjectIndex)];
            break;
        case SelectableObjectType::TurretExit:
            if (selectedObjectIndex >= static_cast<int>(turretExits.size()))
            {
                return;
            }
            clipboard_.colliderVertex.x =
                turretExits[static_cast<size_t>(selectedObjectIndex)].x;
            clipboard_.colliderVertex.y =
                turretExits[static_cast<size_t>(selectedObjectIndex)].y;
            clipboard_.colliderVertex.xVal =
                turretExits[static_cast<size_t>(selectedObjectIndex)].xVal;
            clipboard_.colliderVertex.yVal =
                turretExits[static_cast<size_t>(selectedObjectIndex)].yVal;
            break;
        default:
            return;
    }
    clipboard_.valid = true;
}

bool ModdingTools::pasteFromClipboard()
{
    if (!clipboard_.valid || !canEditObjectType(clipboard_.type) || !rmlModel_)
    {
        return false;
    }
    switch (clipboard_.type)
    {
        case SelectableObjectType::Texture:
        {
            TextureInfo t = clipboard_.texture;
            t.posXVal += kModdingPasteNudgeWorld;
            t.posYVal += kModdingPasteNudgeWorld;
            floatToString(t.posXVal, t.posX, 2);
            floatToString(t.posYVal, t.posY, 2);
            syncTextureTileStrings(t);
            textures.push_back(std::move(t));
            textureSizeAppliedForName.push_back(string());
            selectedObjectType = SelectableObjectType::Texture;
            selectedObjectIndex = static_cast<int>(textures.size()) - 1;
            rmlModel_.DirtyVariable("textures");
            break;
        }
        case SelectableObjectType::Slot:
        {
            SlotInfo s = clipboard_.slot;
            s.posXVal += kModdingPasteNudgeWorld;
            s.posYVal += kModdingPasteNudgeWorld;
            floatToString(s.posXVal, s.posX, 2);
            floatToString(s.posYVal, s.posY, 2);
            slots.push_back(std::move(s));
            selectedObjectType = SelectableObjectType::Slot;
            selectedObjectIndex = static_cast<int>(slots.size()) - 1;
            rmlModel_.DirtyVariable("slots");
            break;
        }
        case SelectableObjectType::ColliderVertex:
        {
            ColliderVertex v = clipboard_.colliderVertex;
            v.xVal += kModdingPasteNudgeWorld;
            v.yVal += kModdingPasteNudgeWorld;
            floatToString(v.xVal, v.x, 2);
            floatToString(v.yVal, v.y, 2);
            collider.push_back(std::move(v));
            selectedObjectType = SelectableObjectType::ColliderVertex;
            selectedObjectIndex = static_cast<int>(collider.size()) - 1;
            rmlModel_.DirtyVariable("collider");
            break;
        }
        case SelectableObjectType::Connector:
        {
            ConnectorInfo c = clipboard_.connector;
            c.posXVal += kModdingPasteNudgeWorld;
            c.posYVal += kModdingPasteNudgeWorld;
            floatToString(c.posXVal, c.posX, 2);
            floatToString(c.posYVal, c.posY, 2);
            connectors.push_back(std::move(c));
            syncStationPartConnectorTextures();
            rmlModel_.DirtyVariable("connectors");
            rmlModel_.DirtyVariable("textures");
            selectedObjectType = SelectableObjectType::Connector;
            selectedObjectIndex = static_cast<int>(connectors.size()) - 1;
            break;
        }
        case SelectableObjectType::TurretExit:
        {
            TurretExitInfo te;
            te.xVal = clipboard_.colliderVertex.xVal + kModdingPasteNudgeWorld;
            te.yVal = clipboard_.colliderVertex.yVal + kModdingPasteNudgeWorld;
            floatToString(te.xVal, te.x, 2);
            floatToString(te.yVal, te.y, 2);
            turretExits.push_back(std::move(te));
            rmlModel_.DirtyVariable("turretExits");
            selectedObjectType = SelectableObjectType::TurretExit;
            selectedObjectIndex = static_cast<int>(turretExits.size()) - 1;
            break;
        }
        default:
            return false;
    }
    switch (clipboard_.type)
    {
        case SelectableObjectType::Texture:
            clipboard_.texture.posXVal += kModdingPasteNudgeWorld;
            clipboard_.texture.posYVal += kModdingPasteNudgeWorld;
            floatToString(
                clipboard_.texture.posXVal, clipboard_.texture.posX, 2);
            floatToString(
                clipboard_.texture.posYVal, clipboard_.texture.posY, 2);
            break;
        case SelectableObjectType::Slot:
            clipboard_.slot.posXVal += kModdingPasteNudgeWorld;
            clipboard_.slot.posYVal += kModdingPasteNudgeWorld;
            floatToString(clipboard_.slot.posXVal, clipboard_.slot.posX, 2);
            floatToString(clipboard_.slot.posYVal, clipboard_.slot.posY, 2);
            break;
        case SelectableObjectType::ColliderVertex:
            clipboard_.colliderVertex.xVal += kModdingPasteNudgeWorld;
            clipboard_.colliderVertex.yVal += kModdingPasteNudgeWorld;
            floatToString(
                clipboard_.colliderVertex.xVal, clipboard_.colliderVertex.x, 2);
            floatToString(
                clipboard_.colliderVertex.yVal, clipboard_.colliderVertex.y, 2);
            break;
        case SelectableObjectType::Connector:
            clipboard_.connector.posXVal += kModdingPasteNudgeWorld;
            clipboard_.connector.posYVal += kModdingPasteNudgeWorld;
            floatToString(
                clipboard_.connector.posXVal, clipboard_.connector.posX, 2);
            floatToString(
                clipboard_.connector.posYVal, clipboard_.connector.posY, 2);
            break;
        case SelectableObjectType::TurretExit:
            clipboard_.colliderVertex.xVal += kModdingPasteNudgeWorld;
            clipboard_.colliderVertex.yVal += kModdingPasteNudgeWorld;
            floatToString(
                clipboard_.colliderVertex.xVal, clipboard_.colliderVertex.x, 2);
            floatToString(
                clipboard_.colliderVertex.yVal, clipboard_.colliderVertex.y, 2);
            break;
        default:
            break;
    }
    syncListSelectionToRml();
    return true;
}

bool ModdingTools::deleteSelectedObject()
{
    if (!canEditObjectType(selectedObjectType) || selectedObjectIndex < 0
        || !rmlModel_)
    {
        return false;
    }
    const int i = selectedObjectIndex;
    switch (selectedObjectType)
    {
        case SelectableObjectType::Texture:
            if (i < 0 || i >= static_cast<int>(textures.size()))
            {
                return false;
            }
            textures.erase(textures.begin() + static_cast<size_t>(i));
            if (i < static_cast<int>(textureSizeAppliedForName.size()))
            {
                textureSizeAppliedForName.erase(
                    textureSizeAppliedForName.begin() + static_cast<size_t>(i));
            }
            if (textureRowNameFocusIndex == i)
            {
                textureRowNameFocusIndex = -1;
            }
            else if (textureRowNameFocusIndex > i)
            {
                textureRowNameFocusIndex--;
            }
            fixSelectionAfterErase(SelectableObjectType::Texture, i);
            rmlModel_.DirtyVariable("textures");
            break;
        case SelectableObjectType::Slot:
            if (i < 0 || i >= static_cast<int>(slots.size()))
            {
                return false;
            }
            slots.erase(slots.begin() + static_cast<size_t>(i));
            fixSelectionAfterErase(SelectableObjectType::Slot, i);
            rmlModel_.DirtyVariable("slots");
            break;
        case SelectableObjectType::ColliderVertex:
            if (i < 0 || i >= static_cast<int>(collider.size()))
            {
                return false;
            }
            collider.erase(collider.begin() + static_cast<size_t>(i));
            fixSelectionAfterErase(SelectableObjectType::ColliderVertex, i);
            rmlModel_.DirtyVariable("collider");
            break;
        case SelectableObjectType::Connector:
            if (i < 0 || i >= static_cast<int>(connectors.size()))
            {
                return false;
            }
            connectors.erase(connectors.begin() + static_cast<size_t>(i));
            fixSelectionAfterErase(SelectableObjectType::Connector, i);
            syncStationPartConnectorTextures();
            rmlModel_.DirtyVariable("connectors");
            rmlModel_.DirtyVariable("textures");
            break;
        case SelectableObjectType::TurretExit:
            if (i < 0 || i >= static_cast<int>(turretExits.size()))
            {
                return false;
            }
            turretExits.erase(turretExits.begin() + static_cast<size_t>(i));
            fixSelectionAfterErase(SelectableObjectType::TurretExit, i);
            rmlModel_.DirtyVariable("turretExits");
            break;
        default:
            return false;
    }
    syncListSelectionToRml();
    return true;
}

bool ModdingTools::onEditorKey(ModdingEditorKey editorKey)
{
    if (!moddingModeUsesTextures(activeMode))
    {
        return false;
    }
    switch (editorKey)
    {
        case ModdingEditorKey::Copy:
            copySelectedToClipboard();
            return clipboard_.valid;
        case ModdingEditorKey::Paste:
            return pasteFromClipboard();
        case ModdingEditorKey::Delete:
            return deleteSelectedObject();
    }
    return false;
}

void ModdingTools::onModdingSelectListRow(Rml::DataModelHandle handle,
                                          Rml::Event& event,
                                          const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 2)
    {
        return;
    }
    const string kindStr = args[0].Get<string>("");
    const int idx = args[1].Get<int>(-1);
    const auto kind = magic_enum::enum_cast<SelectableObjectType>(kindStr);
    if (!kind || *kind == SelectableObjectType::None)
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
        syncListSelectionToRml();
        return;
    }
    switch (*kind)
    {
        case SelectableObjectType::Texture:
            if (!moddingModeUsesTextures(activeMode))
            {
                return;
            }
            if (idx < 0 || idx >= static_cast<int>(textures.size()))
            {
                return;
            }
            break;
        case SelectableObjectType::Slot:
            if (activeMode != ModdingToolsMode::Hull)
            {
                return;
            }
            if (idx < 0 || idx >= static_cast<int>(slots.size()))
            {
                return;
            }
            break;
        case SelectableObjectType::ColliderVertex:
            if (!moddingModeUsesCollider(activeMode))
            {
                return;
            }
            if (idx < 0 || idx >= static_cast<int>(collider.size()))
            {
                return;
            }
            break;
        case SelectableObjectType::Connector:
            if (activeMode != ModdingToolsMode::StationPart)
            {
                return;
            }
            if (idx < 0 || idx >= static_cast<int>(connectors.size()))
            {
                return;
            }
            break;
        case SelectableObjectType::TurretExit:
            if (activeMode != ModdingToolsMode::Module
                || moduleInfo.moduleTypeVal != gobj::ModuleType::Turret)
            {
                return;
            }
            if (idx < 0 || idx >= static_cast<int>(turretExits.size()))
            {
                return;
            }
            break;
        default:
            return;
    }
    selectedObjectType = *kind;
    selectedObjectIndex = idx;
    syncListSelectionToRml();
}

void ModdingTools::onSingleClick(const glm::vec2& worldPos,
                                 float worldZoom,
                                 gfx::RenderEngine* renderer,
                                 bool shiftAlignTextures)
{
    suppressDragAfterClick = false;

    if (!moddingModeUsesTextures(activeMode))
    {
        return;
    }

    const float colliderPickR = kColliderPickR / worldZoom;
    const float connectorPickR = kConnectorPickR / worldZoom;

    auto clearSelection = [this]()
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
        syncListSelectionToRml();
    };

    /** Pick priority: structural/edit handles beat decorative layers. Within
     * the same category, lower `z` = foreground; then lower `index` for
     * stability. */
    struct PickCandidate
    {
        SelectableObjectType type = SelectableObjectType::None;
        int index = -1;
        int z = 0;
    };
    auto pickCategoryPriority = [](SelectableObjectType type) -> int
    {
        switch (type)
        {
            case SelectableObjectType::ColliderVertex:
                return 4;
            case SelectableObjectType::Slot:
                return 3;
            case SelectableObjectType::Connector:
                return 2;
            case SelectableObjectType::TurretExit:
                return 2;
            case SelectableObjectType::Texture:
                return 1;
            default:
                return 0;
        }
    };
    auto betterPick = [&](const PickCandidate& a,
                          const PickCandidate& b) -> bool
    {
        const int pa = pickCategoryPriority(a.type);
        const int pb = pickCategoryPriority(b.type);
        if (pa != pb)
        {
            return pa > pb;
        }
        if (a.z != b.z)
        {
            return a.z < b.z;
        }
        return a.index < b.index;
    };
    PickCandidate bestPick{};
    bestPick.index = -1;
    auto consider = [&](SelectableObjectType type, int index, int z)
    {
        PickCandidate c{type, index, z};
        if (bestPick.index < 0 || betterPick(c, bestPick))
        {
            bestPick = c;
        }
    };

    constexpr int kPickImplicitZ = 0;

    if (moddingModeUsesCollider(activeMode))
    {
        for (int i = 0; i < static_cast<int>(collider.size()); ++i)
        {
            const glm::vec2 v(collider[static_cast<size_t>(i)].xVal,
                              collider[static_cast<size_t>(i)].yVal);
            if (hitDisc(worldPos, v, colliderPickR))
            {
                consider(
                    SelectableObjectType::ColliderVertex, i, kPickImplicitZ);
            }
        }
    }
    if (activeMode == ModdingToolsMode::Hull)
    {
        for (int i = 0; i < static_cast<int>(slots.size()); ++i)
        {
            if (hitSlot(worldPos, slots[static_cast<size_t>(i)], renderer))
            {
                consider(SelectableObjectType::Slot,
                         i,
                         slotDrawZ(slots[static_cast<size_t>(i)]));
            }
        }
    }
    else if (activeMode == ModdingToolsMode::Module)
    {
        if (moduleInfo.moduleTypeVal == gobj::ModuleType::Turret)
        {
            for (int i = 0; i < static_cast<int>(turretExits.size()); ++i)
            {
                const glm::vec2 e(turretExits[static_cast<size_t>(i)].xVal,
                                  turretExits[static_cast<size_t>(i)].yVal);
                if (hitDisc(worldPos, e, colliderPickR))
                {
                    consider(
                        SelectableObjectType::TurretExit, i, kPickImplicitZ);
                }
            }
        }
    }
    else if (moddingModeUsesConnectors(activeMode))
    {
        for (int i = 0; i < static_cast<int>(connectors.size()); ++i)
        {
            const glm::vec2 c(connectors[static_cast<size_t>(i)].posXVal,
                              connectors[static_cast<size_t>(i)].posYVal);
            if (hitDisc(worldPos, c, connectorPickR))
            {
                consider(SelectableObjectType::Connector, i, kPickImplicitZ);
            }
        }
    }

    for (int i = 0; i < static_cast<int>(textures.size()); ++i)
    {
        if (hitTexture(worldPos, textures[static_cast<size_t>(i)]))
        {
            consider(SelectableObjectType::Texture,
                     i,
                     textures[static_cast<size_t>(i)].zIndexVal);
        }
    }

    auto applyPick = [this](const PickCandidate& p)
    {
        selectedObjectType = p.type;
        selectedObjectIndex = p.index;
        syncListSelectionToRml();
    };

    if (shiftAlignTextures
        && selectedObjectType == SelectableObjectType::Texture
        && selectedObjectIndex >= 0
        && selectedObjectIndex < static_cast<int>(textures.size()))
    {
        const TextureInfo& selectedTex =
            textures[static_cast<size_t>(selectedObjectIndex)];
        const glm::vec2 selDraw = moddingTextureDrawSize(selectedTex);
        const float snapDist = std::max(selDraw.x, selDraw.y) * 2.0f
                               + kModdingTexDrawOverlapAddWorld;
        const float snapDistSq = snapDist * snapDist;

        int anchorIdx = -1;
        float bestDistSq = std::numeric_limits<float>::max();
        int bestZ = 0;
        for (int i = 0; i < static_cast<int>(textures.size()); ++i)
        {
            if (i == selectedObjectIndex)
            {
                continue;
            }
            const TextureInfo& cand = textures[static_cast<size_t>(i)];
            const float d2 = distSqPointToModdingTexture(worldPos, cand);
            if (d2 > snapDistSq)
            {
                continue;
            }
            const int zi = cand.zIndexVal;
            const bool betterDist = d2 < bestDistSq - 1.0e-6f;
            const bool sameDistPreferBack =
                std::fabs(d2 - bestDistSq) <= 1.0e-6f
                && (anchorIdx < 0 || zi < bestZ
                    || (zi == bestZ && i < anchorIdx));
            if (anchorIdx < 0 || betterDist || sameDistPreferBack)
            {
                anchorIdx = i;
                bestDistSq = d2;
                bestZ = zi;
            }
        }
        if (anchorIdx >= 0)
        {
            shiftAlignSelectedTextureToAnchor(
                textures[static_cast<size_t>(selectedObjectIndex)],
                textures[static_cast<size_t>(anchorIdx)],
                worldPos);
            suppressDragAfterClick = true;
            if (rmlModel_)
            {
                rmlModel_.DirtyVariable("textures");
            }
            return;
        }
    }

    if (bestPick.index >= 0)
    {
        applyPick(bestPick);
        return;
    }

    clearSelection();
}

void ModdingTools::onLeftMouseDown(const glm::vec2& worldPos,
                                   float worldZoom,
                                   float dragThresholdWorld,
                                   gfx::RenderEngine* renderer,
                                   bool shiftAlignTextures)
{
    (void)worldZoom;
    (void)renderer;
    (void)shiftAlignTextures;
    lmbDragPressWorld = worldPos;
    lmbDragThresholdCfg = dragThresholdWorld;
    lmbPastDragDeadzone = false;
    suppressDragAfterClick = false;
    lmbWorldPressTracked = true;
    lmbHadSelectionOnPress = selectedObjectType != SelectableObjectType::None;
    dragSelectedObject = lmbHadSelectionOnPress;
}

void ModdingTools::onLeftMouseDrag(const glm::vec2& worldPos,
                                   float worldZoom,
                                   bool mouseDragActiveLmb)
{
    if (!dragSelectedObject || selectedObjectIndex < 0)
    {
        return;
    }
    if (!lmbPastDragDeadzone)
    {
        if (!pastDragDeadzone(lmbDragPressWorld,
                              worldPos,
                              worldZoom,
                              lmbDragThresholdCfg,
                              mouseDragActiveLmb))
        {
            return;
        }
        lmbPastDragDeadzone = true;
    }

    switch (selectedObjectType)
    {
        case SelectableObjectType::Texture:
            if (selectedObjectIndex >= static_cast<int>(textures.size()))
            {
                return;
            }
            textures[static_cast<size_t>(selectedObjectIndex)].posXVal =
                worldPos.x;
            textures[static_cast<size_t>(selectedObjectIndex)].posYVal =
                worldPos.y;
            floatToString(
                textures[static_cast<size_t>(selectedObjectIndex)].posXVal,
                textures[static_cast<size_t>(selectedObjectIndex)].posX,
                2);
            floatToString(
                textures[static_cast<size_t>(selectedObjectIndex)].posYVal,
                textures[static_cast<size_t>(selectedObjectIndex)].posY,
                2);
            rmlModel_.DirtyVariable("textures");
            break;
        case SelectableObjectType::Slot:
            if (selectedObjectIndex >= static_cast<int>(slots.size()))
            {
                return;
            }
            slots[static_cast<size_t>(selectedObjectIndex)].posXVal =
                worldPos.x;
            slots[static_cast<size_t>(selectedObjectIndex)].posYVal =
                worldPos.y;
            floatToString(
                slots[static_cast<size_t>(selectedObjectIndex)].posXVal,
                slots[static_cast<size_t>(selectedObjectIndex)].posX,
                2);
            floatToString(
                slots[static_cast<size_t>(selectedObjectIndex)].posYVal,
                slots[static_cast<size_t>(selectedObjectIndex)].posY,
                2);
            rmlModel_.DirtyVariable("slots");
            break;
        case SelectableObjectType::ColliderVertex:
            if (selectedObjectIndex >= static_cast<int>(collider.size()))
            {
                return;
            }
            collider[static_cast<size_t>(selectedObjectIndex)].xVal =
                worldPos.x;
            collider[static_cast<size_t>(selectedObjectIndex)].yVal =
                worldPos.y;
            break;
        case SelectableObjectType::Connector:
            if (selectedObjectIndex >= static_cast<int>(connectors.size()))
            {
                return;
            }
            connectors[static_cast<size_t>(selectedObjectIndex)].posXVal =
                worldPos.x;
            connectors[static_cast<size_t>(selectedObjectIndex)].posYVal =
                worldPos.y;
            floatToString(
                connectors[static_cast<size_t>(selectedObjectIndex)].posXVal,
                connectors[static_cast<size_t>(selectedObjectIndex)].posX,
                2);
            floatToString(
                connectors[static_cast<size_t>(selectedObjectIndex)].posYVal,
                connectors[static_cast<size_t>(selectedObjectIndex)].posY,
                2);
            rmlModel_.DirtyVariable("connectors");
            if (activeMode == ModdingToolsMode::StationPart)
            {
                syncStationPartConnectorTextures();
                rmlModel_.DirtyVariable("textures");
            }
            break;
        case SelectableObjectType::TurretExit:
            if (selectedObjectIndex >= static_cast<int>(turretExits.size()))
            {
                return;
            }
            turretExits[static_cast<size_t>(selectedObjectIndex)].xVal =
                worldPos.x;
            turretExits[static_cast<size_t>(selectedObjectIndex)].yVal =
                worldPos.y;
            floatToString(
                turretExits[static_cast<size_t>(selectedObjectIndex)].xVal,
                turretExits[static_cast<size_t>(selectedObjectIndex)].x,
                2);
            floatToString(
                turretExits[static_cast<size_t>(selectedObjectIndex)].yVal,
                turretExits[static_cast<size_t>(selectedObjectIndex)].y,
                2);
            rmlModel_.DirtyVariable("turretExits");
            break;
        case SelectableObjectType::None:
        default:
            break;
    }
}

void ModdingTools::onLeftMouseUp(const glm::vec2& worldPos,
                                 float worldZoom,
                                 gfx::RenderEngine* renderer,
                                 bool shiftAlignTextures)
{
    const bool syncColliderUiAfterDrag =
        dragSelectedObject && lmbPastDragDeadzone
        && selectedObjectType == SelectableObjectType::ColliderVertex;
    if (lmbWorldPressTracked
        && (!lmbHadSelectionOnPress || !lmbPastDragDeadzone))
    {
        onSingleClick(worldPos, worldZoom, renderer, shiftAlignTextures);
    }
    dragSelectedObject = false;
    lmbPastDragDeadzone = false;
    lmbHadSelectionOnPress = false;
    lmbWorldPressTracked = false;
    if (syncColliderUiAfterDrag && rmlModel_)
    {
        rmlModel_.DirtyVariable("collider");
    }
}

void ModdingTools::onRightMouseDown(const glm::vec2& worldPos,
                                    float dragThresholdWorld)
{
    rmbDragPressWorld = worldPos;
    rmbDragThresholdCfg = dragThresholdWorld;
    rmbPastDragDeadzone = false;
    rmbRotatePrevWorld = worldPos;
    rmbRotateGesture = false;
    if (!moddingModeUsesTextures(activeMode))
    {
        return;
    }
    switch (selectedObjectType)
    {
        case SelectableObjectType::Texture:
            if (selectedObjectIndex >= 0
                && selectedObjectIndex < static_cast<int>(textures.size()))
            {
                rmbRotateGesture = true;
            }
            break;
        case SelectableObjectType::Slot:
            if (selectedObjectIndex >= 0
                && selectedObjectIndex < static_cast<int>(slots.size()))
            {
                rmbRotateGesture = true;
            }
            break;
        case SelectableObjectType::Connector:
            if (activeMode == ModdingToolsMode::StationPart
                && selectedObjectIndex >= 0
                && selectedObjectIndex < static_cast<int>(connectors.size()))
            {
                rmbRotateGesture = true;
            }
            break;
        default:
            break;
    }
}

void ModdingTools::onRightMouseDrag(const glm::vec2& worldPos,
                                    float worldZoom,
                                    bool mouseDragActiveRmb)
{
    (void)worldZoom;
    if (!rmbRotateGesture)
    {
        return;
    }
    if (!rmbPastDragDeadzone)
    {
        if (!pastDragDeadzone(rmbDragPressWorld,
                              worldPos,
                              worldZoom,
                              rmbDragThresholdCfg,
                              mouseDragActiveRmb))
        {
            return;
        }
        rmbPastDragDeadzone = true;
    }

    glm::vec2 pivot{};
    float* rotDeg = nullptr;
    switch (selectedObjectType)
    {
        case SelectableObjectType::Texture:
        {
            if (selectedObjectIndex < 0
                || selectedObjectIndex >= static_cast<int>(textures.size()))
            {
                return;
            }
            TextureInfo& t = textures[static_cast<size_t>(selectedObjectIndex)];
            pivot = {t.posXVal, t.posYVal};
            rotDeg = &t.rotVal;
            break;
        }
        case SelectableObjectType::Slot:
        {
            if (selectedObjectIndex < 0
                || selectedObjectIndex >= static_cast<int>(slots.size()))
            {
                return;
            }
            SlotInfo& s = slots[static_cast<size_t>(selectedObjectIndex)];
            pivot = {s.posXVal, s.posYVal};
            rotDeg = &s.rotVal;
            break;
        }
        case SelectableObjectType::Connector:
        {
            if (selectedObjectIndex < 0
                || selectedObjectIndex >= static_cast<int>(connectors.size()))
            {
                return;
            }
            ConnectorInfo& c =
                connectors[static_cast<size_t>(selectedObjectIndex)];
            pivot = {c.posXVal, c.posYVal};
            rotDeg = &c.rotDegVal;
            break;
        }
        default:
            return;
    }

    const glm::vec2 fromPrev = rmbRotatePrevWorld - pivot;
    const glm::vec2 toCur = worldPos - pivot;
    if (glm::dot(fromPrev, fromPrev) < 1e-8f || glm::dot(toCur, toCur) < 1e-8f)
    {
        rmbRotatePrevWorld = worldPos;
        return;
    }
    const float anglePrev = std::atan2(fromPrev.y, fromPrev.x);
    const float angleCur = std::atan2(toCur.y, toCur.x);
    float deltaRad = angleCur - anglePrev;
    constexpr float kPi = 3.14159265358979323846f;
    while (deltaRad > kPi)
    {
        deltaRad -= 2.0f * kPi;
    }
    while (deltaRad < -kPi)
    {
        deltaRad += 2.0f * kPi;
    }
    *rotDeg += smath::radToDeg(deltaRad);
    rmbRotatePrevWorld = worldPos;

    switch (selectedObjectType)
    {
        case SelectableObjectType::Texture:
        {
            TextureInfo& t = textures[static_cast<size_t>(selectedObjectIndex)];
            floatToString(t.rotVal, t.rot, 2);
            rmlModel_.DirtyVariable("textures");
            break;
        }
        case SelectableObjectType::Slot:
        {
            SlotInfo& s = slots[static_cast<size_t>(selectedObjectIndex)];
            floatToString(s.rotVal, s.rot, 2);
            rmlModel_.DirtyVariable("slots");
            break;
        }
        case SelectableObjectType::Connector:
        {
            ConnectorInfo& c =
                connectors[static_cast<size_t>(selectedObjectIndex)];
            floatToString(c.rotDegVal, c.rot, 2);
            rmlModel_.DirtyVariable("connectors");
            if (activeMode == ModdingToolsMode::StationPart)
            {
                syncStationPartConnectorTextures();
                rmlModel_.DirtyVariable("textures");
            }
            break;
        }
        default:
            break;
    }
}

void ModdingTools::onRightMouseUp()
{
    rmbRotateGesture = false;
    rmbPastDragDeadzone = false;
}

void ModdingTools::setupDataModel(ui::UserInterface& userInterface)
{
    auto moddingToolsConstructor = userInterface.getDataModel("modding-tools");
    if (!moddingToolsConstructor)
    {
        return;
    }
    LG_D("Data model 'modding-tools' created");
    mode = std::string(magic_enum::enum_name(activeMode));
    moddingToolsConstructor.Bind("mode", &mode);
    moddingToolsConstructor.BindEventCallback(
        "onModdingNewHull", &ModdingTools::onModdingNewHull, this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingNewModule", &ModdingTools::onModdingNewModule, this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingNewStationPart",
        &ModdingTools::onModdingNewStationPart,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingNewProjectile", &ModdingTools::onModdingNewProjectile, this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingNewMissile", &ModdingTools::onModdingNewMissile, this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingNewAsteroid", &ModdingTools::onModdingNewAsteroid, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddCompositionEntry", &ModdingTools::onAddCompositionEntry, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearComposition", &ModdingTools::onClearComposition, this);
    moddingToolsConstructor.BindEventCallback(
        "onRemoveCompositionEntry",
        &ModdingTools::onRemoveCompositionEntry,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onAddChildEntry", &ModdingTools::onAddChildEntry, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearChildren", &ModdingTools::onClearChildren, this);
    moddingToolsConstructor.BindEventCallback(
        "onRemoveChildEntry", &ModdingTools::onRemoveChildEntry, this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingFileSave", &ModdingTools::onModdingFileSave, this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingFileLoad", &ModdingTools::onModdingFileLoad, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddTexture", &ModdingTools::onAddTexture, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearTextures", &ModdingTools::onClearTextures, this);
    moddingToolsConstructor.BindEventCallback(
        "removeTexture", &ModdingTools::onRemoveTexture, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddBaseTexture", &ModdingTools::onAddBaseTexture, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearBaseTextures", &ModdingTools::onClearBaseTextures, this);
    moddingToolsConstructor.BindEventCallback(
        "removeBaseTexture", &ModdingTools::onRemoveBaseTexture, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddSlot", &ModdingTools::onAddSlot, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearSlots", &ModdingTools::onClearSlots, this);
    moddingToolsConstructor.BindEventCallback(
        "removeSlot", &ModdingTools::onRemoveSlot, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddColliderVertex", &ModdingTools::onAddColliderVertex, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearColliderVertices",
        &ModdingTools::onClearColliderVertices,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onRemoveColliderVertex", &ModdingTools::onRemoveColliderVertex, this);
    moddingToolsConstructor.BindEventCallback(
        "onAutoGenerateCollider", &ModdingTools::onAutoGenerateCollider, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddConnector", &ModdingTools::onAddConnector, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearConnectors", &ModdingTools::onClearConnectors, this);
    moddingToolsConstructor.BindEventCallback(
        "onRemoveConnector", &ModdingTools::onRemoveConnector, this);
    moddingToolsConstructor.BindEventCallback(
        "onAddTurretExit", &ModdingTools::onAddTurretExit, this);
    moddingToolsConstructor.BindEventCallback(
        "onClearTurretExits", &ModdingTools::onClearTurretExits, this);
    moddingToolsConstructor.BindEventCallback(
        "onRemoveTurretExit", &ModdingTools::onRemoveTurretExit, this);
    moddingToolsConstructor.BindEventCallback(
        "onTextureNameFocus", &ModdingTools::onTextureNameFocus, this);
    moddingToolsConstructor.BindEventCallback(
        "onGlobalNewTexturePickerFocus",
        &ModdingTools::onGlobalNewTexturePickerFocus,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onTextureRowNonNameFocus",
        &ModdingTools::onTextureRowNonNameFocus,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onPickTextureName", &ModdingTools::onPickTextureName, this);
    moddingToolsConstructor.BindEventCallback(
        "onPickNewTextureNameFromPicker",
        &ModdingTools::onPickNewTextureNameFromPicker,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onBaseTextureNameFocus", &ModdingTools::onBaseTextureNameFocus, this);
    moddingToolsConstructor.BindEventCallback(
        "onGlobalNewBaseTexturePickerFocus",
        &ModdingTools::onGlobalNewBaseTexturePickerFocus,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onBaseTextureRowNonNameFocus",
        &ModdingTools::onBaseTextureRowNonNameFocus,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onPickBaseTextureName", &ModdingTools::onPickBaseTextureName, this);
    moddingToolsConstructor.BindEventCallback(
        "onPickNewBaseTextureNameFromPicker",
        &ModdingTools::onPickNewBaseTextureNameFromPicker,
        this);
    moddingToolsConstructor.BindEventCallback(
        "onModdingSelectListRow", &ModdingTools::onModdingSelectListRow, this);
    if (auto storageVolumesHandle =
            moddingToolsConstructor.RegisterStruct<StorageVolumesInfo>())
    {
        storageVolumesHandle.RegisterMember("containerS",
                                            &StorageVolumesInfo::containerS);
        storageVolumesHandle.RegisterMember("containerL",
                                            &StorageVolumesInfo::containerL);
        storageVolumesHandle.RegisterMember("tank", &StorageVolumesInfo::tank);
        storageVolumesHandle.RegisterMember("bulk", &StorageVolumesInfo::bulk);
    }
    if (auto hullHandle = moddingToolsConstructor.RegisterStruct<GeneralInfo>())
    {
        hullHandle.RegisterMember("name", &GeneralInfo::name);
        hullHandle.RegisterMember("hp", &GeneralInfo::hp);
        hullHandle.RegisterMember("width", &GeneralInfo::width);
        hullHandle.RegisterMember("length", &GeneralInfo::length);
        hullHandle.RegisterMember("mass", &GeneralInfo::mass);
        hullHandle.RegisterMember("inertia", &GeneralInfo::inertia);
        hullHandle.RegisterMember("internalVolume",
                                  &GeneralInfo::internalVolume);
        hullHandle.RegisterMember("internalGyroTorque",
                                  &GeneralInfo::internalGyroTorque);
        hullHandle.RegisterMember("shipClass", &GeneralInfo::shipClass);
        hullHandle.RegisterMember("storageVolumes",
                                  &GeneralInfo::storageVolumes);
        hullHandle.RegisterMember("colliderRestitution",
                                  &GeneralInfo::colliderRestitutionVal);
    }
    moddingToolsConstructor.Bind("hull", &genInfo);
    if (auto stationPartHandle =
            moddingToolsConstructor.RegisterStruct<StationPartInfo>())
    {
        stationPartHandle.RegisterMember("partType",
                                         &StationPartInfo::partType);
        stationPartHandle.RegisterMember("storageVolumes",
                                         &StationPartInfo::storageVolumes);
    }
    moddingToolsConstructor.Bind("stationPart", &stationPartInfo);
    if (auto projectileHandle =
            moddingToolsConstructor.RegisterStruct<ProjectileInfo>())
    {
        projectileHandle.RegisterMember("description",
                                          &ProjectileInfo::description);
        projectileHandle.RegisterMember("dmg", &ProjectileInfo::dmg);
        projectileHandle.RegisterMember("lifetime", &ProjectileInfo::lifetime);
        projectileHandle.RegisterMember("damageType",
                                        &ProjectileInfo::damageType);
    }
    moddingToolsConstructor.Bind("projectile", &projectileInfo);
    if (auto missileHandle =
            moddingToolsConstructor.RegisterStruct<MissileInfo>())
    {
        missileHandle.RegisterMember("description", &MissileInfo::description);
        missileHandle.RegisterMember("dmg", &MissileInfo::dmg);
        missileHandle.RegisterMember("detonationRadius",
                                     &MissileInfo::detonationRadius);
        missileHandle.RegisterMember("lifetime", &MissileInfo::lifetime);
        missileHandle.RegisterMember("damageType", &MissileInfo::damageType);
    }
    moddingToolsConstructor.Bind("missile", &missileInfo);
    if (auto asteroidHandle =
            moddingToolsConstructor.RegisterStruct<AsteroidInfo>())
    {
        asteroidHandle.RegisterMember("description",
                                      &AsteroidInfo::description);
        asteroidHandle.RegisterMember("asteroidType",
                                      &AsteroidInfo::asteroidType);
        asteroidHandle.RegisterMember("volume", &AsteroidInfo::volume);
    }
    moddingToolsConstructor.Bind("asteroid", &asteroidInfo);
    if (auto compositionHandle =
            moddingToolsConstructor.RegisterStruct<CompositionEntryInfo>())
    {
        compositionHandle.RegisterMember("itemName",
                                       &CompositionEntryInfo::itemName);
        compositionHandle.RegisterMember("fraction",
                                       &CompositionEntryInfo::fraction);
    }
    moddingToolsConstructor.RegisterArray<std::vector<CompositionEntryInfo>>();
    moddingToolsConstructor.Bind("composition", &compositionEntries);
    if (auto childHandle =
            moddingToolsConstructor.RegisterStruct<ChildEntryInfo>())
    {
        childHandle.RegisterMember("asteroidName", &ChildEntryInfo::asteroidName);
        childHandle.RegisterMember("count", &ChildEntryInfo::count);
    }
    moddingToolsConstructor.RegisterArray<std::vector<ChildEntryInfo>>();
    moddingToolsConstructor.Bind("children", &childrenEntries);
    moddingToolsConstructor.Bind("extendComposition", &extendComposition);
    moddingToolsConstructor.Bind("extendChildren", &extendChildren);
    if (auto moduleHandle =
            moddingToolsConstructor.RegisterStruct<ModuleInfo>())
    {
        moduleHandle.RegisterMember("moduleType", &ModuleInfo::moduleType);
        moduleHandle.RegisterMember("slotType", &ModuleInfo::slotType);
        moduleHandle.RegisterMember("description", &ModuleInfo::description);
        moduleHandle.RegisterMember("mass", &ModuleInfo::mass);
        moduleHandle.RegisterMember("maxThrust", &ModuleInfo::maxThrust);
        moduleHandle.RegisterMember("storageVolumes",
                                    &ModuleInfo::storageVolumes);
        moduleHandle.RegisterMember("hangarMaxShipClass",
                                    &ModuleInfo::hangarMaxShipClass);
        moduleHandle.RegisterMember("hangarSpace", &ModuleInfo::hangarSpace);
        moduleHandle.RegisterMember("turretType", &ModuleInfo::turretType);
        moduleHandle.RegisterMember("turretProjectile",
                                    &ModuleInfo::turretProjectile);
        moduleHandle.RegisterMember("turretMissile", &ModuleInfo::turretMissile);
        moduleHandle.RegisterMember("turretNumBarrels",
                                    &ModuleInfo::turretNumBarrels);
        moduleHandle.RegisterMember("turretRotSpeed",
                                    &ModuleInfo::turretRotSpeed);
        moduleHandle.RegisterMember("turretOffsetX",
                                    &ModuleInfo::turretOffsetX);
        moduleHandle.RegisterMember("turretOffsetY",
                                    &ModuleInfo::turretOffsetY);
        moduleHandle.RegisterMember("turretRot", &ModuleInfo::turretRot);
        moduleHandle.RegisterMember("turretExitSpeed",
                                    &ModuleInfo::turretExitSpeed);
        moduleHandle.RegisterMember("turretReloadTime",
                                    &ModuleInfo::turretReloadTime);
        moduleHandle.RegisterMember("turretDps", &ModuleInfo::turretDps);
        moduleHandle.RegisterMember("turretBeamWidth",
                                    &ModuleInfo::turretBeamWidth);
        moduleHandle.RegisterMember("turretBeamLength",
                                    &ModuleInfo::turretBeamLength);
        moduleHandle.RegisterMember("turretBeamColor",
                                    &ModuleInfo::turretBeamColor);
        moduleHandle.RegisterMember("turretArcAngle",
                                    &ModuleInfo::turretArcAngle);
        moduleHandle.RegisterMember("turretArcLength",
                                    &ModuleInfo::turretArcLength);
        moduleHandle.RegisterMember("turretArcColor",
                                    &ModuleInfo::turretArcColor);
    }
    moddingToolsConstructor.Bind("module", &moduleInfo);
    moddingToolsConstructor.RegisterArray<std::vector<string>>();
    if (auto textureHandle =
            moddingToolsConstructor.RegisterStruct<TextureInfo>())
    {
        // Use string-backed editable fields to avoid disruptive parse resets
        // while the user is still typing (e.g. "-", "0.").
        textureHandle.RegisterMember("name", &TextureInfo::name);
        textureHandle.RegisterMember("posX", &TextureInfo::posX);
        textureHandle.RegisterMember("posY", &TextureInfo::posY);
        textureHandle.RegisterMember("sizeX", &TextureInfo::sizeX);
        textureHandle.RegisterMember("sizeY", &TextureInfo::sizeY);
        textureHandle.RegisterMember("rot", &TextureInfo::rot);
        textureHandle.RegisterMember("flags", &TextureInfo::flags);
        textureHandle.RegisterMember("zIndex", &TextureInfo::zIndex);
        textureHandle.RegisterMember("tileCntX", &TextureInfo::tileCntX);
        textureHandle.RegisterMember("tileCntY", &TextureInfo::tileCntY);
        textureHandle.RegisterMember("tileOffX", &TextureInfo::tileOffX);
        textureHandle.RegisterMember("tileOffY", &TextureInfo::tileOffY);
        textureHandle.RegisterMember("tileModifiers",
                                     &TextureInfo::tileModifiers);
        textureHandle.RegisterMember("nameSuggestions",
                                     &TextureInfo::nameSuggestions);
    }
    moddingToolsConstructor.RegisterArray<std::vector<TextureInfo>>();
    moddingToolsConstructor.Bind("textures", &textures);
    moddingToolsConstructor.Bind("baseTextures", &baseTextures);
    moddingToolsConstructor.Bind("renderTextureNames", &renderTextureNames);
    moddingToolsConstructor.Bind("activeTextureIndex", &activeTextureIndex);
    moddingToolsConstructor.Bind("selectedListKind", &selectedListKind);
    moddingToolsConstructor.Bind("selectedListIndex", &selectedListIndex);
    moddingToolsConstructor.Bind("textureRowNameFocusIndex",
                                 &textureRowNameFocusIndex);
    moddingToolsConstructor.Bind("newTexturePickerName", &newTexturePickerName);
    moddingToolsConstructor.Bind("filteredNewTexturePickerNames",
                                 &filteredNewTexturePickerNames);
    moddingToolsConstructor.Bind("newBaseTexturePickerName",
                                 &newBaseTexturePickerName);
    moddingToolsConstructor.Bind("filteredNewBaseTexturePickerNames",
                                 &filteredNewBaseTexturePickerNames);
    moddingToolsConstructor.Bind("baseTextureRowNameFocusIndex",
                                 &baseTextureRowNameFocusIndex);
    if (auto slotHandle = moddingToolsConstructor.RegisterStruct<SlotInfo>())
    {
        slotHandle.RegisterMember("slotType", &SlotInfo::slotType);
        slotHandle.RegisterMember("posX", &SlotInfo::posX);
        slotHandle.RegisterMember("posY", &SlotInfo::posY);
        slotHandle.RegisterMember("rot", &SlotInfo::rot);
        slotHandle.RegisterMember("minAngle", &SlotInfo::minAngle);
        slotHandle.RegisterMember("maxAngle", &SlotInfo::maxAngle);
        slotHandle.RegisterMember("hasAngleLimits", &SlotInfo::hasAngleLimits);
    }
    moddingToolsConstructor.RegisterArray<std::vector<SlotInfo>>();
    moddingToolsConstructor.Bind("slots", &slots);

    if (auto colliderHandle =
            moddingToolsConstructor.RegisterStruct<ColliderVertex>())
    {
        colliderHandle.RegisterMember("xVal", &ColliderVertex::xVal);
        colliderHandle.RegisterMember("yVal", &ColliderVertex::yVal);
    }
    moddingToolsConstructor.RegisterArray<std::vector<ColliderVertex>>();
    moddingToolsConstructor.Bind("collider", &collider);
    if (auto connectorHandle =
            moddingToolsConstructor.RegisterStruct<ConnectorInfo>())
    {
        connectorHandle.RegisterMember("posX", &ConnectorInfo::posX);
        connectorHandle.RegisterMember("posY", &ConnectorInfo::posY);
        connectorHandle.RegisterMember("rot", &ConnectorInfo::rot);
    }
    moddingToolsConstructor.RegisterArray<std::vector<ConnectorInfo>>();
    moddingToolsConstructor.Bind("connectors", &connectors);
    if (auto turretExitHandle =
            moddingToolsConstructor.RegisterStruct<TurretExitInfo>())
    {
        turretExitHandle.RegisterMember("x", &TurretExitInfo::x);
        turretExitHandle.RegisterMember("y", &TurretExitInfo::y);
    }
    moddingToolsConstructor.RegisterArray<std::vector<TurretExitInfo>>();
    moddingToolsConstructor.Bind("turretExits", &turretExits);

    moddingToolsConstructor.Bind("openFilepath", &openFilepath);
    moddingToolsConstructor.Bind("extendTextures", &extendTextures);
    moddingToolsConstructor.Bind("extendSlots", &extendSlots);
    moddingToolsConstructor.Bind("extendCollider", &extendCollider);
    moddingToolsConstructor.Bind("extendConnectors", &extendConnectors);

    rmlModel_ = moddingToolsConstructor.GetModelHandle();
}

void ModdingTools::onModdingNewHull(Rml::DataModelHandle handle,
                                    Rml::Event& event,
                                    const Rml::VariantList& args)
{
    activeMode = ModdingToolsMode::Hull;
    openFilepath = "";
    genInfo = GeneralInfo{};
    stationPartInfo = StationPartInfo{};
    textures.clear();
    baseTextures.clear();
    baseTextures.clear();
    textureSizeAppliedForName.clear();
    baseTextureSizeAppliedForName.clear();
    resetNewTexturePickerState();
    slots.clear();
    collider.clear();
    connectors.clear();
    turretExits.clear();
    genInfo.colliderRestitutionVal = 0.1f;
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncModeToRml();
    updateHullDerivedFromCollider();
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("stationPart");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("slots");
    handle.DirtyVariable("collider");
    handle.DirtyVariable("connectors");
    handle.DirtyVariable("turretExits");
    syncListSelectionToRml();
    LG_D("Modding tools: new hull");
}

void ModdingTools::onModdingNewModule(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    activeMode = ModdingToolsMode::Module;
    openFilepath = "";
    genInfo = GeneralInfo{};
    moduleInfo = ModuleInfo{};
    stationPartInfo = StationPartInfo{};
    textures.clear();
    baseTextures.clear();
    textureSizeAppliedForName.clear();
    baseTextureSizeAppliedForName.clear();
    resetNewTexturePickerState();
    slots.clear();
    collider.clear();
    connectors.clear();
    turretExits.clear();
    turretExits.clear();
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncModeToRml();
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("module");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("turretExits");
    syncListSelectionToRml();
    LG_D("Modding tools: new module");
}

void ModdingTools::onModdingNewStationPart(Rml::DataModelHandle handle,
                                           Rml::Event& event,
                                           const Rml::VariantList& args)
{
    activeMode = ModdingToolsMode::StationPart;
    openFilepath = "";
    genInfo = GeneralInfo{};
    stationPartInfo = StationPartInfo{};
    textures.clear();
    baseTextures.clear();
    textureSizeAppliedForName.clear();
    baseTextureSizeAppliedForName.clear();
    resetNewTexturePickerState();
    slots.clear();
    collider.clear();
    connectors.clear();
    genInfo.colliderRestitutionVal = 0.1f;
    hpVal = 1000.0f;
    floatToString(hpVal, genInfo.hp, 2);
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncModeToRml();
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("stationPart");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("baseTextures");
    handle.DirtyVariable("collider");
    handle.DirtyVariable("connectors");
    handle.DirtyVariable("turretExits");
    syncListSelectionToRml();
    LG_D("Modding tools: new station part");
}

void ModdingTools::onModdingNewProjectile(Rml::DataModelHandle handle,
                                          Rml::Event& event,
                                          const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    activeMode = ModdingToolsMode::Projectile;
    openFilepath = "";
    genInfo = GeneralInfo{};
    projectileInfo = ProjectileInfo{};
    stationPartInfo = StationPartInfo{};
    moduleInfo = ModuleInfo{};
    missileInfo = MissileInfo{};
    textures.clear();
    baseTextures.clear();
    textureSizeAppliedForName.clear();
    baseTextureSizeAppliedForName.clear();
    resetNewTexturePickerState();
    slots.clear();
    collider.clear();
    connectors.clear();
    turretExits.clear();
    genInfo.colliderRestitutionVal = 0.1f;
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncModeToRml();
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("projectile");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("collider");
    syncListSelectionToRml();
    LG_D("Modding tools: new projectile");
}

void ModdingTools::onModdingNewMissile(Rml::DataModelHandle handle,
                                       Rml::Event& event,
                                       const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    activeMode = ModdingToolsMode::Missile;
    openFilepath = "";
    genInfo = GeneralInfo{};
    missileInfo = MissileInfo{};
    stationPartInfo = StationPartInfo{};
    moduleInfo = ModuleInfo{};
    projectileInfo = ProjectileInfo{};
    textures.clear();
    baseTextures.clear();
    textureSizeAppliedForName.clear();
    baseTextureSizeAppliedForName.clear();
    resetNewTexturePickerState();
    slots.clear();
    collider.clear();
    connectors.clear();
    turretExits.clear();
    genInfo.colliderRestitutionVal = 0.1f;
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncModeToRml();
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("missile");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("collider");
    syncListSelectionToRml();
    LG_D("Modding tools: new missile");
}

void ModdingTools::onModdingNewAsteroid(Rml::DataModelHandle handle,
                                        Rml::Event& event,
                                        const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    activeMode = ModdingToolsMode::Asteroid;
    openFilepath = "";
    genInfo = GeneralInfo{};
    asteroidInfo = AsteroidInfo{};
    projectileInfo = ProjectileInfo{};
    missileInfo = MissileInfo{};
    stationPartInfo = StationPartInfo{};
    moduleInfo = ModuleInfo{};
    compositionEntries.clear();
    childrenEntries.clear();
    textures.clear();
    baseTextures.clear();
    textureSizeAppliedForName.clear();
    baseTextureSizeAppliedForName.clear();
    resetNewTexturePickerState();
    slots.clear();
    collider.clear();
    connectors.clear();
    turretExits.clear();
    genInfo.colliderRestitutionVal = 0.1f;
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncModeToRml();
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("asteroid");
    handle.DirtyVariable("composition");
    handle.DirtyVariable("children");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("collider");
    syncListSelectionToRml();
    LG_D("Modding tools: new asteroid");
}

void ModdingTools::onAddCompositionEntry(Rml::DataModelHandle handle,
                                         Rml::Event& event,
                                         const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    compositionEntries.push_back(CompositionEntryInfo{});
    rmlModel_.DirtyVariable("composition");
}

void ModdingTools::onClearComposition(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    compositionEntries.clear();
    rmlModel_.DirtyVariable("composition");
}

void ModdingTools::onRemoveCompositionEntry(Rml::DataModelHandle handle,
                                            Rml::Event& event,
                                            const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int idx = args[0].Get<int>(0);
    if (idx < 0 || idx >= static_cast<int>(compositionEntries.size()))
    {
        return;
    }
    compositionEntries.erase(compositionEntries.begin() + idx);
    rmlModel_.DirtyVariable("composition");
}

void ModdingTools::onAddChildEntry(Rml::DataModelHandle handle,
                                   Rml::Event& event,
                                   const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    childrenEntries.push_back(ChildEntryInfo{});
    rmlModel_.DirtyVariable("children");
}

void ModdingTools::onClearChildren(Rml::DataModelHandle handle,
                                   Rml::Event& event,
                                   const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    childrenEntries.clear();
    rmlModel_.DirtyVariable("children");
}

void ModdingTools::onRemoveChildEntry(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int idx = args[0].Get<int>(0);
    if (idx < 0 || idx >= static_cast<int>(childrenEntries.size()))
    {
        return;
    }
    childrenEntries.erase(childrenEntries.begin() + idx);
    rmlModel_.DirtyVariable("children");
}

void ModdingTools::onModdingFileSave(Rml::DataModelHandle handle,
                                     Rml::Event& event,
                                     const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    parseEditorNumericFields();

    const string defaultFile =
        sanitizeHullKey(genInfo.name.empty() ? string("asset") : genInfo.name)
        + ".yaml";
    std::string path;
    if (!osh::pick_save_file_path(path, "Save as", defaultFile))
    {
        return;
    }
    switch (activeMode)
    {
        case ModdingToolsMode::Hull:
        {
            if (textures.empty())
            {
                LG_W("Modding tools: no textures to save");
                return;
            }
            if (!saveHullDataToPath(path))
            {
                LG_W("Modding tools: failed to write {}", path);
                return;
            }
            openFilepath = std::move(path);
            handle.DirtyVariable("openFilepath");
            LG_D("Modding tools: saved hull to {}", openFilepath);
        }
        break;
        case ModdingToolsMode::Module:
        {
            if (textures.empty())
            {
                LG_W("Modding tools: no textures to save");
                return;
            }
            if (!saveModuleDataToPath(path))
            {
                LG_W("Modding tools: failed to write {}", path);
                return;
            }
            openFilepath = std::move(path);
            handle.DirtyVariable("openFilepath");
            LG_D("Modding tools: saved module to {}", openFilepath);
        }
        break;
        case ModdingToolsMode::StationPart:
        {
            if (textures.empty())
            {
                LG_W("Modding tools: no textures to save");
                return;
            }
            if (!saveStationPartDataToPath(path))
            {
                LG_W("Modding tools: failed to write {}", path);
                return;
            }
            openFilepath = std::move(path);
            handle.DirtyVariable("openFilepath");
            LG_D("Modding tools: saved station part to {}", openFilepath);
        }
        break;
        case ModdingToolsMode::Projectile:
        {
            if (textures.empty())
            {
                LG_W("Modding tools: no textures to save");
                return;
            }
            if (!saveProjectileDataToPath(path))
            {
                LG_W("Modding tools: failed to write {}", path);
                return;
            }
            openFilepath = std::move(path);
            handle.DirtyVariable("openFilepath");
            LG_D("Modding tools: saved projectile to {}", openFilepath);
        }
        break;
        case ModdingToolsMode::Missile:
        {
            if (textures.empty())
            {
                LG_W("Modding tools: no textures to save");
                return;
            }
            if (!saveMissileDataToPath(path))
            {
                LG_W("Modding tools: failed to write {}", path);
                return;
            }
            openFilepath = std::move(path);
            handle.DirtyVariable("openFilepath");
            LG_D("Modding tools: saved missile to {}", openFilepath);
        }
        break;
        case ModdingToolsMode::Asteroid:
        {
            if (textures.empty())
            {
                LG_W("Modding tools: no textures to save");
                return;
            }
            if (!saveAsteroidDataToPath(path))
            {
                LG_W("Modding tools: failed to write {}", path);
                return;
            }
            openFilepath = std::move(path);
            handle.DirtyVariable("openFilepath");
            LG_D("Modding tools: saved asteroid to {}", openFilepath);
        }
        break;
        default:
            return;
    }
}

void ModdingTools::onModdingFileLoad(Rml::DataModelHandle handle,
                                     Rml::Event& event,
                                     const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    std::string path;
    if (!osh::pick_open_file_path(path, "Open game object YAML", openFilepath))
    {
        return;
    }
    const ModdingToolsMode assetType = determineAssetType(path);
    switch (assetType)
    {
        case ModdingToolsMode::Hull:
            if (!loadHullDataFromPath(path))
            {
                LG_W("Modding tools: failed to load hull from {}", path);
                return;
            }
            LG_D("Modding tools: loaded hull from {}", openFilepath);
            break;
        case ModdingToolsMode::Module:
            if (!loadModuleDataFromPath(path))
            {
                LG_W("Modding tools: failed to load module from {}", path);
                return;
            }
            LG_D("Modding tools: loaded module from {}", openFilepath);
            break;
        case ModdingToolsMode::StationPart:
            if (!loadStationPartDataFromPath(path))
            {
                LG_W("Modding tools: failed to load station part from {}",
                     path);
                return;
            }
            LG_D("Modding tools: loaded station part from {}", openFilepath);
            break;
        case ModdingToolsMode::Projectile:
            if (!loadProjectileDataFromPath(path))
            {
                LG_W("Modding tools: failed to load projectile from {}", path);
                return;
            }
            LG_D("Modding tools: loaded projectile from {}", openFilepath);
            break;
        case ModdingToolsMode::Missile:
            if (!loadMissileDataFromPath(path))
            {
                LG_W("Modding tools: failed to load missile from {}", path);
                return;
            }
            LG_D("Modding tools: loaded missile from {}", openFilepath);
            break;
        case ModdingToolsMode::Asteroid:
            if (!loadAsteroidDataFromPath(path))
            {
                LG_W("Modding tools: failed to load asteroid from {}", path);
                return;
            }
            LG_D("Modding tools: loaded asteroid from {}", openFilepath);
            break;
        default:
            LG_W("Modding tools: unsupported asset type: {}", path);
            return;
    }
    openFilepath = std::move(path);
    handle.DirtyVariable("openFilepath");
    handle.DirtyVariable("hull");
    handle.DirtyVariable("module");
    handle.DirtyVariable("textures");
    handle.DirtyVariable("baseTextures");
    handle.DirtyVariable("slots");
    handle.DirtyVariable("collider");
    handle.DirtyVariable("connectors");
    handle.DirtyVariable("turretExits");
    handle.DirtyVariable("stationPart");
    handle.DirtyVariable("projectile");
    handle.DirtyVariable("missile");
    handle.DirtyVariable("asteroid");
    handle.DirtyVariable("composition");
    handle.DirtyVariable("children");
    handle.DirtyVariable("mode");
    textureSizeAppliedForName.resize(textures.size());
    for (size_t i = 0; i < textures.size(); ++i)
    {
        textureSizeAppliedForName[i] = makeTextureSizeSyncKey(textures[i]);
    }
    resetNewTexturePickerState();
    handle.DirtyVariable("newTexturePickerName");
    handle.DirtyVariable("filteredNewTexturePickerNames");
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;
    textureRowNameFocusIndex = -1;
    syncListSelectionToRml();
}

void ModdingTools::onAddTexture(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    textures.push_back(makeNewTextureEntry());
    textureSizeAppliedForName.push_back(string());
    selectedObjectType = SelectableObjectType::Texture;
    selectedObjectIndex = static_cast<int>(textures.size()) - 1;
    rmlModel_.DirtyVariable("textures");
    syncListSelectionToRml();
}

void ModdingTools::onClearTextures(Rml::DataModelHandle handle,
                                   Rml::Event& event,
                                   const Rml::VariantList& args)
{
    textures.clear();
    textureSizeAppliedForName.clear();
    textureRowNameFocusIndex = -1;
    resetNewTexturePickerState();
    if (selectedObjectType == SelectableObjectType::Texture)
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
    }
    rmlModel_.DirtyVariable("textures");
    syncListSelectionToRml();
}

void ModdingTools::onRemoveTexture(Rml::DataModelHandle handle,
                                   Rml::Event& event,
                                   const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i >= 0 && i < static_cast<int>(textures.size()))
    {
        textures.erase(textures.begin() + static_cast<size_t>(i));
        if (i < static_cast<int>(textureSizeAppliedForName.size()))
        {
            textureSizeAppliedForName.erase(textureSizeAppliedForName.begin()
                                            + static_cast<size_t>(i));
        }
        fixSelectionAfterErase(SelectableObjectType::Texture, i);
        if (textureRowNameFocusIndex == i)
        {
            textureRowNameFocusIndex = -1;
        }
        else if (textureRowNameFocusIndex > i)
        {
            textureRowNameFocusIndex--;
        }
        handle.DirtyVariable("textures");
        syncListSelectionToRml();
    }
}

void ModdingTools::onAddBaseTexture(Rml::DataModelHandle handle,
                                    Rml::Event& event,
                                    const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    baseTextures.push_back(makeNewTextureEntry());
    baseTextureSizeAppliedForName.push_back(string());
    rmlModel_.DirtyVariable("baseTextures");
}

void ModdingTools::onClearBaseTextures(Rml::DataModelHandle handle,
                                       Rml::Event& event,
                                       const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    baseTextures.clear();
    baseTextureSizeAppliedForName.clear();
    baseTextureRowNameFocusIndex = -1;
    newBaseTexturePickerName.clear();
    filteredNewBaseTexturePickerNames.clear();
    rmlModel_.DirtyVariable("baseTextures");
    rmlModel_.DirtyVariable("baseTextureRowNameFocusIndex");
    rmlModel_.DirtyVariable("newBaseTexturePickerName");
    rmlModel_.DirtyVariable("filteredNewBaseTexturePickerNames");
}

void ModdingTools::onRemoveBaseTexture(Rml::DataModelHandle handle,
                                       Rml::Event& event,
                                       const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i >= 0 && i < static_cast<int>(baseTextures.size()))
    {
        baseTextures.erase(baseTextures.begin() + static_cast<size_t>(i));
        if (i < static_cast<int>(baseTextureSizeAppliedForName.size()))
        {
            baseTextureSizeAppliedForName.erase(
                baseTextureSizeAppliedForName.begin() + static_cast<size_t>(i));
        }
        if (baseTextureRowNameFocusIndex == i)
        {
            baseTextureRowNameFocusIndex = -1;
        }
        else if (baseTextureRowNameFocusIndex > i)
        {
            baseTextureRowNameFocusIndex--;
        }
        rmlModel_.DirtyVariable("baseTextures");
        rmlModel_.DirtyVariable("baseTextureRowNameFocusIndex");
    }
}

void ModdingTools::onTextureNameFocus(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i < 0 || i >= static_cast<int>(textures.size()))
    {
        return;
    }
    textureRowNameFocusIndex = i;
    selectedObjectType = SelectableObjectType::Texture;
    selectedObjectIndex = i;
    refreshPerRowTextureNameSuggestions();
    syncListSelectionToRml();
}

void ModdingTools::onGlobalNewTexturePickerFocus(Rml::DataModelHandle handle,
                                                 Rml::Event& event,
                                                 const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    (void)args;
    textureRowNameFocusIndex = -1;
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("textureRowNameFocusIndex");
    }
}

void ModdingTools::onTextureRowNonNameFocus(Rml::DataModelHandle handle,
                                            Rml::Event& event,
                                            const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    textureRowNameFocusIndex = -1;
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("textureRowNameFocusIndex");
    }
}

void ModdingTools::onPickNewTextureNameFromPicker(Rml::DataModelHandle handle,
                                                  Rml::Event& event,
                                                  const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    if (!moddingModeUsesTextures(activeMode))
    {
        return;
    }
    const string picked = args[0].Get<string>("");
    if (picked.empty())
    {
        return;
    }
    TextureInfo texture = makeNewTextureEntry();
    texture.name = picked;
    textures.push_back(std::move(texture));
    textureSizeAppliedForName.push_back(string());
    selectedObjectType = SelectableObjectType::Texture;
    selectedObjectIndex = static_cast<int>(textures.size()) - 1;
    handle.DirtyVariable("textures");
    handle.DirtyVariable("baseTextures");
    syncListSelectionToRml();
}

void ModdingTools::applyTextureNameToRow(int rowIndex, const string& pickedName)
{
    if (rowIndex < 0 || rowIndex >= static_cast<int>(textures.size())
        || pickedName.empty())
    {
        return;
    }
    TextureInfo& tex = textures[static_cast<size_t>(rowIndex)];
    if (tex.name == pickedName)
    {
        return;
    }
    tex.name = pickedName;
    if (rowIndex < static_cast<int>(textureSizeAppliedForName.size()))
    {
        textureSizeAppliedForName[static_cast<size_t>(rowIndex)].clear();
    }
    syncTextureTileStrings(tex);
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("textures");
    }
}

void ModdingTools::onPickTextureName(Rml::DataModelHandle handle,
                                     Rml::Event& event,
                                     const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    if (args.size() != 2)
    {
        return;
    }
    const int rowFromUi = args[0].Get<int>(-1);
    const string picked = args[1].Get<string>("");
    if (picked.empty())
    {
        return;
    }
    int row = rowFromUi;
    if (row < 0 || row >= static_cast<int>(textures.size()))
    {
        row = textureRowNameFocusIndex;
    }
    if (row < 0 || row >= static_cast<int>(textures.size()))
    {
        return;
    }
    applyTextureNameToRow(row, picked);
    textureRowNameFocusIndex = row;
    selectedObjectType = SelectableObjectType::Texture;
    selectedObjectIndex = row;
    refreshPerRowTextureNameSuggestions();
    syncListSelectionToRml();
}

void ModdingTools::onBaseTextureNameFocus(Rml::DataModelHandle handle,
                                          Rml::Event& event,
                                          const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i < 0 || i >= static_cast<int>(baseTextures.size()))
    {
        return;
    }
    baseTextureRowNameFocusIndex = i;
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextureRowNameFocusIndex");
        rmlModel_.DirtyVariable("baseTextures");
    }
}

void ModdingTools::onGlobalNewBaseTexturePickerFocus(
    Rml::DataModelHandle handle,
    Rml::Event& event,
    const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    (void)args;
    baseTextureRowNameFocusIndex = -1;
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextureRowNameFocusIndex");
    }
}

void ModdingTools::onBaseTextureRowNonNameFocus(Rml::DataModelHandle handle,
                                                Rml::Event& event,
                                                const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    baseTextureRowNameFocusIndex = -1;
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextureRowNameFocusIndex");
    }
}

void ModdingTools::onPickBaseTextureName(Rml::DataModelHandle handle,
                                         Rml::Event& event,
                                         const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    if (args.size() != 2)
    {
        return;
    }
    int row = args[0].Get<int>(-1);
    const string picked = args[1].Get<string>("");
    if (picked.empty())
    {
        return;
    }
    if (row < 0 || row >= static_cast<int>(baseTextures.size()))
    {
        row = baseTextureRowNameFocusIndex;
    }
    if (row < 0 || row >= static_cast<int>(baseTextures.size()))
    {
        return;
    }
    TextureInfo& tex = baseTextures[static_cast<size_t>(row)];
    tex.name = picked;
    if (row < static_cast<int>(baseTextureSizeAppliedForName.size()))
    {
        baseTextureSizeAppliedForName[static_cast<size_t>(row)].clear();
    }
    syncTextureTileStrings(tex);
    baseTextureRowNameFocusIndex = row;
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextures");
        rmlModel_.DirtyVariable("baseTextureRowNameFocusIndex");
    }
}

void ModdingTools::onPickNewBaseTextureNameFromPicker(
    Rml::DataModelHandle handle,
    Rml::Event& event,
    const Rml::VariantList& args)
{
    (void)event;
    (void)handle;
    if (args.size() != 1)
    {
        return;
    }
    const string picked = args[0].Get<string>("");
    if (picked.empty())
    {
        return;
    }
    TextureInfo texture = makeNewTextureEntry();
    texture.name = picked;
    baseTextures.push_back(std::move(texture));
    baseTextureSizeAppliedForName.push_back(string());
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextures");
    }
}

void ModdingTools::onAddSlot(Rml::DataModelHandle handle,
                             Rml::Event& event,
                             const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    slots.push_back(SlotInfo{});
    rmlModel_.DirtyVariable("slots");
}

void ModdingTools::onClearSlots(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args)
{
    slots.clear();
    if (selectedObjectType == SelectableObjectType::Slot)
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
    }
    handle.DirtyVariable("slots");
    syncListSelectionToRml();
}

void ModdingTools::onRemoveSlot(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i >= 0 && i < static_cast<int>(slots.size()))
    {
        slots.erase(slots.begin() + static_cast<size_t>(i));
        fixSelectionAfterErase(SelectableObjectType::Slot, i);
        handle.DirtyVariable("slots");
        syncListSelectionToRml();
    }
}


void ModdingTools::onAddColliderVertex(Rml::DataModelHandle handle,
                                       Rml::Event& event,
                                       const Rml::VariantList& args)
{
    collider.push_back(ColliderVertex{});
    updateHullDerivedFromCollider();
    updateAsteroidDerivedFromCollider();
    rmlModel_.DirtyVariable("collider");
}

void ModdingTools::onClearColliderVertices(Rml::DataModelHandle handle,
                                           Rml::Event& event,
                                           const Rml::VariantList& args)
{
    collider.clear();
    if (selectedObjectType == SelectableObjectType::ColliderVertex)
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
    }
    updateHullDerivedFromCollider();
    updateAsteroidDerivedFromCollider();
    rmlModel_.DirtyVariable("collider");
    syncListSelectionToRml();
}

void ModdingTools::generateColliderFromVisibleTextures(
    gfx::RenderEngine& renderer)
{
    if (!moddingModeUsesTextures(activeMode))
    {
        return;
    }

    parseEditorNumericFields();

    std::vector<glm::vec2> samples;
    samples.reserve(4096);
    for (const TextureInfo& tex : textures)
    {
        if (tex.name.empty())
        {
            continue;
        }
        std::string path;
        if (!renderer.getTextureFilePath(tex.name, path))
        {
            continue;
        }
        const std::optional<RgbaImage> image = loadRgbaImageFromPath(path);
        if (!image)
        {
            LG_W("Modding tools: could not load texture image for collider: {}",
                 tex.name);
            continue;
        }
        appendOpaqueTextureSamples(tex, *image, samples);
    }

    collider.clear();
    selectedObjectType = SelectableObjectType::None;
    selectedObjectIndex = -1;

    if (samples.size() < 3)
    {
        LG_W(
            "Modding tools: not enough opaque texture samples for collider "
            "(need at least 3)");
        if (rmlModel_)
        {
            rmlModel_.DirtyVariable("collider");
        }
        syncListSelectionToRml();
        return;
    }

    const std::vector<glm::vec2> hull = convexHull(std::move(samples));
    collider.reserve(hull.size());
    for (const glm::vec2& p : hull)
    {
        ColliderVertex v;
        v.xVal = p.x;
        v.yVal = p.y;
        floatToString(v.xVal, v.x, 2);
        floatToString(v.yVal, v.y, 2);
        collider.push_back(std::move(v));
    }

    updateHullDerivedFromCollider();
    updateAsteroidDerivedFromCollider();
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("collider");
    }
    syncListSelectionToRml();
    LG_I("Modding tools: generated collider with {} vertices", collider.size());
}

void ModdingTools::onAutoGenerateCollider(Rml::DataModelHandle handle,
                                          Rml::Event& event,
                                          const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    if (drawRenderer_ == nullptr)
    {
        LG_W("Modding tools: auto collider requires an active render view");
        return;
    }
    generateColliderFromVisibleTextures(*drawRenderer_);
}

void ModdingTools::onRemoveColliderVertex(Rml::DataModelHandle handle,
                                          Rml::Event& event,
                                          const Rml::VariantList& args)
{
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i >= 0 && i < static_cast<int>(collider.size()))
    {
        collider.erase(collider.begin() + static_cast<size_t>(i));
        fixSelectionAfterErase(SelectableObjectType::ColliderVertex, i);
        updateHullDerivedFromCollider();
        updateAsteroidDerivedFromCollider();
        handle.DirtyVariable("collider");
        syncListSelectionToRml();
    }
}

void ModdingTools::onAddConnector(Rml::DataModelHandle handle,
                                  Rml::Event& event,
                                  const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    connectors.push_back(ConnectorInfo{});
    handle.DirtyVariable("connectors");
    syncStationPartConnectorTextures();
    handle.DirtyVariable("textures");
    handle.DirtyVariable("baseTextures");
}

void ModdingTools::onClearConnectors(Rml::DataModelHandle handle,
                                     Rml::Event& event,
                                     const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    connectors.clear();
    if (selectedObjectType == SelectableObjectType::Connector)
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
    }
    handle.DirtyVariable("connectors");
    syncStationPartConnectorTextures();
    handle.DirtyVariable("textures");
    syncListSelectionToRml();
}

void ModdingTools::onRemoveConnector(Rml::DataModelHandle handle,
                                     Rml::Event& event,
                                     const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i >= 0 && i < static_cast<int>(connectors.size()))
    {
        connectors.erase(connectors.begin() + static_cast<size_t>(i));
        fixSelectionAfterErase(SelectableObjectType::Connector, i);
        handle.DirtyVariable("connectors");
        syncStationPartConnectorTextures();
        handle.DirtyVariable("textures");
        syncListSelectionToRml();
    }
}

void ModdingTools::syncTurretNumBarrelsFromExits()
{
    applyTurretNumBarrelsFromExits(moduleInfo, turretExits);
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("module");
    }
}

void ModdingTools::onAddTurretExit(Rml::DataModelHandle handle,
                                   Rml::Event& event,
                                   const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    turretExits.push_back(TurretExitInfo{});
    syncTurretNumBarrelsFromExits();
    handle.DirtyVariable("turretExits");
}

void ModdingTools::onClearTurretExits(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    (void)args;
    turretExits.clear();
    syncTurretNumBarrelsFromExits();
    handle.DirtyVariable("turretExits");
}

void ModdingTools::onRemoveTurretExit(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    if (args.size() != 1)
    {
        return;
    }
    const int i = args[0].Get<int>(-1);
    if (i >= 0 && i < static_cast<int>(turretExits.size()))
    {
        turretExits.erase(turretExits.begin() + static_cast<size_t>(i));
        syncTurretNumBarrelsFromExits();
        handle.DirtyVariable("turretExits");
    }
}

void ModdingTools::syncStationPartConnectorTextures()
{
    if (activeMode != ModdingToolsMode::StationPart)
    {
        return;
    }
    textures.erase(
        std::remove_if(textures.begin(),
                       textures.end(),
                       [](const TextureInfo& t)
                       { return toLowerCopy(t.name) == "station-connector"; }),
        textures.end());

    for (const auto& c : connectors)
    {
        const vec2 p(c.posXVal, c.posYVal);
        const float rad = smath::degToRad(c.rotDegVal);
        const vec2 offset =
            -smath::rotateVec2(vec2(0.0f, gobj::kConnectorHeight / 2.0f), rad);
        const vec2 corner = p + offset;
        TextureInfo t;
        t.name = "station-connector";
        t.posXVal = corner.x;
        t.posYVal = corner.y;
        t.sizeXVal = gobj::kConnectorWidth;
        t.sizeYVal = gobj::kConnectorHeight;
        t.rotVal = -c.rotDegVal;
        t.zIndexVal = 0;
        t.flags = gobj::TextureFlags::None;
        floatToString(t.posXVal, t.posX, 2);
        floatToString(t.posYVal, t.posY, 2);
        floatToString(t.sizeXVal, t.sizeX, 2);
        floatToString(t.sizeYVal, t.sizeY, 2);
        floatToString(t.rotVal, t.rot, 2);
        intToString(static_cast<int>(t.zIndexVal), t.zIndex);
        textures.push_back(std::move(t));
    }

    if (selectedObjectType == SelectableObjectType::Texture
        && (selectedObjectIndex < 0
            || selectedObjectIndex >= static_cast<int>(textures.size())))
    {
        selectedObjectType = SelectableObjectType::None;
        selectedObjectIndex = -1;
    }
    textureSizeAppliedForName.resize(textures.size());
    syncListSelectionToRml();
}

void ModdingTools::updateHullDerivedFromCollider()
{
    if (activeMode != ModdingToolsMode::Hull)
    {
        return;
    }
    baseTextureSizeAppliedForName.resize(baseTextures.size());
    for (size_t i = 0; i < baseTextures.size(); ++i)
    {
        baseTextureSizeAppliedForName[i] =
            makeTextureSizeSyncKey(baseTextures[i]);
    }
    vector<vec2> verts;
    verts.reserve(collider.size());
    for (const ColliderVertex& v : collider)
    {
        verts.push_back(vec2(v.xVal, v.yVal));
    }
    const std::optional<vec2> ext = smath::colliderLocalExtents(verts);
    if (ext.has_value())
    {
        genInfo.widthVal = ext->x;
        genInfo.lengthVal = ext->y;
    }
    else
    {
        genInfo.widthVal = 0.0f;
        genInfo.lengthVal = 0.0f;
    }
    floatToString(genInfo.widthVal, genInfo.width, 2);
    floatToString(genInfo.lengthVal, genInfo.length, 2);
    genInfo.shipClassVal = gobj::inferShipClassFromColliderVertices(verts);
    genInfo.shipClass = string(magic_enum::enum_name(genInfo.shipClassVal));
    genInfo.inertiaVal = smath::approximateInertia(
        genInfo.massVal, genInfo.widthVal, genInfo.lengthVal);
    formatModdingInertiaKString(genInfo.inertiaVal, genInfo.inertia);
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("hull");
    }
}

void ModdingTools::updateAsteroidDerivedFromCollider()
{
    if (activeMode != ModdingToolsMode::Asteroid)
    {
        return;
    }
    asteroidInfo.volumeVal = moddingAsteroidVolumeFromCollider(collider);
    floatToString(asteroidInfo.volumeVal, asteroidInfo.volume, 2);
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("asteroid");
    }
}

void ModdingTools::parseEditorNumericFields()
{
    parseGeneralInfoNumericFields(genInfo, hpVal);

    for (auto& texture : textures)
    {
        tryParseFloat(texture.posX, texture.posXVal);
        tryParseFloat(texture.posY, texture.posYVal);
        tryParseFloat(texture.sizeX, texture.sizeXVal);
        tryParseFloat(texture.sizeY, texture.sizeYVal);
        tryParseFloat(texture.rot, texture.rotVal);
        tryParseInt(texture.zIndex, texture.zIndexVal);
        tryParseFloat(texture.tileCntX, texture.tileCntXVal);
        tryParseFloat(texture.tileCntY, texture.tileCntYVal);
        tryParseFloat(texture.tileOffX, texture.tileOffXVal);
        tryParseFloat(texture.tileOffY, texture.tileOffYVal);
        floatToString(texture.posXVal, texture.posX, 2);
        floatToString(texture.posYVal, texture.posY, 2);
        floatToString(texture.sizeXVal, texture.sizeX, 2);
        floatToString(texture.sizeYVal, texture.sizeY, 2);
        floatToString(texture.rotVal, texture.rot, 2);
        intToString(texture.zIndexVal, texture.zIndex);
        syncTextureTileStrings(texture);
    }
    for (auto& texture : baseTextures)
    {
        tryParseFloat(texture.posX, texture.posXVal);
        tryParseFloat(texture.posY, texture.posYVal);
        tryParseFloat(texture.sizeX, texture.sizeXVal);
        tryParseFloat(texture.sizeY, texture.sizeYVal);
        tryParseFloat(texture.rot, texture.rotVal);
        tryParseInt(texture.zIndex, texture.zIndexVal);
        tryParseFloat(texture.tileCntX, texture.tileCntXVal);
        tryParseFloat(texture.tileCntY, texture.tileCntYVal);
        tryParseFloat(texture.tileOffX, texture.tileOffXVal);
        tryParseFloat(texture.tileOffY, texture.tileOffYVal);
        floatToString(texture.posXVal, texture.posX, 2);
        floatToString(texture.posYVal, texture.posY, 2);
        floatToString(texture.sizeXVal, texture.sizeX, 2);
        floatToString(texture.sizeYVal, texture.sizeY, 2);
        floatToString(texture.rotVal, texture.rot, 2);
        intToString(texture.zIndexVal, texture.zIndex);
        syncTextureTileStrings(texture);
    }
    for (auto& slot : slots)
    {
        tryParseFloat(slot.posX, slot.posXVal);
        tryParseFloat(slot.posY, slot.posYVal);
        tryParseFloat(slot.rot, slot.rotVal);
        tryParseFloat(slot.minAngle, slot.minAngleVal);
        tryParseFloat(slot.maxAngle, slot.maxAngleVal);
        floatToString(slot.posXVal, slot.posX, 2);
        floatToString(slot.posYVal, slot.posY, 2);
        floatToString(slot.rotVal, slot.rot, 2);
        floatToString(slot.minAngleVal, slot.minAngle, 2);
        floatToString(slot.maxAngleVal, slot.maxAngle, 2);
        auto slotType =
            magic_enum::enum_cast<gobj::ModuleSlotType>(slot.slotType);
        if (slotType.has_value())
        {
            slot.slotTypeVal = slotType.value();
        }
        slot.hasAngleLimits =
            gobj::moduleSlotTypeHasAngleLimits(slot.slotTypeVal);
    }
    auto partType =
        magic_enum::enum_cast<gobj::StationPartType>(stationPartInfo.partType);
    if (partType.has_value())
    {
        stationPartInfo.partTypeVal = partType.value();
    }
    parseStorageVolumesInfoStrings(stationPartInfo.storageVolumes);
    parseModuleInfoNumericFields(moduleInfo);
    parseProjectileInfoNumericFields(projectileInfo);
    parseMissileInfoNumericFields(missileInfo);
    for (auto& entry : compositionEntries)
    {
        parseCompositionEntryFields(entry);
    }
    for (auto& entry : childrenEntries)
    {
        parseChildEntryFields(entry);
    }
    auto astType =
        magic_enum::enum_cast<gobj::AsteroidType>(asteroidInfo.asteroidType);
    if (astType.has_value())
    {
        asteroidInfo.asteroidTypeVal = astType.value();
    }
    asteroidInfo.asteroidType =
        std::string(magic_enum::enum_name(asteroidInfo.asteroidTypeVal));
    if (moduleInfo.moduleTypeVal == gobj::ModuleType::Turret)
    {
        syncTurretNumBarrelsFromExits();
    }
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("module");
        rmlModel_.DirtyVariable("stationPart");
        rmlModel_.DirtyVariable("projectile");
        rmlModel_.DirtyVariable("missile");
        rmlModel_.DirtyVariable("asteroid");
        rmlModel_.DirtyVariable("composition");
        rmlModel_.DirtyVariable("children");
    }

    for (auto& connector : connectors)
    {
        tryParseFloat(connector.posX, connector.posXVal);
        tryParseFloat(connector.posY, connector.posYVal);
        tryParseFloat(connector.rot, connector.rotDegVal);
        floatToString(connector.posXVal, connector.posX, 2);
        floatToString(connector.posYVal, connector.posY, 2);
        floatToString(connector.rotDegVal, connector.rot, 2);
    }
    for (auto& turretExit : turretExits)
    {
        tryParseFloat(turretExit.x, turretExit.xVal);
        tryParseFloat(turretExit.y, turretExit.yVal);
        floatToString(turretExit.xVal, turretExit.x, 2);
        floatToString(turretExit.yVal, turretExit.y, 2);
    }
    rmlModel_.DirtyVariable("connectors");
    rmlModel_.DirtyVariable("turretExits");
    rmlModel_.DirtyVariable("stationPart");
    rmlModel_.DirtyVariable("hull");
    if (activeMode == ModdingToolsMode::Hull)
    {
        updateHullDerivedFromCollider();
    }
    if (activeMode == ModdingToolsMode::Asteroid)
    {
        updateAsteroidDerivedFromCollider();
    }
    if (activeMode == ModdingToolsMode::StationPart)
    {
        syncStationPartConnectorTextures();
        rmlModel_.DirtyVariable("textures");
    }
    rmlModel_.DirtyVariable("baseTextures");
}

void ModdingTools::refreshPerRowTextureNameSuggestions()
{
    if (!moddingModeUsesTextures(activeMode))
    {
        return;
    }
    bool anyChange = false;
    for (size_t i = 0; i < textures.size(); ++i)
    {
        if (static_cast<int>(i) != textureRowNameFocusIndex
            && !textures[i].nameSuggestions.empty())
        {
            textures[i].nameSuggestions.clear();
            anyChange = true;
        }
    }
    if (textureRowNameFocusIndex < 0
        || textureRowNameFocusIndex >= static_cast<int>(textures.size()))
    {
        if (anyChange && rmlModel_)
        {
            rmlModel_.DirtyVariable("textures");
        }
        return;
    }

    TextureInfo& tex = textures[static_cast<size_t>(textureRowNameFocusIndex)];
    if (!textureNameUsesBoundsBleed(tex.name))
    {
        if (!tex.nameSuggestions.empty())
        {
            tex.nameSuggestions.clear();
            anyChange = true;
        }
    }
    else
    {
        const string query = toLowerCopy(tex.name);
        std::vector<string> filtered;
        filtered.reserve(renderTextureNames.size());
        for (const string& textureName : renderTextureNames)
        {
            const string lowerName = toLowerCopy(textureName);
            if (query.empty() || lowerName.find(query) != string::npos)
            {
                filtered.push_back(textureName);
            }
        }
        if (filtered.size() > 20)
        {
            filtered.resize(20);
        }
        if (filtered.size() != tex.nameSuggestions.size()
            || !std::equal(
                filtered.begin(), filtered.end(), tex.nameSuggestions.begin()))
        {
            tex.nameSuggestions = std::move(filtered);
            anyChange = true;
        }
    }
    if (anyChange && rmlModel_)
    {
        rmlModel_.DirtyVariable("textures");
    }

    bool anyBaseChange = false;
    for (size_t i = 0; i < baseTextures.size(); ++i)
    {
        if (static_cast<int>(i) != baseTextureRowNameFocusIndex
            && !baseTextures[i].nameSuggestions.empty())
        {
            baseTextures[i].nameSuggestions.clear();
            anyBaseChange = true;
        }
    }
    if (baseTextureRowNameFocusIndex >= 0
        && baseTextureRowNameFocusIndex < static_cast<int>(baseTextures.size()))
    {
        TextureInfo& btex =
            baseTextures[static_cast<size_t>(baseTextureRowNameFocusIndex)];
        const string query = toLowerCopy(btex.name);
        std::vector<string> filtered;
        filtered.reserve(renderTextureNames.size());
        for (const string& textureName : renderTextureNames)
        {
            const string lowerName = toLowerCopy(textureName);
            if (query.empty() || lowerName.find(query) != string::npos)
            {
                filtered.push_back(textureName);
            }
        }
        if (filtered.size() > 20)
        {
            filtered.resize(20);
        }
        if (filtered.size() != btex.nameSuggestions.size()
            || !std::equal(filtered.begin(),
                           filtered.end(),
                           btex.nameSuggestions.begin()))
        {
            btex.nameSuggestions = std::move(filtered);
            anyBaseChange = true;
        }
    }
    if (anyBaseChange && rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextures");
    }
}

void ModdingTools::refreshNewTexturePickerSuggestions()
{
    const string query = toLowerCopy(newTexturePickerName);
    std::vector<string> filtered;
    filtered.reserve(renderTextureNames.size());
    for (const string& textureName : renderTextureNames)
    {
        const string lowerName = toLowerCopy(textureName);
        if (query.empty() || lowerName.find(query) != string::npos)
        {
            filtered.push_back(textureName);
        }
    }
    if (filtered.size() > 20)
    {
        filtered.resize(20);
    }
    if (filteredNewTexturePickerNames != filtered)
    {
        filteredNewTexturePickerNames = std::move(filtered);
        rmlModel_.DirtyVariable("filteredNewTexturePickerNames");
    }

    const string baseQuery = toLowerCopy(newBaseTexturePickerName);
    std::vector<string> baseFiltered;
    baseFiltered.reserve(renderTextureNames.size());
    for (const string& textureName : renderTextureNames)
    {
        const string lowerName = toLowerCopy(textureName);
        if (baseQuery.empty() || lowerName.find(baseQuery) != string::npos)
        {
            baseFiltered.push_back(textureName);
        }
    }
    if (baseFiltered.size() > 20)
    {
        baseFiltered.resize(20);
    }
    if (filteredNewBaseTexturePickerNames != baseFiltered)
    {
        filteredNewBaseTexturePickerNames = std::move(baseFiltered);
        rmlModel_.DirtyVariable("filteredNewBaseTexturePickerNames");
    }
}

void ModdingTools::resetNewTexturePickerState()
{
    newTexturePickerName.clear();
    filteredNewTexturePickerNames.clear();
    newBaseTexturePickerName.clear();
    filteredNewBaseTexturePickerNames.clear();
    if (rmlModel_)
    {
        rmlModel_.DirtyVariable("newTexturePickerName");
        rmlModel_.DirtyVariable("filteredNewTexturePickerNames");
        rmlModel_.DirtyVariable("newBaseTexturePickerName");
        rmlModel_.DirtyVariable("filteredNewBaseTexturePickerNames");
    }
}

void ModdingTools::syncTextureSizesFromNames(gfx::RenderEngine& renderer)
{
    if (!moddingModeUsesTextures(activeMode))
    {
        return;
    }
    while (textureSizeAppliedForName.size() < textures.size())
    {
        textureSizeAppliedForName.push_back(string());
    }
    if (textureSizeAppliedForName.size() > textures.size())
    {
        textureSizeAppliedForName.resize(textures.size());
    }
    bool dirty = false;
    for (size_t i = 0; i < textures.size(); ++i)
    {
        TextureInfo& tex = textures[i];
        const string syncKey = makeTextureSizeSyncKey(tex);
        if (syncKey == textureSizeAppliedForName[i] || tex.name.empty())
        {
            continue;
        }
        const string previousKey = textureSizeAppliedForName[i];
        textureSizeAppliedForName[i] = syncKey;

        glm::vec2 baseTile{};
        if (tryTextureBaseTileSize(renderer, tex, baseTile))
        {
            setTextureSizeFromBaseTile(tex, baseTile);
            dirty = true;
            continue;
        }

        float oldTileX = 1.0f;
        float oldTileY = 1.0f;
        if (!previousKey.empty()
            && parseTextureSizeSyncKeyTileCounts(
                previousKey, oldTileX, oldTileY))
        {
            baseTile.x = tex.sizeXVal / oldTileX;
            baseTile.y = tex.sizeYVal / oldTileY;
            setTextureSizeFromBaseTile(tex, baseTile);
            dirty = true;
        }
    }
    if (dirty && rmlModel_)
    {
        rmlModel_.DirtyVariable("textures");
    }

    while (baseTextureSizeAppliedForName.size() < baseTextures.size())
    {
        baseTextureSizeAppliedForName.push_back(string());
    }
    if (baseTextureSizeAppliedForName.size() > baseTextures.size())
    {
        baseTextureSizeAppliedForName.resize(baseTextures.size());
    }
    bool baseDirty = false;
    for (size_t i = 0; i < baseTextures.size(); ++i)
    {
        TextureInfo& tex = baseTextures[i];
        const string syncKey = makeTextureSizeSyncKey(tex);
        if (syncKey == baseTextureSizeAppliedForName[i] || tex.name.empty())
        {
            continue;
        }
        baseTextureSizeAppliedForName[i] = syncKey;
        glm::vec2 baseTile{};
        if (tryTextureBaseTileSize(renderer, tex, baseTile))
        {
            setTextureSizeFromBaseTile(tex, baseTile);
            baseDirty = true;
        }
    }
    if (baseDirty && rmlModel_)
    {
        rmlModel_.DirtyVariable("baseTextures");
    }
}

TextureInfo ModdingTools::makeNewTextureEntry()
{
    TextureInfo texture;
    texture.zIndexVal = 0;
    intToString(texture.zIndexVal, texture.zIndex);
    syncTextureTileStrings(texture);
    if (moddingModeUsesTextures(activeMode) && !textures.empty())
    {
        const TextureInfo* lowest = &textures.front();
        for (const auto& t : textures)
        {
            if (t.posYVal > lowest->posYVal)
            {
                lowest = &t;
            }
        }
        texture.posXVal = lowest->posXVal;
        texture.posYVal =
            lowest->posYVal + 0.5f * (lowest->sizeYVal + texture.sizeYVal);
        floatToString(texture.posXVal, texture.posX, 2);
        floatToString(texture.posYVal, texture.posY, 2);
    }
    return texture;
}

void ModdingTools::draw(gfx::RenderEngine& renderer)
{
    drawRenderer_ = &renderer;
    const std::vector<string> currentTextureNames = renderer.getTextureNames();
    if (renderTextureNames != currentTextureNames)
    {
        renderTextureNames = currentTextureNames;
        rmlModel_.DirtyVariable("renderTextureNames");
    }

    parseEditorNumericFields();
    refreshPerRowTextureNameSuggestions();
    refreshNewTexturePickerSuggestions();
    syncTextureSizesFromNames(renderer);

    const gfx::ShaderHandle blueprintGrid =
        renderer.getShaderHandle("blueprintgrid");
    if (blueprintGrid.isValid())
    {
        constexpr float kGridCellWorld = 10.0f;
        constexpr float kMajorEveryCells = 5.0f;
        renderer.drawBlueprintGridBackground(
            0, blueprintGrid, kGridCellWorld, kMajorEveryCells);
    }
    if (moddingModeIsActive(activeMode))
    {
        constexpr float kWorldAxesHalfExtent = 10000.0f;
        const float zoom = renderer.getWorldZoom();
        const float axisThickness = zoom > 1e-6f ? (2.0f / zoom) : 2.0f;
        /** 0.5 alpha (A=0x80). X axis y=0 green; Y axis x=0 red; ABGR. */
        constexpr uint32_t kAxisGreenAbgr = 0x8000ff00u;
        constexpr uint32_t kAxisRedAbgr = 0x800000ffu;
        renderer.drawLine(glm::vec2(-kWorldAxesHalfExtent, 0.0f),
                          glm::vec2(kWorldAxesHalfExtent, 0.0f),
                          kAxisGreenAbgr,
                          axisThickness);
        renderer.drawLine(glm::vec2(0.0f, -kWorldAxesHalfExtent),
                          glm::vec2(0.0f, kWorldAxesHalfExtent),
                          kAxisRedAbgr,
                          axisThickness);
    }
    switch (activeMode)
    {
        case ModdingToolsMode::Hull:
            drawTextures(renderer, gfx::RenderEngine::zIdxShipHull);
            drawSlots(renderer);
            drawColliders(renderer);
            break;
        case ModdingToolsMode::Module:
        {
            const int16_t z = gfx::RenderEngine::zIdxShipHull
                              + gobj::ModuleSlotZOffset[static_cast<size_t>(
                                  moduleInfo.slotTypeVal)];
            // The center of the view is the rotation center of the turret
            const bool isTurret =
                moduleInfo.moduleTypeVal == gobj::ModuleType::Turret;
            const vec2 offset =
                isTurret ? moduleInfo.turretOffsetVal : vec2(0.0f);
            const float rot =
                isTurret ? -smath::degToRad(moduleInfo.turretRotVal) : 0.0f;
            const auto drawLayer =
                [&](const vector<TextureInfo>& layer, int16_t layerZ)
            {
                for (const auto& texture : layer)
                {
                    renderer.queueTexRect(
                        smath::rotateVec2(vec2(texture.posXVal, texture.posYVal)
                                              - offset,
                                          rot),
                        moddingTextureDrawSize(texture),
                        renderer.getTextureHandle(texture.name),
                        rot - smath::degToRad(texture.rotVal),
                        layerZ + texture.zIndexVal,
                        0xffffffff,
                        0,
                        glm::vec2(texture.tileOffXVal, texture.tileOffYVal),
                        glm::vec2(texture.tileCntXVal, texture.tileCntYVal));
                }
            };
            const int16_t zTurret = z + (baseTextures.empty() ? 0 : 1);
            drawLayer(baseTextures, z);
            drawTextures(renderer, zTurret);
            drawLayer(moduleInfo.topTextures, zTurret + 1);
            if (moduleInfo.moduleTypeVal == gobj::ModuleType::Turret)
            {
                drawTurretExits(renderer);
            }
            break;
        }
        case ModdingToolsMode::StationPart:
            drawTextures(renderer, gfx::RenderEngine::zIdxStation);
            drawColliders(renderer);
            drawConnectors(renderer);
            break;
        case ModdingToolsMode::Projectile:
        case ModdingToolsMode::Missile:
        case ModdingToolsMode::Asteroid:
            drawTextures(renderer, gfx::RenderEngine::zIdxShipHull);
            drawColliders(renderer);
            break;
        default:
            break;
    }
}

void ModdingTools::drawTextures(gfx::RenderEngine& renderer, int16_t zParent)
{
    for (size_t i = 0; i < textures.size(); ++i)
    {
        auto& texture = textures[i];
        const gfx::TextureHandle texHandle =
            renderer.getTextureHandle(texture.name);
        const bool sel = selectedObjectType == SelectableObjectType::Texture
                         && selectedObjectIndex == static_cast<int>(i);
        const glm::vec2 drawSize = moddingTextureDrawSize(texture);
        // Match Model::drawTextures / drawTexRect: body rot 0 → pass
        // -texture.rot
        renderer.queueTexRect(
            glm::vec2(texture.posXVal, texture.posYVal),
            drawSize,
            texHandle,
            -smath::degToRad(texture.rotVal),
            zParent + texture.zIndexVal,
            tintIfSelected(0xffffffff, sel),
            0,
            glm::vec2(texture.tileOffXVal, texture.tileOffYVal),
            glm::vec2(texture.tileCntXVal, texture.tileCntYVal));
    }
}

void ModdingTools::drawSlots(gfx::RenderEngine& renderer)
{
    for (size_t i = 0; i < slots.size(); ++i)
    {
        const SlotInfo& slot = slots[i];
        const bool sel = selectedObjectType == SelectableObjectType::Slot
                         && selectedObjectIndex == static_cast<int>(i);
        switch (slot.slotTypeVal)
        {
            case gobj::ModuleSlotType::RoofS_Common:
            case gobj::ModuleSlotType::RoofM_Common:
            case gobj::ModuleSlotType::RoofL_Common:
                drawRoofSlot(renderer, slot, sel);
                break;
            case gobj::ModuleSlotType::ThrusterMainS_Common:
            case gobj::ModuleSlotType::ThrusterMainM_Common:
            case gobj::ModuleSlotType::ThrusterMainL_Common:
                drawThrusterMainSlot(renderer, slot, sel);
                break;
            case gobj::ModuleSlotType::ThrusterManeuverS_Common:
            case gobj::ModuleSlotType::ThrusterManeuverM_Common:
            case gobj::ModuleSlotType::ThrusterManeuverL_Common:
                drawThrusterManeuverSlot(renderer, slot, sel);
                break;
            case gobj::ModuleSlotType::BayS_Common:
            case gobj::ModuleSlotType::BayM_Common:
            case gobj::ModuleSlotType::BayL_Common:
            case gobj::ModuleSlotType::BayXL_Common:
                drawBaySlot(renderer, slot, sel);
                break;
            default:
                break;
        }
    }
}

void ModdingTools::drawColliders(gfx::RenderEngine& renderer)
{
    const float zoom = renderer.getWorldZoom();
    const glm::vec2 dotRadius(kColliderDotSize / zoom, kColliderDotSize / zoom);
    const float lineWidth = 0.66f * kColliderDotSize / zoom;

    for (size_t i = 0; i < collider.size(); ++i)
    {
        const auto& vertex = collider[i];
        const bool sel =
            selectedObjectType == SelectableObjectType::ColliderVertex
            && selectedObjectIndex == static_cast<int>(i);
        renderer.drawEllipse(glm::vec2(vertex.xVal, vertex.yVal),
                             dotRadius,
                             tintIfSelected(kColliderColor, sel),
                             0.0f);
    }
    if (collider.size() > 1)
    {
        for (size_t i = 0; i < collider.size(); ++i)
        {
            const size_t next = (i + 1) % collider.size();
            const ColliderVertex& a = collider[i];
            const ColliderVertex& b = collider[next];
            const bool selSeg =
                selectedObjectType == SelectableObjectType::ColliderVertex
                && (selectedObjectIndex == static_cast<int>(i)
                    || selectedObjectIndex == static_cast<int>(next));
            renderer.drawLine(glm::vec2(a.xVal, a.yVal),
                              glm::vec2(b.xVal, b.yVal),
                              tintIfSelected(kColliderColor, selSeg),
                              lineWidth);
        }
    }
}

void ModdingTools::drawConnectors(gfx::RenderEngine& renderer)
{
    const float zoom = renderer.getWorldZoom();
    const glm::vec2 dotR(4.0f / zoom, 4.0f / zoom);
    const float lineW = 1.0f / zoom;
    for (size_t i = 0; i < connectors.size(); ++i)
    {
        const auto& c = connectors[i];
        const bool sel = selectedObjectType == SelectableObjectType::Connector
                         && selectedObjectIndex == static_cast<int>(i);
        const glm::vec2 p(c.posXVal, c.posYVal);
        renderer.drawEllipse(p, dotR, tintIfSelected(0xffffff00, sel), 0.0f);

        const float rad = smath::degToRad(c.rotDegVal);
        const vec2 offset =
            -smath::rotateVec2(vec2(0.0f, gobj::kConnectorHeight / 2.0f), rad);
        renderer.drawLine(
            p, p - 5.0f * offset, tintIfSelected(0xffffff00, sel), lineW);
    }
}

void ModdingTools::drawTurretExits(gfx::RenderEngine& renderer)
{
    constexpr uint32_t kTurretExitColor = 0xff40c0ffu;
    constexpr float kTurretExitLineLength = 1.0f;
    const float zoom = renderer.getWorldZoom();
    const float lineW = 1.0f / std::max(zoom, 1e-3f);
    for (const auto& exit : turretExits)
    {
        const glm::vec2 p0(exit.xVal, exit.yVal);
        const glm::vec2 p1(exit.xVal, exit.yVal + kTurretExitLineLength);
        renderer.drawLine(p0, p1, kTurretExitColor, lineW);
    }
}

void ModdingTools::drawRoofSlot(gfx::RenderEngine& renderer,
                                const SlotInfo& slot,
                                bool selected)
{
    const float zoom = renderer.getWorldZoom();
    // drawExampleSlotTexture(renderer,
    //                        slot,
    //                        exampleSlotTextureName(slot.slotTypeVal),
    //                        0xffffff00,
    //                        selected);
    const vec2 pos = glm::vec2(slot.posXVal, slot.posYVal);
    const vec2 vert = vec2(0.0f, 2.0f);
    const vec2 horz = vec2(2.0f, 0.0f);
    renderer.drawLine(pos - vert, pos + vert, 0xffffff00, 1.0f / zoom);
    renderer.drawLine(pos - horz, pos + horz, 0xffffff00, 1.0f / zoom);
}

void ModdingTools::drawThrusterMainSlot(gfx::RenderEngine& renderer,
                                        const SlotInfo& slot,
                                        bool selected)
{
    drawExampleSlotTexture(renderer,
                           slot,
                           exampleSlotTextureName(slot.slotTypeVal),
                           0xffffff00,
                           selected);
}

void ModdingTools::drawThrusterManeuverSlot(gfx::RenderEngine& renderer,
                                            const SlotInfo& slot,
                                            bool selected)
{
    drawExampleSlotTexture(renderer,
                           slot,
                           exampleSlotTextureName(slot.slotTypeVal),
                           0xffffff00,
                           selected);
}

void ModdingTools::drawBaySlot(gfx::RenderEngine& renderer,
                               const SlotInfo& slot,
                               bool selected)
{
    drawExampleSlotTexture(renderer,
                           slot,
                           exampleSlotTextureName(slot.slotTypeVal),
                           0xffffff00,
                           selected);
}

bool ModdingTools::loadHullDataFromPath(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: YAML error loading {}: {}", path, e.what());
        return false;
    }

    const YAML::Node hullMap = root["hull"];
    if (!hullMap || !hullMap.IsMap() || hullMap.size() == 0)
    {
        LG_W("Modding tools: {} has no hull map", path);
        return false;
    }

    const auto hullIt = hullMap.begin();
    const YAML::Node hullNode = hullIt->second;
    if (!hullNode || !hullNode.IsMap())
    {
        LG_W("Modding tools: invalid hull entry in {}", path);
        return false;
    }

    activeMode = ModdingToolsMode::Hull;
    syncModeToRml();
    textures.clear();
    slots.clear();
    collider.clear();
    connectors.clear();
    turretExits.clear();
    stationPartInfo = StationPartInfo{};
    genInfo.colliderRestitutionVal = 0.1f;
    genInfo = GeneralInfo{};

    const string hullMapKey = hullIt->first.as<string>();

    try
    {
        const bool yamlTextureBoundsBleed =
            root[kYamlTextureBoundsBleedKey].IsDefined()
            && root[kYamlTextureBoundsBleedKey].as<bool>();

        if (hullNode["name"])
        {
            genInfo.name = hullNode["name"].as<string>();
        }
        if (genInfo.name.empty())
        {
            genInfo.name = hullIt->first.as<string>();
        }
        if (hullNode["hullpoints"])
        {
            hpVal = hullNode["hullpoints"].as<float>();
            floatToString(hpVal, genInfo.hp, 2);
        }
        if (hullNode["mass"])
        {
            genInfo.massVal = hullNode["mass"].as<float>();
            formatModdingMassTonsString(genInfo.massVal, genInfo.mass);
        }
        if (hullNode["internal-gyro-torque"])
        {
            genInfo.internalGyroTorqueVal =
                hullNode["internal-gyro-torque"].as<float>();
            formatModdingTorqueKNmString(genInfo.internalGyroTorqueVal,
                                         genInfo.internalGyroTorque);
        }
        if (hullNode["internal-volume"])
        {
            genInfo.internalVolumeVal = hullNode["internal-volume"].as<float>();
        }
        else
        {
            genInfo.internalVolumeVal = 0.0f;
        }
        floatToString(genInfo.internalVolumeVal, genInfo.internalVolume, 2);
        loadModuleStorageVolumesFromYaml(hullNode, genInfo.storageVolumes);

        string texKey;
        if (hullNode["textures"])
        {
            texKey = hullNode["textures"].as<string>();
        }
        TextureYamlLoadOptions texOpts;
        texOpts.yamlTextureBoundsBleed = yamlTextureBoundsBleed;
        loadTexturesFromRootBundle(root, texKey, textures, texOpts);
        if (!texKey.empty() && textures.empty())
        {
            LG_W(
                "Modding tools: hull references textures '{}' but bundle "
                "missing in {}",
                texKey,
                path);
        }

        if (hullNode["slots"] && hullNode["slots"].IsSequence())
        {
            for (const auto& sn : hullNode["slots"])
            {
                SlotInfo s;
                string modType = "RoofS_Common";
                if (sn["mod-type"])
                {
                    modType = sn["mod-type"].as<string>();
                }
                s.slotType = modType;
                auto st =
                    magic_enum::enum_cast<gobj::ModuleSlotType>(s.slotType);
                if (st.has_value())
                {
                    s.slotTypeVal = st.value();
                }
                else
                {
                    s.slotType = "RoofS_Common";
                    s.slotTypeVal = gobj::ModuleSlotType::RoofS_Common;
                }

                float px = 0.0f;
                float py = 0.0f;
                const YAML::Node p = sn["pos"];
                if (p && p.IsSequence() && p.size() >= 2)
                {
                    px = p[0].as<float>();
                    py = p[1].as<float>();
                }
                s.posXVal = px;
                s.posYVal = py;
                floatToString(s.posXVal, s.posX, 2);
                floatToString(s.posYVal, s.posY, 2);

                float rotDeg = 0.0f;
                if (sn["rot"])
                {
                    rotDeg = sn["rot"].as<float>();
                }
                s.rotVal = rotDeg;
                floatToString(s.rotVal, s.rot, 2);

                if (gobj::moduleSlotTypeHasAngleLimits(s.slotTypeVal))
                {
                    float minAngleDeg = -180.0f;
                    float maxAngleDeg = 180.0f;
                    if (sn["min-angle"])
                    {
                        minAngleDeg = sn["min-angle"].as<float>();
                    }
                    if (sn["max-angle"])
                    {
                        maxAngleDeg = sn["max-angle"].as<float>();
                    }
                    s.minAngleVal = minAngleDeg;
                    s.maxAngleVal = maxAngleDeg;
                    floatToString(s.minAngleVal, s.minAngle, 2);
                    floatToString(s.maxAngleVal, s.maxAngle, 2);
                }
                s.hasAngleLimits =
                    gobj::moduleSlotTypeHasAngleLimits(s.slotTypeVal);

                slots.push_back(std::move(s));
            }
        }

        const YAML::Node colliderRoot = root["collider"];
        if (colliderRoot && colliderRoot[hullMapKey]
            && colliderRoot[hullMapKey].IsMap())
        {
            loadColliderVerticesFromEntry(colliderRoot[hullMapKey],
                                          collider,
                                          genInfo.colliderRestitutionVal);
        }
        updateHullDerivedFromCollider();
    }
    catch (const YAML::Exception& e)
    {
        LG_W(
            "Modding tools: error parsing hull data in {}: {}", path, e.what());
        textures.clear();
        slots.clear();
        collider.clear();
        connectors.clear();
        stationPartInfo = StationPartInfo{};
        genInfo.colliderRestitutionVal = 0.1f;
        genInfo = GeneralInfo{};
        activeMode = ModdingToolsMode::None;
        syncModeToRml();
        return false;
    }

    resetNewTexturePickerState();
    parseEditorNumericFields();
    return true;
}

ModdingToolsMode ModdingTools::determineAssetType(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception&)
    {
        return ModdingToolsMode::None;
    }
    if (!root || !root.IsMap())
    {
        return ModdingToolsMode::None;
    }
    const YAML::Node hullMap = root["hull"];
    if (hullMap && hullMap.IsMap() && hullMap.size() > 0)
    {
        return ModdingToolsMode::Hull;
    }
    const YAML::Node moduleMap = root["module"];
    if (moduleMap && moduleMap.IsMap() && moduleMap.size() > 0)
    {
        return ModdingToolsMode::Module;
    }
    const YAML::Node spMap = root["station-part"];
    if (spMap && spMap.IsMap() && spMap.size() > 0)
    {
        return ModdingToolsMode::StationPart;
    }
    const YAML::Node projectileMap = root["projectiles"];
    if (projectileMap && projectileMap.IsMap() && projectileMap.size() > 0)
    {
        return ModdingToolsMode::Projectile;
    }
    const YAML::Node missileMap = root["missiles"];
    if (missileMap && missileMap.IsMap() && missileMap.size() > 0)
    {
        return ModdingToolsMode::Missile;
    }
    const YAML::Node asteroidMap = root["asteroids"];
    if (asteroidMap && asteroidMap.IsMap() && asteroidMap.size() > 0)
    {
        return ModdingToolsMode::Asteroid;
    }
    return ModdingToolsMode::None;
}

bool ModdingTools::loadModuleDataFromPath(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: YAML error loading {}: {}", path, e.what());
        return false;
    }

    const YAML::Node moduleMap = root["module"];
    if (!moduleMap || !moduleMap.IsMap() || moduleMap.size() == 0)
    {
        LG_W("Modding tools: {} has no module map", path);
        return false;
    }

    const auto modIt = moduleMap.begin();
    const YAML::Node modNode = modIt->second;
    if (!modNode || !modNode.IsMap())
    {
        LG_W("Modding tools: invalid module entry in {}", path);
        return false;
    }

    activeMode = ModdingToolsMode::Module;
    syncModeToRml();
    textures.clear();
    slots.clear();
    collider.clear();
    connectors.clear();
    moduleInfo = ModuleInfo{};
    stationPartInfo = StationPartInfo{};
    genInfo = GeneralInfo{};

    const string moduleMapKey = modIt->first.as<string>();

    try
    {
        const bool yamlTextureBoundsBleed =
            root[kYamlTextureBoundsBleedKey].IsDefined()
            && root[kYamlTextureBoundsBleedKey].as<bool>();

        if (modNode["name"])
        {
            genInfo.name = modNode["name"].as<string>();
        }
        if (genInfo.name.empty())
        {
            genInfo.name = moduleMapKey;
        }

        if (modNode["description"])
        {
            moduleInfo.description = modNode["description"].as<string>();
        }

        string slotTypeStr = "ThrusterMainS_Common";
        if (modNode["slot-type"])
        {
            slotTypeStr = modNode["slot-type"].as<string>();
        }
        moduleInfo.slotType = slotTypeStr;
        const auto st =
            magic_enum::enum_cast<gobj::ModuleSlotType>(moduleInfo.slotType);
        if (st.has_value())
        {
            moduleInfo.slotTypeVal = st.value();
        }
        else
        {
            moduleInfo.slotType = "ThrusterMainS_Common";
            moduleInfo.slotTypeVal = gobj::ModuleSlotType::ThrusterMainS_Common;
        }

        string typeStr = "MainThruster";
        if (modNode["type"])
        {
            typeStr = modNode["type"].as<string>();
        }
        moduleInfo.moduleType = typeStr;
        const auto mt =
            magic_enum::enum_cast<gobj::ModuleType>(moduleInfo.moduleType);
        if (mt.has_value())
        {
            moduleInfo.moduleTypeVal = mt.value();
        }
        else
        {
            moduleInfo.moduleType = "MainThruster";
            moduleInfo.moduleTypeVal = gobj::ModuleType::MainThruster;
        }

        if (modNode["mass"])
        {
            moduleInfo.massVal = modNode["mass"].as<float>();
            formatModdingMassTonsString(moduleInfo.massVal, moduleInfo.mass);
        }
        if (modNode[kModuleBaseTextureYamlKey])
        {
            moduleInfo.baseTexture =
                modNode[kModuleBaseTextureYamlKey].as<string>();
        }

        moduleInfo.maxThrustVal = 100000.0f;
        formatModdingThrustMNString(moduleInfo.maxThrustVal,
                                    moduleInfo.maxThrust);
        moduleInfo.storageVolumes = StorageVolumesInfo{};
        moduleInfo.turretType = "Projectile";
        moduleInfo.turretTypeVal = def::TurretType::Projectile;
        moduleInfo.turretProjectile.clear();
        moduleInfo.turretMissile.clear();
        moduleInfo.turretBeamColorVal = 0xFFFFFFFFu;
        moduleInfo.turretBeamColor = "4294967295";
        moduleInfo.turretArcColorVal = 0xFFFFFFFFu;
        moduleInfo.turretArcColor = "4294967295";
        moduleInfo.turretNumBarrels = "0";
        moduleInfo.turretNumBarrelsVal = 0;
        moduleInfo.turretRotSpeed = "1";
        moduleInfo.turretRotSpeedVal = 1.0f;
        moduleInfo.topTextures.clear();
        moduleInfo.turretOffsetX = "0";
        moduleInfo.turretOffsetY = "0";
        moduleInfo.turretRot = "0";
        moduleInfo.turretOffsetVal = vec2(0.0f);
        moduleInfo.turretRotVal = 0.0f;
        const YAML::Node dataNode = modNode["data"];
        if (dataNode && dataNode.IsMap())
        {
            if (dataNode["max-thrust"])
            {
                moduleInfo.maxThrustVal = dataNode["max-thrust"].as<float>();
                formatModdingThrustMNString(moduleInfo.maxThrustVal,
                                            moduleInfo.maxThrust);
            }
            loadModuleStorageVolumesFromYaml(dataNode,
                                             moduleInfo.storageVolumes);
            if (dataNode["max-ship-class"])
            {
                moduleInfo.hangarMaxShipClass =
                    dataNode["max-ship-class"].as<string>();
                if (auto sc = magic_enum::enum_cast<def::ShipClass>(
                        moduleInfo.hangarMaxShipClass);
                    sc.has_value())
                {
                    moduleInfo.hangarMaxShipClassVal = sc.value();
                }
            }
            TRY_YAML_DICT(moduleInfo.hangarLaunchFrom,
                          dataNode["launch-from"],
                          vec2(0.0f));
            TRY_YAML_DICT(moduleInfo.hangarLaunchDistance,
                          dataNode["launch-distance"],
                          moduleInfo.hangarLaunchDistance);
            TRY_YAML_DICT(moduleInfo.turretPointDefense,
                          dataNode["point-defense"],
                          false);
            if (dataNode["hangar-space"])
            {
                moduleInfo.hangarSpaceVal =
                    dataNode["hangar-space"].as<float>();
                floatToString(
                    moduleInfo.hangarSpaceVal, moduleInfo.hangarSpace, 2);
            }
            if (dataNode[kTurretTypeYamlKey])
            {
                moduleInfo.turretType =
                    dataNode[kTurretTypeYamlKey].as<string>();
            }
            if (auto tt = magic_enum::enum_cast<def::TurretType>(
                    moduleInfo.turretType);
                tt.has_value())
            {
                moduleInfo.turretTypeVal = tt.value();
            }
            if (dataNode[kTurretRotSpeedYamlKey])
            {
                moduleInfo.turretRotSpeedVal =
                    dataNode[kTurretRotSpeedYamlKey].as<float>();
                floatToString(moduleInfo.turretRotSpeedVal,
                              moduleInfo.turretRotSpeed,
                              2);
            }
            moduleInfo.sfx = readSfxYaml(dataNode);
            if (const YAML::Node offset = dataNode["turret-offset"];
                offset && offset.IsSequence() && offset.size() == 2)
            {
                moduleInfo.turretOffsetVal = {offset[0].as<float>(),
                                              offset[1].as<float>()};
                floatToString(
                    moduleInfo.turretOffsetVal.x, moduleInfo.turretOffsetX, 3);
                floatToString(
                    moduleInfo.turretOffsetVal.y, moduleInfo.turretOffsetY, 3);
            }
            if (dataNode["turret-rot"])
            {
                moduleInfo.turretRotVal = dataNode["turret-rot"].as<float>();
                floatToString(moduleInfo.turretRotVal, moduleInfo.turretRot, 2);
            }
            if (dataNode[kTurretProjectileYamlKey])
            {
                moduleInfo.turretProjectile =
                    dataNode[kTurretProjectileYamlKey].as<string>();
            }
            if (dataNode[kTurretMissileYamlKey])
            {
                moduleInfo.turretMissile =
                    dataNode[kTurretMissileYamlKey].as<string>();
            }
            if (dataNode["exit-speed"])
            {
                moduleInfo.turretExitSpeedVal =
                    dataNode["exit-speed"].as<float>();
                floatToString(moduleInfo.turretExitSpeedVal,
                              moduleInfo.turretExitSpeed,
                              2);
            }
            if (dataNode["reload-time"])
            {
                moduleInfo.turretReloadTimeVal =
                    dataNode["reload-time"].as<float>();
                floatToString(moduleInfo.turretReloadTimeVal,
                              moduleInfo.turretReloadTime,
                              2);
            }
            if (dataNode["dps"])
            {
                moduleInfo.turretDpsVal = dataNode["dps"].as<float>();
                floatToString(moduleInfo.turretDpsVal, moduleInfo.turretDps, 2);
            }
            if (dataNode["beam-width"])
            {
                moduleInfo.turretBeamWidthVal =
                    dataNode["beam-width"].as<float>();
                floatToString(moduleInfo.turretBeamWidthVal,
                              moduleInfo.turretBeamWidth,
                              2);
            }
            if (dataNode["beam-length"])
            {
                moduleInfo.turretBeamLengthVal =
                    dataNode["beam-length"].as<float>();
                floatToString(moduleInfo.turretBeamLengthVal,
                              moduleInfo.turretBeamLength,
                              2);
            }
            if (dataNode[kTurretBeamColorYamlKey])
            {
                moduleInfo.turretBeamColorVal =
                    dataNode[kTurretBeamColorYamlKey].as<uint32_t>();
                moduleInfo.turretBeamColor =
                    std::to_string(moduleInfo.turretBeamColorVal);
            }
            if (dataNode["arc-angle"])
            {
                moduleInfo.turretArcAngleVal =
                    dataNode["arc-angle"].as<float>();
                floatToString(
                    moduleInfo.turretArcAngleVal, moduleInfo.turretArcAngle, 2);
            }
            if (dataNode["arc-length"])
            {
                moduleInfo.turretArcLengthVal =
                    dataNode["arc-length"].as<float>();
                floatToString(moduleInfo.turretArcLengthVal,
                              moduleInfo.turretArcLength,
                              2);
            }
            if (dataNode[kTurretArcColorYamlKey])
            {
                moduleInfo.turretArcColorVal =
                    dataNode[kTurretArcColorYamlKey].as<uint32_t>();
                moduleInfo.turretArcColor =
                    std::to_string(moduleInfo.turretArcColorVal);
            }
            const YAML::Node exitsNode = dataNode[kTurretExitsYamlKey];
            if (exitsNode && exitsNode.IsSequence())
            {
                for (const YAML::Node& en : exitsNode)
                {
                    if (!en || !en.IsSequence() || en.size() < 2)
                    {
                        continue;
                    }
                    TurretExitInfo te;
                    te.xVal = en[0].as<float>();
                    te.yVal = en[1].as<float>();
                    floatToString(te.xVal, te.x, 2);
                    floatToString(te.yVal, te.y, 2);
                    turretExits.push_back(std::move(te));
                }
            }
        }

        string texKey;
        if (modNode["textures"])
        {
            texKey = modNode["textures"].as<string>();
        }
        if (texKey.empty())
        {
            texKey = moduleMapKey;
        }

        TextureYamlLoadOptions texOpts;
        texOpts.yamlTextureBoundsBleed = yamlTextureBoundsBleed;
        loadTexturesFromRootBundle(root, texKey, textures, texOpts);
        if (modNode[kModuleBaseTextureYamlKey])
        {
            moduleInfo.baseTexture = modNode[kModuleBaseTextureYamlKey].as<string>();
            if (!moduleInfo.baseTexture.empty())
            {
                loadTexturesFromRootBundle(
                    root, moduleInfo.baseTexture, baseTextures, texOpts);
            }
        }
        if (modNode[kModuleTopTextureYamlKey])
        {
            loadTexturesFromRootBundle(
                root,
                modNode[kModuleTopTextureYamlKey].as<string>(),
                moduleInfo.topTextures,
                texOpts);
        }
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: error parsing module in {}: {}", path, e.what());
        textures.clear();
        moduleInfo = ModuleInfo{};
        genInfo = GeneralInfo{};
        activeMode = ModdingToolsMode::None;
        syncModeToRml();
        return false;
    }

    resetNewTexturePickerState();
    newBaseTexturePickerName.clear();
    filteredNewBaseTexturePickerNames.clear();
    parseEditorNumericFields();
    return true;
}

/** It can not be edited here, takes it from the existing file */
/**
 * The editor only knows a list of points. As long as they are not changed, a
 * collider made of several parts is saved as it is in the file.
 */
static void keepColliderParts(const string& path,
                              const string& key,
                              const std::vector<ColliderVertex>& vertices,
                              YAML::Node& colEntry)
{
    try
    {
        const YAML::Node old = YAML::LoadFile(path)["collider"][key];
        if (!old["parts"])
        {
            return;
        }
        std::vector<ColliderVertex> oldVertices;
        float restitution;
        loadColliderVerticesFromEntry(old, oldVertices, restitution);
        // The precision of the input fields
        const auto isSame = [](const ColliderVertex& a, const ColliderVertex& b)
        {
            return std::fabs(a.xVal - b.xVal) < 0.011f
                   && std::fabs(a.yVal - b.yVal) < 0.011f;
        };
        if (std::ranges::equal(vertices, oldVertices, isSame))
        {
            colEntry.remove("vertices");
            colEntry["parts"] = old["parts"];
        }
    }
    catch (const YAML::Exception&)
    {
        // New file
    }
}

static void keepRace(const string& path,
                     const char* section,
                     const string& key,
                     YAML::Node& node)
{
    try
    {
        if (const YAML::Node race = YAML::LoadFile(path)[section][key]["race"])
        {
            node["race"] = race;
        }
    }
    catch (const YAML::Exception&)
    {
        // New file
    }
}

bool ModdingTools::saveModuleDataToPath(const string& path)
{
    parseEditorNumericFields();

    const string key =
        sanitizeHullKey(genInfo.name.empty() ? string("module") : genInfo.name);
    const string displayName = genInfo.name.empty() ? key : genInfo.name;

    const YAML::Node texBundle = buildTexturesYamlBundle(textures);
    const YAML::Node baseTexBundle = buildTexturesYamlBundle(baseTextures);

    YAML::Node modNode;
    modNode["name"] = displayName;
    modNode["slot-type"] = moduleInfo.slotType;
    modNode["type"] = moduleInfo.moduleType;
    modNode["textures"] = key;
    moduleInfo.baseTexture.clear();
    if (!baseTextures.empty())
    {
        moduleInfo.baseTexture = key + "-base";
        modNode[kModuleBaseTextureYamlKey] = moduleInfo.baseTexture;
    }
    if (!moduleInfo.topTextures.empty())
    {
        modNode[kModuleTopTextureYamlKey] = key + "-top";
    }
    modNode["mass"] = moduleInfo.massVal;
    if (!moduleInfo.description.empty())
    {
        modNode["description"] = moduleInfo.description;
    }

    YAML::Node dataNode(YAML::NodeType::Map);
    writeModuleDataYaml(dataNode, moduleInfo);
    if (moduleInfo.moduleTypeVal == gobj::ModuleType::Turret
        && !turretExits.empty())
    {
        YAML::Node exitsNode(YAML::NodeType::Sequence);
        for (const auto& te : turretExits)
        {
            YAML::Node p(YAML::NodeType::Sequence);
            p.push_back(te.xVal);
            p.push_back(te.yVal);
            exitsNode.push_back(p);
        }
        dataNode[kTurretExitsYamlKey] = exitsNode;
    }
    if (dataNode.size() > 0)
    {
        modNode["data"] = dataNode;
    }

    YAML::Node root;
    root[kYamlTextureBoundsBleedKey] = true;
    root["textures"] = YAML::Node(YAML::NodeType::Map);
    root["textures"][key] = texBundle;
    if (!baseTextures.empty())
    {
        root["textures"][moduleInfo.baseTexture] = baseTexBundle;
    }
    if (!moduleInfo.topTextures.empty())
    {
        root["textures"][key + "-top"] =
            buildTexturesYamlBundle(moduleInfo.topTextures);
    }
    keepRace(path, "module", key, modNode);
    root["module"] = YAML::Node(YAML::NodeType::Map);
    root["module"][key] = modNode;

    std::ofstream out(path);
    if (!out)
    {
        return false;
    }
    out << root;
    return out.good();
}

bool ModdingTools::loadStationPartDataFromPath(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: YAML error loading {}: {}", path, e.what());
        return false;
    }

    const YAML::Node spMap = root["station-part"];
    if (!spMap || !spMap.IsMap() || spMap.size() == 0)
    {
        LG_W("Modding tools: {} has no station-part map", path);
        return false;
    }

    const auto spIt = spMap.begin();
    const YAML::Node partNode = spIt->second;
    if (!partNode || !partNode.IsMap())
    {
        LG_W("Modding tools: invalid station-part entry in {}", path);
        return false;
    }

    activeMode = ModdingToolsMode::StationPart;
    syncModeToRml();
    textures.clear();
    slots.clear();
    collider.clear();
    connectors.clear();
    stationPartInfo = StationPartInfo{};
    genInfo = GeneralInfo{};
    genInfo.colliderRestitutionVal = 0.1f;

    const string partMapKey = spIt->first.as<string>();

    try
    {
        const bool yamlTextureBoundsBleed =
            root[kYamlTextureBoundsBleedKey].IsDefined()
            && root[kYamlTextureBoundsBleedKey].as<bool>();

        if (partNode["name"])
        {
            genInfo.name = partNode["name"].as<string>();
        }
        if (genInfo.name.empty())
        {
            genInfo.name = partMapKey;
        }
        if (partNode["hp"])
        {
            hpVal = partNode["hp"].as<float>();
            floatToString(hpVal, genInfo.hp, 2);
        }
        string typeStr = "Structural";
        if (partNode["type"])
        {
            typeStr = partNode["type"].as<string>();
        }
        stationPartInfo.partType = typeStr;
        const auto pt = magic_enum::enum_cast<gobj::StationPartType>(
            stationPartInfo.partType);
        if (pt.has_value())
        {
            stationPartInfo.partTypeVal = pt.value();
        }
        else
        {
            stationPartInfo.partType = "Structural";
            stationPartInfo.partTypeVal = gobj::StationPartType::Structural;
        }

        stationPartInfo.storageVolumes = StorageVolumesInfo{};
        const YAML::Node dataNode = partNode["data"];
        if (dataNode && dataNode.IsMap())
        {
            loadStationStorageVolumesFromYaml(dataNode,
                                              stationPartInfo.storageVolumes);
        }

        string texKey;
        if (partNode["textures"])
        {
            texKey = partNode["textures"].as<string>();
        }
        string colKey;
        if (partNode["collider"])
        {
            colKey = partNode["collider"].as<string>();
        }
        if (colKey.empty())
        {
            colKey = partMapKey;
        }

        TextureYamlLoadOptions texOpts;
        texOpts.yamlTextureBoundsBleed = yamlTextureBoundsBleed;
        texOpts.skipStationConnector = true;
        loadTexturesFromRootBundle(root, texKey, textures, texOpts);
        if (!texKey.empty() && textures.empty())
        {
            LG_W(
                "Modding tools: station-part references textures '{}' but "
                "bundle "
                "missing in {}",
                texKey,
                path);
        }

        const YAML::Node colliderRoot = root["collider"];
        if (colliderRoot && colliderRoot[colKey]
            && colliderRoot[colKey].IsMap())
        {
            loadColliderVerticesFromEntry(
                colliderRoot[colKey], collider, genInfo.colliderRestitutionVal);
        }

        if (partNode["connectors"] && partNode["connectors"].IsSequence())
        {
            for (const auto& cn : partNode["connectors"])
            {
                ConnectorInfo c;
                float px = 0.0f;
                float py = 0.0f;
                const YAML::Node p = cn["pos"];
                if (p && p.IsSequence() && p.size() >= 2)
                {
                    px = p[0].as<float>();
                    py = p[1].as<float>();
                }
                c.posXVal = px;
                c.posYVal = py;
                floatToString(c.posXVal, c.posX, 2);
                floatToString(c.posYVal, c.posY, 2);

                float rotDeg = 0.0f;
                if (cn["rot"])
                {
                    rotDeg = cn["rot"].as<float>();
                }
                c.rotDegVal = rotDeg;
                floatToString(c.rotDegVal, c.rot, 2);

                connectors.push_back(std::move(c));
            }
        }
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: error parsing station-part in {}: {}",
             path,
             e.what());
        textures.clear();
        collider.clear();
        connectors.clear();
        stationPartInfo = StationPartInfo{};
        genInfo = GeneralInfo{};
        activeMode = ModdingToolsMode::None;
        syncModeToRml();
        return false;
    }

    resetNewTexturePickerState();
    parseEditorNumericFields();
    return true;
}

bool ModdingTools::saveStationPartDataToPath(const string& path)
{
    parseEditorNumericFields();

    const string key =
        sanitizeHullKey(genInfo.name.empty() ? string("part") : genInfo.name);
    const string displayName = genInfo.name.empty() ? key : genInfo.name;

    const YAML::Node texBundle = buildTexturesYamlBundle(textures);

    YAML::Node colEntry;
    if (!collider.empty())
    {
        colEntry["restitution"] = genInfo.colliderRestitutionVal;
        YAML::Node vertSeq(YAML::NodeType::Sequence);
        for (const auto& v : collider)
        {
            YAML::Node pair(YAML::NodeType::Sequence);
            pair.push_back(v.xVal);
            pair.push_back(v.yVal);
            vertSeq.push_back(pair);
        }
        colEntry["vertices"] = vertSeq;
        keepColliderParts(path, key, collider, colEntry);
    }

    YAML::Node partNode;
    partNode["name"] = displayName;
    partNode["type"] = stationPartInfo.partType;
    partNode["textures"] = key;
    partNode["collider"] = key;
    partNode["hp"] = hpVal;

    YAML::Node connSeq(YAML::NodeType::Sequence);
    for (const auto& c : connectors)
    {
        YAML::Node cn;
        cn["pos"] = YAML::Node(YAML::NodeType::Sequence);
        cn["pos"].push_back(c.posXVal);
        cn["pos"].push_back(c.posYVal);
        cn["rot"] = c.rotDegVal;
        connSeq.push_back(cn);
    }
    if (!connectors.empty())
    {
        partNode["connectors"] = connSeq;
    }

    YAML::Node dataNode(YAML::NodeType::Map);
    switch (stationPartInfo.partTypeVal)
    {
        case gobj::StationPartType::Structural:
            dataNode["dummy"] = std::string("nodata");
            break;
        case gobj::StationPartType::Storage:
            writeStationStorageVolumesToYaml(dataNode,
                                             stationPartInfo.storageVolumes);
            break;
        default:
            break;
    }
    if (dataNode.size() > 0)
    {
        partNode["data"] = dataNode;
    }

    YAML::Node root;
    root[kYamlTextureBoundsBleedKey] = true;
    root["textures"] = YAML::Node(YAML::NodeType::Map);
    root["textures"][key] = texBundle;
    root["collider"] = YAML::Node(YAML::NodeType::Map);
    root["collider"][key] = colEntry;
    keepRace(path, "station-part", key, partNode);
    root["station-part"] = YAML::Node(YAML::NodeType::Map);
    root["station-part"][key] = partNode;

    std::ofstream out(path);
    if (!out)
    {
        return false;
    }
    out << root;
    return out.good();
}

bool ModdingTools::loadProjectileDataFromPath(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: YAML error loading {}: {}", path, e.what());
        return false;
    }

    const YAML::Node projectileMap = root["projectiles"];
    if (!projectileMap || !projectileMap.IsMap() || projectileMap.size() == 0)
    {
        LG_W("Modding tools: {} has no projectiles map", path);
        return false;
    }

    const auto projIt = projectileMap.begin();
    const YAML::Node projNode = projIt->second;
    if (!projNode || !projNode.IsMap())
    {
        LG_W("Modding tools: invalid projectile entry in {}", path);
        return false;
    }

    activeMode = ModdingToolsMode::Projectile;
    syncModeToRml();
    textures.clear();
    collider.clear();
    connectors.clear();
    slots.clear();
    turretExits.clear();
    projectileInfo = ProjectileInfo{};
    missileInfo = MissileInfo{};
    stationPartInfo = StationPartInfo{};
    moduleInfo = ModuleInfo{};
    genInfo = GeneralInfo{};
    genInfo.colliderRestitutionVal = 0.1f;

    const string mapKey = projIt->first.as<string>();

    try
    {
        const bool yamlTextureBoundsBleed =
            root[kYamlTextureBoundsBleedKey].IsDefined()
            && root[kYamlTextureBoundsBleedKey].as<bool>();

        if (projNode["name"])
        {
            genInfo.name = projNode["name"].as<string>();
        }
        if (genInfo.name.empty())
        {
            genInfo.name = mapKey;
        }
        if (projNode["description"])
        {
            projectileInfo.description = projNode["description"].as<string>();
        }
        if (projNode["dmg"])
        {
            projectileInfo.dmgVal = projNode["dmg"].as<float>();
            floatToString(projectileInfo.dmgVal, projectileInfo.dmg, 2);
        }
        if (projNode["lifetime"])
        {
            projectileInfo.lifetimeVal = projNode["lifetime"].as<float>();
            floatToString(
                projectileInfo.lifetimeVal, projectileInfo.lifetime, 2);
        }
        projectileInfo.sfx = readSfxYaml(projNode);
        if (projNode["damage-type"])
        {
            projectileInfo.damageType = projNode["damage-type"].as<string>();
            if (auto dt = magic_enum::enum_cast<def::DamageType>(
                    projectileInfo.damageType);
                dt.has_value())
            {
                projectileInfo.damageTypeVal = dt.value();
            }
        }

        string texKey;
        if (projNode["textures"])
        {
            texKey = projNode["textures"].as<string>();
        }
        string colKey;
        if (projNode["collider"])
        {
            colKey = projNode["collider"].as<string>();
        }
        if (colKey.empty())
        {
            colKey = mapKey;
        }

        TextureYamlLoadOptions texOpts;
        texOpts.yamlTextureBoundsBleed = yamlTextureBoundsBleed;
        texOpts.skipStationConnector = true;
        loadTexturesFromRootBundle(root, texKey, textures, texOpts);

        const YAML::Node colliderRoot = root["collider"];
        if (colliderRoot && colliderRoot[colKey]
            && colliderRoot[colKey].IsMap())
        {
            loadColliderVerticesFromEntry(
                colliderRoot[colKey], collider, genInfo.colliderRestitutionVal);
        }
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: error parsing projectile in {}: {}", path, e.what());
        textures.clear();
        collider.clear();
        projectileInfo = ProjectileInfo{};
        genInfo = GeneralInfo{};
        activeMode = ModdingToolsMode::None;
        syncModeToRml();
        return false;
    }

    resetNewTexturePickerState();
    parseEditorNumericFields();
    return true;
}

bool ModdingTools::saveProjectileDataToPath(const string& path)
{
    parseEditorNumericFields();

    const string key = sanitizeHullKey(
        genInfo.name.empty() ? string("projectile") : genInfo.name);
    const string displayName = genInfo.name.empty() ? key : genInfo.name;
    const YAML::Node texBundle = buildTexturesYamlBundle(textures);

    YAML::Node colEntry;
    if (!collider.empty())
    {
        colEntry["restitution"] = genInfo.colliderRestitutionVal;
        YAML::Node vertSeq(YAML::NodeType::Sequence);
        for (const auto& v : collider)
        {
            YAML::Node pair(YAML::NodeType::Sequence);
            pair.push_back(v.xVal);
            pair.push_back(v.yVal);
            vertSeq.push_back(pair);
        }
        colEntry["vertices"] = vertSeq;
        keepColliderParts(path, key, collider, colEntry);
    }

    YAML::Node projNode;
    projNode["name"] = displayName;
    if (!projectileInfo.description.empty())
    {
        projNode["description"] = projectileInfo.description;
    }
    projNode["dmg"] = projectileInfo.dmgVal;
    projNode["lifetime"] = projectileInfo.lifetimeVal;
    projNode["damage-type"] = projectileInfo.damageType;
    projNode["textures"] = key;
    projNode["collider"] = key;
    writeSfxYaml(projNode, projectileInfo.sfx);

    YAML::Node root;
    root[kYamlTextureBoundsBleedKey] = true;
    root["textures"] = YAML::Node(YAML::NodeType::Map);
    root["textures"][key] = texBundle;
    root["collider"] = YAML::Node(YAML::NodeType::Map);
    root["collider"][key] = colEntry;
    root["projectiles"] = YAML::Node(YAML::NodeType::Map);
    root["projectiles"][key] = projNode;

    std::ofstream out(path);
    if (!out)
    {
        return false;
    }
    out << root;
    return out.good();
}

bool ModdingTools::loadMissileDataFromPath(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: YAML error loading {}: {}", path, e.what());
        return false;
    }

    const YAML::Node missileMap = root["missiles"];
    if (!missileMap || !missileMap.IsMap() || missileMap.size() == 0)
    {
        LG_W("Modding tools: {} has no missiles map", path);
        return false;
    }

    const auto missileIt = missileMap.begin();
    const YAML::Node missileNode = missileIt->second;
    if (!missileNode || !missileNode.IsMap())
    {
        LG_W("Modding tools: invalid missile entry in {}", path);
        return false;
    }

    activeMode = ModdingToolsMode::Missile;
    syncModeToRml();
    textures.clear();
    collider.clear();
    connectors.clear();
    slots.clear();
    turretExits.clear();
    missileInfo = MissileInfo{};
    projectileInfo = ProjectileInfo{};
    stationPartInfo = StationPartInfo{};
    moduleInfo = ModuleInfo{};
    genInfo = GeneralInfo{};
    genInfo.colliderRestitutionVal = 0.1f;

    const string mapKey = missileIt->first.as<string>();

    try
    {
        const bool yamlTextureBoundsBleed =
            root[kYamlTextureBoundsBleedKey].IsDefined()
            && root[kYamlTextureBoundsBleedKey].as<bool>();

        if (missileNode["name"])
        {
            genInfo.name = missileNode["name"].as<string>();
        }
        if (genInfo.name.empty())
        {
            genInfo.name = mapKey;
        }
        if (missileNode["description"])
        {
            missileInfo.description = missileNode["description"].as<string>();
        }
        if (missileNode["dmg"])
        {
            missileInfo.dmgVal = missileNode["dmg"].as<float>();
            floatToString(missileInfo.dmgVal, missileInfo.dmg, 2);
        }
        if (missileNode["detonation-radius"])
        {
            missileInfo.detonationRadiusVal =
                missileNode["detonation-radius"].as<float>();
            floatToString(missileInfo.detonationRadiusVal,
                          missileInfo.detonationRadius,
                          2);
        }
        if (missileNode["lifetime"])
        {
            missileInfo.lifetimeVal = missileNode["lifetime"].as<float>();
            floatToString(missileInfo.lifetimeVal, missileInfo.lifetime, 2);
        }
        if (missileNode["damage-type"])
        {
            missileInfo.damageType = missileNode["damage-type"].as<string>();
            if (auto dt = magic_enum::enum_cast<def::DamageType>(
                    missileInfo.damageType);
                dt.has_value())
            {
                missileInfo.damageTypeVal = dt.value();
            }
        }

        string texKey;
        if (missileNode["textures"])
        {
            texKey = missileNode["textures"].as<string>();
        }
        string colKey;
        if (missileNode["collider"])
        {
            colKey = missileNode["collider"].as<string>();
        }
        if (colKey.empty())
        {
            colKey = mapKey;
        }

        TextureYamlLoadOptions texOpts;
        texOpts.yamlTextureBoundsBleed = yamlTextureBoundsBleed;
        texOpts.skipStationConnector = true;
        loadTexturesFromRootBundle(root, texKey, textures, texOpts);

        const YAML::Node colliderRoot = root["collider"];
        if (colliderRoot && colliderRoot[colKey]
            && colliderRoot[colKey].IsMap())
        {
            loadColliderVerticesFromEntry(
                colliderRoot[colKey], collider, genInfo.colliderRestitutionVal);
        }
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: error parsing missile in {}: {}", path, e.what());
        textures.clear();
        collider.clear();
        missileInfo = MissileInfo{};
        genInfo = GeneralInfo{};
        activeMode = ModdingToolsMode::None;
        syncModeToRml();
        return false;
    }

    resetNewTexturePickerState();
    parseEditorNumericFields();
    return true;
}

bool ModdingTools::saveMissileDataToPath(const string& path)
{
    parseEditorNumericFields();

    const string key =
        sanitizeHullKey(genInfo.name.empty() ? string("missile") : genInfo.name);
    const string displayName = genInfo.name.empty() ? key : genInfo.name;
    const YAML::Node texBundle = buildTexturesYamlBundle(textures);

    YAML::Node colEntry;
    if (!collider.empty())
    {
        colEntry["restitution"] = genInfo.colliderRestitutionVal;
        YAML::Node vertSeq(YAML::NodeType::Sequence);
        for (const auto& v : collider)
        {
            YAML::Node pair(YAML::NodeType::Sequence);
            pair.push_back(v.xVal);
            pair.push_back(v.yVal);
            vertSeq.push_back(pair);
        }
        colEntry["vertices"] = vertSeq;
        keepColliderParts(path, key, collider, colEntry);
    }

    YAML::Node missileNode;
    missileNode["name"] = displayName;
    if (!missileInfo.description.empty())
    {
        missileNode["description"] = missileInfo.description;
    }
    missileNode["dmg"] = missileInfo.dmgVal;
    missileNode["detonation-radius"] = missileInfo.detonationRadiusVal;
    missileNode["lifetime"] = missileInfo.lifetimeVal;
    missileNode["damage-type"] = missileInfo.damageType;
    missileNode["textures"] = key;
    missileNode["collider"] = key;

    YAML::Node root;
    root[kYamlTextureBoundsBleedKey] = true;
    root["textures"] = YAML::Node(YAML::NodeType::Map);
    root["textures"][key] = texBundle;
    root["collider"] = YAML::Node(YAML::NodeType::Map);
    root["collider"][key] = colEntry;
    root["missiles"] = YAML::Node(YAML::NodeType::Map);
    root["missiles"][key] = missileNode;

    std::ofstream out(path);
    if (!out)
    {
        return false;
    }
    out << root;
    return out.good();
}

bool ModdingTools::saveHullDataToPath(const string& path)
{
    parseEditorNumericFields();

    const string key =
        sanitizeHullKey(genInfo.name.empty() ? string("hull") : genInfo.name);
    const string displayName = genInfo.name.empty() ? key : genInfo.name;

    const YAML::Node texBundle = buildTexturesYamlBundle(textures);

    YAML::Node hullNode;
    hullNode["name"] = displayName;
    hullNode["hullpoints"] = hpVal;
    hullNode["mass"] = genInfo.massVal;
    hullNode["internal-gyro-torque"] = genInfo.internalGyroTorqueVal;
    hullNode["internal-volume"] = genInfo.internalVolumeVal;
    writeModuleStorageVolumesToYaml(hullNode, genInfo.storageVolumes);
    hullNode["collider"] = key;
    hullNode["textures"] = key;

    YAML::Node slotSeq(YAML::NodeType::Sequence);
    for (const auto& s : slots)
    {
        YAML::Node sn;
        sn["mod-type"] = s.slotType;
        sn["pos"] = YAML::Node(YAML::NodeType::Sequence);
        sn["pos"].push_back(s.posXVal);
        sn["pos"].push_back(s.posYVal);
        sn["rot"] = s.rotVal;
        sn["z"] = 0;
        if (gobj::moduleSlotTypeHasAngleLimits(s.slotTypeVal))
        {
            sn["min-angle"] = s.minAngleVal;
            sn["max-angle"] = s.maxAngleVal;
        }
        slotSeq.push_back(sn);
    }
    if (!slots.empty())
    {
        hullNode["slots"] = slotSeq;
    }
    // Not editable here, keep it from the existing file
    try
    {
        const YAML::Node oldNode = YAML::LoadFile(path)["hull"][key];
        for (const char* oldKey :
             {"reverse-exhausts", "shieldpoints", "faction-logos", "race"})
        {
            if (oldNode[oldKey])
            {
                hullNode[oldKey] = oldNode[oldKey];
            }
        }
    }
    catch (const YAML::Exception&)
    {
        // New file
    }

    YAML::Node colEntry;
    if (!collider.empty())
    {
        colEntry["restitution"] = genInfo.colliderRestitutionVal;
        YAML::Node vertSeq(YAML::NodeType::Sequence);
        for (const auto& v : collider)
        {
            YAML::Node pair(YAML::NodeType::Sequence);
            pair.push_back(v.xVal);
            pair.push_back(v.yVal);
            vertSeq.push_back(pair);
        }
        colEntry["vertices"] = vertSeq;
        keepColliderParts(path, key, collider, colEntry);
    }

    YAML::Node root;
    root[kYamlTextureBoundsBleedKey] = true;
    root["textures"] = YAML::Node(YAML::NodeType::Map);
    root["textures"][key] = texBundle;
    root["collider"] = YAML::Node(YAML::NodeType::Map);
    root["collider"][key] = colEntry;
    root["hull"] = YAML::Node(YAML::NodeType::Map);
    root["hull"][key] = hullNode;

    std::ofstream out(path);
    if (!out)
    {
        return false;
    }
    out << root;
    return out.good();
}

bool ModdingTools::loadAsteroidDataFromPath(const string& path)
{
    YAML::Node root;
    try
    {
        root = YAML::LoadFile(path);
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: YAML error loading {}: {}", path, e.what());
        return false;
    }

    const YAML::Node asteroidMap = root["asteroids"];
    if (!asteroidMap || !asteroidMap.IsMap() || asteroidMap.size() == 0)
    {
        LG_W("Modding tools: {} has no asteroids map", path);
        return false;
    }

    const auto asteroidIt = asteroidMap.begin();
    const YAML::Node asteroidNode = asteroidIt->second;
    if (!asteroidNode || !asteroidNode.IsMap())
    {
        LG_W("Modding tools: invalid asteroid entry in {}", path);
        return false;
    }

    activeMode = ModdingToolsMode::Asteroid;
    syncModeToRml();
    textures.clear();
    collider.clear();
    connectors.clear();
    slots.clear();
    turretExits.clear();
    asteroidInfo = AsteroidInfo{};
    compositionEntries.clear();
    childrenEntries.clear();
    projectileInfo = ProjectileInfo{};
    missileInfo = MissileInfo{};
    stationPartInfo = StationPartInfo{};
    moduleInfo = ModuleInfo{};
    genInfo = GeneralInfo{};
    genInfo.colliderRestitutionVal = 0.1f;

    const string mapKey = asteroidIt->first.as<string>();

    try
    {
        const bool yamlTextureBoundsBleed =
            root[kYamlTextureBoundsBleedKey].IsDefined()
            && root[kYamlTextureBoundsBleedKey].as<bool>();

        if (asteroidNode["name"])
        {
            genInfo.name = asteroidNode["name"].as<string>();
        }
        if (genInfo.name.empty())
        {
            genInfo.name = mapKey;
        }
        if (asteroidNode["description"])
        {
            asteroidInfo.description = asteroidNode["description"].as<string>();
        }
        if (asteroidNode["type"])
        {
            asteroidInfo.asteroidType = asteroidNode["type"].as<string>();
            auto parsed =
                magic_enum::enum_cast<gobj::AsteroidType>(asteroidInfo.asteroidType);
            if (parsed.has_value())
            {
                asteroidInfo.asteroidTypeVal = parsed.value();
            }
        }
        string texKey;
        if (asteroidNode["textures"])
        {
            texKey = asteroidNode["textures"].as<string>();
        }
        string colKey;
        if (asteroidNode["collider"])
        {
            colKey = asteroidNode["collider"].as<string>();
        }
        if (colKey.empty())
        {
            colKey = mapKey;
        }

        TextureYamlLoadOptions texOpts;
        texOpts.yamlTextureBoundsBleed = yamlTextureBoundsBleed;
        texOpts.skipStationConnector = true;
        loadTexturesFromRootBundle(root, texKey, textures, texOpts);

        const YAML::Node colliderRoot = root["collider"];
        if (colliderRoot && colliderRoot[colKey]
            && colliderRoot[colKey].IsMap())
        {
            loadColliderVerticesFromEntry(
                colliderRoot[colKey], collider, genInfo.colliderRestitutionVal);
        }

        if (asteroidInfo.asteroidTypeVal == gobj::AsteroidType::Fragment)
        {
            loadCompositionFromYaml(
                asteroidNode["composition"], compositionEntries);
        }
        else
        {
            loadChildrenFromYaml(asteroidNode["children"], childrenEntries);
        }
    }
    catch (const YAML::Exception& e)
    {
        LG_W("Modding tools: error parsing asteroid in {}: {}", path, e.what());
        textures.clear();
        collider.clear();
        asteroidInfo = AsteroidInfo{};
        compositionEntries.clear();
        childrenEntries.clear();
        genInfo = GeneralInfo{};
        activeMode = ModdingToolsMode::None;
        syncModeToRml();
        return false;
    }

    resetNewTexturePickerState();
    parseEditorNumericFields();
    updateAsteroidDerivedFromCollider();
    return true;
}

bool ModdingTools::saveAsteroidDataToPath(const string& path)
{
    parseEditorNumericFields();

    const string key =
        sanitizeHullKey(genInfo.name.empty() ? string("asteroid") : genInfo.name);
    const string displayName = genInfo.name.empty() ? key : genInfo.name;
    const YAML::Node texBundle = buildTexturesYamlBundle(textures);

    YAML::Node colEntry;
    if (!collider.empty())
    {
        colEntry["restitution"] = genInfo.colliderRestitutionVal;
        YAML::Node vertSeq(YAML::NodeType::Sequence);
        for (const auto& v : collider)
        {
            YAML::Node pair(YAML::NodeType::Sequence);
            pair.push_back(v.xVal);
            pair.push_back(v.yVal);
            vertSeq.push_back(pair);
        }
        colEntry["vertices"] = vertSeq;
        keepColliderParts(path, key, collider, colEntry);
    }

    YAML::Node asteroidNode;
    asteroidNode["name"] = displayName;
    if (!asteroidInfo.description.empty())
    {
        asteroidNode["description"] = asteroidInfo.description;
    }
    asteroidNode["type"] =
        std::string(magic_enum::enum_name(asteroidInfo.asteroidTypeVal));
    asteroidNode["textures"] = key;
    asteroidNode["collider"] = key;
    if (asteroidInfo.asteroidTypeVal == gobj::AsteroidType::Fragment)
    {
        if (!compositionEntries.empty())
        {
            asteroidNode["composition"] =
                buildCompositionYaml(compositionEntries);
        }
    }
    else if (!childrenEntries.empty())
    {
        asteroidNode["children"] = buildChildrenYaml(childrenEntries);
    }

    YAML::Node root;
    root[kYamlTextureBoundsBleedKey] = true;
    root["textures"] = YAML::Node(YAML::NodeType::Map);
    root["textures"][key] = texBundle;
    root["collider"] = YAML::Node(YAML::NodeType::Map);
    root["collider"][key] = colEntry;
    root["asteroids"] = YAML::Node(YAML::NodeType::Map);
    root["asteroids"][key] = asteroidNode;

    std::ofstream out(path);
    if (!out)
    {
        return false;
    }
    out << root;
    return out.good();
}

}  // namespace modding
