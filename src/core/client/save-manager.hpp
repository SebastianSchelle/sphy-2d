#ifndef SAVE_MANAGER_HPP
#define SAVE_MANAGER_HPP

#include "cmd-options.hpp"
#include "config-manager.hpp"
#include "std-inc.hpp"

namespace sphyc
{

struct SaveInfo
{
    string id;
    string name;
    string path;
    tim::Timepoint safetime;
    tim::Duration playtime;
};

/** Predefined world for testing, see WorldSetup for the file format */
struct ScenarioInfo
{
    string id;  // file name without extension
    string name;
    string description;
    string path;
};

class SaveManager
{
  public:
    SaveManager(cfg::ConfigManager& config, sphy::CmdLinOptionsClient& options)
        : config(config), options(options)
    {
    }
    ~SaveManager() {}

    void listSaveInfos(std::vector<SaveInfo>& safes);
    bool getLastSaved(SaveInfo& lastSave);
    /** Sorted by file name */
    vector<ScenarioInfo> listScenarios() const;
    string getScenarioDir() const
    {
        return options.bindir + "/data/test-scenarios";
    }
    /** Folder with the server configuration, used for all scenarios */
    string getScenarioServerDir() const
    {
        return getScenarioDir() + "/server";
    }

  private:
    sphy::CmdLinOptionsClient& options;
    cfg::ConfigManager& config;
};

}  // namespace sphyc

#endif