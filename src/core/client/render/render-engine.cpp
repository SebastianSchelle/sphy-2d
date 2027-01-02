#include "render-engine.hpp"
#include "bgfx/bgfx.h"
#include "config-manager.hpp"
#include "logging.hpp"
#include "shader.hpp"
#include "spine-integration.hpp"
#include "std-inc.hpp"
#include "texture.hpp"
#include "vertex-defines.hpp"
#include "world-def.hpp"
#include <algorithm>

namespace gfx
{

// UI images (Rml LoadTexture): linear filtering + mips.
static constexpr uint32_t kSpriteSamplerFlags = BGFX_SAMPLER_UVW_CLAMP;

// Rml glyph sheets: mip 0 only, point sampling for crisp text.
static constexpr uint32_t kFontSamplerFlags =
    BGFX_SAMPLER_UVW_CLAMP | BGFX_SAMPLER_POINT;

// Tex rects: point sampling avoids bilinear pulling atlas neighbors (black
// fringe).
static constexpr uint32_t kTexRectSamplerFlags =
    BGFX_SAMPLER_UVW_CLAMP | BGFX_SAMPLER_POINT;

static_assert(
    sizeof(TexRectData) % 16 == 0,
    "TexRectData stride must be a multiple of 16 for bgfx instancing");
static_assert(
    sizeof(ParticleInstance) % 16 == 0,
    "ParticleInstance stride must be a multiple of 16 for bgfx instancing");

bgfx::VertexLayout VertexPosColTex::ms_decl;
bgfx::VertexLayout PosVertex::ms_decl;
bgfx::VertexLayout PosColorVertex::ms_decl;
bgfx::VertexLayout PosColorShapeVertex::ms_decl;
bgfx::VertexLayout BeamVertex::ms_decl;
bgfx::VertexLayout VertexSpine::ms_decl;
bgfx::VertexLayout SelectionVertex::ms_decl;

static const PosVertex vertRectangle[] = {{-0.5f, -0.5f},
                                          {0.5f, -0.5f},
                                          {-0.5f, 0.5f},
                                          {0.5f, 0.5f}};
static const uint16_t indRectangle[] = {2, 1, 0, 3, 1, 2};

static const PosVertex vertFullScreenTriangles[] = {{-1.0f, -1.0f},
                                                    {1.0f, -1.0f},
                                                    {-1.0f, 1.0f},
                                                    {1.0f, 1.0f}};
static const uint16_t indFullScreenTriangles[] = {2, 1, 0, 3, 1, 2};

namespace
{

struct ViewCamMoveBinding
{
    GameViewMode mode;
    const char* uiKey;
    ZoomPanCfg defaults;
};

ZoomPanCfg loadZoomPanCfg(cfg::ConfigManager& config,
                          const ViewCamMoveBinding& binding)
{
    const ZoomPanCfg& d = binding.defaults;
    ZoomPanCfg cfg{};
    cfg.zoomStep = CFG_FLOAT(
        config, d.zoomStep, "ui", binding.uiKey, "cam-movement", "zoom-step");
    cfg.maxZoom = CFG_FLOAT(
        config, d.maxZoom, "ui", binding.uiKey, "cam-movement", "zoom-max");
    cfg.minZoom = CFG_FLOAT(
        config, d.minZoom, "ui", binding.uiKey, "cam-movement", "zoom-min");
    cfg.panSpeed = CFG_FLOAT(
        config, d.panSpeed, "ui", binding.uiKey, "cam-movement", "pan-speed");
    return cfg;
}

constexpr ViewCamMoveBinding kViewCamMoveBindings[] = {
    {GameViewMode::ThirdPerson, "third-person", {1.1f, 10.0f, 1.0f, 10.0f}},
    {GameViewMode::Map, "tactical-map", {1.1f, 7.0f, 0.07f, 10.0f}},
    {GameViewMode::ModdingTools, "modding-tools", {1.1f, 30.0f, 0.01f, 5.0f}},
};

}  // namespace


Geometry::Geometry(const void* vertexData,
                   size_t vDatSize,
                   const void* indexData,
                   size_t iDatSize,
                   bgfx::VertexLayout& vertLayout,
                   bool use32BitIndices)
{
    vbh =
        bgfx::createVertexBuffer(bgfx::copy(vertexData, vDatSize), vertLayout);
    uint32_t flags = use32BitIndices ? BGFX_BUFFER_INDEX32 : 0;
    ibh = bgfx::createIndexBuffer(bgfx::copy(indexData, iDatSize), flags);
}

void Geometry::destroy()
{
    if (bgfx::isValid(vbh))
    {
        bgfx::destroy(vbh);
        vbh = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(ibh))
    {
        bgfx::destroy(ibh);
        ibh = BGFX_INVALID_HANDLE;
    }
}

bgfx::VertexBufferHandle Geometry::getVertexBufferHandle() const
{
    return vbh;
}

bgfx::IndexBufferHandle Geometry::getIndexBufferHandle() const
{
    return ibh;
}

RenderEngine::RenderEngine(cfg::ConfigManager& config)
    : config(config), textureHandleFallback(TextureHandle::Invalid())
{
}

RenderEngine::~RenderEngine()
{
    shutdown();
    LG_D("RenderEngine destroyed");
}

void RenderEngine::shutdown()
{
    if (hasShutdown)
    {
        return;
    }
    hasShutdown = true;
    cleanupAll();
}

bool RenderEngine::initPre()
{
    startTime = tim::getCurrentTimeU();

    VertexPosColTex::init();

    texWidth = CFG_INT(config, 2000.0f, "gfx", "tex-width");
    texHeight = CFG_INT(config, 2000.0f, "gfx", "tex-height");
    const int texLayerCnt = CFG_INT(config, 16.0f, "gfx", "tex-layer-cnt");
    const int texBucketSize =
        CFG_INT(config, 1000.0f, "gfx", "tex-bucket-size");
    const float texExcessHeightThreshold =
        CFG_FLOAT(config, 0.8f, "gfx", "tex-excess-height-threshold");

    for (const ViewCamMoveBinding& binding : kViewCamMoveBindings)
    {
        camMoveCfg[static_cast<size_t>(binding.mode)] =
            loadZoomPanCfg(config, binding);
        persistentCamPos[static_cast<size_t>(binding.mode)] = {
            0.0f,
            0.0f,
            0.0f,
            0.0f,
            camMoveCfg[static_cast<size_t>(binding.mode)].maxZoom};
    }

    starParallax.setSpeed(CFG_FLOAT(config, 0.12f, "gfx", "star-parallax"));
    distantAsteroids = std::clamp(
        CFG_FLOAT(config, 1.0f, "gfx", "distant-asteroids"), 0.0f, 2.0f);
    distantAsteroidsSize = std::max(
        CFG_FLOAT(config, 90000.0f, "gfx", "distant-asteroids-size"), 1000.0f);
    spaceDustStrength =
        std::clamp(CFG_FLOAT(config, 1.0f, "gfx", "space-dust"), 0.0f, 2.0f);
    spaceDustSize =
        std::max(CFG_FLOAT(config, 6000.0f, "gfx", "space-dust-size"), 10.0f);

    maxTexPerDrawCall =
        CFG_INT(config, 1024.0f, "gfx", "max-tex-per-draw-call");

    textureLoader.init(texWidth,
                       texHeight,
                       texLayerCnt,
                       texBucketSize,
                       texExcessHeightThreshold);

    PosColorVertex::init();
    PosVertex::init();
    PosColorShapeVertex::init();
    BeamVertex::init();
    VertexSpine::init();
    SelectionVertex::init();

    vbhRectangle = bgfx::createVertexBuffer(
        bgfx::copy(vertRectangle, sizeof(vertRectangle)), PosVertex::ms_decl);
    ibhRectangle = bgfx::createIndexBuffer(
        bgfx::copy(indRectangle, sizeof(indRectangle)), 0);

    vbhFullScreenTriangles = bgfx::createVertexBuffer(
        bgfx::copy(vertFullScreenTriangles, sizeof(vertFullScreenTriangles)),
        PosVertex::ms_decl);
    ibhFullScreenTriangles = bgfx::createIndexBuffer(
        bgfx::copy(indFullScreenTriangles, sizeof(indFullScreenTriangles)), 0);

    if (!bgfx::isValid(u_translation))
    {
        u_translation =
            bgfx::createUniform("u_translation", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_atlasPos))
    {
        u_atlasPos = bgfx::createUniform("u_atlasPos", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_texArray))
    {
        u_texArray =
            bgfx::createUniform("u_texArray", bgfx::UniformType::Sampler);
    }

    if (!bgfx::isValid(u_texLayer))
    {
        u_texLayer = bgfx::createUniform("u_texLayer", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_atlasDbgView))
    {
        u_atlasDbgView =
            bgfx::createUniform("u_atlasDbgView", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_proj))
    {
        u_proj = bgfx::createUniform("u_myproj", bgfx::UniformType::Mat4);
    }

    if (!bgfx::isValid(u_time))
    {
        u_time = bgfx::createUniform("u_time", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_starOffset))
    {
        u_starOffset =
            bgfx::createUniform("u_starOffset", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_dust))
    {
        static_assert(SpaceDust::kNumBack <= 3 && SpaceDust::kNumFront <= 3);
        u_dust =
            bgfx::createUniform("u_dust",
                                bgfx::UniformType::Vec4,
                                3 * SpaceDust::kVec4PerLayer);
    }

    if (!bgfx::isValid(u_rocks))
    {
        u_rocks = bgfx::createUniform(
            "u_rocks", bgfx::UniformType::Vec4, DistantAsteroids::kNumVec4);
    }

    if (!bgfx::isValid(u_grid))
    {
        u_grid = bgfx::createUniform("u_grid", bgfx::UniformType::Vec4);
    }

    if (!bgfx::isValid(u_transform))
    {
        u_transform =
            bgfx::createUniform("u_transform", bgfx::UniformType::Mat4);
    }

    // Initialize with default size (will be updated when window size is known)
    winWidth = 800;
    winHeight = 600;
    updateOrtho();

    geomTransformMatrix = glm::mat4(1.0f);

    return true;
}

bool RenderEngine::initPost()
{
    shaderHandleRml = getShaderHandle("geom");
    if (!shaderHandleRml.isValid())
    {
        LG_E("Could not load geom shader");
        shutdown();
    }
    shaderHandleSpine = getShaderHandle("spine");
    if (!shaderHandleSpine.isValid())
    {
        LG_E("Could not load spine shader");
        shutdown();
    }
    shaderHandleShapes = getShaderHandle("sdf-shapes");
    if (!shaderHandleShapes.isValid())
    {
        LG_E("Could not load sdf-shapes shader");
        shutdown();
    }
    shaderHandleTexRect = getShaderHandle("texrect");
    if (!shaderHandleTexRect.isValid())
    {
        LG_E("Could not load texrect shader");
        shutdown();
    }
    shaderHandleShip = getShaderHandle("ship");
    shaderHandleTexRectTop = getShaderHandle("texrecttop");
    if (!shaderHandleShip.isValid() || !shaderHandleTexRectTop.isValid())
    {
        LG_E("Could not load ship or texrecttop shader");
        shutdown();
    }
    shaderHandleBeam = getShaderHandle("beam");
    if (!shaderHandleBeam.isValid())
    {
        LG_E("Could not load beam shader");
        shutdown();
    }
    shaderHandleParticle = getShaderHandle("particle");
    if (!shaderHandleParticle.isValid())
    {
        LG_E("Could not load particle shader");
        shutdown();
    }
    shaderHandleMuzzle = getShaderHandle("muzzle");
    shaderHandleSelection = getShaderHandle("selection");
    shaderHandleCrosshair = getShaderHandle("crosshair");
    if (!shaderHandleMuzzle.isValid() || !shaderHandleSelection.isValid()
        || !shaderHandleCrosshair.isValid())
    {
        LG_E("Could not load muzzle, selection or crosshair shader");
        shutdown();
    }
    if (!getShaderHandle("dustback").isValid()
        || !getShaderHandle("dustfront").isValid()
        || !getShaderHandle("asteroidsback").isValid())
    {
        LG_E("Could not load space dust or distant asteroid shaders");
        shutdown();
    }
    return true;
}

GeometryHandle RenderEngine::compileGeometry(const void* vertexData,
                                             size_t vDatSize,
                                             const void* indexData,
                                             size_t iDatSize,
                                             bgfx::VertexLayout& vertLayout,
                                             bool use32BitIndices)
{
    Geometry geometry(
        vertexData, vDatSize, indexData, iDatSize, vertLayout, use32BitIndices);
    GeometryHandleUuid handle = compiledGeometryLib.addWithRandomKey(geometry);
    return handle.handle;
}

void RenderEngine::releaseGeometry(GeometryHandle handle)
{
    Geometry* geometry = compiledGeometryLib.getItem(handle);
    if (geometry)
    {
        geometry->destroy();
        compiledGeometryLib.removeItem(handle);
    }
}

void RenderEngine::renderCompiledGeometry(GeometryHandle geometryHandle,
                                          const glm::vec2& translation,
                                          TextureHandle textureHandle,
                                          bgfx::ViewId viewId)
{
    changeRenderState(RenderState::DrawCompiledGeometry);

    if (!shaderHandleRml.isValid())
    {
        return;
    }

    const Geometry* geometry = compiledGeometryLib.getItem(geometryHandle);
    if (!geometry)
    {
        LG_W("Invalid geometry handle: {}", geometryHandle.value());
        return;
    }

    auto& texLib = textureLoader.getTextureLib();
    Texture* texture = texLib.getItem(textureHandle);
    if (!texture)
    {
        texture = texLib.getItem(textureHandleFallback);  // Fallback texture
        if (!texture)
        {
            textureHandleFallback =
                textureLoader.getTextureLib().getHandle("fallback");
            texture = texLib.getItem(textureHandleFallback);
        }
    }

    const uint32_t samplerFlags =
        texture->usesPointSampling() ? kFontSamplerFlags : kSpriteSamplerFlags;
    bgfx::setTexture(
        0, u_texArray, texture->getTexIdent().texHandle, samplerFlags);

    float layerArr[] = {
        static_cast<float>(texture->getTexIdent().layerIdx), 0.0f, 0.0f, 0.0f};
    bgfx::setUniform(u_texLayer, layerArr);

    float atlasPos[] = {texture->getRelBounds().x,
                        texture->getRelBounds().y,
                        texture->getRelBounds().z,
                        texture->getRelBounds().w};

    bgfx::setUniform(u_atlasPos, atlasPos);

    float trArr[] = {translation.x, translation.y, 0.0f, 0.0f};
    bgfx::setUniform(u_translation, trArr);
    const float* projForView = (viewId == kWorldView) ? worldViewProj : ortho;
    bgfx::setUniform(u_proj, projForView);

    bgfx::setUniform(u_transform, &geomTransformMatrix);

    // Set render state
    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
                     | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                             BGFX_STATE_BLEND_INV_SRC_ALPHA);

