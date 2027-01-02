#ifndef ITEM_ICONS_HPP
#define ITEM_ICONS_HPP

#include <mod-manager.hpp>
#include <std-inc.hpp>
#include <unordered_map>

namespace sphyc
{

/** Finds the images of items for the UI */
class ItemIcons
{
  public:
    /**
     * The icon texture of the item, else its texture in the world, else the
     * icon of its type.
     * @return path relative to the documents of the UI
     */
    const string& get(mod::ModManager& modManager, const gobj::Item& item);

  private:
    std::unordered_map<string, string> icons;  // by the name of the item
};

}  // namespace sphyc

#endif
