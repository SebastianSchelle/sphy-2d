#include "lib-recipes.hpp"
#include <algorithm>
#include <daScript/daScript.h>
#include <daScript/daScriptModule.h>
#include <daScript/misc/free_list.h>
#include <filesystem>
#include <map>
#include <mod-manager.hpp>
#include <sphy-bindings.hpp>
#include <yaml-cpp/yaml.h>

namespace mod
{

namespace
{

thread_local bool gDasThreadRuntimeReady = false;
std::once_flag gDasGlobalRuntimeInitOnce;

class DasLogWriter : public das::TextWriter
{
  public:
    void output() override
    {
        const uint64_t newPos = tellp();
        if (newPos == pos)
        {
            return;
        }

        std::string msg(data() + pos, size_t(newPos - pos));
        pos = newPos;

        if (msg.empty())
        {
            return;
        }

        if (msg.find("error") != std::string::npos
            || msg.find("internal error") != std::string::npos
            || msg.find("assertion failed") != std::string::npos)
        {
            LG_E("{}", msg);
        }
        else if (msg.find("warning") != std::string::npos)
        {
            LG_W("{}", msg);
        }
        else
        {
            LG_D("{}", msg);
        }

        clear();
        pos = 0;
    }

  private:
    uint64_t pos = 0;
};

class DasLoggingContext : public das::Context
{
  public:
    explicit DasLoggingContext(uint32_t stackSize) : das::Context(stackSize) {}

