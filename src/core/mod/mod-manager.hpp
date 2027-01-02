#ifndef MOD_MANAGER_HPP
#define MOD_MANAGER_HPP

#include "cmd-options.hpp"
#include "config-manager.hpp"
#include "lib-recipes.hpp"
#ifdef CLIENT
// Forward declarations only: including RmlUi here forces RTTI in
// mod-manager.cpp (RmlUi uses typeid) and breaks -fno-rtti matching with
// libDaScript.
namespace gfx
{
class RenderEngine;
class SpineIntegration;
}
namespace ui
{
class UserInterface;
}
#include <spine-integration.hpp>
#include <texture.hpp>
#endif
#include <asset-factory.hpp>
#include <functional>
#include <item-lib.hpp>
#include <lib-asteroid.hpp>
#include <lib-collider.hpp>
#include <lib-drone.hpp>
#include <lib-hull.hpp>
#include <lib-item.hpp>
#include <lib-modules.hpp>
#include <lib-projectile.hpp>
#include <lib-race.hpp>
#include <lib-recipes.hpp>
#include <lib-sfx.hpp>
#include <lib-station-part.hpp>
#include <lib-textures.hpp>
#include <std-inc.hpp>

#ifdef FMT_THROW
#pragma push_macro("FMT_THROW")
#undef FMT_THROW
#define SPHY_RESTORE_FMT_THROW 1
#endif
#include <daScript/daScript.h>
#ifdef SPHY_RESTORE_FMT_THROW
#pragma pop_macro("FMT_THROW")
#undef SPHY_RESTORE_FMT_THROW
#endif

#include <logging.hpp>

#ifdef SERVER
namespace gfx
{
struct AnimationData
{
};
using AnimationDataHandle = typename con::ItemLib<AnimationData>::Handle;
}  // namespace gfx
#endif

namespace mod
{

#ifdef CLIENT
struct MenuDataMod
{
    std::string id;
    std::string name;
    std::string description;
    bool hasModOptions;
};
#endif

class Mod;

struct PtrHandles
{
#ifdef CLIENT
    gfx::RenderEngine* renderEngine;
    gfx::SpineIntegration* spineIntegration;
    ui::UserInterface* userInterface;
    ui::Localisation* locale;
    /// When set (e.g. mod load worker thread), RmlUi calls must run through
    /// this so they execute on the main thread. Blocks caller until the main
    /// loop runs the task.
    std::function<bool(std::function<bool()>)> runUiBool;
#endif
    mod::Mod* currentMod;
};

struct ModInfo
{
    std::string id;
    std::string name;
    std::string description;
    std::vector<std::string> dependencies;
    std::string manifestPath;
    std::string modDir;
    bool modFound = false;
    bool hasModOptions = false;
};


typedef std::function<void(void)> ModFnLoadMod;
typedef ModFnLoadMod ModFnLoadModClient;
typedef ModFnLoadMod ModFnLoadModServer;
typedef std::function<void(void)> ModFnInitGame;
typedef ModFnInitGame ModFnInitGameClient;
typedef ModFnInitGame ModFnInitGameServer;

class ModScript
{
  public:
    ModScript(const string& path);
    ~ModScript();
    bool load();

  private:
    bool findEntryFunctions();
    string path;
    das::ProgramPtr program;
    das::ContextPtr context;
};

using ModScriptHandle = typename con::ItemLib<ModScript>::Handle;

class Mod
{
  public:
    Mod(const string& id, const string& name, const string& description);
    ~Mod();
    bool loadScript(const string& name, const string& path);
    const string& getId() const;
    const string& getName() const;
    const string& getDescription() const;

  private:
    string id;
    string name;
    string description;
    con::ItemLib<ModScript> modScripts;
};

using ModHandle = typename con::ItemLib<Mod>::Handle;

struct MappedTexture
{
#ifdef CLIENT
    gfx::TextureHandle texHandle;
    string path;  // of the image file, for the UI
#endif
};

using MappedTextureHandle = typename con::ItemLib<MappedTexture>::Handle;

class ResourceMap
{
  public:
    ResourceMap();
    ~ResourceMap();
    void addTexture(const string& texName, const MappedTexture& mappedTexture);
    MappedTextureHandle getTextureHandle(const string& texName) const;
    const MappedTexture*
    getMappedTexture(const MappedTextureHandle& mappedTextureHandle);

  private:
    con::ItemLib<MappedTexture> textureId;
};

class ModManager
{
  public:
#ifdef SERVER
    ModManager(cfg::ConfigManager& config,
               const sphy::CmdLinOptionsServer& options);
#else
    ModManager(cfg::ConfigManager& config,
               const sphy::CmdLinOptionsClient& options);
#endif
    ~ModManager();
    bool parseModList(const std::string& modList,
                      std::vector<std::string>& modListVec);
    bool loadMods(PtrHandles& ptrHandles);
    bool checkDependencies(std::vector<std::string>& modList,
                           const std::string& modDir);
    /** Names of the textures in the folders `textures/factions` of all mods */
    const vector<string>& getFactionLogos() const
    {
        return factionLogos;
    }
    ResourceMap& getResourceMap()
    {
        return resourceMap;
    }
#ifdef CLIENT
    void populateMenuData(vector<MenuDataMod>& mods);
#endif

