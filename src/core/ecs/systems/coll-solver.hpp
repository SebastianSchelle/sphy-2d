#ifndef COLL_SOLVER_HPP
#define COLL_SOLVER_HPP

#include <algorithm>
#include <std-inc.hpp>

/**
 * Collision response for rigid bodies with rotation.
 *
 * Sequential impulses: Every contact point stops the approaching movement at
 * that point (normal) and the sliding along the surface (friction). Impulses
 * are accumulated over the iterations, so that later iterations can correct
 * earlier ones if a body touches multiple others.
 */
namespace ecs::solver
{

constexpr int kIterations = 8;
/** Contacts approaching slower than this do not bounce [m/s] */
constexpr float kMinBounceSpeed = 0.5f;
/** Overlap that is not corrected, keeps resting contacts stable [m] */
constexpr float kPenetrationSlop = 0.01f;
/** Part of the overlap which is corrected per tick */
constexpr float kPenetrationCorrection = 0.4f;

struct Params
{
    float friction = 0.2f;
    /** Collisions do not spin up bodies above this [rad/s] */
    float maxRotVel = 6.0f;
};

/** Defaults: immovable body */
struct Body
{
    vec2 pos = {0.0f, 0.0f};  // center of rotation
    vec2* vel = nullptr;
    float* rotVel = nullptr;
    float invMass = 0.0f;
    float invInertia = 0.0f;

    static Body
    dynamic(const vec2& pos, vec2& vel, float& rotVel, float mass, float inertia)
    {
        return {.pos = pos,
                .vel = &vel,
                .rotVel = &rotVel,
                .invMass = mass > 0.0f ? 1.0f / mass : 0.0f,
                .invInertia = inertia > 0.0f ? 1.0f / inertia : 0.0f};
    }
};

inline float cross(const vec2& a, const vec2& b)
{
    return a.x * b.y - a.y * b.x;
}

class Constraint
{
  public:
    /** normal: unit vector from a to b */
    Constraint(const Body& a,
               const Body& b,
               const vec2& normal,
               const sat2d::ContactPoints& contact,
               float restitution,
               const Params& params)
        : a(a), b(b), normal(normal), tangent(-normal.y, normal.x),
          count(contact.count), params(params),
          maxRotA(rotLimit(a, params)), maxRotB(rotLimit(b, params))
    {
        for (int i = 0; i < count; ++i)
        {
            Point& p = points[i];
            p.ra = contact.points[i] - a.pos;
            p.rb = contact.points[i] - b.pos;
            p.massN = effectiveMass(p, normal);
            p.massT = effectiveMass(p, tangent);
            const float approach = glm::dot(relativeVel(p), normal);
            if (-approach > impactSpeed)
            {
                impactSpeed = -approach;
                impactEnergy = 0.5f * p.massN * approach * approach;
            }
            p.bounce =
                approach < -kMinBounceSpeed ? -restitution * approach : 0.0f;
        }
    }

    void solve()
    {
        for (int i = 0; i < count; ++i)
        {
            Point& p = points[i];
            const float maxFriction = params.friction * p.impulseN;
            const float jT = -p.massT * glm::dot(relativeVel(p), tangent);
            const float newT =
                std::clamp(p.impulseT + jT, -maxFriction, maxFriction);
            apply(p, tangent * (newT - p.impulseT));
            p.impulseT = newT;
        }
        for (int i = 0; i < count; ++i)
        {
            Point& p = points[i];
            const float jN =
                -p.massN * (glm::dot(relativeVel(p), normal) - p.bounce);
            // Contacts only push
            const float newN = std::max(p.impulseN + jN, 0.0f);
            apply(p, normal * (newN - p.impulseN));
            p.impulseN = newN;
        }
    }

    /** Approaching speed before the collision, 0 if separating */
    float getImpactSpeed() const
    {
        return impactSpeed;
    }
    /** Kinetic energy of the approaching movement */
    float getImpactEnergy() const
    {
        return impactEnergy;
    }

    /** After the last iteration of all constraints */
    void limitRotation()
    {
        if (a.rotVel)
        {
            *a.rotVel = std::clamp(*a.rotVel, -maxRotA, maxRotA);
        }
        if (b.rotVel)
        {
            *b.rotVel = std::clamp(*b.rotVel, -maxRotB, maxRotB);
        }
    }

  private:
    struct Point
    {
        vec2 ra;  // from center of a to the contact
        vec2 rb;
        float massN = 0.0f;
        float massT = 0.0f;
        float bounce = 0.0f;  // desired separation speed
        float impulseN = 0.0f;
        float impulseT = 0.0f;
    };

    static float rotLimit(const Body& body, const Params& params)
    {
        return body.rotVel
                   ? std::max(params.maxRotVel, std::abs(*body.rotVel))
                   : params.maxRotVel;
    }

    float effectiveMass(const Point& p, const vec2& dir) const
    {
        const float ca = cross(p.ra, dir);
        const float cb = cross(p.rb, dir);
        const float k = a.invMass + b.invMass + ca * ca * a.invInertia
                        + cb * cb * b.invInertia;
        return k > 0.0f ? 1.0f / k : 0.0f;
    }

    static vec2 velAt(const Body& body, const vec2& r)
    {
        return body.vel ? *body.vel + *body.rotVel * vec2(-r.y, r.x)
                        : vec2(0.0f, 0.0f);
    }

    vec2 relativeVel(const Point& p) const
    {
        return velAt(b, p.rb) - velAt(a, p.ra);
    }

    void apply(const Point& p, const vec2& impulse)
    {
        if (a.vel)
        {
            *a.vel -= impulse * a.invMass;
            *a.rotVel -= cross(p.ra, impulse) * a.invInertia;
        }
        if (b.vel)
        {
            *b.vel += impulse * b.invMass;
            *b.rotVel += cross(p.rb, impulse) * b.invInertia;
        }
    }

    Body a;
    Body b;
    vec2 normal;
    vec2 tangent;
    int count;
    Point points[2];
    float impactSpeed = 0.0f;
    float impactEnergy = 0.0f;
    Params params;
    float maxRotA;
    float maxRotB;
};

inline void solve(vector<Constraint>& constraints)
{
    for (int i = 0; i < kIterations; ++i)
    {
        for (auto& constraint : constraints)
        {
            constraint.solve();
        }
    }
    for (auto& constraint : constraints)
    {
        constraint.limitRotation();
    }
}

/**
 * Movements that reduce the overlap. The lighter body moves further, immovable
 * bodies stay in place.
 */
inline void separate(float invMassA,
                     float invMassB,
                     const vec2& normal,
                     float penetration,
                     vec2& moveA,
                     vec2& moveB)
{
    moveA = moveB = vec2(0.0f, 0.0f);
    const float invMass = invMassA + invMassB;
    const float depth = penetration - kPenetrationSlop;
    if (invMass <= 0.0f || depth <= 0.0f)
    {
        return;
    }
    const vec2 move = normal * (kPenetrationCorrection * depth / invMass);
    moveA = -move * invMassA;
    moveB = move * invMassB;
}

}  // namespace ecs::solver

#endif
