#ifndef STD_INC_HPP
#define STD_INC_HPP

#include <algorithm>
#include <bitsery/adapter/buffer.h>
#include <bitsery/adapter/stream.h>
#include <bitsery/bitsery.h>
#include <bitsery/traits/string.h>
#include <bitsery/traits/vector.h>
#include <boost/asio.hpp>
#include <boost/chrono.hpp>
#include <boost/container/vector.hpp>
#include <boost/date_time/posix_time/posix_time_config.hpp>
#include <boost/date_time/posix_time/posix_time_duration.hpp>
#include <boost/date_time/posix_time/posix_time_types.hpp>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <cmath>
#include <concurrentqueue.h>
#include <cstdint>
#include <entt/entity/entity.hpp>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <limits>

// cmath / POSIX do not guarantee M_PI; M_PIf is non-standard (GNU extension).
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_PIf
#define M_PIf static_cast<float>(M_PI)
#endif
#include <logging.hpp>
#include <memory.h>
#include <optional>
#include <string>
#include <yaml-cpp/yaml.h>

using moodycamel::ConcurrentQueue;
using std::string;
using std::unordered_map;
using std::vector;
namespace fs = std::filesystem;
namespace asio = boost::asio;
using tcp = asio::ip::tcp;
using udp = asio::ip::udp;

using glm::vec2;
using glm::vec3;
using glm::vec4;
using Buffer = std::vector<uint8_t>;
using OutputAdapter = bitsery::OutputBufferAdapter<Buffer>;
using InputAdapter = bitsery::InputBufferAdapter<Buffer>;

#define DO_PERIODIC_EXTNOW(timekeeper_, interval_, now, callback_)             \
    if (tim::durationU(timekeeper_, now) > interval_)                          \
    {                                                                          \
        callback_();                                                           \
        timekeeper_ = now;                                                     \
    }
#define DO_PERIODIC_U_EXTNOW(timekeeper_, interval_, now, callback_)           \
    if ((now - timekeeper_) > interval_)                                       \
    {                                                                          \
        callback_();                                                           \
        timekeeper_ = now;                                                     \
    }

#define DO_PERIODIC(timekeeper_, interval_, callback_)                         \
    tim::Timepoint now = tim::getCurrentTimeU();                               \
    DO_PERIODIC_EXTNOW(timekeeper_, interval_, now, callback_)

#define DO_PERIODIC_U(timekeeper_, interval_, callback_)                       \
    long now = tim::nowU();                                                    \
    DO_PERIODIC_EXTNOW(timekeeper_, interval_, now, callback_)

#define SLEEP_S(sec) std::this_thread::sleep_for(std::chrono::seconds(sec))
#define SLEEP_MS(millis)                                                       \
    std::this_thread::sleep_for(std::chrono::milliseconds(millis))

#define TIM_1MS 1000
#define TIM_10MS 10000
#define TIM_100MS 100000
#define TIM_1S 1000000
#define TIM_10S 10000000
#define TIM_100S 100000000
#define TIM_1000S 1000000000
#define TIM_1M 60000000
#define TIM_5M 300000000
#define TIM_10M 600000000
#define TIM_1H 3600000000
#define TIM_1D 86400000000

#define TYPE_NAME_STR(T) #T
constexpr uint32_t hashConst(const char* s, size_t i = 0)
{
    return !s[i] ? 0u
                 : (hashConst(s, i + 1) * 31u + static_cast<uint32_t>(s[i]))
                       & 0xFFFFFFFFu;
}
#define TYPE_ID(T) (::hashConst(TYPE_NAME_STR(T)))
#define COMP_HASH(T) (::hashConst(T::NAME.c_str()))

#define SAPI(id) s.value2b(id)
#define S4b(value) s.value4b(value)
#define S2b(value) s.value2b(value)
#define S1b(value) s.value1b(value)
#define SOBJ(value) s.object(value)
#define STXT(value, size) s.text1b(value, size)

#define EXT_SER(type, block)                                                   \
    template <typename S> void serialize(S& s, type& o)                        \
    {                                                                          \
        block                                                                  \
    }
#define EXT_DES(type, block)                                                   \
    template <typename D> void deserialize(D& s, type& o)                      \
    {                                                                          \
        block                                                                  \
    }

#define EXT_FMT(tName, strFmt, ...)                                            \
    template <> struct fmt::formatter<tName>                                   \
    {                                                                          \
        constexpr auto parse(fmt::format_parse_context& ctx)                   \
        {                                                                      \
            return ctx.begin();                                                \
        }                                                                      \
        template <typename FormatContext>                                      \
        auto format(const tName& o, FormatContext& ctx) const                  \
        {                                                                      \
            return fmt::format_to(ctx.out(), strFmt, __VA_ARGS__);             \
        }                                                                      \
    }


#define SAVE_SER_OBJECT(ser_, obj_, type_)                                     \
    ser_.value4b(TYPE_ID(type_));                                              \
    ser_.value2b(type_::VERSION);                                              \
    ser_.object(obj_);

#define SER_OBJ_PREP()                                                         \
    std::vector<uint8_t> data_;                                                \
    bitsery::Serializer<OutputAdapter> ser_(OutputAdapter{data_});
#define SER_OBJ_FIN() data_.resize(ser_.adapter().writtenBytesCount());

#define DES_OBJ_PREP(dat)                                                      \
    bitsery::Deserializer<InputAdapter> des_(                                  \
        InputAdapter{dat.begin(), dat.size()});

