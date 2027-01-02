#ifndef MODDING_TOOLS_HPP
#define MODDING_TOOLS_HPP

#include "std-inc.hpp"
#include <map>
#include <yaml-cpp/yaml.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Event.h>
#include <lib-hull.hpp>
#include <lib-textures.hpp>
#include <lib-modules.hpp>
#include <lib-station-part.hpp>
#include <lib-projectile.hpp>
#include <lib-asteroid.hpp>
#include <turret-def.hpp>
#include <ship-def.hpp>

namespace gfx
{
class RenderEngine;
}

namespace ui
{
class UserInterface;
}

namespace modding
{

enum class SelectableObjectType
{
    None,
    Texture,
    Slot,
    ColliderVertex,
    Connector,
    TurretExit,
};

enum class ModdingToolsMode
{
    None,
    Hull,
    Module,
    StationPart,
    Projectile,
    Missile,
    Asteroid,
};

enum class ModdingEditorKey
{
    Copy,
    Paste,
    Delete,
};

struct TextureInfo
{
    string name;
    string posX = "0.0";
    string posY = "0.0";
    string sizeX = "100.0";
    string sizeY = "100.0";
    string rot = "0.0";
    string zIndex = "0";
    string tileCntX = "1";
    string tileCntY = "1";
    string tileOffX = "0";
    string tileOffY = "0";

    float posXVal = 0.0f;
    float posYVal = 0.0f;
    float sizeXVal = 100.0f;
    float sizeYVal = 100.0f;
    float rotVal = 0.0f;
    float tileCntXVal = 1.0f;
    float tileCntYVal = 1.0f;
    float tileOffXVal = 0.0f;
    float tileOffYVal = 0.0f;
    gobj::TextureFlags flags;
    int zIndexVal = 0;
    /** UI only: name picker list for this row (not saved to YAML). */
    vector<string> nameSuggestions;
    /** UI only: compact tile repeat/offset summary for list rows. */
    string tileModifiers;
};

struct SlotInfo
{
    string slotType = "RoofS_Common";
    string posX = "0.0";
    string posY = "0.0";
    string rot = "0.0";
    string minAngle = "-180";
    string maxAngle = "180";

