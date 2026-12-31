#include "lib-sfx.hpp"
#include <algorithm>
#include <logging.hpp>

namespace gobj
{

SfxRef SfxRef::fromYaml(const YAML::Node& node,
                        const char* key,
                        const con::ItemLib<Sfx>& sfxLib)
{
    SfxRef ref;
    const YAML::Node sfxNode = node[key];
    if (!sfxNode)
    {
        return ref;
    }
    string name;
    if (sfxNode.IsMap())
    {
        TRY_YAML_DICT(name, sfxNode["name"], "");
        TRY_YAML_DICT(ref.volume, sfxNode["volume"], ref.volume);
        TRY_YAML_DICT(ref.variation, sfxNode["variation"], ref.variation);
        ref.volume = std::max(0.0f, ref.volume);
        ref.variation = std::max(0.0f, ref.variation);
    }
    else
    {
        TRY_YAML_DICT(name, sfxNode, "");
    }
    if (name.empty())
    {
        return ref;
    }
    ref.sfx = sfxLib.getHandle(name);
    if (!ref.sfx.isValid())
    {
        LG_W("Sound {} ({}) not found", name, key);
    }
    return ref;
}

}  // namespace gobj