#define SAVE_OBJ_PREP()                                                        \
    std::vector<uint8_t> data_;                                                \
    bitsery::Serializer<OutputAdapter> ser_(OutputAdapter{data_});

#define SAVE_OBJ_FIN(path_)                                                    \
    std::ofstream file_(path_, std::ios::out | std::ios::binary);              \
    data_.resize(ser_.adapter().writtenBytesCount());                          \
    file_.write(reinterpret_cast<const char*>(data_.data()), data_.size());    \
    file_.close();

#define TRY_YAML_DICT(value_, node_, default_value_)                           \
    try                                                                        \
    {                                                                          \
        value_ = (node_).as<decltype(value_)>();                               \
    }                                                                          \
    catch (YAML::Exception e)                                                  \
    {                                                                          \
        value_ = (default_value_);                                             \
    }

bool LOAD_OBJ(
    const std::string& path_,
    std::function<bool(uint32_t,
                       uint16_t,
                       bitsery::Deserializer<InputAdapter>&)> callback);

enum class ClientGameState
{
    Init,
    LoadingMods,
    MainMenu,
    VersionCheck,
    Authenticating,
    Authenticated,
    LoadWorld,
    NotifyServerReady,
    GameLoop,
    ModdingTools,
    AtlasDebug,
};

enum class SaveType
{
    Normal,
    Menu,
    Test,
    Scenario,  // test scenario, never saved
};

namespace tim
{
const extern boost::posix_time::ptime epoch;

typedef boost::posix_time::ptime Timepoint;
typedef boost::posix_time::time_duration Duration;

inline Timepoint getCurrentTimeU()
{
    return boost::posix_time::microsec_clock::local_time();
}

inline long durationU(Timepoint t1, Timepoint t2)
{
    return (t2 - t1).total_microseconds();
}

inline long nowU()
{
    return durationU(epoch, getCurrentTimeU());
}

}  // namespace tim


namespace sec
{

inline std::string uuid()
{
    boost::uuids::uuid uuid = boost::uuids::random_generator()();
    return std::string(uuid.begin(), uuid.end());
}

}  // namespace sec

namespace YAML
{
template <> struct convert<vec2>
{
    static Node encode(const vec2& v)
    {
        Node node;
        node.push_back(v.x);
        node.push_back(v.y);
        return node;
    }

    static bool decode(const Node& node, vec2& v)
    {
        if (!node.IsSequence() || node.size() != 2)
            return false;
        v.x = node[0].as<float>();
        v.y = node[1].as<float>();
        return true;
    }
};
}  // namespace YAML

/*template <> struct fmt::formatter<vector<string>>
{
    constexpr auto parse(fmt::format_parse_context& ctx)
    {
        return ctx.begin();
    }
    template <typename FormatContext>
    auto format(const vector<string>& strings, FormatContext& ctx) const
    {
        std::string joined;
        for (size_t i = 0; i < strings.size(); ++i)
        {
            joined += strings[i];
            if (i + 1 < strings.size())
                joined += ", ";
        }
        return fmt::format_to(ctx.out(), "[{}]", joined);
    }
};*/

// Bitsery finds serialize(S&, T&) via ADL on T. glm::vec2 lives in namespace
// glm, so these overloads must be in glm — global EXT_SER(vec2) is not visible
// to bitsery::details::HasSerializeFunction.
namespace glm
{
template <typename S> void serialize(S& s, vec2& o)
{
    s.value4b(o.x);
    s.value4b(o.y);
}
template <typename D> void deserialize(D& s, vec2& o)
{
    s.value4b(o.x);
    s.value4b(o.y);
}
template <typename S> void serialize(S& s, vec3& o)
{
    s.value4b(o.x);
    s.value4b(o.y);
    s.value4b(o.z);
}
template <typename D> void deserialize(D& s, vec3& o)
{
    s.value4b(o.x);
    s.value4b(o.y);
    s.value4b(o.z);
}
template <typename S> void serialize(S& s, vec4& o)
{
    s.value4b(o.x);
    s.value4b(o.y);
    s.value4b(o.z);
    s.value4b(o.w);
}
template <typename D> void deserialize(D& s, vec4& o)
{
    s.value4b(o.x);
    s.value4b(o.y);
    s.value4b(o.z);
    s.value4b(o.w);
}
}  // namespace glm

// Bitsery ADL note:
// std::vector lives in namespace std, so generic serialize/deserialize
// overloads for vectors must be discoverable from std during ADL.
namespace std
{
template <typename S, typename T, typename Allocator>
void serialize(S& s, vector<T, Allocator>& o)
{
    s.container(o, std::numeric_limits<std::size_t>::max());
}

template <typename D, typename T, typename Allocator>
void deserialize(D& d, vector<T, Allocator>& o)
{
    d.container(o, std::numeric_limits<std::size_t>::max());
}
}  // namespace std