    gobj::ModuleSlotType slotTypeVal = gobj::ModuleSlotType::RoofS_Common;
    float posXVal = 0.0f;
    float posYVal = 0.0f;
    float rotVal = 0.0f;
    float minAngleVal = -180.0f;
    float maxAngleVal = 180.0f;
    /** Rml: show min/max angle fields for roof and bay slot types. */
    bool hasAngleLimits = true;
};

struct ColliderVertex
{
    string x = "0.0";
    string y = "0.0";
    float xVal = 0.0f;
    float yVal = 0.0f;
};

/** Editable storage capacities (module `volume-*` / station-part `cap-*` YAML). */
struct StorageVolumesInfo
{
    string containerS = "0";
    string containerL = "0";
    string tank = "0";
    string bulk = "0";
    float containerSVal = 0.0f;
    float containerLVal = 0.0f;
    float tankVal = 0.0f;
    float bulkVal = 0.0f;
};

struct GeneralInfo
{
    string name = "new";
    string hp = "1000.0";
    string width = "0";
    string length = "0";
    /** Display: metric tons (game mass = tons × 1000). */
    string mass = "1";
    /** Display: k(t·m²) (game inertia = value × 1000). */
    string inertia = "0";
    /** Display: kN·m (game torque N·m = value × 1000). Hull only. */
    string internalGyroTorque = "10";
    string internalVolume = "0";  // [m^3]
    string shipClass = "Drone";
    float widthVal = 0.0f;
    float lengthVal = 0.0f;
    float massVal = 1000.0f;
    float inertiaVal = 0.0f;
    float internalGyroTorqueVal = 10000.0f;
    float internalVolumeVal = 0.0f;
    def::ShipClass shipClassVal = def::ShipClass::Drone;
    float colliderRestitutionVal = 0.1f;
    StorageVolumesInfo storageVolumes;
};

struct StationPartInfo
{
    string partType = "Structural";
    gobj::StationPartType partTypeVal = gobj::StationPartType::Structural;
    /** `data.cap-*` for Storage station parts. */
    StorageVolumesInfo storageVolumes;
};

struct ProjectileInfo
{
    string description;
    string dmg = "1";
    float dmgVal = 1.0f;
    string lifetime = "10";
    float lifetimeVal = 10.0f;
    string damageType = "Kinetic";
    def::DamageType damageTypeVal = def::DamageType::Kinetic;
    // Sounds (sfx-*) and fire, not editable but kept when saving
    std::map<string, YAML::Node> sfx;
};

struct MissileInfo
{
    string description;
    string dmg = "1000";
    float dmgVal = 1000.0f;
    string detonationRadius = "20";
    float detonationRadiusVal = 20.0f;
    string lifetime = "10";
    float lifetimeVal = 10.0f;
    string damageType = "Explosive";
    def::DamageType damageTypeVal = def::DamageType::Explosive;
};

struct CompositionEntryInfo
{
    string itemName;
    /** UI percent (0–100); saved to YAML as fraction 0–1. */
    string fraction = "0";
    float fractionVal = 0.0f;
};

struct ChildEntryInfo
{
    string asteroidName;
    /** How many of this child asteroid spawn when the parent breaks apart. */
    string count = "1";
    float countVal = 1.0f;  // 0.3: one in 30 % of the cases
};

struct AsteroidInfo
{
    string description;
    string asteroidType = "Fragment";
    gobj::AsteroidType asteroidTypeVal = gobj::AsteroidType::Fragment;
    /** Read-only: (4/3)πr³ from collider extents. */
    string volume = "0";
    float volumeVal = 0.0f;
};

struct ModuleInfo
{
    string moduleType = "MainThruster";
    gobj::ModuleType moduleTypeVal = gobj::ModuleType::MainThruster;
    string slotType = "ThrusterMainS_Common";
    gobj::ModuleSlotType slotTypeVal = gobj::ModuleSlotType::ThrusterMainS_Common;
    string description;
    /** Display: metric tons (game mass = tons × 1000). */
    string mass = "1";
    float massVal = 1000.0f;
    /** Textures-lib key written to module `base-texture` (`module.texturesBase`). */
    string baseTexture;
    /** Written to `top-texture`, drawn above the turret. No editor yet. */
    vector<TextureInfo> topTextures;
    /** Turrets in bays: rotation center [m] and direction of the angle 0
     * [deg], `data.turret-offset` / `data.turret-rot` */
    string turretOffsetX = "0";
    string turretOffsetY = "0";
    string turretRot = "0";
    vec2 turretOffsetVal = vec2(0.0f);
    float turretRotVal = 0.0f;
    /** Display: MN (game max-thrust in N = MN × 1e6). */
    string maxThrust = "0.10";
    float maxThrustVal = 100000.0f;
    /** `data.volume-*` for Storage modules. */
    StorageVolumesInfo storageVolumes;
    /** `data.max-ship-class` / `data.hangar-space` for Hangar modules. */
    string hangarMaxShipClass = "Drone";
    def::ShipClass hangarMaxShipClassVal = def::ShipClass::Drone;
    string hangarSpace = "0";
    float hangarSpaceVal = 0.0f;
    vec2 hangarLaunchFrom = vec2(0.0f);  // not in the UI, kept in the file
    float hangarLaunchDistance = 8.0f;
    bool turretPointDefense = false;
    /** `data.turret-type` / `data.num-barrels` for Turret modules. */
    string turretType = "Projectile";
    def::TurretType turretTypeVal = def::TurretType::Projectile;
    /** `data.projectile` / `data.missile` lib keys. */
    string turretProjectile;
    string turretMissile;
    string turretNumBarrels = "1";
    int turretNumBarrelsVal = 1;
    /** `data.rot-speed` — turret traverse rate (rad/s). */
    string turretRotSpeed = "1";
    float turretRotSpeedVal = 1.0f;
    // Sounds (sfx-*) and fire, not editable but kept when saving
    std::map<string, YAML::Node> sfx;
    /** Projectile-like turret params (`proj-dmg`, `exit-speed`, `reload-time`). */
    string turretExitSpeed = "1000";
    float turretExitSpeedVal = 1000.0f;
    string turretReloadTime = "1";
    float turretReloadTimeVal = 1.0f;
    /** Beam/arc turret params. */
    string turretDps = "1";
    float turretDpsVal = 1.0f;
    string turretBeamWidth = "1";
    float turretBeamWidthVal = 1.0f;
    string turretBeamLength = "1000";
    float turretBeamLengthVal = 1000.0f;
    string turretBeamColor = "4294967295";
    uint32_t turretBeamColorVal = 0xFFFFFFFFu;
    string turretArcAngle = "10";
    float turretArcAngleVal = 10.0f;
    string turretArcLength = "1000";
    float turretArcLengthVal = 1000.0f;
    string turretArcColor = "4294967295";
    uint32_t turretArcColorVal = 0xFFFFFFFFu;
};

struct ConnectorInfo
{
    string posX = "0.0";
    string posY = "0.0";
    string rot = "0.0";
    float posXVal = 0.0f;
    float posYVal = 0.0f;
    float rotDegVal = 0.0f;
};

struct TurretExitInfo
{
    string x = "0.0";
    string y = "0.0";
    float xVal = 0.0f;
    float yVal = 0.0f;
};

class ModdingTools
{
  public:
    ModdingTools() = default;