    bgfx::setState(state);

    // Set vertex and index buffers
    bgfx::setVertexBuffer(0, geometry->getVertexBufferHandle());
    bgfx::setIndexBuffer(geometry->getIndexBufferHandle());

    if (scissorRegionEnabled)
    {
        bgfx::setScissor(scissorRegionPosition.x,
                         scissorRegionPosition.y,
                         scissorRegionSize.x,
                         scissorRegionSize.y);
    }
    else
    {
        bgfx::setScissor(0, 0, winWidth, winHeight);
    }

    // Submit to the specified view
    bgfx::submit(viewId,
                 compiledShaderLib.getItem(shaderHandleRml)->getHandle());
}


void RenderEngine::setWindowSize(int width, int height, float scale)
{
    displayScale = scale;
    winWidth = width;
    winHeight = height;
    updateOrtho();
    bgfx::setViewRect(kWorldView, 0, 0, bgfx::BackbufferRatio::Equal);
    bgfx::setViewRect(kUiView, 0, 0, bgfx::BackbufferRatio::Equal);
}

vec2 RenderEngine::screenToWorldPixel(const vec2& screenPx) const
{
    const float wf = float(winWidth);
    const float hf = float(winHeight);
    const float ndcX = 2.f * screenPx.x / wf - 1.f;
    const float ndcY = 1.f - 2.f * screenPx.y / hf;

    float clip[4] = {ndcX, ndcY, 0.0f, 1.0f};

    float worldH[4];
    bx::vec4MulMtx(worldH, clip, invWvp);

    const float outW = worldH[3];
    if (bx::abs(outW) > 1e-6f)
    {
        return {worldH[0] / outW, worldH[1] / outW};
    }
    return {worldH[0], worldH[1]};
}

vec2 RenderEngine::screenToWorldRel(const vec2& screenPosRel) const
{
    float clip[4] = {screenPosRel.x, screenPosRel.y, 0.0f, 1.0f};

    float worldH[4];
    bx::vec4MulMtx(worldH, clip, invWvp);

    const float outW = worldH[3];
    if (bx::abs(outW) > 1e-6f)
    {
        return {worldH[0] / outW, worldH[1] / outW};
    }
    return {worldH[0], worldH[1]};
}


vec2 RenderEngine::worldToScreenPixel(const vec2& worldPos) const
{
    const vec2 ndc = worldToScreenRel(worldPos);
    const float wf = float(winWidth);
    const float hf = float(winHeight);
    return {(ndc.x + 1.0f) * 0.5f * wf, (1.0f - ndc.y) * 0.5f * hf};
}

vec2 RenderEngine::worldToScreenRel(const vec2& worldPos) const
{
    float worldH[4] = {worldPos.x, worldPos.y, 0.0f, 1.0f};
    float clip[4];
    bx::vec4MulMtx(clip, worldH, worldViewProj);

    const float outW = clip[3];
    if (bx::abs(outW) > 1e-6f)
    {
        return {clip[0] / outW, clip[1] / outW};
    }
    return {clip[0], clip[1]};
}

void RenderEngine::updateOrtho()
{
    bx::mtxOrtho(ortho,
                 0.0f,              // left
                 float(winWidth),   // right
                 float(winHeight),  // bottom
                 0.0f,              // top  (flip Y!)
                 0.0f,              // near
                 1000.0f,           // far
                 0.0f,              // offset
                 bgfx::getCaps()->homogeneousDepth);
}