namespace smath
{

inline float degToRad(float deg)
{
    return deg * M_PI / 180.0f;
}

inline float radToDeg(float rad)
{
    return rad * 180.0f / M_PI;
}

inline float between(float d, float min, float max)
{
    return d >= min && d <= max;
}

inline float angleError(float target, float current)
{
    float error = fmodf(target - current + M_PI, 2.0f * M_PI);
    if (error < 0)
        error += 2.0f * M_PI;
    return error - M_PI;
}

/** True if [min, max] covers the full circle, i.e. does not restrict anything. */
inline bool isFullCircle(float min, float max)
{
    return max - min >= 2.0f * M_PIf - 1e-4f;
}

/**
 * Restrict an angle to [min, max], with -pi <= min <= 0 <= max <= pi.
 * Out of range angles snap to the limit that is closer on the circle.
 * The result is wrapped to [-pi, pi], unless the range is the full circle.
 */
inline float angleLimit(float angle, float min, float max)
{
    if (isFullCircle(min, max))
    {
        return angle;
    }
    const float wrapped = angleError(angle, 0.0f);
    if (wrapped >= min && wrapped <= max)
    {
        return wrapped;
    }
    return fabsf(angleError(wrapped, min)) < fabsf(angleError(wrapped, max))
               ? min
               : max;
}

/** True if the angle is inside [min, max], see angleLimit(). */
inline bool angleInLimits(float angle, float min, float max)
{
    return fabsf(angleError(angle, angleLimit(angle, min, max))) < 1e-4f;
}

inline float angleClamp(float angle)
{
    if (angle > 2 * M_PIf)
    {
        return angle - 2 * M_PIf;
    }
    else if (angle < 0.0f)
    {
        return angle + 2 * M_PIf;
    }
    return angle;
}

// Rotate a 2D vector by `radians` in the **world plane** (X right, Y down).
// Positive angle is **clockwise** (screen-space), matching `Transform::rot`
// and the SDF / tex-rect vertex shaders (same cos/sin matrix).
inline vec2 rotateVec2(const vec2& v, float s, float c)
{
    return vec2(c * v.x - s * v.y, s * v.x + c * v.y);
}

inline vec2 rotateVec2(const vec2& v, float radians)
{
    return rotateVec2(v, std::sin(radians), std::cos(radians));
}

inline vec2 perpVec2(vec2 vec)
{
    return vec2(-vec.y, vec.x);
}

inline float min(float a, float b, float c)
{
    return std::min(a, std::min(b, c));
}

typedef vec4 Rect;

inline bool intersectsRect(const Rect& rect1, const Rect& rect2)
{
    return rect1.x < rect2.z && rect1.z > rect2.x && rect1.y < rect2.w
           && rect1.w > rect2.y;
}

inline bool pointInsideRect(const vec2& point, const Rect& rect)
{
    return point.x >= rect.x && point.x <= rect.z && point.y >= rect.y
           && point.y <= rect.w;
}

inline vec2 colliderLocalExtents(const vector<vec2>& vertices)
{
    if (vertices.empty())
    {
        return vec2(0.5f, 0.5f);
    }
    vec2 lower = vertices.front();
    vec2 upper = vertices.front();
    for (const vec2& v : vertices)
    {
        lower.x = std::min(lower.x, v.x);
        lower.y = std::min(lower.y, v.y);
        upper.x = std::max(upper.x, v.x);
        upper.y = std::max(upper.y, v.y);
    }
    return upper - lower;
}

inline float approximateInertiaMassFactor(float width, float length)
{
    const float w = std::max(width, 1e-6f);
    const float l = std::max(length, 1e-6f);
    return (w * w + l * l) / 12.0f;
}

inline float approximateInertia(float mass, float width, float length)
{
    const float m = std::max(mass, 1e-6f);
    return m * approximateInertiaMassFactor(width, length);
}

inline glm::vec2 calculateInterceptDirection(glm::vec2 projectilePos,
                                             glm::vec2 targetPos,
                                             glm::vec2 originVelocity,
                                             float projectileExitSpeed,
                                             glm::vec2 targetVelocity)
{
    const glm::vec2 r = targetPos - projectilePos;
    const glm::vec2 v = targetVelocity - originVelocity;

    const float A = glm::dot(v, v) - projectileExitSpeed * projectileExitSpeed;
    const float B = glm::dot(r, v);
    const float C = glm::dot(r, r);

    constexpr float epsilon = 1e-6f;

    float t = -1.0f;

    if (std::abs(A) < epsilon)
    {
        if (std::abs(B) < epsilon)
            return vec2(0.0f, 1.0f);

        t = -C / (2.0f * B);
    }
    else
    {
        const float discriminant = B * B - A * C;

        if (discriminant < 0.0f)
            return vec2(0.0f, 1.0f);

        const float sqrtDiscriminant = std::sqrt(discriminant);

        const float t0 = (-B - sqrtDiscriminant) / A;
        const float t1 = (-B + sqrtDiscriminant) / A;

        if (t0 > epsilon && t1 > epsilon)
            t = std::min(t0, t1);
        else if (t0 > epsilon)
            t = t0;
        else if (t1 > epsilon)
            t = t1;
        else
            return vec2(0.0f, 1.0f);
    }

    const glm::vec2 relativeIntercept = r + v * t;
    const float lenSq = glm::dot(relativeIntercept, relativeIntercept);

    if (lenSq < epsilon * epsilon)
        return vec2(0.0f, 1.0f);

    return relativeIntercept / std::sqrt(lenSq);
}

}  // namespace smath

namespace ctrl
{

typedef struct
{
    float kp;
    float ki;
    float kd;
    float prev_error;
    float integral;
} PID;

void pidInit(PID* pid, float kp, float ki, float kd);
float pidCompute(PID* pid, float dt, float error);

typedef struct
{
    float kp;
    float kd;
    float prev_error;
    float setpoint;
} PD;

void pdInit(PD* pd, float kp, float kd);
float pdCompute(PD* pd, float dt, float error);
/// Same as pdCompute but does not clamp to [-1,1] (for torque limits
/// elsewhere).
float pdComputeUnclamped(PD* pd, float dt, float error);

typedef struct
{
    glm::vec2 kp;
    glm::vec2 ki;
    glm::vec2 kd;
    glm::vec2 prev_error;
    glm::vec2 integral;
} PID2D;

}  // namespace ctrl

