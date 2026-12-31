#include <exception>
#include <save-manager.hpp>

namespace sphyc
{

void SaveManager::listSaveInfos(std::vector<SaveInfo>& saves)
{
    try
    {
        for (const auto& fileEntry :
             std::filesystem::directory_iterator(options.localSaveDir))
        {
            if (fileEntry.is_directory())
            {
                string infoPath = fileEntry.path().string() + "/info.yaml";
                try
                {
                    YAML::Node info = YAML::LoadFile(infoPath);
                    try
                    {
                        string name = info["name"].as<string>();
                        saves.push_back(
                            SaveInfo{.id = name,
                                     .name = name,
                                     .path = fileEntry.path().string()});
                    }
                    catch (YAML::Exception e)
                    {
                        LG_E("Failed to parse save info for {}", infoPath);
                    }
                }
                catch (std::exception e)
                {
                    LG_E("Failed to open save info {}", infoPath);
                }
            }
        }
    }
    catch (std::exception e)
    {
        LG_E("Failed to iterate over save game folder {}",
             options.localSaveDir);
    }
}

vector<ScenarioInfo> SaveManager::listScenarios() const
{
    vector<ScenarioInfo> scenarios;
    std::error_code ec;
    for (const auto& entry :
         std::filesystem::directory_iterator(getScenarioDir(), ec))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".yaml")
        {
            continue;
        }
        const string path = entry.path().string();
        try
        {
            const YAML::Node node = YAML::LoadFile(path);
            const string id = entry.path().stem().string();
            scenarios.push_back(
                {.id = id,
                 .name = node["name"].as<string>(id),
                 .description = node["description"].as<string>(""),
                 .path = path});
        }
        catch (const YAML::Exception& e)
        {
            LG_E("Failed to load test scenario {}: {}", path, e.what());
        }
    }
    if (ec)
    {
        LG_E("Failed to read test scenarios from {}: {}",
             getScenarioDir(),
             ec.message());
    }
    std::sort(scenarios.begin(),
              scenarios.end(),
              [](const ScenarioInfo& a, const ScenarioInfo& b)
              { return a.id < b.id; });
    return scenarios;
}

bool SaveManager::getLastSaved(SaveInfo& lastSave)
{
    vector<SaveInfo> saves;
    listSaveInfos(saves);
    if (!saves.size())
    {
        return false;
    }
    lastSave = saves.back();
    return true;
}

}  // namespace sphyc
