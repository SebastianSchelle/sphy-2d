#include <draw-queue.hpp>
#include <gtest/gtest.h>

using Queue = gfx::DrawQueue<int>;

TEST(DrawQueue, SortsByZThenShaderThenTexture)
{
    Queue queue;
    queue.addSprite({.z = 5, .shader = 1, .texture = 1}, 1);
    queue.addSprite({.z = -5, .shader = 2, .texture = 2}, 2);
    queue.addSprite({.z = -5, .shader = 2, .texture = 1}, 3);
    queue.addSprite({.z = -5, .shader = 1, .texture = 9}, 4);
    queue.addSprite({.z = -5, .shader = 2, .texture = 1}, 5);  // above 3
    queue.addSprite({.view = 1, .z = -50}, 6);
    queue.sort();
    std::vector<int> order;
    for (const auto& item : queue.getItems())
    {
        order.push_back(queue.getSprite(item));
    }
    EXPECT_EQ(order, (std::vector<int>{4, 3, 5, 2, 1, 6}));
}

TEST(DrawQueue, BatchesNeighbours)
{
    Queue queue;
    for (int i = 0; i < 5; ++i)
    {
        queue.addSprite({.z = int16_t(i), .shader = 1, .texture = 1}, i);
    }
    queue.addSprite({.z = 5, .shader = 1, .texture = 2}, 5);
    const uint8_t vertex = 0;
    const uint16_t index = 0;
    // A beam between two sprites, which could otherwise be one call
    queue.addGeometry(
        {.z = 6, .shader = 1, .texture = 2}, &vertex, 1, &index, 1);
    queue.addSprite({.z = 7, .shader = 1, .texture = 2}, 6);
    queue.sort();
    EXPECT_EQ(queue.findBatchEnd(0), 5);  // also with different z
    EXPECT_EQ(queue.findBatchEnd(0, 3), 3);
    EXPECT_EQ(queue.findBatchEnd(5), 6);
    EXPECT_EQ(queue.findBatchEnd(6), 7);
    EXPECT_EQ(queue.findBatchEnd(7), 8);
}

TEST(DrawQueue, KeepsGeometryAndCalls)
{
    Queue queue;
    const std::vector<float> first{1.0f, 2.0f, 3.0f};
    const std::vector<float> second{4.0f};
    const std::vector<uint16_t> indices{0, 1, 2};
    int called = 0;
    queue.addGeometry({.z = 2}, first.data(), 3, indices.data(), 3);
    queue.addGeometry({.z = 1}, second.data(), 1, indices.data(), 1);
    queue.addCall({.z = 3}, [&called]() { ++called; });
    queue.addCall({.z = 3}, [&called]() { ++called; });
    queue.sort();
    const auto& items = queue.getItems();
    ASSERT_EQ(items.size(), 4u);
    float value = 0.0f;
    std::memcpy(&value, queue.getVertices(items[0]), sizeof(value));
    EXPECT_EQ(value, 4.0f);
    std::memcpy(&value, queue.getVertices(items[1]) + 8, sizeof(value));
    EXPECT_EQ(value, 3.0f);
    EXPECT_EQ(queue.getIndices(items[1])[2], 2);
    EXPECT_EQ(queue.findBatchEnd(2), 3);  // calls are never combined
    queue.call(items[2]);
    queue.call(items[3]);
    EXPECT_EQ(called, 2);
    queue.clear();
    EXPECT_TRUE(queue.empty());
}