EXT_FMT(vec2, "[{}, {}]", o.x, o.y);
EXT_FMT(vec3, "[{}, {}, {}]", o.x, o.y, o.z);
EXT_FMT(vec4, "[{}, {}, {}, {}]", o.x, o.y, o.z, o.w);

namespace fmt
{
template <typename T, typename Allocator>
struct formatter<std::vector<T, Allocator>>
{
    constexpr auto parse(format_parse_context& ctx)
    {
        return ctx.begin();
    }

    template <typename FormatContext>
    auto format(const std::vector<T, Allocator>& v, FormatContext& ctx) const
    {
        auto out = ctx.out();
        *out++ = '[';
        for (std::size_t i = 0; i < v.size(); ++i)
        {
            if (i != 0)
            {
                *out++ = ',';
                *out++ = ' ';
            }
            out = fmt::format_to(out, "{}", v[i]);
        }
        *out++ = ']';
        return out;
    }
};
}  // namespace fmt


namespace sat2d
{
inline void projectOntoAxis(const std::vector<vec2>& poly,
                            const vec2& axis,
                            float& outMin,
                            float& outMax)
{
    outMin = outMax = glm::dot(poly[0], axis);
    for (size_t i = 1; i < poly.size(); ++i)
    {
        const float p = glm::dot(poly[i], axis);
        outMin = std::min(outMin, p);
        outMax = std::max(outMax, p);
    }
}

inline vec2 centroid(const std::vector<vec2>& poly)
{
    vec2 sum(0.0f);
    for (const vec2& v : poly)
    {
        sum += v;
    }
    return sum / static_cast<float>(poly.size());
}

// Ray:
//
//     P(t) = origin + dir * t
//
// where dir does not have to be normalized.
// The returned distance is the scalar t such that:
//
//     hitPoint = origin + dir * t
//
// If dir is normalized, t is the actual world-space distance.
//
// Convex polygon only; vertices in consistent winding (CW or CCW).
//
// Returns true if the ray intersects the polygon for:
//     0 <= t <= maxT
//
// If origin is inside the polygon, hitT will be 0.
inline bool rayVsConvex(const vec2& origin,
                        const vec2& dir,
                        float maxT,
                        const std::vector<vec2>& poly,
                        float& hitT,
                        vec2& hitPoint)
{
    const size_t n = poly.size();
    if (n < 3 || maxT < 0.0f)
    {
        return false;
    }
    constexpr float kEps = 1e-6f;
    const float dirLenSq = glm::dot(dir, dir);
    if (dirLenSq < 1e-12f)
    {
        return false;
    }
    float area2 = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        const vec2& a = poly[i];
        const vec2& b = poly[(i + 1) % n];
        area2 += a.x * b.y - b.x * a.y;
    }
    if (std::fabs(area2) < kEps)
    {
        return false;
    }
    const float windingSign = area2 > 0.0f ? 1.0f : -1.0f;
    float tEnter = 0.0f;
    float tExit = maxT;

    for (size_t i = 0; i < n; ++i)
    {
        const vec2& a = poly[i];
        const vec2& b = poly[(i + 1) % n];
        const vec2 edge = b - a;
        const float c0 =
            windingSign
            * (edge.x * (origin.y - a.y) - edge.y * (origin.x - a.x));

        const float cd = windingSign * (edge.x * dir.y - edge.y * dir.x);
        if (std::fabs(cd) < kEps)
        {
            if (c0 < -kEps)
            {
                return false;
            }
            continue;
        }
        const float t = -c0 / cd;
        if (cd > 0.0f)
        {
            // t >= -c0/cd
            tEnter = std::max(tEnter, t);
        }
        else
        {
            // t <= -c0/cd
            tExit = std::min(tExit, t);
        }

        if (tEnter > tExit + kEps)
        {
            return false;
        }
    }
    if (tExit < -kEps || tEnter > maxT + kEps)
    {
        return false;
    }
    hitT = std::max(0.0f, tEnter);

    if (hitT > maxT)
    {
        return false;
    }
    hitPoint = origin + dir * hitT;
    return true;
}


