#include "config-node.hpp"

namespace cfg
{

bool yamlNodeIsString(YAML::Node& node)
{
    if (!node.IsScalar())
        return false;
    try
    {
        const string& value = node.as<string>();
        return true;
    }
    catch (std::exception& e)
    {
        return false;
    }
}

bool yamlNodeIsFloat(YAML::Node& node)
{
    if (!node.IsScalar())
        return false;
    try
    {
        const float& value = node.as<float>();
        return true;
    }
    catch (std::exception& e)
    {
        return false;
    }
}

ConfigNode::ConfigNode(const string& name) : name(name) {}

ConfigNode::~ConfigNode() {}

void ConfigNode::iterateThroughChildren(
    std::vector<string>& path,
    std::function<void(const ConfigNode& node)> callback) const
{
}

ConfigBranch::ConfigBranch(const string& file,
                           const string& name,
                           YAML::Node& node)
    : ConfigNode(name)
{
    if (!node.IsMap())
    {
        throw InvalidConfigItem(file, name);
    }
    LG_D("Create config branch {}", name.c_str());
    addDefs(node, file);
}

ConfigBranch::~ConfigBranch()
{
    for (auto& child : children)
    {
        delete child.second;
    }
}

nodeVal_t ConfigBranch::get(std::vector<string>& path,
                            const nodeVal_t& def) const
{
    if (!path.empty())
    {
        const auto& child = children.find(path.back());
        if (child != children.end())
        {
            path.pop_back();
            return child->second->get(path, def);
        }
    }
    return def;
}

const ConfigNode* ConfigBranch::getBranch(std::vector<string>& path) const
{
    if (!path.empty())
    {
        const auto& child = children.find(path.back());
        if (child != children.end())
        {
            path.pop_back();
            return child->second;
        }
    }
    return nullptr;
}

void ConfigBranch::set(std::vector<string>& path, nodeVal_t value)
{
    if (!path.empty())
    {
        const auto& child = children.find(path.back());
        if (child != children.end())
        {
            path.pop_back();
            child->second->set(path, value);
            return;
        }
    }
    LG_E("Config branch {} not found", name.c_str());
}

void ConfigBranch::iterateThroughChildren(
    std::vector<string>& path,
    std::function<void(const ConfigNode& node)> callback) const
{
    if (!path.empty())
    {
        const auto& child = children.find(path.back());
        if (child != children.end())
        {
            path.pop_back();
            child->second->iterateThroughChildren(path, callback);
        }
    }
    else
    {
        for (const auto& child : children)
        {
            callback(*child.second);
        }
    }
}

void ConfigBranch::addDefs(YAML::Node& node, const string& file)
{
    for (auto it = node.begin(); it != node.end(); ++it)
    {
        const string& branchName = it->first.as<std::string>();
        if (it->second.IsMap())
        {
            children[branchName] =
                new ConfigBranch(file, branchName, it->second);
        }
        else if (it->second.IsScalar())
        {
            if (yamlNodeIsString(it->second))
            {
                const string& value = it->second.as<string>();
                if (value.ends_with(".yaml"))
                {
                    std::filesystem::path currentPath(file);
                    YAML::Node cfgBranch =
                        YAML::LoadFile(currentPath.parent_path() / value);
                    children[branchName] =
                        new ConfigBranch(file, branchName, cfgBranch);
                    continue;
                }
            }
            children[branchName] = new ConfigLeaf(file, branchName, it->second);
        }
        else if (it->second.IsSequence())
        {
            // Lists have no config path, they are read directly from the yaml
            LG_D("Skip list {} in config {}", branchName, file);
        }
        else
        {
            throw InvalidConfigItem(file, branchName);
        }
    }
}


ConfigLeaf::ConfigLeaf(const string& file,
                       const string& name,
                       const YAML::Node& node)
    : ConfigNode(name)
{
    if (!node.IsScalar())
    {
        throw InvalidConfigItem(file, name);
    }
    try
    {
        value = node.as<float>();
        valueDefault = value;
        LG_D(
            "Create config leaf {} ({})", name.c_str(), std::get<float>(value));
    }
    catch (YAML::BadConversion& e)
    {
        try
        {
            value = (float)node.as<uint>();
            valueDefault = value;
            LG_D("Create config leaf {} ({})",
                 name.c_str(),
                 std::get<float>(value));
        }
        catch (YAML::BadConversion& e)
        {
            try
            {
                value = node.as<string>();
                valueDefault = value;
                LG_D("Create config leaf {} ({})",
                     name.c_str(),
                     std::get<string>(value).c_str());
            }
            catch (YAML::BadConversion& e)
            {
                throw InvalidConfigItem(file, name);
            }
        }
    }
}

ConfigLeaf::~ConfigLeaf() {}

nodeVal_t ConfigLeaf::get(std::vector<string>& path, const nodeVal_t& def) const
{
    return value;
}

const ConfigNode* ConfigLeaf::getBranch(std::vector<string>& path) const
{
    return nullptr;
}

void ConfigLeaf::set(std::vector<string>& path, nodeVal_t value)
{
    this->value = value;
    LG_D("Set config leaf {} to {}", name.c_str(), std::get<float>(value));
}

void ConfigLeaf::iterateThroughChildren(
    std::vector<string>& path,
    std::function<void(const ConfigNode& node)> callback) const
{
    callback(*this);
}

}  // namespace cfg