    void setupDataModel(ui::UserInterface& userInterface);
    void draw(gfx::RenderEngine& renderer);

    void onSingleClick(const glm::vec2& worldPos,
                       float worldZoom,
                       gfx::RenderEngine* renderer = nullptr,
                       bool shiftAlignTextures = false);
    void onLeftMouseDown(const glm::vec2& worldPos,
                         float worldZoom,
                         float dragThresholdWorld,
                         gfx::RenderEngine* renderer = nullptr,
                         bool shiftAlignTextures = false);
    /** While LMB held; uses ui::MouseState::dragActive[0] plus world-space deadzone (same as MouseState). */
    void onLeftMouseDrag(const glm::vec2& worldPos,
                         float worldZoom,
                         bool mouseDragActiveLmb);
    void onLeftMouseUp(const glm::vec2& worldPos,
                       float worldZoom,
                       gfx::RenderEngine* renderer = nullptr,
                       bool shiftAlignTextures = false);

    void onRightMouseDown(const glm::vec2& worldPos, float dragThresholdWorld);
    void onRightMouseDrag(const glm::vec2& worldPos,
                          float worldZoom,
                          bool mouseDragActiveRmb);
    void onRightMouseUp();

    /** Copy/paste/delete when the key was not consumed by RmlUI (e.g. not typing in a field). */
    bool onEditorKey(ModdingEditorKey editorKey);

    Rml::DataModelHandle dataModel() const
    {
        return rmlModel_;
    }