// Convex polygon only; vertices in consistent winding (CW or CCW).
inline bool pointInConvex(const vec2& p, const std::vector<vec2>& poly)
{
    const size_t n = poly.size();
    if (n < 3)
    {
        return false;
    }
    constexpr float kEps = 1e-6f;
    std::optional<int> sign;
    for (size_t i = 0; i < n; ++i)
    {
        const vec2& a = poly[i];
        const vec2& b = poly[(i + 1) % n];
        const float cross =
            (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        if (std::fabs(cross) < kEps)
        {
            continue;
        }
        const int s = cross > 0.0f ? 1 : -1;
        if (!sign)
        {
            sign = s;
        }
        else if (*sign != s)
        {
            return false;
        }
    }
    return true;
}

/** @param hull  around all parts, see gobj::Collider */
inline bool pointInParts(const vec2& p,
                         const std::vector<vec2>& hull,
                         const std::vector<std::vector<vec2>>& parts)
{
    return pointInConvex(p, hull)
           && (parts.size() == 1
               || std::any_of(parts.begin(),
                              parts.end(),
                              [&](const std::vector<vec2>& part)
                              { return pointInConvex(p, part); }));
}

/** First hit of all parts, see rayVsConvex */
inline bool rayVsParts(const vec2& origin,
                       const vec2& dir,
                       float maxT,
                       const std::vector<vec2>& hull,
                       const std::vector<std::vector<vec2>>& parts,
                       float& hitT,
                       vec2& hitPoint)
{
    if (!rayVsConvex(origin, dir, maxT, hull, hitT, hitPoint))
    {
        return false;
    }
    if (parts.size() == 1)
    {
        return true;
    }
    bool hit = false;
    for (const auto& part : parts)
    {
        float t;
        vec2 point;
        if (rayVsConvex(origin, dir, maxT, part, t, point)
            && (!hit || t < hitT))
        {
            hit = true;
            hitT = t;
            hitPoint = point;
        }
    }
    return hit;
}

/** Counterclockwise, without duplicate vertices and vertices inside edges */
inline std::vector<vec2> convexHull(std::vector<vec2> points)
{
    std::sort(points.begin(),
              points.end(),
              [](const vec2& a, const vec2& b)
              { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3)
    {
        return points;
    }
    std::vector<vec2> hull;
    const auto add = [&hull](const vec2& p, size_t minSize)
    {
        while (hull.size() > minSize)
        {
            const vec2 a = hull[hull.size() - 2];
            const vec2 b = hull.back();
            if ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) > 0.0f)
            {
                break;
            }
            hull.pop_back();
        }
        hull.push_back(p);
    };
    for (const vec2& p : points)  // lower side
    {
        add(p, 1);
    }
    const size_t lower = hull.size();
    for (size_t i = points.size() - 1; i-- > 0;)  // upper side
    {
        add(points[i], lower);
    }
    hull.pop_back();  // same as the first
    return hull;
}

inline float convexPolygonArea(const std::vector<vec2>& poly)
{
    const size_t n = poly.size();
    if (n < 3)
    {
        return 0.0f;
    }
    float twice = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        const vec2& v0 = poly[i];
        const vec2& v1 = poly[(i + 1) % n];
        twice += v0.x * v1.y - v0.y * v1.x;
    }
    return 0.5f * std::fabs(twice);
}

inline void translateVertices(const vector<vec2>& vertices,
                              vector<vec2>& translated,
                              const vec2& pos,
                              float c,
                              float s)
{
    const size_t n = vertices.size();
    translated.resize(n);
    for (size_t i = 0; i < n; ++i)
    {
        const vec2& v = vertices[i];
        translated[i].x = c * v.x - s * v.y + pos.x;
        translated[i].y = s * v.x + c * v.y + pos.y;
    }
}

inline void translateVertices(const vector<vec2>& vertices,
                              vector<vec2>& translated,
                              const vec2& pos,
                              float rot)
{
    const float c = cosf(rot);
    const float s = sinf(rot);
    translateVertices(vertices, translated, pos, c, s);
}

inline bool intervalsOverlapOnAxis(const std::vector<vec2>& a,
                                   const std::vector<vec2>& b,
                                   const vec2& axis,
                                   float eps)
{
    float amin;
    float amax;
    float bmin;
    float bmax;
    projectOntoAxis(a, axis, amin, amax);
    projectOntoAxis(b, axis, bmin, bmax);
    return !(amax < bmin - eps || bmax < amin - eps);
}

inline bool testAxesFromPolygon(const std::vector<vec2>& polyA,
                                const std::vector<vec2>& polyB)
{
    constexpr float kEpsLenSq = 1e-12f;
    constexpr float kEpsSep = 1e-6f;

    const size_t n = polyA.size();
    for (size_t i = 0; i < n; ++i)
    {
        const vec2& v0 = polyA[i];
        const vec2& v1 = polyA[(i + 1) % n];
        const vec2 edge = v1 - v0;
        const vec2 axis(-edge.y, edge.x);
        if (glm::dot(axis, axis) < kEpsLenSq)
        {
            continue;
        }
        if (!intervalsOverlapOnAxis(polyA, polyB, axis, kEpsSep))
        {
            return false;
        }
    }
    return true;
}

// Separating axis + minimum penetration (MTV length along chosen unit normal).
// On success, outNormal points from polygon a toward polygon b; outPenetration
// is positive overlap along that normal (world units if vertices are world).
inline bool convexConvexMTV(const std::vector<vec2>& a,
                            const std::vector<vec2>& b,
                            vec2& outNormalAToB,
                            float& outPenetration)
{
    if (a.size() < 3 || b.size() < 3)
    {
        return false;
    }

    constexpr float kEpsLenSq = 1e-12f;
    constexpr float kEpsSep = 1e-6f;

    float minOverlap = std::numeric_limits<float>::max();
    vec2 bestN(1.0f, 0.0f);

    // Edge normals of poly are the possible axes
    const auto considerAxes = [&](const std::vector<vec2>& poly) -> bool
    {
        const size_t n = poly.size();
        for (size_t i = 0; i < n; ++i)
        {
            const vec2& v0 = poly[i];
            const vec2& v1 = poly[(i + 1) % n];
            const vec2 edge = v1 - v0;
            const vec2 axis(-edge.y, edge.x);
            const float lenSq = glm::dot(axis, axis);
            if (lenSq < kEpsLenSq)
            {
                continue;
            }
            const vec2 unitAxis = axis * glm::inversesqrt(lenSq);

            float amin;
            float amax;
            float bmin;
            float bmax;
            projectOntoAxis(a, unitAxis, amin, amax);
            projectOntoAxis(b, unitAxis, bmin, bmax);
            // Distance to push b out of a, along and against the axis. Also
            // correct if one polygon is completely inside of the other.
            const float along = amax - bmin;
            const float against = bmax - amin;
            const float ov = std::min(along, against);
            if (ov < kEpsSep)
            {
                return false;
            }
            if (ov < minOverlap)
            {
                minOverlap = ov;
                bestN = along <= against ? unitAxis : -unitAxis;
            }
        }
        return true;
    };

    if (!considerAxes(a) || !considerAxes(b))
    {
        return false;
    }

    if (minOverlap >= std::numeric_limits<float>::max() * 0.5f)
    {
        return false;
    }

    outNormalAToB = bestN;
    outPenetration = minOverlap;
    return true;
}