void RenderEngine::updateWorldView(float dt)
{
    // Smooth zoom
    zoomSmoothing = false;
    if (worldZoom < worldZoomDes)
    {
        if (dt > 1.0e-6f)
        {
            float zoomStep = camMoveCfg[static_cast<size_t>(viewMode)].zoomStep;
            float fact = 1.0f + (zoomStep - 1.0f) * dt * 15.0f;
            worldZoom = std::min(worldZoomDes, worldZoom * fact);
        }
        zoomSmoothing = true;
    }
    else if (worldZoom > worldZoomDes)
    {
        if (dt > 1.0e-6f)
        {
            float zoomStep = camMoveCfg[static_cast<size_t>(viewMode)].zoomStep;
            float fact = 1.0f + (zoomStep - 1.0f) * dt * 15.0f;
            worldZoom = std::max(worldZoomDes, worldZoom / fact);
        }
        zoomSmoothing = true;
    }

    const float pxPerMeter = worldZoom * displayScale;

    // Keep zoomWorldPos under zoomPxPos for this zoom. Must run before the
    // view matrix is built — panning afterwards left the drawn frame one
    // zoom step behind (error grows with distance from screen center).
    // In third person the camera follows the ship, so the center is kept.
    if (zoomSmoothing && viewMode != GameViewMode::ThirdPerson)
    {
        worldCameraX =
            zoomWorldPos.x - (zoomPxPos.x - winWidth * 0.5f) / pxPerMeter;
        worldCameraY =
            zoomWorldPos.y - (zoomPxPos.y - winHeight * 0.5f) / pxPerMeter;
        const float camXBefore = worldCameraX;
        const float camYBefore = worldCameraY;
        applyCameraSectorRebase();
        zoomWorldPos.x += worldCameraX - camXBefore;
        zoomWorldPos.y += worldCameraY - camYBefore;
    }

    // The camera position jumps at sector borders, the global position does not
    const double sectorSize = worldShape ? worldShape->sectorSize : 0.0;
    cameraGlobal = {sectorOffsetX * sectorSize + worldCameraX,
                    sectorOffsetY * sectorSize + worldCameraY};
    metersPerPixel = 1.0f / pxPerMeter;
    starParallax.update(cameraGlobal, winWidth / pxPerMeter);

    float scaleMtx[16];
    float transMtx[16];
    float trX = -worldCameraX + (winWidth * 0.5f) / pxPerMeter;
    float trY = -worldCameraY + (winHeight * 0.5f) / pxPerMeter;
    bx::mtxScale(scaleMtx, pxPerMeter, pxPerMeter, 1.0f);
    bx::mtxTranslate(transMtx, trX, trY, 0.0f);
    bx::mtxMul(worldView, transMtx, scaleMtx);
    bx::mtxMul(worldViewProj, worldView, ortho);
    bx::mtxInverse(invWvp, worldViewProj);
}

TextureHandle RenderEngine::loadTexture(const std::string& name,
                                        const std::string& type,
                                        const std::string& path)
{
    return textureLoader.loadTexture(name, type, path);
}

TextureHandle RenderEngine::loadTexture(const std::string& name,
                                        const std::string& type,
                                        const std::string& path,
                                        glm::vec2& dimensions)
{
    return textureLoader.loadTexture(name, type, path, dimensions);
}

TextureHandle RenderEngine::generateTexture(const std::string& name,
                                            const std::string& type,
                                            const void* data,
                                            int width,
                                            int height,
                                            const std::string& path)
{
    return textureLoader.generateTexture(name, type, data, width, height, path);
}

void RenderEngine::setScissorRegion(const glm::vec2& position,
                                    const glm::vec2& size)
{
    scissorRegionPosition = position;
    scissorRegionSize = size;
}

void RenderEngine::setScissorRegionEnabled(bool enable)
{
    scissorRegionEnabled = enable;
}

void RenderEngine::setTransform(const glm::mat4& transform)
{
    geomTransformMatrix = transform;
}

glm::ivec2 RenderEngine::getAtlasTextureSize() const
{
    return glm::ivec2(texWidth, texHeight);
}

size_t RenderEngine::getGpuTextureArrayCount() const
{
    return textureLoader.getGpuTextureArrayCount();
}

bool RenderEngine::getGpuTextureArrayInfo(size_t index,
                                          GpuTextureArrayInfo& out) const
{
    return textureLoader.getGpuTextureArrayInfo(index, out);
}

void RenderEngine::drawAtlasDebugLayer(bgfx::ViewId viewId,
                                       bgfx::TextureHandle texArray,
                                       uint8_t layer,
                                       uint8_t mipLevel,
                                       uint16_t texWidthFull,
                                       uint16_t texHeightFull,
                                       int previewX,
                                       int previewY,
                                       int previewW,
                                       int previewH)
{
    ShaderHandle sh = getShaderHandle("atlas-debug");
    if (!sh.isValid() || !bgfx::isValid(texArray) || !bgfx::isValid(u_texArray)
        || !bgfx::isValid(u_texLayer) || !bgfx::isValid(u_atlasDbgView))
    {
        return;
    }
    changeRenderState(RenderState::DrawFullScreenTriangles);
    const float layerMip[] = {float(layer), float(mipLevel), 0.0f, 0.0f};
    bgfx::setUniform(u_texLayer, layerMip);

    const float wf = std::max(1.0f, float(winWidth));
    const float hf = std::max(1.0f, float(winHeight));
    float ndcHalfW = 1.0f;
    float ndcHalfH = 1.0f;
    float ndcCx = 0.0f;
    float ndcCy = 0.0f;
    if (previewW > 0 && previewH > 0)
    {
        const uint32_t mipW = std::max(1u, uint32_t(texWidthFull) >> mipLevel);
        const uint32_t mipH = std::max(1u, uint32_t(texHeightFull) >> mipLevel);
        const float ax = float(previewW);
        const float ay = float(previewH);
        const float scale = std::min(ax / float(mipW), ay / float(mipH));
        const float qw = float(mipW) * scale;
        const float qh = float(mipH) * scale;
        const float cx = float(previewX) + ax * 0.5f;
        const float cyTop = float(previewY) + ay * 0.5f;
        ndcCx = (cx / wf) * 2.0f - 1.0f;
        ndcCy = 1.0f - (cyTop / hf) * 2.0f;
        ndcHalfW = qw / wf;
        ndcHalfH = qh / hf;
    }
    const float atlasDbgView[] = {ndcHalfW, ndcHalfH, ndcCx, ndcCy};
    bgfx::setUniform(u_atlasDbgView, atlasDbgView);
    bgfx::setTexture(0,
                     u_texArray,
                     texArray,
                     BGFX_SAMPLER_UVW_CLAMP | BGFX_SAMPLER_MIN_POINT
                         | BGFX_SAMPLER_MAG_POINT);
    bgfx::setVertexBuffer(0, vbhFullScreenTriangles);
    bgfx::setIndexBuffer(ibhFullScreenTriangles);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
    bgfx::submit(viewId, compiledShaderLib.getItem(sh)->getHandle());
}

std::string RenderEngine::getAtlasRegistrySummary() const
{
    return textureLoader.getAtlasRegistrySummary();
}

void RenderEngine::fillAtlasDebugGpuArrayOptions(
    std::vector<AtlasDebugSelectOption>& out) const
{
    textureLoader.fillAtlasDebugGpuArrayOptions(out);
}

void RenderEngine::fillAtlasDebugLayerOptions(
    int gpuArrayIndex,
    std::vector<AtlasDebugSelectOption>& out) const
{
    textureLoader.fillAtlasDebugLayerOptions(gpuArrayIndex, out);
}

void RenderEngine::fillAtlasDebugMipOptions(
    int gpuArrayIndex,
    std::vector<AtlasDebugSelectOption>& out) const
{
    textureLoader.fillAtlasDebugMipOptions(gpuArrayIndex, out);
}

void RenderEngine::fillAtlasDebugKindPickRows(
    std::vector<AtlasDebugKindPickRow>& out)
{
    textureLoader.fillAtlasDebugKindPickRows(out);
}

void RenderEngine::cleanupAll()
{
    cleanupTextures();
    cleanupShaders();
    cleanupGeometry();

    if (bgfx::isValid(vbhRectangle))
    {
        bgfx::destroy(vbhRectangle);
        vbhRectangle = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(ibhRectangle))
    {
        bgfx::destroy(ibhRectangle);
        ibhRectangle = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(vbhFullScreenTriangles))
    {
        bgfx::destroy(vbhFullScreenTriangles);
        vbhFullScreenTriangles = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(ibhFullScreenTriangles))
    {
        bgfx::destroy(ibhFullScreenTriangles);
        ibhFullScreenTriangles = BGFX_INVALID_HANDLE;
    }

    if (bgfx::isValid(u_translation))
    {
        bgfx::destroy(u_translation);
        u_translation = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_proj))
    {
        bgfx::destroy(u_proj);
        u_proj = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_texArray))
    {
        bgfx::destroy(u_texArray);
        u_texArray = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_texLayer))
    {
        bgfx::destroy(u_texLayer);
        u_texLayer = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_atlasDbgView))
    {
        bgfx::destroy(u_atlasDbgView);
        u_atlasDbgView = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_atlasPos))
    {
        bgfx::destroy(u_atlasPos);
        u_atlasPos = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_time))
    {
        bgfx::destroy(u_time);
        u_time = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_starOffset))
    {
        bgfx::destroy(u_starOffset);
        u_starOffset = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_dust))
    {
        bgfx::destroy(u_dust);
        u_dust = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_rocks))
    {
        bgfx::destroy(u_rocks);
        u_rocks = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_grid))
    {
        bgfx::destroy(u_grid);
        u_grid = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(u_transform))
    {
        bgfx::destroy(u_transform);
        u_transform = BGFX_INVALID_HANDLE;
    }
}