  private:
    void onModdingNewHull(Rml::DataModelHandle handle,
                          Rml::Event& event,
                          const Rml::VariantList& args);
    void onModdingNewModule(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args);
    void onModdingNewStationPart(Rml::DataModelHandle handle,
                                 Rml::Event& event,
                                 const Rml::VariantList& args);
    void onModdingNewProjectile(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args);
    void onModdingNewMissile(Rml::DataModelHandle handle,
                             Rml::Event& event,
                             const Rml::VariantList& args);
    void onModdingNewAsteroid(Rml::DataModelHandle handle,
                              Rml::Event& event,
                              const Rml::VariantList& args);
    void onAddCompositionEntry(Rml::DataModelHandle handle,
                               Rml::Event& event,
                               const Rml::VariantList& args);
    void onClearComposition(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args);
    void onRemoveCompositionEntry(Rml::DataModelHandle handle,
                                  Rml::Event& event,
                                  const Rml::VariantList& args);
    void onAddChildEntry(Rml::DataModelHandle handle,
                         Rml::Event& event,
                         const Rml::VariantList& args);
    void onClearChildren(Rml::DataModelHandle handle,
                         Rml::Event& event,
                         const Rml::VariantList& args);
    void onRemoveChildEntry(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args);
    void onModdingFileSave(Rml::DataModelHandle handle,
                           Rml::Event& event,
                           const Rml::VariantList& args);
    void onModdingFileLoad(Rml::DataModelHandle handle,
                           Rml::Event& event,
                           const Rml::VariantList& args);
    void onAddTexture(Rml::DataModelHandle handle,
                      Rml::Event& event,
                      const Rml::VariantList& args);
    void onClearTextures(Rml::DataModelHandle handle,
                         Rml::Event& event,
                         const Rml::VariantList& args);
    void onRemoveTexture(Rml::DataModelHandle handle,
                         Rml::Event& event,
                         const Rml::VariantList& args);
    void onAddBaseTexture(Rml::DataModelHandle handle,
                          Rml::Event& event,
                          const Rml::VariantList& args);
    void onClearBaseTextures(Rml::DataModelHandle handle,
                             Rml::Event& event,
                             const Rml::VariantList& args);
    void onRemoveBaseTexture(Rml::DataModelHandle handle,
                             Rml::Event& event,
                             const Rml::VariantList& args);
    void onAddSlot(Rml::DataModelHandle handle,
                   Rml::Event& event,
                   const Rml::VariantList& args);
    void onClearSlots(Rml::DataModelHandle handle,
                      Rml::Event& event,
                      const Rml::VariantList& args);
    void onRemoveSlot(Rml::DataModelHandle handle,
                      Rml::Event& event,
                      const Rml::VariantList& args);
    void onAddColliderVertex(Rml::DataModelHandle handle,
                             Rml::Event& event,
                             const Rml::VariantList& args);
    void onClearColliderVertices(Rml::DataModelHandle handle,
                                 Rml::Event& event,
                                 const Rml::VariantList& args);
    void onRemoveColliderVertex(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args);
    void onAutoGenerateCollider(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args);
    void onAddConnector(Rml::DataModelHandle handle,
                        Rml::Event& event,
                        const Rml::VariantList& args);
    void onClearConnectors(Rml::DataModelHandle handle,
                           Rml::Event& event,
                           const Rml::VariantList& args);
    void onRemoveConnector(Rml::DataModelHandle handle,
                           Rml::Event& event,
                           const Rml::VariantList& args);
    void onAddTurretExit(Rml::DataModelHandle handle,
                         Rml::Event& event,
                         const Rml::VariantList& args);
    void onClearTurretExits(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args);
    void onRemoveTurretExit(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args);
    void onTextureNameFocus(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args);
    void onGlobalNewTexturePickerFocus(Rml::DataModelHandle handle,
                                       Rml::Event& event,
                                       const Rml::VariantList& args);
    /** Hides per-row name suggestions (focus moved off the name field). */
    void onTextureRowNonNameFocus(Rml::DataModelHandle handle,
                                  Rml::Event& event,
                                  const Rml::VariantList& args);
    void onPickTextureName(Rml::DataModelHandle handle,
                           Rml::Event& event,
                           const Rml::VariantList& args);
    void onPickNewTextureNameFromPicker(Rml::DataModelHandle handle,
                                        Rml::Event& event,
                                        const Rml::VariantList& args);
    void onBaseTextureNameFocus(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args);
    void onGlobalNewBaseTexturePickerFocus(Rml::DataModelHandle handle,
                                           Rml::Event& event,
                                           const Rml::VariantList& args);
    void onBaseTextureRowNonNameFocus(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args);
    void onPickBaseTextureName(Rml::DataModelHandle handle,
                               Rml::Event& event,
                               const Rml::VariantList& args);
    void onPickNewBaseTextureNameFromPicker(Rml::DataModelHandle handle,
                                            Rml::Event& event,
                                            const Rml::VariantList& args);
    void onModdingSelectListRow(Rml::DataModelHandle handle,
                                Rml::Event& event,
                                const Rml::VariantList& args);
    void syncModeToRml();
    void syncListSelectionToRml();
    void fixSelectionAfterErase(SelectableObjectType listKind, int erasedIndex);
    bool canEditObjectType(SelectableObjectType type) const;
    void copySelectedToClipboard();
    bool pasteFromClipboard();
    bool deleteSelectedObject();

    void drawRoofSlot(gfx::RenderEngine& renderer,
                      const SlotInfo& slot,
                      bool selected);
    void drawThrusterMainSlot(gfx::RenderEngine& renderer,
                              const SlotInfo& slot,
                              bool selected);
    void drawThrusterManeuverSlot(gfx::RenderEngine& renderer,
                                 const SlotInfo& slot,
                                 bool selected);
    void drawBaySlot(gfx::RenderEngine& renderer,
                     const SlotInfo& slot,
                     bool selected);
    void drawColliders(gfx::RenderEngine& renderer);
    void drawSlots(gfx::RenderEngine& renderer);
    void drawTextures(gfx::RenderEngine& renderer, int16_t zParent = 0);
    void drawConnectors(gfx::RenderEngine& renderer);
    void drawTurretExits(gfx::RenderEngine& renderer);
    void syncTurretNumBarrelsFromExits();