struct ContactPoints
{
    vec2 points[2];
    int count = 0;
};

struct ContactEdge
{
    vec2 v0;
    vec2 v1;
    vec2 support;  // vertex furthest along the search direction
};

/** Edge which faces dir. Works for any winding and duplicate vertices. */
inline ContactEdge findContactEdge(const std::vector<vec2>& poly,
                                   const vec2& dir)
{
    const size_t n = poly.size();
    size_t best = 0;
    float bestDist = glm::dot(poly[0], dir);
    for (size_t i = 1; i < n; ++i)
    {
        const float dist = glm::dot(poly[i], dir);
        if (dist > bestDist)
        {
            bestDist = dist;
            best = i;
        }
    }
    const vec2 support = poly[best];
    // Of both adjacent edges, take the one more perpendicular to dir
    ContactEdge edge{.v0 = support, .v1 = support, .support = support};
    float bestSlope = std::numeric_limits<float>::max();
    for (const size_t step : {size_t(1), n - 1})
    {
        size_t i = best;
        for (size_t k = 1; k < n; ++k)
        {
            i = (i + step) % n;
            const vec2 diff = poly[i] - support;
            const float len2 = glm::dot(diff, diff);
            if (len2 < 1e-8f)
            {
                continue;  // duplicate vertex
            }
            const float slope =
                std::fabs(glm::dot(diff, dir)) * glm::inversesqrt(len2);
            if (slope < bestSlope)
            {
                bestSlope = slope;
                edge.v1 = poly[i];
            }
            break;
        }
    }
    return edge;
}

/**
 * Points where two overlapping convex polygons touch: one if a corner hits, two
 * if edges lie on each other. normal: result of convexConvexMTV.
 */
inline ContactPoints convexContactPoints(const std::vector<vec2>& a,
                                         const std::vector<vec2>& b,
                                         const vec2& normal)
{
    const ContactEdge edgeA = findContactEdge(a, normal);
    const ContactEdge edgeB = findContactEdge(b, -normal);
    const vec2 lenA = edgeA.v1 - edgeA.v0;
    const vec2 lenB = edgeB.v1 - edgeB.v0;
    const float dA = glm::dot(lenA, lenA);
    const float dB = glm::dot(lenB, lenB);
    if (dA < 1e-8f || dB < 1e-8f)
    {
        return {.points = {edgeB.support}, .count = 1};
    }

    // Reference: edge which is more perpendicular to the normal. The edge of
    // the other polygon is clipped to it.
    const bool refIsA = std::fabs(glm::dot(lenA, normal)) * std::sqrt(dB)
                        <= std::fabs(glm::dot(lenB, normal)) * std::sqrt(dA);
    const ContactEdge& ref = refIsA ? edgeA : edgeB;
    const ContactEdge& inc = refIsA ? edgeB : edgeA;
    const vec2 outward = refIsA ? normal : -normal;
    const vec2 along = glm::normalize(ref.v1 - ref.v0);
    const float lo = glm::dot(ref.v0, along);
    const float hi = glm::dot(ref.v1, along);

    const float s0 = glm::dot(inc.v0, along);
    const float s1 = glm::dot(inc.v1, along);
    float t0 = 0.0f;
    float t1 = 1.0f;
    if (std::fabs(s1 - s0) > 1e-6f)
    {
        const float tLo = (lo - s0) / (s1 - s0);
        const float tHi = (hi - s0) / (s1 - s0);
        t0 = std::max(t0, std::min(tLo, tHi));
        t1 = std::min(t1, std::max(tLo, tHi));
    }
    ContactPoints res;
    if (t0 <= t1)
    {
        const float surface = glm::dot(ref.support, outward);
        for (const float t : {t0, t1})
        {
            const vec2 p = inc.v0 + (inc.v1 - inc.v0) * t;
            // Only the part which is below the reference surface
            if (glm::dot(p, outward) <= surface + 1e-4f)
            {
                res.points[res.count++] = p;
            }
        }
        if (res.count == 2)
        {
            const vec2 diff = res.points[1] - res.points[0];
            res.count = glm::dot(diff, diff) < 1e-6f ? 1 : 2;
        }
    }
    if (res.count == 0)
    {
        res.points[res.count++] = inc.support;
    }
    return res;
}

inline bool convexConvex(const std::vector<vec2>& a, const std::vector<vec2>& b)
{
    vec2 n;
    float pen;
    return convexConvexMTV(a, b, n, pen);
}

// inline bool pointInConvexPolygon(const vec2& point,
//                                  const std::vector<vec2>& polygon)
// {
//     if (polygon.size() < 3)
//     {
//         return false;
//     }

//     constexpr float kEps = 1e-6f;

//     bool positive = false;
//     bool negative = false;

