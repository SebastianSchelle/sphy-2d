#ifndef TIGHT_PATH_HPP
#define TIGHT_PATH_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <queue>
#include <std-inc.hpp>

/**
 * Finds a way through narrow gaps and out of dead ends.
 *
 * The collision avoidance (coll-avoidance.hpp) is fast, but it only knows
 * bounding boxes and looks a few seconds ahead. This is a search on a grid
 * around the ship (A*) with the real shapes of all objects and the rotation of
 * the ship. Others are expected to stand still.
 */
namespace ecs::tight
{

using Polygon = std::vector<vec2>;  // convex

/** The front is local +y, same as transforms */
struct Pose
{
    vec2 pos;
    float rot;
    float clearance = 0.0f;  // free space around the ship [m]
};
using Path = std::vector<Pose>;

/** Circles which cover the hull of a ship */
struct Body
{
    struct Disc
    {
        vec2 center;  // local
        float radius;
    };
    std::vector<Disc> discs;
    float halfWidth = 0.0f;
    float radius = 0.0f;  // around the position

    static Body fromHull(const Polygon& hull)
    {
        return fromParts({hull});
    }

    /** The ship can have several convex parts, see gobj::Collider */
    static Body fromParts(const std::vector<Polygon>& parts)
    {
        Body body;
        if (parts.empty() || parts[0].size() < 3)
        {
            return body;
        }
        vec2 lower = parts[0][0];
        vec2 upper = parts[0][0];
        for (const auto& part : parts)
        {
            for (const auto& p : part)
            {
                lower = glm::min(lower, p);
                upper = glm::max(upper, p);
                body.radius = std::max(body.radius, glm::length(p));
            }
        }
        const vec2 size = upper - lower;
        const int axis = size.x > size.y ? 0 : 1;
        const int side = 1 - axis;
        body.halfWidth = 0.5f * size[side];
        const int num = std::clamp(
            int(std::ceil(1.6f * size[axis] / std::max(size[side], 0.1f))),
            1,
            10);
        const float step = size[axis] / float(num);
        for (int i = 0; i < num; ++i)
        {
            const float from = lower[axis] + step * float(i);
            const float to = from + step;
            // Width of the hull in this slice
            float min = 1e9f;
            float max = -1e9f;
            const auto add = [&](float value)
            {
                min = std::min(min, value);
                max = std::max(max, value);
            };
            for (const auto& part : parts)
            {
                for (size_t k = 0; k < part.size(); ++k)
                {
                    const vec2& a = part[k];
                    const vec2& b = part[(k + 1) % part.size()];
                    if (a[axis] >= from && a[axis] <= to)
                    {
                        add(a[side]);
                    }
                    for (const float cut : {from, to})
                    {
                        const float da = a[axis] - cut;
                        const float db = b[axis] - cut;
                        if (da * db < 0.0f)
                        {
                            add(a[side] + (b[side] - a[side]) * da / (da - db));
                        }
                    }
                }
            }
            if (min > max)
            {
                continue;
            }
            Disc disc;
            disc.center[axis] = 0.5f * (from + to);
            disc.center[side] = 0.5f * (min + max);
            disc.radius = std::hypot(0.5f * step, 0.5f * (max - min));
            body.discs.push_back(disc);
        }
        return body;
    }
};

/** Negative inside of the polygon */
inline float calcDistance(const vec2& p, const Polygon& poly)
{
    float best = 1e9f;
    bool left = true;
    bool right = true;
    for (size_t i = 0; i < poly.size(); ++i)
    {
        const vec2& a = poly[i];
        const vec2 edge = poly[(i + 1) % poly.size()] - a;
        const vec2 rel = p - a;
        const float len2 = std::max(glm::dot(edge, edge), 1e-9f);
        const float t = std::clamp(glm::dot(rel, edge) / len2, 0.0f, 1.0f);
        best = std::min(best, glm::length(rel - t * edge));
        const float cross = edge.x * rel.y - edge.y * rel.x;
        left &= cross >= 0.0f;
        right &= cross <= 0.0f;
    }
    return left || right ? -best : best;
}

struct Params
{
    float margin = 0.7f;         // always kept to others [m]
    float comfortMargin = 6.0f;  // smaller gaps are avoided if possible [m]
    int maxStates = 40000;       // limits the time of the search
};

class Planner
{
  public:
    static constexpr int kCells = 96;
    static constexpr float kOuterScale = 4.0f;  // of the cells, see outer
    static constexpr int kHeadings = 16;
    static constexpr float kHeadingStep = 2.0f * M_PIf / float(kHeadings);

