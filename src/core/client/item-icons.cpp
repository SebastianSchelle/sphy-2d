#include "item-icons.hpp"
#include <filesystem>

namespace sphyc
{

const string& ItemIcons::get(mod::ModManager& modManager,
                             const gobj::Item& item)
{
    namespace fs = std::filesystem;
    auto [it, isNew] = icons.try_emplace(item.name);
    if (!isNew)
    {
        return it->second;
    }
    for (const auto& handle : {item.iconTexture, item.worldTexture})
    {
        const auto* texture =
            handle != GenericHandle::Invalid()
                ? modManager.getResourceMap().getMappedTexture(
                      *(const mod::MappedTextureHandle*)&handle)
                : nullptr;
        if (texture && !texture->path.empty())
        {
            // All documents are in a folder next to this one
            const auto dir = fs::absolute("modules/core/assets/ui/map");
            it->second = fs::absolute(texture->path)
                             .lexically_normal()
                             .lexically_relative(dir.lexically_normal())
                             .generic_string();
            return it->second;
        }
    }
    string type(magic_enum::enum_name(item.type));
    std::ranges::transform(
        type, type.begin(), [](unsigned char c) { return std::tolower(c); });
    it->second = "../assets/icons/items/" + type + ".png";
    return it->second;
}

}  // namespace sphyc