void RenderEngine::cleanupTextures() {}

void RenderEngine::cleanupShaders()
{
    ShaderHandle shaderHandle = ShaderHandle::Invalid();
    while ((shaderHandle = compiledShaderLib.firstAliveHandle()).isValid())
    {
        compiledShaderLib.getItem(shaderHandle)->destroy();
        compiledShaderLib.removeItem(shaderHandle);
    }
}

void RenderEngine::cleanupGeometry()
{
    GeometryHandle handle = GeometryHandle::Invalid();
    while ((handle = compiledGeometryLib.firstAliveHandle()).isValid())
    {
        Geometry* geometry = compiledGeometryLib.getItem(handle);
        if (geometry)
        {
            geometry->destroy();
        }
        compiledGeometryLib.removeItem(handle);
    }
}

ShaderHandle RenderEngine::loadShader(const std::string& name,
                                      const std::string& vsPath,
                                      const std::string& fsPath)
{
    const ShaderProgram shaderProgram = ShaderProgram(vsPath, fsPath);
    return compiledShaderLib.addItem(name, shaderProgram);
}

void RenderEngine::releaseShader(ShaderHandle handle)
{
    compiledShaderLib.removeItem(handle);
}

bool RenderEngine::changeRenderState(RenderState newState)
{
    if (renderState != newState)
    {
        switch ((int)renderState)
        {
            case (int)RenderState::Idle:
                break;
            case (int)RenderState::DrawTexRects:
                submitTexRects();
                break;
            case (int)RenderState::DrawFullScreenTriangles:
                break;
            case (int)RenderState::DrawCompiledGeometry:
                break;
            case (int)RenderState::DrawTransient:
                submitTransient();
                break;
            default:
                break;
        }
        renderState = newState;
        return true;
    }
    return false;
}

void RenderEngine::startFrame()
{
    renderState = RenderState::Idle;

    texRectSorted.clear();
    texRectData.clear();
    currentTexRectCount = 0;
    currTex = BGFX_INVALID_HANDLE;
    trsVertCnt = 0;
    trsIndCnt = 0;
    trsIndStart = 0;
    trsLayoutHash = 0;
    currShader = ShaderHandle::Invalid();
    currState = 0;

    bool showStats = false;
    bgfx::setDebug(showStats ? BGFX_DEBUG_STATS | BGFX_DEBUG_TEXT : 0);
    bgfx::setViewClear(
        kWorldView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x05060aff, 1.0f, 0);

    bgfx::setViewRect(kWorldView, 0, 0, bgfx::BackbufferRatio::Equal);
    bgfx::setViewRect(kUiView, 0, 0, bgfx::BackbufferRatio::Equal);
    bgfx::setViewTransform(kWorldView, worldView, ortho);

    bgfx::touch(kWorldView);
    bgfx::touch(kUiView);

    tim::Timepoint now = tim::getCurrentTimeU();
    frameTime = (float)tim::durationU(startTime, now) / 1000000.0f;
    float timeVec[4] = {frameTime, 0.0f, 0.0f, 0.0f};
    bgfx::setUniform(u_time, timeVec);
    const vec2 stars = starParallax.getOffset();
    const float starVec[4] = {stars.x, stars.y, 0.0f, 0.0f};
    bgfx::setUniform(u_starOffset, starVec);
}

void RenderEngine::endFrame()
{
    changeRenderState(RenderState::Idle);
    bgfx::frame();
}

void RenderEngine::drawDistantAsteroids()
{
    const auto shader = getShaderHandle("asteroidsback");
    const vec2 halfView =
        screenToWorldRel({1.0f, 1.0f}) - screenToWorldRel({0.0f, 0.0f});
    const auto uniform = DistantAsteroids::calc(cameraGlobal,
                                                halfView,
                                                metersPerPixel,
                                                distantAsteroids,
                                                distantAsteroidsSize);
    if (!shader.isValid() || uniform.view.z <= 0.0f)
    {
        return;
    }
    changeRenderState(RenderState::DrawFullScreenTriangles);
    bgfx::setUniform(u_rocks, &uniform, DistantAsteroids::kNumVec4);
    bgfx::setVertexBuffer(0, vbhFullScreenTriangles);
    bgfx::setIndexBuffer(ibhFullScreenTriangles);
    bgfx::setState(BGFX_STATE_WRITE_RGB
                   | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                           BGFX_STATE_BLEND_INV_SRC_ALPHA));
    bgfx::submit(kWorldView, compiledShaderLib.getItem(shader)->getHandle());
}

void RenderEngine::drawSpaceDust(bool front)
{
    drawDustLayers(front, cameraGlobal, metersPerPixel, spaceDustStrength);
}

void RenderEngine::drawLoadingBackground()
{
    // Independent of the camera, which is not valid without a world
    constexpr float kCloudPixels = 1100.0f;
    constexpr float kStrength = 1.8f;      // nothing else is visible
    constexpr double kDriftPixels = 12.0;  // [1/s]
    const float scale = spaceDustSize / (kCloudPixels * displayScale);
    const double drift = kDriftPixels * displayScale * scale * frameTime;
    const glm::dvec2 camera(drift, 0.4 * drift);

    drawFullScreenTriangles(kWorldView, getShaderHandle("distantstars"));
    for (const bool front : {false, true})
    {
        drawDustLayers(front, camera, scale, kStrength * spaceDustStrength);
    }
}

void RenderEngine::drawDustLayers(bool front,
                                  const glm::dvec2& camera,
                                  float metersPerPx,
                                  float strength)
{
    // By name, it is also used while the mods are still loading
    const auto shader = getShaderHandle(front ? "dustfront" : "dustback");
    if (!shader.isValid())
    {
        return;
    }
    const size_t first = front ? SpaceDust::kNumBack : 0;
    const size_t num = front ? SpaceDust::kNumFront : SpaceDust::kNumBack;
    const vec2 halfView =
        (metersPerPx / metersPerPixel)
        * (screenToWorldRel({1.0f, 1.0f}) - screenToWorldRel({0.0f, 0.0f}));

    std::array<SpaceDust::Uniform, 3> layers{};
    bool visible = false;
    for (size_t i = 0; i < num; ++i)
    {
        layers[i] = SpaceDust::calcLayer(first + i,
                                         camera,
                                         halfView,
                                         metersPerPx,
                                         frameTime,
                                         strength,
                                         spaceDustSize);
        visible |= layers[i].view.z > 0.0f;
    }
    if (!visible)
    {
        return;
    }
    changeRenderState(RenderState::DrawFullScreenTriangles);
    bgfx::setUniform(u_dust, layers.data(), 3 * SpaceDust::kVec4PerLayer);
    bgfx::setVertexBuffer(0, vbhFullScreenTriangles);
    bgfx::setIndexBuffer(ibhFullScreenTriangles);
    bgfx::setState(BGFX_STATE_WRITE_RGB
                   | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                           BGFX_STATE_BLEND_INV_SRC_ALPHA));
    bgfx::submit(kWorldView, compiledShaderLib.getItem(shader)->getHandle());
}

void RenderEngine::drawFullScreenTriangles(bgfx::ViewId viewId,
                                           ShaderHandle shaderHandle)
{
    if (shaderHandle.isValid())
    {
        changeRenderState(RenderState::DrawFullScreenTriangles);
        bgfx::setVertexBuffer(0, vbhFullScreenTriangles);
        bgfx::setIndexBuffer(ibhFullScreenTriangles);
        bgfx::setState(BGFX_STATE_WRITE_RGB);
        bgfx::submit(viewId,
                     compiledShaderLib.getItem(shaderHandle)->getHandle());
    }
}

void RenderEngine::drawBlueprintGridBackground(bgfx::ViewId viewId,
                                               ShaderHandle shaderHandle,
                                               float cellWorld,
                                               float majorEveryCells)
{
    if (!shaderHandle.isValid() || !bgfx::isValid(u_grid))
    {
        return;
    }
    const float cell = cellWorld < 0.25f ? 0.25f : cellWorld;
    const float major = majorEveryCells < 1.0f ? 1.0f : majorEveryCells;
    const float gridParams[4] = {cell, major, 0.0f, 0.0f};
    bgfx::setUniform(u_grid, gridParams);
    drawFullScreenTriangles(viewId, shaderHandle);
}