    /** Objects which are farther away than this are not needed [m] */
    static float calcRange(const Body& body)
    {
        return 0.5f * float(kCells) * kOuterScale * calcCellSize(body);
    }

    /**
     * @param goalRadius  the target is reached at this distance
     * @return the way to the target, or to the border of the searched area if
     * the target is outside of it. Empty if there is none.
     */
    Path plan(const Body& body,
              const Pose& start,
              const vec2& target,
              float goalRadius,
              const std::vector<Polygon>& obstacles,
              const Params& params)
    {
        if (body.discs.empty())
        {
            return {};
        }
        const float cell = calcCellSize(body);
        inner.reset(start.pos, cell);
        outer.reset(start.pos, kOuterScale * cell);
        float maxDisc = 0.0f;
        for (const auto& disc : body.discs)
        {
            maxDisc = std::max(maxDisc, disc.radius);
        }
        inner.fillDistances(obstacles, maxDisc + params.comfortMargin);
        outer.fillDistances(obstacles, maxDisc + params.comfortMargin);
        prepareDiscs(body);
        states.assign(size_t(kCells * kCells * kHeadings), State{});

        const int startHeading =
            int(std::lround(start.rot / kHeadingStep)) & (kHeadings - 1);
        constexpr int kCenter = kCells / 2;
        const int startIdx = toIndex(kCenter, kCenter, startHeading);
        // The ship may already touch something, then it only has to get away
        const float startClearance = calcClearance(startIdx, start.pos);
        const float leaveDist = body.radius;
        const auto isFree = [&](const vec2& pos, float clearance)
        {
            if (clearance >= params.margin)
            {
                return true;
            }
            return startClearance < params.margin
                   && clearance >= startClearance - 0.3f
                   && glm::distance(pos, start.pos) < leaveDist;
        };

        const float goalDist = std::max(goalRadius, 1.5f * cell);
        const float needed = calcNeededSpace(body, params.margin);
        // Optimistic, a cell can be next to the middle of a gap
        outer.fillWays(target,
                       goalRadius,
                       needed - 0.5f * outer.cell,
                       [&](const vec2& pos)
                       { return glm::distance(pos, target); });
        inner.fillWays(target,
                       goalRadius,
                       needed,
                       [&](const vec2& pos) { return outer.readWay(pos); });
        if (inner.ways[size_t(kCenter * kCells + kCenter)] >= kNoWay)
        {
            return {};
        }

        Queue open;
        constexpr float kGreed = 1.3f;  // not the best way, but found faster
        const auto estimate = [&](int idx)
        { return kGreed * inner.ways[size_t(idx / kHeadings)]; };

        states[size_t(startIdx)].cost = 0.0f;
        open.push({estimate(startIdx), startIdx});
        int numDone = 0;
        while (!open.empty() && numDone < params.maxStates)
        {
            const int idx = open.top().second;
            open.pop();
            if (states[size_t(idx)].done)
            {
                continue;
            }
            states[size_t(idx)].done = true;
            ++numDone;
            const auto [x, y, heading] = fromIndex(idx);
            const vec2 pos = inner.toPos(x, y);
            if (isBorder(x, y) || glm::distance(pos, target) < goalDist)
            {
                restWay = inner.ways[size_t(idx / kHeadings)];
                return makePath(idx, start);
            }
            for (int dx = -1; dx <= 1; ++dx)
            {
                for (int dy = -1; dy <= 1; ++dy)
                {
                    for (int turn = -1; turn <= 1; ++turn)
                    {
                        if (dx == 0 && dy == 0 && turn == 0)
                        {
                            continue;
                        }
                        const int next = toIndex(
                            x + dx, y + dy, (heading + turn) & (kHeadings - 1));
                        auto& state = states[size_t(next)];
                        if (state.done)
                        {
                            continue;
                        }
                        const vec2 nextPos = inner.toPos(x + dx, y + dy);
                        if (!state.known)
                        {
                            state.known = true;
                            state.clearance = calcClearance(next, nextPos);
                        }
                        if (inner.ways[size_t(next / kHeadings)] >= kNoWay
                            || !isFree(nextPos, state.clearance))
                        {
                            continue;
                        }
                        const float cost = states[size_t(idx)].cost
                                           + calcCost({dx, dy},
                                                      heading,
                                                      turn,
                                                      body,
                                                      state.clearance,
                                                      params);
                        if (cost < state.cost)
                        {
                            state.cost = cost;
                            state.parent = idx;
                            open.push({cost + estimate(next), next});
                        }
                    }
                }
            }
        }
        return {};
    }