//     for (size_t i = 0; i < polygon.size(); ++i)
//     {
//         const vec2& a = polygon[i];
//         const vec2& b = polygon[(i + 1) % polygon.size()];

//         const vec2 edge = b - a;
//         const vec2 rel = point - a;

//         const float cross = edge.x * rel.y - edge.y * rel.x;

//         if (cross > kEps)
//             positive = true;
//         else if (cross < -kEps)
//             negative = true;
//         else
//             return false;  // On edge

//         if (positive && negative)
//             return false;
//     }

//     return true;
// }

}  // namespace sat2d

struct game_entity
{
    using entity_type = std::uint32_t;

    std::uint32_t value{};

    constexpr game_entity() = default;
    constexpr game_entity(std::uint32_t value) : value{value} {}

    constexpr operator std::uint32_t() const noexcept
    {
        return value;
    }

    constexpr bool operator==(const game_entity&) const = default;
};

struct game_entity_traits
{
    using value_type = game_entity;
    using entity_type = std::uint32_t;
    using version_type = std::uint8_t;

    // lower 24 bits = entity index
    static constexpr entity_type entity_mask = 0x00FFFFFF;

    // 8 bits = version
    static constexpr entity_type version_mask = 0xFF;
};

namespace entt
{

template <>
struct entt_traits<game_entity> : basic_entt_traits<game_entity_traits>
{
    static constexpr std::size_t page_size = ENTT_SPARSE_PAGE;
};

}  // namespace entt

using Registry = entt::basic_registry<game_entity>;

struct GenericHandle
{
    static constexpr GenericHandle Invalid()
    {
        return {0, 0};
    }
    uint16_t idx;
    uint16_t gen;

    bool operator==(const GenericHandle& other) const
    {
        return idx == other.idx && gen == other.gen;
    }
    bool operator!=(const GenericHandle& other) const
    {
        return !(*this == other);
    }
};

struct GenericHandle32
{
    static constexpr GenericHandle32 Invalid()
    {
        return {0, 0};
    }
    uint32_t idx;
    uint16_t gen;

    bool operator==(const GenericHandle32& other) const
    {
        return idx == other.idx && gen == other.gen;
    }
    bool operator!=(const GenericHandle32& other) const
    {
        return !(*this == other);
    }
};

using Predicate = std::function<int(int)>;

static inline void ltrim(std::string& str, Predicate const& pred = isspace)
{
    str.erase(str.begin(), std::find_if_not(str.begin(), str.end(), pred));
}

static inline void rtrim(std::string& str, Predicate const& pred = isspace)
{
    str.erase((std::find_if_not(str.rbegin(), str.rend(), pred)).base(),
              str.end());
}

static inline void trim(std::string& str, Predicate const& pred = isspace)
{
    ltrim(str, pred);
    rtrim(str, pred);
}

inline std::vector<std::string> split(const std::string& s, bool tr = false)
{
    std::vector<std::string> result;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ','))
    {
        if (tr)
            trim(item);
        result.push_back(item);
    }
    return result;
}

bool tryParseFloat(const string& text, float& outValue);
bool tryParseInt(const string& text, int& outValue);
void floatToString(float value, string& outText, int precision = 2);
void intToString(int value, string& outText);
constexpr string emptyString = "";

#define SER_GENERIC_HANDLE                                                     \
    S2b(o.idx);                                                                \
    S2b(o.gen);
EXT_SER(GenericHandle, SER_GENERIC_HANDLE)
EXT_DES(GenericHandle, SER_GENERIC_HANDLE)

EXT_FMT(GenericHandle, "({}, {})", o.idx, o.gen);

#define SER_GENERIC_HANDLE_32                                                  \
    S4b(o.idx);                                                                \
    S2b(o.gen);
EXT_SER(GenericHandle32, SER_GENERIC_HANDLE_32)
EXT_DES(GenericHandle32, SER_GENERIC_HANDLE_32)

EXT_FMT(GenericHandle32, "({}, {})", o.idx, o.gen);

template <typename T, typename Pred>
typename std::vector<T>::iterator
insert_sorted(std::vector<T>& vec, T const& item, Pred pred)
{
    return vec.insert(std::upper_bound(vec.begin(), vec.end(), item, pred),
                      item);
}


#define ENUM_BIN_OPS(enum_name)                                                \
    inline constexpr enum_name operator&(enum_name x, enum_name y)             \
    {                                                                          \
        return static_cast<enum_name>(static_cast<int>(x)                      \
                                      & static_cast<int>(y));                  \
    }                                                                          \
    inline constexpr enum_name operator|(enum_name x, enum_name y)             \
    {                                                                          \
        return static_cast<enum_name>(static_cast<int>(x)                      \
                                      | static_cast<int>(y));                  \
    }                                                                          \
    inline constexpr enum_name operator^(enum_name x, enum_name y)             \
    {                                                                          \
        return static_cast<enum_name>(static_cast<int>(x)                      \
                                      ^ static_cast<int>(y));                  \
    }                                                                          \
    inline constexpr enum_name operator~(enum_name x)                          \
    {                                                                          \
        return static_cast<enum_name>(~static_cast<int>(x));                   \
    }                                                                          \
    inline enum_name& operator&=(enum_name& x, enum_name y)                    \
    {                                                                          \
        x = x & y;                                                             \
        return x;                                                              \
    }                                                                          \
    inline enum_name& operator|=(enum_name& x, enum_name y)                    \
    {                                                                          \
        x = x | y;                                                             \
        return x;                                                              \
    }                                                                          \
    inline enum_name& operator^=(enum_name& x, enum_name y)                    \
    {                                                                          \
        x = x ^ y;                                                             \
        return x;                                                              \
    }

