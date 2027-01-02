#ifndef DRAW_QUEUE_HPP
#define DRAW_QUEUE_HPP

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <type_traits>
#include <vector>

namespace gfx
{

/** Drawing order, see zIdx... in RenderEngine */
struct DrawKey
{
    uint16_t view = 0;
    int16_t z = 0;  // higher ones are drawn above others
    // Objects with the same z are sorted for few draw calls
    uint16_t shader = 0;
    uint16_t texture = UINT16_MAX;
    uint64_t state = 0;  // blending
    uint32_t order = 0;  // of the calls, set by the queue

    auto operator<=>(const DrawKey&) const = default;

    /** Can be drawn with one call if nothing is between them */
    bool isSameBatch(const DrawKey& other) const
    {
        return view == other.view && shader == other.shader
               && texture == other.texture && state == other.state;
    }
};

/**
 * Everything which is drawn in a frame, sorted by its z-index. The data is
 * copied, so it is independent of the order of the calls. Without GPU objects.
 *
 * @tparam Instance  instance of a textured rectangle
 */
template <typename Instance> class DrawQueue
{
  public:
    enum class Type : uint8_t
    {
        Sprite,    // drawn with instancing
        Geometry,  // vertices and indices
        Call,      // draws itself
    };

    struct Item
    {
        DrawKey key;
        Type type;
        uint32_t first;  // sprite, byte of the vertices, or call
        uint32_t numVertices = 0;
        uint32_t firstIndex = 0;
        uint32_t numIndices = 0;
    };

    void clear()
    {
        items.clear();
        sprites.clear();
        vertices.clear();
        indices.clear();
        calls.clear();
    }
    bool empty() const
    {
        return items.empty();
    }

    void addSprite(const DrawKey& key, const Instance& sprite)
    {
        add({.key = key,
             .type = Type::Sprite,
             .first = (uint32_t)sprites.size()});
        sprites.push_back(sprite);
    }
    /** @param index  starts at 0 for each geometry */
    template <typename Vertex>
    void addGeometry(const DrawKey& key,
                     const Vertex* vertex,
                     size_t numVertices,
                     const uint16_t* index,
                     size_t numIndices)
    {
        static_assert(std::is_trivially_copyable_v<Vertex>);
        add({.key = key,
             .type = Type::Geometry,
             .first = (uint32_t)vertices.size(),
             .numVertices = (uint32_t)numVertices,
             .firstIndex = (uint32_t)indices.size(),
             .numIndices = (uint32_t)numIndices});
        const size_t size = numVertices * sizeof(Vertex);
        vertices.resize(vertices.size() + size);
        std::memcpy(vertices.data() + vertices.size() - size, vertex, size);
        indices.insert(indices.end(), index, index + numIndices);
    }
    void addCall(const DrawKey& key, std::function<void()> call)
    {
        add({.key = key, .type = Type::Call, .first = (uint32_t)calls.size()});
        calls.push_back(std::move(call));
    }

    void sort()
    {
        std::ranges::sort(items, {}, &Item::key);
    }
    const std::vector<Item>& getItems() const
    {
        return items;
    }
    /**
     * End of the items which can be drawn together with the first one
     *
     * @param maxSprites  for one draw call
     */
    size_t findBatchEnd(size_t first, size_t maxSprites = SIZE_MAX) const
    {
        const size_t maxItems =
            items[first].type == Type::Sprite ? maxSprites : SIZE_MAX;
        size_t end = first + 1;
        while (items[first].type != Type::Call && end < items.size()
               && end - first < maxItems && items[end].type == items[first].type
               && items[end].key.isSameBatch(items[first].key))
        {
            ++end;
        }
        return end;
    }

    const Instance& getSprite(const Item& item) const
    {
        return sprites[item.first];
    }
    const uint8_t* getVertices(const Item& item) const
    {
        return vertices.data() + item.first;
    }
    const uint16_t* getIndices(const Item& item) const
    {
        return indices.data() + item.firstIndex;
    }
    void call(const Item& item) const
    {
        calls[item.first]();
    }

  private:
    void add(Item item)
    {
        item.key.order = (uint32_t)items.size();
        items.push_back(item);
    }

    std::vector<Item> items;
    std::vector<Instance> sprites;
    std::vector<uint8_t> vertices;
    std::vector<uint16_t> indices;
    std::vector<std::function<void()>> calls;
};

}  // namespace gfx

#endif