    /** Length of the way from the end of the last path to the target [m] */
    float getRestWay() const
    {
        return restWay;
    }

  private:
    struct State
    {
        float cost = 1e9f;
        float clearance = 0.0f;
        int parent = -1;
        bool known = false;  // clearance
        bool done = false;
    };

    using Entry = std::pair<float, int>;
    using Queue =
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>>;
    static constexpr float kNoWay = 1e9f;

    /** Distances around the ship */
    struct Grid
    {
        float cell = 1.0f;
        vec2 origin = vec2(0.0f);
        std::vector<float> distances;  // to the next object, of cell centers
        std::vector<float> ways;       // to the target, of cell centers

        /** The center cell is exactly at pos */
        void reset(const vec2& pos, float cellSize)
        {
            cell = cellSize;
            origin = pos - 0.5f * float(kCells) * vec2(cell);
        }
        vec2 toPos(int x, int y) const
        {
            return origin + cell * vec2(float(x), float(y));
        }

        void fillDistances(const std::vector<Polygon>& obstacles, float range)
        {
            distances.assign(size_t(kCells * kCells), range);
            for (const auto& poly : obstacles)
            {
                if (poly.size() < 3)
                {
                    continue;
                }
                vec2 lower = poly[0];
                vec2 upper = poly[0];
                for (const auto& p : poly)
                {
                    lower = glm::min(lower, p);
                    upper = glm::max(upper, p);
                }
                const vec2 from = (lower - range - origin) / cell;
                const vec2 to = (upper + range - origin) / cell;
                const int x0 = std::max(0, int(std::floor(from.x)));
                const int y0 = std::max(0, int(std::floor(from.y)));
                const int x1 = std::min(kCells - 1, int(std::ceil(to.x)));
                const int y1 = std::min(kCells - 1, int(std::ceil(to.y)));
                for (int y = y0; y <= y1; ++y)
                {
                    for (int x = x0; x <= x1; ++x)
                    {
                        auto& dist = distances[size_t(y * kCells + x)];
                        dist = std::min(dist, calcDistance(toPos(x, y), poly));
                    }
                }
            }
        }

        /**
         * Length of the way to the target for each cell, without the rotation
         * of the ship. Leads the search out of dead ends, and it is cheap to
         * find out that there is no way at all.
         */
        template <typename F>
        void fillWays(const vec2& target,
                      float goalRadius,
                      float needed,
                      F&& getBorderWay)
        {
            const float goalDist = std::max(goalRadius, 1.5f * cell);
            ways.assign(size_t(kCells * kCells), kNoWay);
            Queue open;
            for (int y = 0; y < kCells; ++y)
            {
                for (int x = 0; x < kCells; ++x)
                {
                    const int idx = y * kCells + x;
                    if (distances[size_t(idx)] < needed)
                    {
                        continue;
                    }
                    const vec2 pos = toPos(x, y);
                    float way = glm::distance(pos, target);
                    if (way >= goalDist)
                    {
                        way = isBorder(x, y) ? getBorderWay(pos) : kNoWay;
                    }
                    if (way < kNoWay)
                    {
                        ways[size_t(idx)] = way;
                        open.push({way, idx});
                    }
                }
            }
            while (!open.empty())
            {
                const auto [way, idx] = open.top();
                open.pop();
                if (way > ways[size_t(idx)])
                {
                    continue;
                }
                const int x = idx % kCells;
                const int y = idx / kCells;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    for (int dy = -1; dy <= 1; ++dy)
                    {
                        const int nx = x + dx;
                        const int ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= kCells || ny >= kCells)
                        {
                            continue;
                        }
                        const int next = ny * kCells + nx;
                        const float nextWay =
                            way + cell * (dx != 0 && dy != 0 ? 1.4142f : 1.0f);
                        if (nextWay < ways[size_t(next)]
                            && distances[size_t(next)] >= needed)
                        {
                            ways[size_t(next)] = nextWay;
                            open.push({nextWay, next});
                        }
                    }
                }
            }
        }