    void
    to_out(const das::LineInfo* at, int level, const char* message) override
    {
        (void)at;
        const std::string msg = message ? std::string(message) : std::string();
        if (msg.empty())
        {
            return;
        }

        if (level >= das::LogLevel::error)
        {
            LG_E("{}", msg);
        }
        else if (level >= das::LogLevel::warning)
        {
            LG_W("{}", msg);
        }
        else if (level >= das::LogLevel::info)
        {
            LG_I("{}", msg);
        }
        else
        {
            LG_D("{}", msg);
        }
    }
};

void ensureDasRuntimeForCurrentThread(const string& daslibpath)
{
    if (gDasThreadRuntimeReady)
    {
        return;
    }

    // Thread-local daScript TLS bootstrap for the current worker thread.
    das::daScriptEnvironment::ensure();

    // Global module setup must happen exactly once process-wide.
    std::call_once(gDasGlobalRuntimeInitOnce,
                   [daslibpath]()
                   {
                       // "daslib" = deploy/daslib; stdlib is
                       // getDasRoot()+"/daslib/" (…/daslib/daslib/)
                       das::setDasRoot(daslibpath);
                       // Same set as the daslang console (incl. UriParser,
                       // JobQue, …).
                       das::register_builtin_modules();
                       // Register custom modules after builtins.
                       mod::touchSphyBindingsModule();
                       das::Module::Initialize();
                       LG_D("daScript runtime initialized globally");
                   });

    gDasThreadRuntimeReady = true;
}

}  // namespace

#ifdef SERVER
ModManager::ModManager(cfg::ConfigManager& config,
                       const sphy::CmdLinOptionsServer& options)
    : config(config), options(options)
{
}
#else
ModManager::ModManager(cfg::ConfigManager& config,
                       const sphy::CmdLinOptionsClient& options)
    : config(config), options(options)
{
}
#endif

ModManager::~ModManager() {}

bool ModManager::parseModList(const std::string& modList,
                              std::vector<std::string>& modListVec)
{
    if (!std::filesystem::exists(modList))
    {
        LG_E("Mod list file not found: {}", modList);
        return false;
    }
    LG_I("Parsing mod list from {}", modList);
    modListVec.clear();
    std::ifstream file(modList);
    std::string line;
    while (std::getline(file, line))
    {
        auto i = std::remove(line.begin(), line.end(), ' ');
        if (line.empty())
        {
            continue;
        }
        LG_I("Found mod in list: {}", line);
        modListVec.push_back(line);
    }
    file.close();
    return true;
}

bool ModManager::checkDependencies(std::vector<std::string>& modList,
                                   const std::string& modDir)
{
    processedDependencies.clear();
    std::vector<std::string> modListCpy = modList;
    while (!modListCpy.empty())
    {
        const std::string nextMod = modListCpy.front();
        if (!checkDependency(nextMod, modListCpy, modDir))
        {
            return false;
        }
    }
    return true;
}

bool ModManager::checkDependency(const std::string& modId,
                                 std::vector<std::string>& modList,
                                 const std::string& modDir)
{
    ModInfo modInfo;
    modInfo.id = modId;

    modInfo.modDir = modDir + "/" + modId;
    modInfo.manifestPath = modInfo.modDir + "/manifest.yaml";
    if (std::filesystem::exists(modInfo.manifestPath))
    {
        LG_D("Mod manifest found: {}", modInfo.manifestPath);
        modInfo.modFound = true;
        YAML::Node manifest;
        try
        {
            manifest = YAML::LoadFile(modInfo.manifestPath);
            if (manifest["deps"])
            {
                modInfo.dependencies =
                    manifest["deps"].as<std::vector<std::string>>();
            }
            if (manifest["desc"])
            {
                modInfo.description = manifest["desc"].as<std::string>();
            }
            if (manifest["name"])
            {
                modInfo.name = manifest["name"].as<std::string>();
            }
        }
        catch (const YAML::Exception& e)
        {
            LG_E("Failed to load mod manifest: {}", e.what());
            return false;
        }
        for (const auto& dependency : modInfo.dependencies)
        {
            LG_D("Found dependency: {}", dependency);
            if (checkIfDependencyProcessed(dependency))
            {
                LG_D("Dependency already processed");
            }
            else
            {
                checkDependency(dependency, modList, modDir);
            }
        }
    }
    else
    {
        LG_E("Mod manifest not found: {}", modInfo.manifestPath);
        return false;
    }
    modList.erase(std::remove(modList.begin(), modList.end(), modId),
                  modList.end());
    processedDependencies.push_back(modInfo);
    return true;
}

bool ModManager::loadMods(PtrHandles& ptrHandles)
{
    for (const auto& mod : processedDependencies)
    {
        if (!loadMod(ptrHandles, mod))
        {
            LG_E("Failed to load mod: {}", mod.id);
            return false;
        }
    }
    return true;
}

bool ModManager::checkIfDependencyProcessed(const std::string& modId)
{
    for (const auto& mod : processedDependencies)
    {
        if (mod.id == modId)
        {
            return true;
        }
    }
    return false;
}

bool ModManager::loadMod(PtrHandles& ptrHandles, const ModInfo& modInfo)
{
    LG_I("Loading mod: {}", modInfo.id);
    Mod mod(modInfo.id, modInfo.name, modInfo.description);
    ModHandle modHandle = modLib.addItem(modInfo.id, mod);
    modHandles.push_back(modHandle);
    ptrHandles.currentMod = modLib.getItem(modHandle);

    try
    {
        YAML::Node manifest = YAML::LoadFile(modInfo.manifestPath);

        if (!loadTextures(ptrHandles, modInfo))
        {
            return false;
        }
        if (!loadAnimations(ptrHandles, modInfo))
        {
            return false;
        }
        if (!loadSfx(modInfo))
        {
            return false;
        }
#ifdef CLIENT
        findMusic(modInfo);
        if (!loadFonts(ptrHandles, modInfo))
        {
            return false;
        }
        if (!loadLocalisationTables(ptrHandles, modInfo))
        {
            return false;
        }
        if (!loadModOptions(ptrHandles, const_cast<ModInfo&>(modInfo)))
        {
            return false;
        }
        // Handle shaders if present and is a map
        if (manifest["shaders"])
        {
            if (!manifest["shaders"].IsMap())
            {
                LG_E(
                    "Failed to load mod manifest: invalid node; 'shaders' "
                    "should be a map");
                return false;
            }
            if (!loadShaders(ptrHandles, modInfo, manifest["shaders"]))
            {
                return false;
            }
        }

        // Handle ui docs if present and is a map
        if (manifest["ui-docs"])
        {
            if (!manifest["ui-docs"].IsMap())
            {
                LG_E(
                    "Failed to load mod manifest: invalid node; 'ui-docs' "
                    "should be a map");
                return false;
            }
            if (!loadUiDocs(ptrHandles, modInfo, manifest["ui-docs"]))
            {
                return false;
            }
        }
#endif
        if (!loadGameLibs(ptrHandles, modInfo))
        {
            return false;
        }

        if (manifest["scripts"])
        {
            if (!manifest["scripts"].IsMap())
            {
                LG_E(
                    "Failed to load mod manifest: invalid node; 'scripts' "
                    "should be a map");
                return false;
            }
            if (!loadScripts(ptrHandles, modInfo, manifest["scripts"]))
            {
                return false;
            }
        }
    }
    catch (const YAML::Exception& e)
    {
        LG_E("Failed to load mod manifest: {}", e.what());
        return false;
    }

    LG_I("Mod loaded: {}", modInfo.id);
    return true;
}

bool ModManager::loadScripts(PtrHandles& ptrHandles,
                             const ModInfo& modInfo,
                             YAML::Node scripts)
{
    // Defensive: uiDocs node must be a map
    if (!scripts.IsMap())
    {
        LG_E("Failed to load scripts: invalid node; expected a map");
        return false;
    }
    // With DAS_FREE_LIST enabled, each worker thread that compiles scripts
    // should hold a cache guard for the duration of that compilation scope.
    das::ReuseCacheGuard reuseCacheGuard;
    ensureDasRuntimeForCurrentThread(options.bindir + "/daslib");
    for (YAML::const_iterator it = scripts.begin(); it != scripts.end(); ++it)
    {
        if (it->first.IsScalar() && it->second.IsScalar())
        {
            try
            {
                const std::string scriptName = it->first.as<std::string>();
                const std::string scriptPath =
                    modInfo.modDir + "/scripts/" + it->second.as<std::string>();
                if (!ptrHandles.currentMod->loadScript(scriptName, scriptPath))
                {
                    LG_E("Failed to load script: {}", scriptPath);
                    return false;
                }
            }
            catch (const YAML::Exception& e)
            {
                LG_E("Failed to parse script node: {}", e.what());
                return false;
            }
            catch (const std::exception& e)
            {
                LG_E("Failed to load script '{}': {}",
                     it->first.as<std::string>(),
                     e.what());
                return false;
            }
        }
        else
        {
            LG_E(
                "Failed to load script: invalid node; script entry should be a "
                "map with a scalar key");
            return false;
        }
    }
    return true;
}

bool ModManager::runInitScript(PtrHandles& ptrHandles, const ModInfo& modInfo)
{
    (void)ptrHandles;
    (void)modInfo;
    // Lua init scripts are no longer part of PtrHandles/runtime. Keep this as
    // a successful no-op for compatibility until legacy script support returns.
    return true;
}


bool ModManager::loadGameLibs(PtrHandles& ptrHandles, const ModInfo& modInfo)
{
    std::string assetsPath = modInfo.modDir + "/assets/game-objects";
    if (!std::filesystem::exists(assetsPath))
    {
        return true;
    }
    std::vector<std::string> yamlPaths;
    for (const auto& fileEntry :
         std::filesystem::recursive_directory_iterator(assetsPath))
    {
        if (fileEntry.is_regular_file()
            && fileEntry.path().extension() == ".yaml")
        {
            yamlPaths.push_back(fileEntry.path().string());
        }
    }
    std::sort(yamlPaths.begin(), yamlPaths.end());
    for (GameLibLoadPhase phase : {GameLibLoadPhase::Dependencies,
                                   GameLibLoadPhase::Ammunition,
                                   GameLibLoadPhase::GameObjects,
                                   GameLibLoadPhase::Recipes})
    {
        for (const std::string& gameObjectPath : yamlPaths)
        {
            if (!loadGameLib(ptrHandles, gameObjectPath, phase))
            {
                return false;
            }
        }
        if (phase == GameLibLoadPhase::GameObjects)
        {
            loadAsteroidChildren();
        }
    }
    return true;
}

void ModManager::loadAsteroidChildren()
{
    for (const auto& [key, node] : parentAsteroids)
    {
        if (auto* asteroid = asteroidLib.getItem(asteroidLib.getHandle(key)))
        {
            gobj::Asteroid::loadChildrenFromYaml(*asteroid, node, asteroidLib);
        }
    }
    parentAsteroids.clear();
}

bool ModManager::loadGameLib(PtrHandles& ptrHandles,
                             const std::string& path,
                             GameLibLoadPhase phase)
{
    (void)ptrHandles;
    YAML::Node libs = YAML::LoadFile(path);
    if (!libs.IsMap())
    {
        LG_E("Failed to load game library: root must be a map; path: {}", path);
        return true;
    }

    const auto foreachObjectDef = [](const YAML::Node& section, auto onItem)
    {
        if (!section || !section.IsMap())
        {
            return;
        }
        for (const auto& entry : section)
        {
            if (entry.first.IsScalar() && entry.second.IsMap())
            {
                onItem(entry.first.as<std::string>(), entry.second);
            }
        }
    };

    if (phase == GameLibLoadPhase::Dependencies)
    {
        foreachObjectDef(libs["races"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Race race = gobj::Race::fromYaml(node);
                             string key = race.name != "" ? race.name : objName;
                             raceLib.addItem(key, race);
                             LG_I("Added race: {}", key);
                         });
        foreachObjectDef(libs["textures"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Textures textures =
                                 gobj::Textures::fromYaml(node, resourceMap);
                             texturesLib.addItem(objName, textures);
                             LG_I("Added textures: {}", objName);
                         });
        foreachObjectDef(libs["map-icon"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::MapIcon mapIcon =
                                 gobj::MapIcon::fromYaml(node, resourceMap);
                             mapIconLib.addItem(objName, mapIcon);
                             LG_I("Added map icon: {}", objName);
                         });
        foreachObjectDef(libs["collider"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Collider collider =
                                 gobj::Collider::fromYaml(node, resourceMap);
                             colliderLib.addItem(objName, collider);
                             LG_I("Added collider: {}", objName);
                         });
        foreachObjectDef(libs["items"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Item item =
                                 gobj::Item::fromYaml(node, resourceMap);
                             string key = item.name != "" ? item.name : objName;
                             itemLib.addItem(key, item);
                             LG_I("Added item: {}", key);
                         });
    }
    else if (phase == GameLibLoadPhase::Ammunition)
    {
        foreachObjectDef(libs["projectiles"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Projectile projectile =
                                 gobj::Projectile::fromYaml(
                                     node, texturesLib, sfxLib);
                             string key = projectile.name != ""
                                              ? projectile.name
                                              : objName;
                             projectileLib.addItem(key, projectile);
                             LG_I("Added projectile: {}", key);
                         });
        foreachObjectDef(libs["missiles"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Missile missile =
                                 gobj::Missile::fromYaml(node, texturesLib);
                             string key =
                                 missile.name != "" ? missile.name : objName;
                             missileLib.addItem(key, missile);
                             LG_I("Added missile: {}", key);
                         });
        foreachObjectDef(libs["beams"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Beam beam =
                                 gobj::Beam::fromYaml(node, sfxLib);
                             string key = beam.name != "" ? beam.name : objName;
                             beamLib.addItem(key, beam);
                             LG_I("Added beam: {}", key);
                         });
    }
    else if (phase == GameLibLoadPhase::GameObjects)
    {
        foreachObjectDef(libs["module"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Module module =
                                 gobj::Module::fromYaml(node,
                                                        texturesLib,
                                                        projectileLib,
                                                        missileLib,
                                                        beamLib,
                                                        sfxLib,
                                                        raceLib);
                             string key =
                                 module.name != "" ? module.name : objName;
                             moduleLib.addItem(key, module);
                             LG_I("Added module: {}", key);
                         });
        foreachObjectDef(libs["drones"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Drone drone = gobj::Drone::fromYaml(
                                 node, texturesLib, beamLib);
                             string key =
                                 drone.name != "" ? drone.name : objName;
                             droneLib.addItem(key, drone);
                             LG_I("Added drone: {}", key);
                         });
        foreachObjectDef(
            libs["drone-skins"],
            [&](const std::string& raceName, const YAML::Node& node)
            {
                auto* race = raceLib.getItem(raceLib.getHandle(raceName));
                if (!race)
                {
                    LG_E("Drone skins: race {} not found", raceName);
                    return;
                }
                race->readDroneSkins(node, texturesLib);
            });
        foreachObjectDef(libs["hull"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::Hull hull = gobj::Hull::fromYaml(
                                 node, texturesLib, colliderLib, raceLib);
                             string key = hull.name != "" ? hull.name : objName;
                             hullLib.addItem(key, hull);
                             LG_I("Added hull blueprint: {}", key);
                         });
        foreachObjectDef(libs["station-part"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             const gobj::StationPart stationPart =
                                 gobj::StationPart::fromYaml(
                                     node, texturesLib, colliderLib, raceLib);
                             string key = stationPart.name != ""
                                              ? stationPart.name
                                              : objName;
                             stationPartLib.addItem(key, stationPart);
                             LG_I("Added station part: {}", key);
                         });
        foreachObjectDef(libs["asteroids"],
                         [&](const std::string& objName, const YAML::Node& node)
                         {
                             gobj::Asteroid asteroid = gobj::Asteroid::fromYaml(
                                 node, itemLib, texturesLib, colliderLib);
                             string key =
                                 asteroid.name != "" ? asteroid.name : objName;
                             asteroidLib.addItem(key, asteroid);
                             parentAsteroids.emplace_back(key, node);
                             LG_I("Added asteroid: {}", key);
                         });
    }
    else
    {
        foreachObjectDef(
            libs["ship-recipes"],
            [&](const std::string& objName, const YAML::Node& node)
            {
                const gobj::ShipRecipe shipRecipe = gobj::ShipRecipe::fromYaml(
                    node, hullLib, moduleLib, raceLib, droneLib);
                string key = shipRecipe.name != "" ? shipRecipe.name : objName;
                shipRecipeLib.addItem(key, shipRecipe);
                LG_I("Added ship recipe: {}", key);
            });
    }
    return true;
}


Mod::Mod(const std::string& id,
         const std::string& name,
         const std::string& description)
    : id(id), name(name), description(description)
{
}
Mod::~Mod() {}

bool Mod::loadScript(const string& name, const string& path)
{
    ModScript script(path);
    if (!script.load())
    {
        LG_E("Failed to load daScript file: {}", path);
        return false;
    }
    modScripts.addItem(name, script);
    return true;
}

const std::string& Mod::getId() const
{
    return id;
}

const std::string& Mod::getName() const
{
    return name;
}

const std::string& Mod::getDescription() const
{
    return description;
}

ModScript::ModScript(const string& path) : path(path) {}

ModScript::~ModScript() {}

bool ModScript::load()
{
    if (!std::filesystem::exists(path))
    {
        LG_E("Script file not found: {}", path);
        return false;
    }

    DasLogWriter tout;
    das::ModuleGroup dummyLibGroup;
    auto fAccess = das::make_smart<das::FsFileAccess>();
    program = das::compileDaScript(path, fAccess, tout, dummyLibGroup);

    if (!program)
    {
        LG_E("compileDaScript returned null program for '{}'", path);
        return false;
    }

    if (program->failed())
    {
        LG_E("daScript compilation failed: {}", path);
        for (auto& err : program->errors)
        {
            LG_E("{}",
                 reportError(err.at, err.what, err.extra, err.fixme, err.cerr));
        }
        return false;
    }

    context =
        das::ContextPtr(new DasLoggingContext(program->getContextStackSize()));
    if (!program->simulate(*context, tout))
    {
        LG_E("daScript simulation failed: {}", path);
        for (auto& err : program->errors)
        {
            LG_E("{}",
                 das::reportError(
                     err.at, err.what, err.extra, err.fixme, err.cerr));
        }
        return false;
    }

    return findEntryFunctions();
}

bool ModScript::findEntryFunctions()
{
    auto* fnAtLoad = context->findFunction("atLoad");
    if (!fnAtLoad)
    {
        LG_D("No atLoad() in '{}'", path);
        return true;
    }

    context->evalWithCatch(fnAtLoad, nullptr);
    if (auto ex = context->getException())
    {
        LG_E("Exception in atLoad() for '{}': {}", path, ex);
        return false;
    }

    LG_D("Executed atLoad() for '{}'", path);
    return true;
}

bool ModManager::loadTextures(PtrHandles& ptrHandles, const ModInfo& modInfo)
{
    const std::string texturesDir = modInfo.modDir + "/assets/textures";
    if (!std::filesystem::exists(texturesDir))
    {
        LG_I("Textures directory not found: {}", texturesDir);
        return true;
    }
    for (const auto& dirEntry :
         std::filesystem::directory_iterator(texturesDir))
    {
        if (dirEntry.is_directory())
        {
            const std::string texType = dirEntry.path().filename().string();
            const std::string path = dirEntry.path().string();
            for (const auto& fileEntry :
                 std::filesystem::directory_iterator(path))
            {
                if (fileEntry.is_regular_file()
                    && fileEntry.path().extension() == ".png")
                {
                    const std::string texName =
                        fileEntry.path().stem().string();
                    const std::string texPath = fileEntry.path().string();
                    if (texType == "factions")
                    {
                        // The order of the files is not defined
                        factionLogos.insert(
                            std::ranges::lower_bound(factionLogos, texName),
                            texName);
                    }
#ifdef CLIENT
                    gfx::TextureHandle texHandle = loadTextureClient(
                        ptrHandles, texName, texType, texPath);
                    resourceMap.addTexture(
                        texName,
                        MappedTexture{.texHandle = texHandle, .path = texPath});
#endif
#ifdef SERVER
                    resourceMap.addTexture(texName, MappedTexture());
#endif
                }
            }
        }
    }
    return true;
}

static bool isSoundFile(const std::filesystem::directory_entry& entry)
{
    const std::string ext = entry.path().extension().string();
    return entry.is_regular_file()
           && (ext == ".wav" || ext == ".ogg" || ext == ".flac"
               || ext == ".mp3");
}

#ifdef CLIENT
void ModManager::findMusic(const ModInfo& modInfo)
{
    const std::string musicDir = modInfo.modDir + "/assets/music";
    if (!std::filesystem::exists(musicDir))
    {
        return;
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(musicDir))
    {
        if (isSoundFile(entry))
        {
            musicFiles.push_back(entry.path().string());
        }
    }
}
#endif

bool ModManager::loadSfx(const ModInfo& modInfo)
{
    const std::string sfxDir = modInfo.modDir + "/assets/sfx";
    if (!std::filesystem::exists(sfxDir))
    {
        LG_I("Sfx directory not found: {}", sfxDir);
        return true;
    }
    // Takes of all sounds. Sorted, as the handles are sent from the server to
    // the client.
    std::map<std::string, std::vector<std::filesystem::path>> files;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(sfxDir))
    {
        if (!isSoundFile(entry))
        {
            continue;
        }
        std::string name = entry.path().stem().string();
        const size_t dot = name.find_last_of('.');
        if (dot != std::string::npos && dot > 0 && dot + 1 < name.size()
            && name.find_first_not_of("0123456789", dot + 1)
                   == std::string::npos)
        {
            name.resize(dot);
        }
        files[name].push_back(entry.path());
    }
    for (auto& [name, takes] : files)
    {
        gobj::Sfx sfx;
#ifdef CLIENT
        std::sort(takes.begin(), takes.end());
        for (const auto& file : takes)
        {
            // A broken sound is no reason to stop, it stays silent
            auto sound = audio::loadSound(name, file.string());
            if (!sound)
            {
                LG_E("Failed to load sound: {}", file.string());
                continue;
            }
            LG_I("Loaded sound: {} ({} channels, {:.2f} s)",
                 file.filename().string(),
                 sound->channels,
                 (float)sound->frames() / audio::kSampleRate);
            sfx.takes.push_back(std::move(sound));
        }
#endif
        sfxLib.addItem(name, sfx);
    }
    return true;
}