void RenderEngine::drawDebugCheckerboard(bgfx::ViewId viewId,
                                         ShaderHandle shaderHandle,
                                         float cellWorld,
                                         float highlightStrength)
{
    if (!shaderHandle.isValid() || !bgfx::isValid(u_grid))
    {
        return;
    }
    const float cell = cellWorld < 1.0f ? 1.0f : cellWorld;
    const float strength =
        highlightStrength < 0.0f
            ? 0.0f
            : (highlightStrength > 1.0f ? 1.0f : highlightStrength);
    const float gridParams[4] = {cell, strength, 0.0f, 0.0f};
    bgfx::setUniform(u_grid, gridParams);
    changeRenderState(RenderState::DrawFullScreenTriangles);
    bgfx::setVertexBuffer(0, vbhFullScreenTriangles);
    bgfx::setIndexBuffer(ibhFullScreenTriangles);
    const uint64_t state =
        BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
        | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                BGFX_STATE_BLEND_INV_SRC_ALPHA);
    bgfx::setState(state);
    bgfx::submit(viewId, compiledShaderLib.getItem(shaderHandle)->getHandle());
}

ShaderHandle RenderEngine::getShaderHandle(const std::string& name) const
{
    return compiledShaderLib.getHandle(name);
}

void RenderEngine::enqueueShape(float shapeType,
                                const glm::vec2& pos,
                                const glm::vec2& size,
                                uint32_t colorRGBA,
                                float thickness,
                                float rotationRad,
                                float zIndex,
                                bgfx::ViewId viewId)
{
    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
                     | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA,
                                             BGFX_STATE_BLEND_INV_SRC_ALPHA);
    if (!prepareTransient(RenderState::DrawTransient,
                          viewId,
                          BGFX_INVALID_HANDLE,
                          shaderHandleShapes,
                          PosColorShapeVertex::ms_decl,
                          state,
                          6,
                          4))
    {
        return;
    }

    float thicknessX = 2.0f * thickness / size.x;
    float thicknessY = 2.0f * thickness / size.y;

    PosColorShapeVertex* vertices = (PosColorShapeVertex*)tvbGen.data;
    vec2 hs = size / 2.0f;
    const float cx = pos.x, cy = pos.y;

    const uint32_t vertexOffs = trsVertCnt;
    vertices[trsVertCnt++] = PosColorShapeVertex{-hs.x,
                                                 -hs.y,
                                                 -1.0f,
                                                 -1.0f,
                                                 colorRGBA,
                                                 shapeType,
                                                 thicknessX,
                                                 thicknessY,
                                                 cx,
                                                 cy,
                                                 rotationRad,
                                                 zIndex};
    vertices[trsVertCnt++] = PosColorShapeVertex{hs.x,
                                                 -hs.y,
                                                 1.0f,
                                                 -1.0f,
                                                 colorRGBA,
                                                 shapeType,
                                                 thicknessX,
                                                 thicknessY,
                                                 cx,
                                                 cy,
                                                 rotationRad,
                                                 zIndex};
    vertices[trsVertCnt++] = PosColorShapeVertex{-hs.x,
                                                 hs.y,
                                                 -1.0f,
                                                 1.0f,
                                                 colorRGBA,
                                                 shapeType,
                                                 thicknessX,
                                                 thicknessY,
                                                 cx,
                                                 cy,
                                                 rotationRad,
                                                 zIndex};
    vertices[trsVertCnt++] = PosColorShapeVertex{hs.x,
                                                 hs.y,
                                                 1.0f,
                                                 1.0f,
                                                 colorRGBA,
                                                 shapeType,
                                                 thicknessX,
                                                 thicknessY,
                                                 cx,
                                                 cy,
                                                 rotationRad,
                                                 zIndex};
    uint16_t* indices = (uint16_t*)tibGen.data;
    indices[trsIndCnt++] = vertexOffs + 0;
    indices[trsIndCnt++] = vertexOffs + 1;
    indices[trsIndCnt++] = vertexOffs + 2;
    indices[trsIndCnt++] = vertexOffs + 1;
    indices[trsIndCnt++] = vertexOffs + 3;
    indices[trsIndCnt++] = vertexOffs + 2;
}

void RenderEngine::queueSpine(const SpineDrawCommand& cmd,
                              float zIndex,
                              bgfx::ViewId viewId)
{
    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | cmd.blendMode;

    auto& texLib = textureLoader.getTextureLib();
    Texture* texture = texLib.getItem(cmd.texture);
    if (!texture)
    {
        texture = texLib.getItem(textureHandleFallback);
        if (!texture)
        {
            return;
        }
    }
    const bgfx::TextureHandle arrayHandle = texture->getTexIdent().texHandle;
    if (!prepareTransient(RenderState::DrawTransient,
                          viewId,
                          arrayHandle,
                          shaderHandleSpine,
                          VertexSpine::ms_decl,
                          state,
                          cmd.numIndices,
                          cmd.numVertices))
    {
        return;
    }

    const float x = texture->getRelBounds().x;
    const float y = texture->getRelBounds().y;
    const float width = texture->getRelBounds().z;
    const float height = texture->getRelBounds().w;

    VertexSpine* vertices = (VertexSpine*)tvbGen.data;
    size_t vertexOffs = trsVertCnt;
    for (int i = 0; i < cmd.numVertices; ++i)
    {
        const int j = i * 2;
        vertices[trsVertCnt++] =
            VertexSpine{cmd.positions[j],
                        cmd.positions[j + 1],
                        cmd.colors[i],
                        x + cmd.uvs[j] * width,
                        y + cmd.uvs[j + 1] * height,
                        static_cast<float>(texture->getTexIdent().layerIdx)};
    }
    uint16_t* indices = (uint16_t*)tibGen.data;
    for (int i = 0; i < cmd.numIndices; ++i)
    {
        // todo: + vertexbase
        indices[trsIndCnt++] = vertexOffs + cmd.indices[i];
    }
}

void RenderEngine::drawEllipse(const glm::vec2& pos,
                               const glm::vec2& size,
                               uint32_t colorRGBA,
                               float thickness,
                               float rotationRad,
                               float zIndex,
                               bgfx::ViewId viewId)
{
    enqueueShape(SHAPE_TYPE_CIRCLE,
                 pos,
                 size,
                 colorRGBA,
                 thickness,
                 rotationRad,
                 zIndex,
                 viewId);
}

void RenderEngine::drawShapeRectangle(const glm::vec2& pos,
                                      const glm::vec2& size,
                                      uint32_t colorRGBA,
                                      float thickness,
                                      float rotationRad,
                                      float zIndex,
                                      bgfx::ViewId viewId)
{
    enqueueShape(SHAPE_TYPE_RECTANGLE,
                 pos,
                 size,
                 colorRGBA,
                 thickness,
                 rotationRad,
                 zIndex,
                 viewId);
}

void RenderEngine::drawLine(const glm::vec2& start,
                            const glm::vec2& end,
                            uint32_t colorABGR,
                            float thickness,
                            float zIndex,
                            bgfx::ViewId viewId)
{
    float rot = atan2f(end.y - start.y, end.x - start.x);
    float len = glm::length(end - start);
    vec2 size = vec2(len, thickness);
    drawShapeRectangle(
        (start + end) / 2.0f, size, colorABGR, thickness, rot, zIndex, viewId);
}

void RenderEngine::drawBeam(const glm::vec2& start,
                            const glm::vec2& end,
                            uint32_t colorABGR,
                            float width,
                            bool hit,
                            uint32_t seed)
{
    const float length = glm::length(end - start);
    if (length < 1e-3f || width <= 0.0f)
    {
        return;
    }
    // Space for the glow, in beam widths
    constexpr float extent = 4.5f;
    // Thinner beams would flicker. They get wider and darker instead, but not
    // as much as in reality to stay visible when zoomed out.
    constexpr float minWidthPx = 2.0f;
    const float drawWidth = std::max(width, minWidthPx / worldZoom);
    // The colors of beams are made for low alpha values
    const float alpha = float(colorABGR >> 24) / 255.0f;
    const float power =
        4.0f * std::sqrt(alpha) * std::pow(width / drawWidth, 0.4f);

    if (!prepareTransient(
            RenderState::DrawTransient,
            kWorldView,
            BGFX_INVALID_HANDLE,
            shaderHandleBeam,
            BeamVertex::ms_decl,
            // Adds light, but bright areas do not become a flat color
            BGFX_STATE_WRITE_RGB
                | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                        BGFX_STATE_BLEND_INV_SRC_COLOR),
            6,
            4))
    {
        return;
    }

    const vec2 dir = (end - start) / length;
    const vec2 side = vec2(-dir.y, dir.x);
    const float len = length / drawWidth;
    // Rows of the noise, one beam uses several
    const float row = float(seed % 97) * 8.0f;
    auto* vertices = (BeamVertex*)tvbGen.data;
    auto* indices = (uint16_t*)tibGen.data;
    const uint32_t vertexOffs = trsVertCnt;
    for (int i = 0; i < 4; ++i)
    {
        const float along = i < 2 ? -extent : len + extent;
        const float across = i % 2 == 0 ? -extent : extent;
        const vec2 pos = start + drawWidth * (along * dir + across * side);
        vertices[trsVertCnt++] = BeamVertex{.x = pos.x,
                                            .y = pos.y,
                                            .rgba = colorABGR,
                                            .along = along,
                                            .across = across,
                                            .length = len,
                                            .seed = row,
                                            .power = power,
                                            .hit = hit ? 1.0f : 0.0f,
                                            .extent = extent};
    }
    for (const int i : {0, 1, 2, 1, 3, 2})
    {
        indices[trsIndCnt++] = vertexOffs + i;
    }
}