        /** The best way of the surrounding cells */
        float readWay(const vec2& pos) const
        {
            const vec2 rel = (pos - origin) / cell;
            const int x = std::clamp(int(rel.x), 0, kCells - 2);
            const int y = std::clamp(int(rel.y), 0, kCells - 2);
            const size_t idx = size_t(y * kCells + x);
            return std::min({ways[idx],
                             ways[idx + 1],
                             ways[idx + kCells],
                             ways[idx + kCells + 1]});
        }
    };

    Grid inner;  // the path is searched here
    // Larger but less detailed. Without it, the border of the inner grid would
    // look like an exit, even if it is still inside of the same dead end.
    Grid outer;
    float restWay = 0.0f;
    std::vector<State> states;
    std::array<std::vector<Body::Disc>, kHeadings> discs;  // rotated

    static float calcCellSize(const Body& body)
    {
        return std::clamp(
            std::max(0.4f * body.halfWidth, body.radius / 14.0f), 1.0f, 6.0f);
    }
    static int toIndex(int x, int y, int heading)
    {
        return (y * kCells + x) * kHeadings + heading;
    }
    static std::array<int, 3> fromIndex(int idx)
    {
        const int cellIdx = idx / kHeadings;
        return {cellIdx % kCells, cellIdx / kCells, idx % kHeadings};
    }
    static bool isBorder(int x, int y)
    {
        return x <= 1 || y <= 1 || x >= kCells - 2 || y >= kCells - 2;
    }
    /** Space which the middle of the ship always needs */
    float calcNeededSpace(const Body& body, float margin) const
    {
        float radius = body.discs[0].radius;
        float best = 1e9f;
        for (const auto& disc : body.discs)
        {
            const float dist = glm::length(disc.center);
            if (dist < best)
            {
                best = dist;
                // Not exactly in the middle, so less is certain
                radius = disc.radius - dist;
            }
        }
        constexpr int kCenter = kCells / 2;
        return std::min(radius + margin,
                        inner.distances[size_t(kCenter * kCells + kCenter)])
               - 0.3f;
    }

    /** Interpolated, positions outside of the grid are free */
    float readDistance(const vec2& pos) const
    {
        const vec2 rel = (pos - inner.origin) / inner.cell;
        if (rel.x < 0.0f || rel.y < 0.0f || rel.x >= float(kCells - 1)
            || rel.y >= float(kCells - 1))
        {
            return 1e9f;
        }
        const int x = int(rel.x);
        const int y = int(rel.y);
        const float tx = rel.x - float(x);
        const float ty = rel.y - float(y);
        const auto at = [&](int cx, int cy)
        { return inner.distances[size_t(cy * kCells + cx)]; };
        return (1.0f - ty) * ((1.0f - tx) * at(x, y) + tx * at(x + 1, y))
               + ty * ((1.0f - tx) * at(x, y + 1) + tx * at(x + 1, y + 1));
    }

    void prepareDiscs(const Body& body)
    {
        for (int i = 0; i < kHeadings; ++i)
        {
            const float rot = float(i) * kHeadingStep;
            discs[size_t(i)] = body.discs;
            for (auto& disc : discs[size_t(i)])
            {
                disc.center = smath::rotateVec2(
                    disc.center, std::sin(rot), std::cos(rot));
            }
        }
    }

    float calcClearance(int idx, const vec2& pos) const
    {
        float clearance = 1e9f;
        for (const auto& disc : discs[size_t(idx % kHeadings)])
        {
            clearance = std::min(clearance,
                                 readDistance(pos + disc.center) - disc.radius);
        }
        return clearance;
    }

    float calcCost(const glm::ivec2& move,
                   int heading,
                   int turn,
                   const Body& body,
                   float clearance,
                   const Params& params) const
    {
        const float dist =
            inner.cell * std::hypot(float(move.x), float(move.y));
        float cost = 0.0f;
        if (dist > 0.0f)
        {
            // Forwards is fast, sideways only with the small thrusters
            const float rot = float(heading) * kHeadingStep;
            const vec2 front(-std::sin(rot), std::cos(rot));
            const float cosFront =
                glm::dot(front, vec2(move)) * inner.cell / dist;
            cost = dist * (1.0f + 0.4f * (1.0f - cosFront));
        }
        if (turn != 0)
        {
            cost += 0.3f * kHeadingStep * body.radius;
        }
        const float tightness =
            std::clamp(1.0f - clearance / params.comfortMargin, 0.0f, 1.0f);
        return cost * (1.0f + 2.0f * tightness);
    }

    Path makePath(int idx, const Pose& start) const
    {
        Path path;
        for (; idx >= 0; idx = states[size_t(idx)].parent)
        {
            const auto [x, y, heading] = fromIndex(idx);
            path.push_back({.pos = inner.toPos(x, y),
                            .rot = float(heading) * kHeadingStep,
                            .clearance = states[size_t(idx)].clearance});
        }
        std::ranges::reverse(path);
        path.front() = {.pos = start.pos,
                        .rot = start.rot,
                        .clearance =
                            path.size() > 1 ? path[1].clearance : 0.0f};
        return path;
    }
};