bool ModManager::loadAnimations(PtrHandles& ptrHandles, const ModInfo& modInfo)
{
    const std::string animationsDir = modInfo.modDir + "/assets/animations";
    if (!std::filesystem::exists(animationsDir))
    {
        LG_I("Animations directory not found: {}", animationsDir);
        return true;
    }
    for (const auto& fileEntry :
         std::filesystem::directory_iterator(animationsDir))
    {
        if (fileEntry.is_regular_file()
            && fileEntry.path().extension() == ".atlas")
        {
            string atlasPath = fileEntry.path().string();
            string skelPath = atlasPath;
            skelPath.replace(skelPath.size() - 6, skelPath.size(), ".skel");
            string name = fileEntry.path().filename().stem().string();
            if (std::filesystem::exists(atlasPath)
                && std::filesystem::exists(skelPath))
            {
#ifdef SERVER
                animationLib.addItem(name, {});
#else
                if (!loadAnimationClient(ptrHandles, name, atlasPath, skelPath))
                {
                    LG_E("Failed to load animation data for {}", atlasPath);
                    return false;
                }
#endif
            }
        }
    }
    return true;
}


ResourceMap::ResourceMap() {}
ResourceMap::~ResourceMap() {}

void ResourceMap::addTexture(const string& texName,
                             const MappedTexture& mappedTexture)
{
    MappedTextureHandle mappedTextureHandle =
        textureId.addItem(texName, mappedTexture);
    LG_I("Added mapped texture: {} with handle: {}-{}",
         texName,
         mappedTextureHandle.getIdx(),
         mappedTextureHandle.getGeneration());
}

MappedTextureHandle ResourceMap::getTextureHandle(const string& texName) const
{
    return textureId.getHandle(texName);
}

const MappedTexture*
ResourceMap::getMappedTexture(const MappedTextureHandle& mappedTextureHandle)
{
    return textureId.getItem(mappedTextureHandle);
}

}  // namespace mod

template class con::ItemLib<mod::Mod>;