void RenderEngine::drawSelectionFrame(const SelectionFrame& frame)
{
    // Layout of the shader, in pixels
    constexpr float padding = 5.0f;  // between ship and frame
    constexpr float minHalfSize = 9.0f;
    constexpr float minHeaderWidth = 30.0f;  // half of it
    constexpr float headerHeight = 24.0f;
    constexpr float border = 14.0f;  // for the glow
    constexpr float iconSize = 15.0f;

    auto& texLib = textureLoader.getTextureLib();
    const Texture* texture = texLib.getItem(frame.icon);
    if (!texture)
    {
        texture = texLib.getItem(textureHandleFallback);
        if (!texture)
        {
            return;
        }
    }
    if (!prepareTransient(
            RenderState::DrawTransient,
            kWorldView,
            texture->getTexIdent().texHandle,
            shaderHandleSelection,
            SelectionVertex::ms_decl,
            BGFX_STATE_WRITE_RGB
                | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                        BGFX_STATE_BLEND_INV_SRC_ALPHA),
            6,
            4))
    {
        return;
    }

    const vec2 halfSize = glm::max(0.5f * frame.size * worldZoom + padding,
                                   vec2(minHalfSize, minHalfSize));
    const float halfWidth = std::max(halfSize.x, minHeaderWidth) + border;
    const float top = -halfSize.y - headerHeight - 0.5f * border;
    const float bottom = halfSize.y + border;

    vec2 iconPx(1.0f, 1.0f);
    getTexturePixelSize(frame.icon, iconPx);
    iconPx *= iconSize / std::max({iconPx.x, iconPx.y, 1.0f});
    const auto& uv = texture->getRelBounds();

    auto* vertices = (SelectionVertex*)tvbGen.data;
    auto* indices = (uint16_t*)tibGen.data;
    const uint32_t vertexOffs = trsVertCnt;
    for (int i = 0; i < 4; ++i)
    {
        const vec2 local(i % 2 == 0 ? -halfWidth : halfWidth,
                         i < 2 ? top : bottom);
        const vec2 pos = frame.pos + local / worldZoom;
        vertices[trsVertCnt++] =
            SelectionVertex{.x = pos.x,
                            .y = pos.y,
                            .rgba = frame.colorABGR,
                            .localX = local.x,
                            .localY = local.y,
                            .halfWidth = halfSize.x,
                            .halfHeight = halfSize.y,
                            .hull = frame.hull,
                            .shield = frame.shield,
                            .selected = frame.selected ? 1.0f : 0.0f,
                            .iconLayer = float(texture->getTexIdent().layerIdx),
                            .iconU = uv.x,
                            .iconV = uv.y,
                            .iconUSize = uv.z,
                            .iconVSize = uv.w,
                            .iconWidth = iconPx.x,
                            .iconHeight = iconPx.y};
    }
    for (const int i : {0, 1, 2, 1, 3, 2})
    {
        indices[trsIndCnt++] = vertexOffs + i;
    }
}

void RenderEngine::drawCrosshair(const vec2& pos,
                                 float lock,
                                 uint32_t colorABGR)
{
    constexpr float halfSize = 24.0f;  // [px], see the shader
    const Texture* texture =
        textureLoader.getTextureLib().getItem(textureHandleFallback);
    if (!texture)
    {
        return;
    }
    if (!prepareTransient(
            RenderState::DrawTransient,
            kWorldView,
            texture->getTexIdent().texHandle,
            shaderHandleCrosshair,
            SelectionVertex::ms_decl,
            BGFX_STATE_WRITE_RGB
                | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                        BGFX_STATE_BLEND_INV_SRC_ALPHA),
            6,
            4))
    {
        return;
    }
    auto* vertices = (SelectionVertex*)tvbGen.data;
    auto* indices = (uint16_t*)tibGen.data;
    const uint32_t vertexOffs = trsVertCnt;
    for (int i = 0; i < 4; ++i)
    {
        const vec2 local(i % 2 == 0 ? -halfSize : halfSize,
                         i < 2 ? -halfSize : halfSize);
        const vec2 corner = pos + local / worldZoom;
        vertices[trsVertCnt++] = SelectionVertex{.x = corner.x,
                                                 .y = corner.y,
                                                 .rgba = colorABGR,
                                                 .localX = local.x,
                                                 .localY = local.y,
                                                 .hull = lock};
    }
    for (const int i : {0, 1, 2, 1, 3, 2})
    {
        indices[trsIndCnt++] = vertexOffs + i;
    }
}

void RenderEngine::drawParticles(const std::vector<ParticleInstance>& particles)
{
    submitParticles(particles,
                    shaderHandleParticle,
                    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                          BGFX_STATE_BLEND_INV_SRC_COLOR));
}

void RenderEngine::drawEffects(const std::vector<ParticleInstance>& particles)
{
    submitParticles(particles,
                    shaderHandleMuzzle,
                    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                          BGFX_STATE_BLEND_INV_SRC_ALPHA));
}

void RenderEngine::submitParticles(
    const std::vector<ParticleInstance>& particles,
    ShaderHandle shader,
    uint64_t state)
{
    const uint16_t stride = sizeof(ParticleInstance);
    const uint32_t num = bgfx::getAvailInstanceDataBuffer(
        static_cast<uint32_t>(particles.size()), stride);
    if (num == 0)
    {
        return;
    }
    changeRenderState(RenderState::Idle);
    bgfx::InstanceDataBuffer buffer;
    bgfx::allocInstanceDataBuffer(&buffer, num, stride);
    memcpy(buffer.data, particles.data(), size_t(num) * stride);
    bgfx::setUniform(u_proj, worldViewProj);
    bgfx::setState(BGFX_STATE_WRITE_RGB | state);
    bgfx::setVertexBuffer(0, vbhRectangle);
    bgfx::setIndexBuffer(ibhRectangle);
    bgfx::setInstanceDataBuffer(&buffer, 0, num);
    bgfx::submit(kWorldView, compiledShaderLib.getItem(shader)->getHandle());
}

tim::Timepoint RenderEngine::getStartTime() const
{
    return startTime;
}

bool RenderEngine::prepareTransient(const RenderState rstate,
                                    const bgfx::ViewId viewId,
                                    const bgfx::TextureHandle hTex,
                                    const ShaderHandle shader,
                                    const bgfx::VertexLayout& layout,
                                    uint64_t state,
                                    int numIdx,
                                    int numVert)
{
    const bool texChange = bgfx::isValid(hTex) && (currTex.idx != hTex.idx);
    if (!changeRenderState(rstate)
        && (currViewId != viewId || texChange || currShader != shader
            || currState != state))
    {
        submitTransient();
    }
    // The rest of the buffers is used by the next batches. A new one for each
    // of them would soon exceed the limit for a frame.
    if (trsLayoutHash != layout.m_hash
        || trsVertCnt + numVert > MAX_TRS_VERTICES
        || trsIndCnt + numIdx > MAX_TRS_INDICES)
    {
        submitTransient();
        if (numVert > MAX_TRS_VERTICES || numIdx > MAX_TRS_INDICES
            || !allocateTransient(layout))
        {
            return false;
        }
    }
    currViewId = viewId;
    currTex = hTex;
    currShader = shader;
    currState = state;
    return true;
}

bool RenderEngine::allocateTransient(const bgfx::VertexLayout& layout)
{
    trsVertCnt = 0;
    trsIndCnt = 0;
    trsIndStart = 0;
    trsLayoutHash = 0;
    if (bgfx::getAvailTransientVertexBuffer(MAX_TRS_VERTICES, layout)
            < MAX_TRS_VERTICES
        || bgfx::getAvailTransientIndexBuffer(MAX_TRS_INDICES, false)
               < MAX_TRS_INDICES)
    {
        warnBufferFull();
        return false;
    }
    bgfx::allocTransientVertexBuffer(&tvbGen, MAX_TRS_VERTICES, layout);
    bgfx::allocTransientIndexBuffer(&tibGen, MAX_TRS_INDICES, false);
    trsLayoutHash = layout.m_hash;
    return true;
}

void RenderEngine::warnBufferFull()
{
    const long now = tim::nowU();
    DO_PERIODIC_U_EXTNOW(
        lastBufferWarning,
        5 * TIM_1S,
        now,
        []() { LG_W("Too much to draw, some objects are missing"); });
}

void RenderEngine::submitTransient()
{
    if (trsIndCnt > trsIndStart)
    {
        if (currShader.isValid())
        {
            const float* projForView =
                (currViewId == kWorldView) ? worldViewProj : ortho;
            bgfx::setUniform(u_proj, projForView);
            bgfx::setState(currState);
            if (bgfx::isValid(currTex))
            {
                bgfx::setTexture(0, u_texArray, currTex, kTexRectSamplerFlags);
            }
            bgfx::setVertexBuffer(0, &tvbGen, 0, trsVertCnt);
            bgfx::setIndexBuffer(&tibGen, trsIndStart, trsIndCnt - trsIndStart);
            bgfx::submit(currViewId,
                         compiledShaderLib.getItem(currShader)->getHandle());
        }
        else
        {
            LG_W("Invalid shader handle");
        }
        trsIndStart = trsIndCnt;
    }
}