    bool saveHullDataToPath(const string& path);
    bool loadHullDataFromPath(const string& path);
    bool saveStationPartDataToPath(const string& path);
    bool loadStationPartDataFromPath(const string& path);
    bool saveModuleDataToPath(const string& path);
    bool loadModuleDataFromPath(const string& path);
    bool saveProjectileDataToPath(const string& path);
    bool loadProjectileDataFromPath(const string& path);
    bool saveMissileDataToPath(const string& path);
    bool loadMissileDataFromPath(const string& path);
    bool saveAsteroidDataToPath(const string& path);
    bool loadAsteroidDataFromPath(const string& path);
    /** Drops any station-connector rows and appends one per connector (StationPart mode). */
    void syncStationPartConnectorTextures();
    void parseEditorNumericFields();
    void updateHullDerivedFromCollider();
    void updateAsteroidDerivedFromCollider();
    void refreshPerRowTextureNameSuggestions();
    void applyTextureNameToRow(int rowIndex, const string& pickedName);
    void refreshNewTexturePickerSuggestions();
    void syncTextureSizesFromNames(gfx::RenderEngine& renderer);
    void resetNewTexturePickerState();
    TextureInfo makeNewTextureEntry();
    ModdingToolsMode determineAssetType(const string& path);
    void generateColliderFromVisibleTextures(gfx::RenderEngine& renderer);

    Rml::DataModelHandle rmlModel_;
    gfx::RenderEngine* drawRenderer_ = nullptr;
    string openFilepath;
    ModdingToolsMode activeMode = ModdingToolsMode::None;
    /** magic_enum::enum_name(activeMode); bound to Rml as "mode" */
    string mode;
    GeneralInfo genInfo;
    StationPartInfo stationPartInfo;
    ProjectileInfo projectileInfo;
    MissileInfo missileInfo;
    AsteroidInfo asteroidInfo;
    ModuleInfo moduleInfo;
    vector<CompositionEntryInfo> compositionEntries;
    vector<ChildEntryInfo> childrenEntries;
    float hpVal = 0.0f;
    vector<TextureInfo> textures;
    vector<TextureInfo> baseTextures;
    vector<string> renderTextureNames;
    /** Add-texture row: filter field and suggestion list (Hull / StationPart). */
    string newTexturePickerName;
    vector<string> filteredNewTexturePickerNames;
    string newBaseTexturePickerName;
    vector<string> filteredNewBaseTexturePickerNames;
    /** Last name|tileCnt sync key we applied auto pixel-size scaling for. */
    vector<string> textureSizeAppliedForName;
    vector<string> baseTextureSizeAppliedForName;
    vector<SlotInfo> slots;
    vector<ColliderVertex> collider;
    vector<ConnectorInfo> connectors;
    vector<TurretExitInfo> turretExits;
    /** Physics restitution for hull collider; YAML key `restitution` under `collider:<hullKey>`. */
    bool extendTextures = true;
    bool extendSlots = true;
    bool extendCollider = true;
    bool extendConnectors = true;
    bool extendComposition = true;
    bool extendChildren = true;
    int activeTextureIndex = -1;
    /** For RML row highlight / expressions (`magic_enum::enum_name`). */
    string selectedListKind = "None";
    int selectedListIndex = -1;
    /** Per-row texture name field focus; controls visibility of that row's name
     * suggestions (-1 = none). Global "Add by name" list is unaffected. */
    int textureRowNameFocusIndex = -1;
    int baseTextureRowNameFocusIndex = -1;

    SelectableObjectType selectedObjectType = SelectableObjectType::None;
    int selectedObjectIndex = -1;
    bool dragSelectedObject = false;
    /** Set when shift+texture align runs so LMB drag does not move selection. */
    bool suppressDragAfterClick = false;

    glm::vec2 lmbDragPressWorld{};
    float lmbDragThresholdCfg = 300.f;
    bool lmbPastDragDeadzone = false;
    bool lmbHadSelectionOnPress = false;
    /** True only after onLeftMouseDown (world press); UI clicks must not run onSingleClick. */
    bool lmbWorldPressTracked = false;

    bool rmbRotateGesture = false;
    glm::vec2 rmbDragPressWorld{};
    glm::vec2 rmbRotatePrevWorld{};
    float rmbDragThresholdCfg = 300.f;
    bool rmbPastDragDeadzone = false;

    struct ModdingClipboard
    {
        bool valid = false;
        SelectableObjectType type = SelectableObjectType::None;
        TextureInfo texture;
        SlotInfo slot;
        ColliderVertex colliderVertex;
        ConnectorInfo connector;
    };
    ModdingClipboard clipboard_;

};

}  // namespace modding

#endif