    con::ItemLib<gobj::Hull>& getHullLib()
    {
        return hullLib;
    }
    con::ItemLib<gobj::ModuleSlot>& getModuleSlotLib()
    {
        return moduleSlotLib;
    }
    con::ItemLib<gobj::Textures>& getTexturesLib()
    {
        return texturesLib;
    }
    con::ItemLib<gobj::MapIcon>& getMapIconLib()
    {
        return mapIconLib;
    }
    con::ItemLib<gobj::Collider>& getColliderLib()
    {
        return colliderLib;
    }
    con::ItemLib<gobj::Module>& getModuleLib()
    {
        return moduleLib;
    }
    con::ItemLib<gobj::StationPart>& getStationPartLib()
    {
        return stationPartLib;
    }
    con::ItemLib<gobj::Projectile>& getProjectileLib()
    {
        return projectileLib;
    }
    con::ItemLib<gobj::Missile>& getMissileLib()
    {
        return missileLib;
    }
    con::ItemLib<gobj::Item>& getItemLib()
    {
        return itemLib;
    }
    con::ItemLib<gobj::Asteroid>& getAsteroidLib()
    {
        return asteroidLib;
    }
    con::ItemLib<gobj::Beam>& getBeamLib()
    {
        return beamLib;
    }
    con::ItemLib<gobj::Drone>& getDroneLib()
    {
        return droneLib;
    }
    con::ItemLib<gobj::Race>& getRaceLib()
    {
        return raceLib;
    }
    con::ItemLib<gobj::ShipRecipe>& getShipRecipeLib()
    {
        return shipRecipeLib;
    }
    con::ItemLib<gfx::AnimationData>& getAnimationLib()
    {
        return animationLib;
    }
#ifdef CLIENT
    /** Files in assets/music of all mods */
    const std::vector<std::string>& getMusicFiles() const
    {
        return musicFiles;
    }
#endif
    con::ItemLib<gobj::Sfx>& getSfxLib()
    {
        return sfxLib;
    }

  private:
    bool checkDependency(const std::string& modId,
                         std::vector<std::string>& modList,
                         const std::string& modDir);
    bool checkIfDependencyProcessed(const std::string& modId);
    bool loadMod(PtrHandles& ptrHandles, const ModInfo& modInfo);
    bool loadTextures(PtrHandles& ptrHandles, const ModInfo& modInfo);
    bool loadAnimations(PtrHandles& ptrHandles, const ModInfo& modInfo);
    bool loadSfx(const ModInfo& modInfo);
#ifdef CLIENT
    /** Only collects the files, see audio::MusicPlayer */
    void findMusic(const ModInfo& modInfo);
#endif
#ifdef CLIENT
    bool loadShaders(PtrHandles& ptrHandles,
                     const ModInfo& modInfo,
                     YAML::Node shaders);
    bool loadFonts(PtrHandles& ptrHandles, const ModInfo& modInfo);
    bool loadLocalisationTables(PtrHandles& ptrHandles, const ModInfo& modInfo);
    gfx::TextureHandle loadTextureClient(PtrHandles& ptrHandles,
                                         const string& texName,
                                         const string& texType,
                                         const string& texPath);
    bool loadAnimationClient(PtrHandles& ptrHandles,
                             const string& name,
                             const string& atlasPath,
                             const string& skelPath);
    bool loadUiDocs(PtrHandles& ptrHandles,
                    const ModInfo& modInfo,
                    YAML::Node uiDocs);
    bool loadModOptions(PtrHandles& ptrHandles, ModInfo& modInfo);
#endif
    bool runInitScript(PtrHandles& ptrHandles, const ModInfo& modInfo);
    bool loadGameLibs(PtrHandles& ptrHandles, const ModInfo& modInfo);
    /** Load one YAML game-objects file. Dependencies pass must run before
     * GameObjects for the same mod. */
    /** Until all files of a mod are loaded, children can be in any of them */
    std::vector<std::pair<std::string, YAML::Node>> parentAsteroids;
    void loadAsteroidChildren();

    enum class GameLibLoadPhase : uint8_t
    {
        Dependencies,
        Ammunition,
        GameObjects,
        Recipes
    };
    bool loadGameLib(PtrHandles& ptrHandles,
                     const std::string& path,
                     GameLibLoadPhase phase);
    bool loadScripts(PtrHandles& ptrHandles,
                     const ModInfo& modInfo,
                     YAML::Node scripts);

    cfg::ConfigManager& config;
    std::vector<ModInfo> processedDependencies;
    con::ItemLib<Mod> modLib;
    std::vector<ModHandle> modHandles;
    ResourceMap resourceMap;
    vector<string> factionLogos;  // sorted
#ifdef SERVER
    const sphy::CmdLinOptionsServer& options;
#else
    const sphy::CmdLinOptionsClient& options;
#endif

    con::ItemLib<gobj::Race> raceLib;
    con::ItemLib<gobj::Hull> hullLib;
    con::ItemLib<gobj::ModuleSlot> moduleSlotLib;
    con::ItemLib<gobj::Textures> texturesLib;
    con::ItemLib<gobj::MapIcon> mapIconLib;
    con::ItemLib<gobj::Collider> colliderLib;
    con::ItemLib<gobj::Module> moduleLib;
    con::ItemLib<gobj::StationPart> stationPartLib;
    con::ItemLib<gobj::Projectile> projectileLib;
    con::ItemLib<gobj::Missile> missileLib;
    con::ItemLib<gobj::Item> itemLib;
    con::ItemLib<gobj::Asteroid> asteroidLib;
    con::ItemLib<gobj::Beam> beamLib;
    con::ItemLib<gobj::Drone> droneLib;
    con::ItemLib<gobj::ShipRecipe> shipRecipeLib;
    con::ItemLib<gfx::AnimationData> animationLib;
    con::ItemLib<gobj::Sfx> sfxLib;
#ifdef CLIENT
    std::vector<std::string> musicFiles;
#endif
};

}  // namespace mod

#endif