void RenderEngine::queueTexRect(const glm::vec2& pos,
                                const glm::vec2& size,
                                TextureHandle textureHandle,
                                float rotationRad,
                                int8_t zIndex,
                                uint32_t colorABGR,
                                bgfx::ViewId viewId,
                                const glm::vec2& uvOffset,
                                const glm::vec2& uvScale)
{
    // Ships are between both, see zIdxShipHull and gobj::ModuleSlotZOffset
    constexpr int8_t maxBelow = 20;
    queueTexRect(pos,
                 size,
                 textureHandle,
                 rotationRad,
                 zIndex,
                 colorABGR,
                 viewId,
                 uvOffset,
                 uvScale,
                 zIndex <= maxBelow ? TexRectLayer::Below : TexRectLayer::Above,
                 glm::vec2(0.0f));
}

/** Both are in one value, it is split by shader/ship */
static glm::vec2 packShipDamage(const RenderEngine::ShipDamage& damage)
{
    constexpr float kRemovedSteps = 255.0f;
    const float removed =
        std::round(std::clamp(damage.removed, 0.0f, 1.0f) * kRemovedSteps);
    return {damage.damage + 4.0f * removed, damage.seed};
}

void RenderEngine::queueShipLogo(const glm::vec2& hullPos,
                                 float hullRot,
                                 const glm::vec2& offset,
                                 float rot,
                                 float size,
                                 TextureHandle textureHandle,
                                 int8_t zIndex,
                                 uint32_t colorABGR,
                                 const ShipDamage& damage)
{
    queueTexRect(hullPos + smath::rotateVec2(offset, hullRot),
                 glm::vec2(size, size),
                 textureHandle,
                 hullRot + rot,
                 zIndex,
                 colorABGR,
                 kWorldView,
                 offset,
                 // No tiles: marks a logo for the shader, which needs its
                 // place on the hull instead
                 glm::vec2(0.0f, rot),
                 TexRectLayer::Ship,
                 packShipDamage(damage));
}

void RenderEngine::queueShipTexRect(const glm::vec2& pos,
                                    const glm::vec2& size,
                                    TextureHandle textureHandle,
                                    float rotationRad,
                                    int8_t zIndex,
                                    const glm::vec2& uvOffset,
                                    const glm::vec2& uvScale,
                                    const ShipDamage& damage)
{
    queueTexRect(pos,
                 size,
                 textureHandle,
                 rotationRad,
                 zIndex,
                 0xffffffff,
                 kWorldView,
                 uvOffset,
                 uvScale,
                 TexRectLayer::Ship,
                 packShipDamage(damage));
}

void RenderEngine::queueTexRect(const glm::vec2& pos,
                                const glm::vec2& size,
                                TextureHandle textureHandle,
                                float rotationRad,
                                int8_t zIndex,
                                uint32_t colorABGR,
                                bgfx::ViewId viewId,
                                const glm::vec2& uvOffset,
                                const glm::vec2& uvScale,
                                TexRectLayer layer,
                                const glm::vec2& damageSeed)
{
    auto& texLib = textureLoader.getTextureLib();
    Texture* texture = texLib.getItem(textureHandle);
    if (!texture)
    {
        texture = texLib.getItem(textureHandleFallback);
        if (!texture)
        {
            return;
        }
    }

    const bgfx::TextureHandle arrayHandle = texture->getTexIdent().texHandle;
    const uint8_t a = (colorABGR >> 24) & 0xff;
    const uint8_t b = (colorABGR >> 16) & 0xff;
    const uint8_t g = (colorABGR >> 8) & 0xff;
    const uint8_t r = (colorABGR >> 0) & 0xff;

    texRectData.push_back(TexRectDataWrapper{
        arrayHandle,
        TexRectData{
            vec4(pos.x, pos.y, size.x, size.y),
            glm::vec4(texture->getRelBounds()),
            vec4(rotationRad,
                 static_cast<float>(texture->getTexIdent().layerIdx),
                 damageSeed.x,
                 damageSeed.y),
            vec4(uvOffset.x, uvOffset.y, uvScale.x, uvScale.y),
            vec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f),
        },
        viewId,
        layer});
    insert_sorted(texRectSorted,
                  ZSortEntry{
                      layer,
                      static_cast<uint32_t>(texRectData.size() - 1),
                      zIndex,
                      static_cast<uint16_t>(arrayHandle.idx),
                  },
                  [](const ZSortEntry& a, const ZSortEntry& b)
                  {
                      if (a.layer != b.layer)
                      {
                          return a.layer > b.layer;
                      }
                      if (a.zIndex != b.zIndex)
                      {
                          return a.zIndex > b.zIndex;
                      }
                      return a.texArrayIdx > b.texArrayIdx;
                  });
}

void RenderEngine::submitTexRects()
{
    if (currentTexRectCount == 0 || !bgfx::isValid(currTex)
        || idbTex.data == nullptr)
    {
        currentTexRectCount = 0;
        currTex = BGFX_INVALID_HANDLE;
        LG_W("Failed to submit texrects");
        return;
    }

    bgfx::setTexture(0, u_texArray, currTex, kTexRectSamplerFlags);

    // Premultiplied fragment output (fs_texrect.sc); same blend as Rml
    // geometry.
    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
                     | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                             BGFX_STATE_BLEND_INV_SRC_ALPHA);

    const float* projForView =
        (currViewId == kWorldView) ? worldViewProj : ortho;
    bgfx::setUniform(u_proj, projForView);
    bgfx::setState(state);
    bgfx::setVertexBuffer(0, vbhRectangle);
    bgfx::setIndexBuffer(ibhRectangle);
    bgfx::setInstanceDataBuffer(&idbTex, 0, (uint32_t)currentTexRectCount);
    const ShaderHandle shader =
        currLayer == TexRectLayer::Ship    ? shaderHandleShip
        : currLayer == TexRectLayer::Above ? shaderHandleTexRectTop
                                           : shaderHandleTexRect;
    bgfx::submit(currViewId, compiledShaderLib.getItem(shader)->getHandle());

    currentTexRectCount = 0;
    currTex = BGFX_INVALID_HANDLE;
}

void RenderEngine::flushQueuedTexRect()
{
    changeRenderState(RenderState::DrawTexRects);

    if (texRectSorted.empty())
    {
        return;
    }
    const auto& entry = texRectSorted.back();
    texRectSorted.pop_back();
    const auto& wrapper = texRectData[entry.vecIdx];

    const bgfx::TextureHandle arrayHandle =
        texRectData[entry.vecIdx].arrayHandle;
    if (currentTexRectCount > 0 && bgfx::isValid(currTex)
        && (currTex.idx != arrayHandle.idx || currViewId != wrapper.viewId
            || currLayer != wrapper.layer))
    {
        submitTexRects();
    }

    if (currentTexRectCount > 0 && currentTexRectCount >= texRectCapacity)
    {
        submitTexRects();
    }

    if (currentTexRectCount == 0)
    {
        if (!allocateForTexRects(countSameBatch(wrapper)))
        {
            return;
        }
        currTex = arrayHandle;
        currViewId = wrapper.viewId;
        currLayer = wrapper.layer;
    }

    TexRectData* inst =
        reinterpret_cast<TexRectData*>(idbTex.data) + currentTexRectCount;
    inst->rect = wrapper.texRectData.rect;
    inst->atlasUv = wrapper.texRectData.atlasUv;
    inst->rotLay = wrapper.texRectData.rotLay;
    inst->uvOffScale = wrapper.texRectData.uvOffScale;
    inst->colorAbgr = wrapper.texRectData.colorAbgr;
    currentTexRectCount++;
}

void RenderEngine::flushQueuedTexRects()
{
    while (!texRectSorted.empty())
    {
        flushQueuedTexRect();
    }
}

uint32_t RenderEngine::countSameBatch(const TexRectDataWrapper& first) const
{
    uint32_t count = 1;
    for (auto it = texRectSorted.rbegin();
         it != texRectSorted.rend() && count < maxTexPerDrawCall;
         ++it, ++count)
    {
        const auto& next = texRectData[it->vecIdx];
        if (next.arrayHandle.idx != first.arrayHandle.idx
            || next.viewId != first.viewId || next.layer != first.layer)
        {
            break;
        }
    }
    return count;
}

bool RenderEngine::allocateForTexRects(uint32_t count)
{
    // Only what is needed: there are many small batches, and the buffer for all
    // of them in a frame is limited
    const uint16_t stride = static_cast<uint16_t>(sizeof(TexRectData));
    texRectCapacity = bgfx::getAvailInstanceDataBuffer(count, stride);
    if (texRectCapacity < count)
    {
        warnBufferFull();
    }
    if (texRectCapacity == 0)
    {
        return false;
    }
    bgfx::allocInstanceDataBuffer(&idbTex, texRectCapacity, stride);
    return true;
}

void RenderEngine::zoom(float amount, const vec2& curserPx, bool instant)
{
    updateWorldView(0.0f);
    float zoomStep = camMoveCfg[static_cast<size_t>(viewMode)].zoomStep;
    float maxZoom = camMoveCfg[static_cast<size_t>(viewMode)].maxZoom;
    float minZoom = camMoveCfg[static_cast<size_t>(viewMode)].minZoom;

    zoomPxPos = curserPx;
    zoomWorldPos = screenToWorldPixel(curserPx);

    worldZoomDes =
        std::clamp(worldZoomDes * std::pow(zoomStep, amount), minZoom, maxZoom);
    if (instant)
    {
        worldZoom = worldZoomDes;
    }
    persistentCamPos[static_cast<size_t>(viewMode)].zoom = worldZoomDes;
}

