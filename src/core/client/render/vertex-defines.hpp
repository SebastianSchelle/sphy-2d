#ifndef VERTEX_DEFINES_HPP
#define VERTEX_DEFINES_HPP

#include "std-inc.hpp"
#include <bgfx/bgfx.h>
#include <bx/math.h>

namespace gfx
{

struct VertexSpine
{
    float x;
    float y;
    uint32_t rgba;
    float u;
    float v;
    float lay;

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 3, bgfx::AttribType::Float)
            .end();
    }

    static bgfx::VertexLayout ms_decl;
};

struct VertexPosColTex
{
    float x;
    float y;
    uint32_t rgba;
    float u;
    float v;

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
            .end();
    }

    static bgfx::VertexLayout ms_decl;
};

struct PosVertex
{
    float m_x;
    float m_y;

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .end();
    };

    static bgfx::VertexLayout ms_decl;
};

struct PosColorVertex
{
    float m_x;
    float m_y;
    uint32_t m_abgr;

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .end();
    };

    static bgfx::VertexLayout ms_decl;
};

struct PosColorShapeVertex
{
    float offsetX, offsetY;  // Unrotated half-size offset (GPU rotates)
    float u, v;              // Local shape space (-1..1)
    uint32_t rgba;           // Color
    float shapeType;         // 0=tri,1=rect,2=circle,3=line
    float thicknessX;  // outline thickness for rect X (local), or thickness for
                       // circle
    float thicknessY;  // outline thickness for rect Y (local); separate attr so
                       // .z is reliable
    float centerX, centerY;  // Shape center (world)
    float rotationRad;       // Rotation in radians (applied on GPU)
    float zIndex;  // Depth ordering (clip Z, same convention as drawTexRect)

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord1, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord2, 1, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord3, 4, bgfx::AttribType::Float)
            .end();
    };

    static bgfx::VertexLayout ms_decl;
};

/** Lengths are in beam widths, see shader/beam */
struct BeamVertex
{
    float x, y;           // world
    uint32_t rgba;        // alpha is not used, see power
    float along, across;  // position relative to the start of the beam
    float length;
    float seed;    // each beam has other irregularities
    float power;   // amount of light
    float hit;     // 1: ends at an object, 0: in empty space
    float extent;  // distance from the beam to the border of the drawn area

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord1, 3, bgfx::AttribType::Float)
            .end();
    };

    static bgfx::VertexLayout ms_decl;
};

struct WeldVertex
{
    float x, y;  // world
    uint32_t rgba;
    float localX, localY;  // relative to the contact, +y: away from the hull
    float seed;            // each one has other sparks
    float extent;          // half size of the drawn area

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
            .end();
    };

    static bgfx::VertexLayout ms_decl;
};

/** Lengths are in pixels at display scale 1, see shader/selection */
struct SelectionVertex
{
    float x, y;  // world
    uint32_t rgba;
    float localX, localY;  // relative to the center of the frame
    float halfWidth, halfHeight;
    float hull, shield;  // 0..1, shield is negative if there is none
    float selected;      // 1, 0: only hovered
    float iconLayer;
    float iconU, iconV, iconUSize, iconVSize;
    float iconWidth, iconHeight;

    static void init()
    {
        ms_decl.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord1, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord2, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord3, 2, bgfx::AttribType::Float)
            .end();
    };

    static bgfx::VertexLayout ms_decl;
};

}  // namespace gfx

#endif  // VERTEX_DEFINES_HPP