namespace gfx
{
constexpr float kTexturePixelToWorld = 0.15f;

enum class GameViewMode : uint8_t
{
    ThirdPerson,
    Map,
    Menu,
    AtlasDebug,
    ModdingTools,
    Count,
    Connecting,
};

#define SER_GMV S1b(*(uint8_t*)&o);
EXT_SER(GameViewMode, SER_GMV)
EXT_DES(GameViewMode, SER_GMV)

}  // namespace gfx


namespace bitn
{
inline uint bit_set(uint number, uint n)
{
    return number | ((uint)1 << n);
}
inline uint bit_clear(uint number, uint n)
{
    return number & ~((uint)1 << n);
}
inline uint toggle(uint number, uint n)
{
    return number ^ ((uint)1 << n);
}
inline uint set_to(uint number, uint n, bool x)
{
    return (number & ~((uint)1 << n)) | ((uint)x << n);
}
inline bool check(uint number, uint n)
{
    return (number >> n) & (uint)1;
}
}  // namespace bitn
namespace bitm
{
inline uint set(uint number, uint mask)
{
    return number | mask;
}
inline uint clear(uint number, uint mask)
{
    return number & ~mask;
}
inline uint toggle(uint number, uint mask)
{
    return number ^ mask;
}
inline uint set_to(uint number, uint mask, bool x)
{
    return x ? (number | mask) : (number & ~mask);
}
inline bool check(uint number, uint mask)
{
    return (number & mask) != 0;
}
}  // namespace bitm


/**
 * History of samples, has to cover the render delay: DEPTH * sample interval.
 * If T has a MAX_EXTRAPOLATION [us], the last movement continues for this time
 * when the next sample is late. Otherwise there is no result.
 */
template <class T, uint8_t DEPTH = 5> class InterpolData
{
  public:
    void addSample(const T& sample, long ts, int minDt = 0)
    {
        if (minDt > 0 && timestamps[newest] > ts - minDt)
        {
            return;
        }
        if (timestamps[newest] - ts > MAX_REORDER_TIME)
        {
            // Not a reordered packet, the clock of the server was changed
            clear();
        }
        if (ts == timestamps[newest])
        {
            history[newest] = sample;
            return;
        }
        uint8_t i = next(newest);
        if (ts < timestamps[newest])
        {
            // Reordered packet, keep the history sorted
            if (ts <= timestamps[i])
            {
                return;
            }
            newest = i;
            for (int n = 0; n < DEPTH - 1 && timestamps[previous(i)] > ts; ++n)
            {
                history[i] = history[previous(i)];
                timestamps[i] = timestamps[previous(i)];
                i = previous(i);
            }
        }
        else
        {
            newest = i;
        }
        history[i] = sample;
        timestamps[i] = ts;
    }
    bool interpolate(long time,
                     T& t,
                     const T::ExtraParam& extraParam,
                     bool relaxed = false) const
    {
        if (time > timestamps[newest])
        {
            return extrapolate(time, t, extraParam);
        }
        uint8_t p = newest;
        uint8_t n = newest;
        uint8_t i = 0;
        while (time < timestamps[p])
        {
            if (i++ == DEPTH - 1)
            {
                if (relaxed)
                {
                    n = newest;
                    p = previous(n);
                    break;
                }
                else
                {
                    return false;
                }
            }
            n = p;
            p = previous(p);
        }
        float alpha;
        if (timestamps[p] == 0)
        {
            if (relaxed)
            {
                t = history[n];
                return true;
            }
            else
            {
                return false;
            }
        }
        else if (n == p)
        {
            // Exactly the newest sample
            t = history[p];
            return true;
        }
        else
        {
            alpha = (float)(time - timestamps[p])
                    / (float)(timestamps[n] - timestamps[p]);
            t = history[p].mix(history[n], alpha, extraParam);
            return true;
        }
    }
    long newestTime() const
    {
        return timestamps[newest];
    }
    bool hasRecentData(long time)
    {
        return timestamps[newest] > time;
    }
    T latest() const
    {
        return history[newest];
    }
    void clear()
    {
        for (int i = 0; i < DEPTH; ++i)
        {
            timestamps[i] = 0;
        }
    }

  private:
    static constexpr long MAX_REORDER_TIME = 10000000;  // [us]

    bool
    extrapolate(long time, T& t, const typename T::ExtraParam& extraParam) const
    {
        if constexpr (requires { T::MAX_EXTRAPOLATION; })
        {
            const uint8_t p = previous(newest);
            if (timestamps[p] == 0
                || time - timestamps[newest] > T::MAX_EXTRAPOLATION)
            {
                return false;
            }
            const float alpha = (float)(time - timestamps[p])
                                / (float)(timestamps[newest] - timestamps[p]);
            t = history[p].mix(history[newest], alpha, extraParam);
            return true;
        }
        else
        {
            return false;
        }
    }

    uint8_t next(uint8_t i) const
    {
        return (i + 1) % DEPTH;
    }

    uint8_t previous(uint8_t i) const
    {
        return (i + DEPTH - 1) % DEPTH;
    }
    long timestamps[DEPTH] = {0};
    T history[DEPTH];
    uint8_t newest = 0;
};

// Do not `using smath::Rect` at file scope: macOS SDK (MacTypes.h) defines a
// global `struct Rect`; a using-declaration would collide with Carbon's type.

#endif