void RenderEngine::panWorld(PanDirection dirX, PanDirection dirY)
{
    float panSpeed = camMoveCfg[static_cast<size_t>(viewMode)].panSpeed;
    worldCameraX += (float)dirX * panSpeed / worldZoom;
    worldCameraY += (float)dirY * panSpeed / worldZoom;
    applyCameraSectorRebase();
}

void RenderEngine::panWorld(const glm::vec2& delta)
{
    worldCameraX += delta.x;
    worldCameraY += delta.y;
    // todo: rebase guard missing. This leads to weird artifacts with sector
    // jumps not too critical right now, this enables pan during smooth zoom
    // if(zoomSmoothing)
    // {
    //     zoomWorldPos += delta;
    // }
    applyCameraSectorRebase();
}

void RenderEngine::setWorldShape(const def::WorldShape* worldShape)
{
    this->worldShape = worldShape;
}

void RenderEngine::applyCameraSectorRebase()
{
    if (!worldShape)
    {
        return;
    }
    // if (viewMode == GameViewMode::Map)
    // {
    //     sectorOffsetX = activeSectorX;
    //     sectorOffsetY = activeSectorY;
    //     worldCameraX = std::clamp(worldCameraX,
    //                               -worldShape->sectorSize / 2.0f,
    //                               worldShape->sectorSize / 2.0f);
    //     worldCameraY = std::clamp(worldCameraY,
    //                               -worldShape->sectorSize / 2.0f,
    //                               worldShape->sectorSize / 2.0f);
    // }
    else
    {
        int deltaOffsX = std::clamp(
            (int)floorf(worldCameraX / worldShape->sectorSize + 0.5f),
            (int32_t)(-sectorOffsetX),
            (int32_t)(worldShape->numSectorX - 1) - sectorOffsetX);
        int deltaOffsY = std::clamp(
            (int)floorf(worldCameraY / worldShape->sectorSize + 0.5f),
            (int32_t)(-sectorOffsetY),
            (int32_t)(worldShape->numSectorY - 1) - sectorOffsetY);
        sectorOffsetX += deltaOffsX;
        sectorOffsetY += deltaOffsY;
        worldCameraX =
            std::clamp(worldCameraX - deltaOffsX * worldShape->sectorSize,
                       -worldShape->sectorSize / 2.0f,
                       worldShape->sectorSize / 2.0f);
        worldCameraY =
            std::clamp(worldCameraY - deltaOffsY * worldShape->sectorSize,
                       -worldShape->sectorSize / 2.0f,
                       worldShape->sectorSize / 2.0f);
    }

    saveViewCameraState(viewMode);
}

void RenderEngine::screenToSectorCoords(const vec2& screenPx,
                                        def::SectorCoords& sectorCoords) const
{
    vec2 worldPos = screenToWorldPixel(screenPx);
    worldToSectorCoords(worldPos, sectorCoords);
}

void RenderEngine::screenToSectorCoordsRel(
    const vec2& screenRel,
    def::SectorCoords& sectorCoords) const
{
    vec2 worldPos = screenToWorldRel(screenRel);
    worldToSectorCoords(worldPos, sectorCoords);
}

void RenderEngine::worldToSectorCoords(const vec2& worldPos,
                                       def::SectorCoords& sectorCoords) const
{
    if (!worldShape)
    {
        return;
    }
    const float sectorSizeHalf = worldShape->sectorSize / 2.0f;
    int xOffset = (int)floorf(worldPos.x / worldShape->sectorSize + 0.5f);
    sectorCoords.pos.x = std::clamp(
        xOffset + sectorOffsetX, 0, (int32_t)(worldShape->numSectorX - 1));
    int yOffset = (int)floorf(worldPos.y / worldShape->sectorSize + 0.5f);
    sectorCoords.pos.y = std::clamp(
        yOffset + sectorOffsetY, 0, (int32_t)(worldShape->numSectorY - 1));

    const float S = worldShape->sectorSize;
    // worldPos is in camera-local space (same as worldCamera* after rebasing).
    // Absolute sector sx has world center sx*S in absolute coords; in local
    // space that center is (sx - sectorOffset) * S — see Sector / worldToLocal
    // style math.
    const float cx = (float(sectorCoords.pos.x) - float(sectorOffsetX)) * S;
    const float cy = (float(sectorCoords.pos.y) - float(sectorOffsetY)) * S;
    sectorCoords.sectorPos = {
        std::clamp(worldPos.x - cx, -sectorSizeHalf, sectorSizeHalf),
        std::clamp(worldPos.y - cy, -sectorSizeHalf, sectorSizeHalf)};
}

void RenderEngine::getViewportRect(smath::Rect& rect) const
{
    const vec2 tl = screenToWorldRel(vec2(-1.0f, 1.0f));
    const vec2 br = screenToWorldRel(vec2(1.0f, -1.0f));
    rect.x = tl.x;
    rect.y = tl.y;
    rect.z = br.x;
    rect.w = br.y;
}

TextureHandle RenderEngine::getTextureHandle(const std::string& name)
{
    return textureLoader.getTextureHandle(name);
}

bool RenderEngine::getTexturePixelSize(const std::string& name,
                                       glm::vec2& sizePx)
{
    const TextureHandle handle = textureLoader.getTextureHandle(name);
    if (!handle.isValid())
    {
        return false;
    }
    return getTexturePixelSize(handle, sizePx);
}

bool RenderEngine::getTexturePixelSize(TextureHandle textureHandle,
                                       glm::vec2& sizePx)
{
    Texture* texture = textureLoader.getTextureLib().getItem(textureHandle);
    if (texture == nullptr)
    {
        return false;
    }
    const StoragePtr storage = texture->getStoragePtr();
    sizePx = glm::vec2(storage.rect.width, storage.rect.height);
    return true;
}

bool RenderEngine::getTextureFilePath(const std::string& name,
                                      std::string& pathOut)
{
    const TextureHandle handle = textureLoader.getTextureHandle(name);
    if (!handle.isValid())
    {
        return false;
    }
    const Texture* texture = textureLoader.getTextureLib().getItem(handle);
    if (texture == nullptr)
    {
        return false;
    }
    pathOut = texture->getPath();
    return !pathOut.empty();
}

std::vector<std::string> RenderEngine::getTextureNames() const
{
    return textureLoader.getTextureNames();
}

void RenderEngine::panWorldTo(const def::SectorCoords& sectorCoords)
{
    sectorOffsetX = sectorCoords.pos.x;
    sectorOffsetY = sectorCoords.pos.y;
    worldCameraX = sectorCoords.sectorPos.x;
    worldCameraY = sectorCoords.sectorPos.y;
    applyCameraSectorRebase();
}

void RenderEngine::clbToggleMap()
{
    if (viewMode == GameViewMode::Map)
    {
        viewMode = GameViewMode::ThirdPerson;
        restoreViewCameraState(GameViewMode::ThirdPerson);
    }
    else
    {
        viewMode = GameViewMode::Map;
        restoreViewCameraState(GameViewMode::Map);
    }
}

void RenderEngine::gotoModdingTools()
{
    viewMode = GameViewMode::ModdingTools;
    restoreViewCameraState(GameViewMode::ModdingTools);
}

void RenderEngine::startGame()
{
    viewMode = GameViewMode::ThirdPerson;
    restoreViewCameraState(GameViewMode::ThirdPerson);
}

void RenderEngine::saveViewCameraState(GameViewMode mode)
{
    persistentCamPos[static_cast<size_t>(mode)].x = worldCameraX;
    persistentCamPos[static_cast<size_t>(mode)].y = worldCameraY;
    persistentCamPos[static_cast<size_t>(mode)].xOffs = sectorOffsetX;
    persistentCamPos[static_cast<size_t>(mode)].yOffs = sectorOffsetY;
    persistentCamPos[static_cast<size_t>(mode)].zoom = worldZoom;
}

void RenderEngine::restoreViewCameraState(GameViewMode mode)
{
    worldCameraX = persistentCamPos[static_cast<size_t>(mode)].x;
    worldCameraY = persistentCamPos[static_cast<size_t>(mode)].y;
    sectorOffsetX = persistentCamPos[static_cast<size_t>(mode)].xOffs;
    sectorOffsetY = persistentCamPos[static_cast<size_t>(mode)].yOffs;
    worldZoom = persistentCamPos[static_cast<size_t>(mode)].zoom;
    if (worldZoom < camMoveCfg[static_cast<size_t>(mode)].minZoom)
    {
        worldZoom = camMoveCfg[static_cast<size_t>(mode)].minZoom;
    }
    if (worldZoom > camMoveCfg[static_cast<size_t>(mode)].maxZoom)
    {
        worldZoom = camMoveCfg[static_cast<size_t>(mode)].maxZoom;
    }
}

void RenderEngine::setActiveSector(int32_t sectorX, int32_t sectorY)
{
    activeSectorX = sectorX;
    activeSectorY = sectorY;
}

}  // namespace gfx
// Explicitly instantiate ItemLib<Geometry> to ensure Handle is fully defined
// Must be outside the gfx namespace
template class con::ItemLib<gfx::Geometry>;