/** What the ship has to do now to follow a path */
struct Command
{
    vec2 pos;
    float rot;
    float speed;  // 0: only turn
    bool finished = false;
};

/**
 * @param progress  index of the path, has to be kept between the calls
 * @param acc       smallest acceleration of the ship [m/s^2]
 * @param maxSpd    [m/s]
 */
inline Command follow(const Path& path,
                      size_t& progress,
                      const vec2& pos,
                      float rot,
                      float acc,
                      float maxSpd)
{
    // Both are larger than a step of the rotation [rad]
    constexpr float kMaxTurnAhead = 1.1f * Planner::kHeadingStep;
    constexpr float kMaxRotError = 1.4f * Planner::kHeadingStep;
    constexpr float kTurnFirst = 0.5f * Planner::kHeadingStep;
    constexpr size_t kWindow = 8;
    size_t nearest = progress;
    float best = 1e9f;
    for (size_t i = progress; i < std::min(path.size(), progress + kWindow);
         ++i)
    {
        // A turn at the same position is done step by step
        if (std::fabs(smath::angleError(path[i].rot, rot)) > kMaxRotError)
        {
            break;
        }
        const float dist =
            glm::distance(path[i].pos, pos)
            + 4.0f * std::fabs(smath::angleError(path[i].rot, rot));
        if (dist <= best)
        {
            best = dist;
            nearest = i;
        }
    }
    progress = nearest;
    if (progress + 1 >= path.size())
    {
        return {.pos = pos, .rot = rot, .speed = 0.0f, .finished = true};
    }
    // Slow in narrow gaps, it has to be possible to stop
    const float clearance = std::max(path[progress].clearance, 0.5f);
    const float speed = std::clamp(
        0.7f * std::sqrt(2.0f * acc * clearance), 1.0f, std::max(1.0f, maxSpd));
    const float ahead = std::clamp(0.6f * speed, 1.0f, 10.0f);
    size_t node = progress + 1;
    while (
        node + 1 < path.size() && glm::distance(path[node].pos, pos) < ahead
        && std::fabs(smath::angleError(path[node + 1].rot, path[progress].rot))
               < kMaxTurnAhead)
    {
        ++node;
    }
    const float rotError =
        std::fabs(smath::angleError(path[progress].rot, rot));
    const float turn = std::fabs(smath::angleError(path[node].rot, rot));
    const float dist = glm::distance(path[node].pos, pos);
    Command cmd{.pos = path[node].pos, .rot = path[node].rot, .speed = speed};
    if (rotError > kMaxRotError)
    {
        // Back to the path, but do not drift away while turning
        cmd.pos = path[progress].pos;
        cmd.rot = path[progress].rot;
        cmd.speed = std::min(speed, 0.7f * glm::distance(cmd.pos, pos));
    }
    else if (dist < 0.3f || turn > kTurnFirst)
    {
        cmd.speed = std::min(speed, 0.7f * dist);
    }
    return cmd;
}

}  // namespace ecs::tight

#endif
