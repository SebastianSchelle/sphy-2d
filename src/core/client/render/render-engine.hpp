#ifndef RENDER_ENGINE_HPP
#define RENDER_ENGINE_HPP

#include "draw-queue.hpp"
#include "std-inc.hpp"
#include <RmlUi/Core/RenderInterface.h>
#include <bgfx/bgfx.h>
#include <bx/math.h>
#include <config-manager.hpp>
#include <distant-asteroids.hpp>
#include <item-lib.hpp>
#include <magic_enum/magic_enum.hpp>
#include <particle-system.hpp>
#include <shader.hpp>
#include <space-dust.hpp>
#include <spine-integration.hpp>
#include <star-parallax.hpp>
#include <texture.hpp>
#include <vertex-defines.hpp>
#include <world-def.hpp>

namespace gfx
{

#define INVALID_GEOMETRY_HANDLE 0
#define MAX_TRS_VERTICES 1024 * 4
#define MAX_TRS_INDICES 1024 * 6

#define SHAPE_TYPE_RECTANGLE 1.0f
#define SHAPE_TYPE_CIRCLE 2.0f
#define SHAPE_TYPE_TRIANGLE 3.0f
#define SHAPE_TYPE_LINE 4.0f

struct PersistentCamPos
{
    float x;
    float y;
    float xOffs;
    float yOffs;
    float zoom;
};

struct Geometry
{
  public:
    Geometry(const void* vertexData,
             size_t vDatSize,
             const void* indexData,
             size_t iDatSize,
             bgfx::VertexLayout& vertLayout,
             bool use32BitIndices = false);

    bgfx::VertexBufferHandle getVertexBufferHandle() const;
    bgfx::IndexBufferHandle getIndexBufferHandle() const;
    void destroy();

  private:
    bgfx::VertexBufferHandle vbh;
    bgfx::IndexBufferHandle ibh;
};

using GeometryHandle = typename con::ItemLib<Geometry>::Handle;
using GeometryHandleUuid = typename con::ItemLib<Geometry>::HandleUuid;

struct TexRectData
{
    vec4 rect;
    vec4 atlasUv;
    vec4 rotLay;
    vec4 uvOffScale;
    vec4 colorAbgr;
};

struct ZoomPanCfg
{
    float zoomStep;
    float maxZoom;
    float minZoom;
    float panSpeed;
};

enum class PanDirection
{
    Up = -1,
    Down = 1,
    Left = -1,
    Right = 1,
    Stop = 0,
};

struct SelectionFrame
{
    vec2 pos;   // center [m]
    vec2 size;  // of the ship [m], the frame is a bit larger
    uint32_t colorABGR;
    bool selected;  // else only hovered
    float hull;     // 0..1
    float shield;   // 0..1, negative: the ship has no shield
    TextureHandle icon = TextureHandle::Invalid();
};

class RenderEngine
{
  public:
    // Drawing order of everything in the world. Objects with the same index are
    // sorted by shader and texture, see DrawQueue
    constexpr static int16_t zIdxStars = -1000;
    constexpr static int16_t zIdxDistantAsteroids = -900;
    constexpr static int16_t zIdxDustBack = -800;
    constexpr static int16_t zIdxGrid = -700;
    constexpr static int16_t zIdxParticles = -600;  // light below all objects

    constexpr static int16_t zIdxMapIconHull = 0;
    constexpr static int16_t zIdxMapIconStation = 100;

    constexpr static int16_t zIdxAsteroid = -50;
    // In the hangar, below the hull of the ship and all of its modules
    constexpr static int16_t zIdxDroneBelow = -20;
    constexpr static int16_t zIdxShipHull = 0;
    constexpr static int16_t zIdxStation = 50;
    constexpr static int16_t zIdxProjectile = 99;
    constexpr static int16_t zIdxDrone = 100;
    constexpr static int16_t zIdxItem = 110;
    constexpr static int16_t zIdxWeld = 120;

    constexpr static int16_t zIdxShape = 200;  // lines, circles, ...
    constexpr static int16_t zIdxSpine = 300;
    constexpr static int16_t zIdxBeam = 400;
    constexpr static int16_t zIdxEffects = 500;  // fire, smoke and debris
    constexpr static int16_t zIdxDustFront = 600;
    // Information about ships
    constexpr static int16_t zIdxSelection = 700;
    constexpr static int16_t zIdxCrosshair = 800;

    RenderEngine(cfg::ConfigManager& config);
    ~RenderEngine();

    RenderEngine(const RenderEngine&) = delete;
    RenderEngine& operator=(const RenderEngine&) = delete;
    RenderEngine(RenderEngine&&) = delete;
    RenderEngine& operator=(RenderEngine&&) = delete;

    bool initPre();
    bool initPost();
    void shutdown();

    void startFrame();
    void endFrame();

    /**
     * @param width, height  size in pixels
     * @param scale          display scale, zoom 1 is this many pixels per meter
     */
    void setWindowSize(int width, int height, float scale);
    float getDisplayScale() const
    {
        return displayScale;
    }
    glm::ivec2 getWindowPixelSize() const
    {
        return {winWidth, winHeight};
    }

    void setScissorRegion(const glm::vec2& position, const glm::vec2& size);
    void setScissorRegionEnabled(bool enabled);
    void setTransform(const glm::mat4& transform);

    /** @param amount  number of zoom-steps, > 0: closer */
    void zoom(float amount, const vec2& curserPx, bool instant = false);
    void panWorld(PanDirection dirX, PanDirection dirY);
    void panWorld(const glm::vec2& delta);
    void panWorldTo(const def::SectorCoords& sectorCoords);
    void panWorldToFollow(const def::SectorCoords& sectorCoords);
    void setActiveSector(int32_t sectorX, int32_t sectorY);
    void clbToggleMap();
    void gotoModdingTools();
    void startGame();

    void setWorldShape(const def::WorldShape* worldShape);
    void updateWorldView(float dt);

    GameViewMode getViewMode() const
    {
        return viewMode;
    }
    glm::vec2 getWorldCameraPosition() const
    {
        return {worldCameraX, worldCameraY};
    }
    float getWorldZoom() const
    {
        return worldZoom;
    }
    int32_t getSectorOffsetX() const
    {
        return sectorOffsetX;
    }
    int32_t getSectorOffsetY() const
    {
        return sectorOffsetY;
    }

    vec2 screenToWorldPixel(const vec2& screenPx) const;
    vec2 screenToWorldRel(const vec2& screenPosRel) const;

    vec2 worldToScreenPixel(const vec2& worldPos) const;
    vec2 worldToScreenRel(const vec2& worldPos) const;
    void screenToSectorCoords(const glm::vec2& screenPx,
                              def::SectorCoords& sectorCoords) const;
    void screenToSectorCoordsRel(const vec2& screenRel,
                                 def::SectorCoords& sectorCoords) const;
    void worldToSectorCoords(const vec2& worldPos,
                             def::SectorCoords& sectorCoords) const;
    void getViewportRect(smath::Rect& rect) const;

    TextureHandle loadTexture(const std::string& name,
                              const std::string& type,
                              const std::string& path);
    TextureHandle loadTexture(const std::string& name,
                              const std::string& type,
                              const std::string& path,
                              glm::vec2& dimensions);
    TextureHandle generateTexture(const std::string& name,
                                  const std::string& type,
                                  const void* data,
                                  int width,
                                  int height,
                                  const std::string& path = "");
    TextureHandle getTextureHandle(const std::string& name);
    bool getTexturePixelSize(const std::string& name, glm::vec2& sizePx);
    bool getTexturePixelSize(TextureHandle textureHandle, glm::vec2& sizePx);
    bool getTextureFilePath(const std::string& name, std::string& pathOut);
    std::vector<std::string> getTextureNames() const;
    TextureHandle getFallbackTextureHandle() const
    {
        return textureHandleFallback;
    }
    glm::ivec2 getAtlasTextureSize() const;
    size_t getGpuTextureArrayCount() const;
    bool getGpuTextureArrayInfo(size_t index, GpuTextureArrayInfo& out) const;
    std::string getAtlasRegistrySummary() const;
    void fillAtlasDebugGpuArrayOptions(
        std::vector<AtlasDebugSelectOption>& out) const;
    void
    fillAtlasDebugLayerOptions(int gpuArrayIndex,
                               std::vector<AtlasDebugSelectOption>& out) const;
    void
    fillAtlasDebugMipOptions(int gpuArrayIndex,
                             std::vector<AtlasDebugSelectOption>& out) const;
    void fillAtlasDebugKindPickRows(std::vector<AtlasDebugKindPickRow>& out);

    ShaderHandle loadShader(const std::string& name,
                            const std::string& vsPath,
                            const std::string& fsPath);
    void releaseShader(ShaderHandle handle);
    ShaderHandle getShaderHandle(const std::string& name) const;

    GeometryHandle compileGeometry(const void* vertexData,
                                   size_t vDatSize,
                                   const void* indexData,
                                   size_t iDatSize,
                                   bgfx::VertexLayout& vertLayout,
                                   bool use32BitIndices = false);
    void releaseGeometry(GeometryHandle handle);
    void renderCompiledGeometry(GeometryHandle geometryHandle,
                                const glm::vec2& translation,
                                TextureHandle textureHandle,
                                bgfx::ViewId viewId = 0);

    void drawTexturedQuad(const glm::vec2& translation,
                          float rotation,
                          TextureHandle textureHandle,
                          bgfx::ViewId viewId = 0);
    void queueTexRect(const glm::vec2& pos,
                      const glm::vec2& size,
                      TextureHandle textureHandle,
                      float rotationRad,
                      int16_t zIndex,
                      uint32_t colorABGR = 0xffffffff,
                      bgfx::ViewId viewId = 0,
                      const glm::vec2& uvOffset = glm::vec2(0.0f),
                      const glm::vec2& uvScale = glm::vec2(1.0f));
    /**
     * Texture of a ship or module, with scratches, holes and fire.
     *
     * The state of the ship decides how much of it is visible.
     */
    struct ShipDamage
    {
        float damage;   // 0..1, up to 2 for wrecks: 1 is burning, 2 is cold
        float removed;  // 0..1, part which was cut out of a wreck
        float seed;     // 0..1, for different damage of each texture
    };
    void queueShipTexRect(const glm::vec2& pos,
                          const glm::vec2& size,
                          TextureHandle textureHandle,
                          float rotationRad,
                          int16_t zIndex,
                          const glm::vec2& uvOffset,
                          const glm::vec2& uvScale,
                          const ShipDamage& damage);
    /**
     * Logo on a ship, with the same damage as the hull below it.
     *
     * @param hullPos    position of the texture of the hull
     * @param hullRot    its rotation [rad]
     * @param offset     of the logo on this texture, not rotated [m]
     * @param rot        of the logo on this texture [rad]
     * @param colorABGR  alpha is the opacity
     * @param damage     same as for the texture of the hull
     */
    void queueShipLogo(const glm::vec2& hullPos,
                       float hullRot,
                       const glm::vec2& offset,
                       float rot,
                       float size,
                       TextureHandle textureHandle,
                       int16_t zIndex,
                       uint32_t colorABGR,
                       const ShipDamage& damage);
    /**
     * Draws everything what is queued: all functions of the world only add it
     * to the queue. Before the textures are changed, e.g. by the UI.
     */
    void flushDrawQueue();

    void queueSpine(const SpineDrawCommand& cmd,
                    int16_t zIndex = zIdxSpine,
                    bgfx::ViewId viewId = 0);
    void drawShapeRectangle(const glm::vec2& pos,
                            const glm::vec2& size,
                            uint32_t colorABGR,
                            float thickness,
                            float rotationRad = 0.0f,
                            int16_t zIndex = zIdxShape,
                            bgfx::ViewId viewId = 0);
    void drawEllipse(const glm::vec2& pos,
                     const glm::vec2& size,
                     uint32_t colorABGR,
                     float thickness,
                     float rotationRad = 0.0f,
                     int16_t zIndex = zIdxShape,
                     bgfx::ViewId viewId = 0);
    void drawLine(const glm::vec2& start,
                  const glm::vec2& end,
                  uint32_t colorABGR,
                  float thickness,
                  int16_t zIndex = zIdxShape,
                  bgfx::ViewId viewId = 0);
    /**
     * Beam of light. It is drawn over ships and asteroids.
     *
     * @param colorABGR  alpha is the brightness
     * @param width      visible width [m], the glow around it is wider
     * @param hit        the end is at an object, not in empty space
     * @param seed       number of the beam, for different irregularities
     */
    void drawBeam(const glm::vec2& start,
                  const glm::vec2& end,
                  uint32_t colorABGR,
                  float width,
                  bool hit,
                  uint32_t seed);
    /**
     * Arc and sparks of a tool which works at the hull of a ship
     *
     * @param dir   unit vector, away from the hull
     * @param seed  number of the tool, for different sparks
     */
    void drawWeld(const glm::vec2& pos, const glm::vec2& dir, uint32_t seed);
    /** Light, drawn below ships and asteroids */
    void drawParticles(const std::vector<ParticleInstance>& particles);
    /** Of turrets and impacts, drawn above ships and asteroids */
    void drawEffects(const std::vector<ParticleInstance>& particles);
    /** Frame around a ship with its class and state, above all objects */
    void drawSelectionFrame(const SelectionFrame& frame);
    /** @param lock  0..1, 1: snapped to a target */
    void drawCrosshair(const vec2& pos, float lock, uint32_t colorABGR);
    /** Belts and fields of asteroids far behind all objects */
    void drawDistantAsteroids();
    /** Dust clouds of the world, below or above all objects */
    void drawSpaceDust(bool front);
    /** Stars and drifting clouds while there is no world yet */
    void drawLoadingBackground();
    void drawFullScreenTriangles(bgfx::ViewId viewId,
                                 ShaderHandle shaderHandle);
    void drawBlueprintGridBackground(bgfx::ViewId viewId,
                                     ShaderHandle shaderHandle,
                                     float cellWorld,
                                     float majorEveryCells = 5.0f);
    void drawDebugCheckerboard(bgfx::ViewId viewId,
                               ShaderHandle shaderHandle,
                               float cellWorld = 1000.0f,
                               float highlightStrength = 0.08f);
    void drawAtlasDebugLayer(bgfx::ViewId viewId,
                             bgfx::TextureHandle texArray,
                             uint8_t layer,
                             uint8_t mipLevel,
                             uint16_t texWidthFull,
                             uint16_t texHeightFull,
                             int previewX,
                             int previewY,
                             int previewW,
                             int previewH);

    tim::Timepoint getStartTime() const;

  private:
    void cleanupAll();
    void cleanupTextures();
    void cleanupShaders();
    void cleanupGeometry();
    void updateOrtho();

    /** The fallback if it does not exist, nullptr only without fallback */
    const Texture* findTexture(TextureHandle handle);
    /** @param texture  nullptr: none */
    DrawKey makeDrawKey(bgfx::ViewId viewId,
                        int16_t zIndex,
                        ShaderHandle shader,
                        const Texture* texture,
                        uint64_t state);
    /** With two triangles, see ibhRectangle */
    template <typename Vertex>
    void queueQuad(const DrawKey& key, const std::array<Vertex, 4>& vertices);
    /** Shader for the whole window, callback() sets its uniforms */
    void queueFullScreen(bgfx::ViewId viewId,
                         int16_t zIndex,
                         ShaderHandle shader,
                         uint64_t state,
                         std::function<void()> callback);
    void queueParticles(const std::vector<ParticleInstance>& particles,
                        ShaderHandle shader,
                        int16_t zIndex,
                        uint64_t state);
    void queueTexRect(const glm::vec2& pos,
                      const glm::vec2& size,
                      TextureHandle textureHandle,
                      float rotationRad,
                      int16_t zIndex,
                      uint32_t colorABGR,
                      bgfx::ViewId viewId,
                      const glm::vec2& uvOffset,
                      const glm::vec2& uvScale,
                      ShaderHandle shader,
                      const glm::vec2& damageSeed);
    /** Of a batch. False if the shader is not valid */
    bool setDrawState(const DrawKey& key);
    void submitDraw(const DrawKey& key);
    void drawSprites(size_t first, size_t end);
    void drawGeometries(size_t first, size_t end);
    /** Of shaders for geometries, nullptr if it is another one */
    const bgfx::VertexLayout* findVertexLayout(uint16_t program);
    /** False if the buffers for this frame are full, then do not draw */
    [[nodiscard]] bool allocateTransient(const bgfx::VertexLayout& layout);
    void warnBufferFull();

    void enqueueShape(float shapeType,
                      const glm::vec2& pos,
                      const glm::vec2& size,
                      uint32_t colorABGR,
                      float thickness,
                      float rotationRad,
                      int16_t zIndex,
                      bgfx::ViewId viewId);
    void applyCameraSectorRebase();
    void saveViewCameraState(GameViewMode mode);
    void restoreViewCameraState(GameViewMode mode);

    TextureLoader textureLoader;
    cfg::ConfigManager& config;

    con::ItemLib<Geometry> compiledGeometryLib;
    con::ItemLib<ShaderProgram> compiledShaderLib;

    bgfx::VertexBufferHandle vbhRectangle;
    bgfx::IndexBufferHandle ibhRectangle;
    bgfx::VertexBufferHandle vbhFullScreenTriangles;
    bgfx::IndexBufferHandle ibhFullScreenTriangles;

    bgfx::UniformHandle u_translation = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_proj = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_texArray = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_texLayer = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_atlasDbgView = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_atlasPos = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_time = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_starOffset = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_dust = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_rocks = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_grid = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_transform = BGFX_INVALID_HANDLE;

    ShaderHandle shaderHandleSpine = ShaderHandle::Invalid();
    ShaderHandle shaderHandleRml = ShaderHandle::Invalid();
    ShaderHandle shaderHandleShapes = ShaderHandle::Invalid();
    ShaderHandle shaderHandleTexRect = ShaderHandle::Invalid();
    ShaderHandle shaderHandleShip = ShaderHandle::Invalid();
    ShaderHandle shaderHandleBeam = ShaderHandle::Invalid();
    ShaderHandle shaderHandleWeld = ShaderHandle::Invalid();
    ShaderHandle shaderHandleParticle = ShaderHandle::Invalid();
    ShaderHandle shaderHandleMuzzle = ShaderHandle::Invalid();
    ShaderHandle shaderHandleSelection = ShaderHandle::Invalid();
    ShaderHandle shaderHandleCrosshair = ShaderHandle::Invalid();
    TextureHandle textureHandleFallback = TextureHandle::Invalid();

    tim::Timepoint startTime;
    float frameTime;

    int winWidth;
    int winHeight;
    float displayScale = 1.0f;
    float ortho[16];
    float worldCameraX = 0.0f;
    float worldCameraY = 0.0f;
    float worldZoom = 1.0f;
    float worldZoomDes = 1.0f;
    bool zoomSmoothing = false;
    vec2 zoomPxPos;
    vec2 zoomWorldPos;
    float worldView[16];
    float worldViewProj[16];
    float invWvp[16];

    ZoomPanCfg camMoveCfg[static_cast<size_t>(GameViewMode::Count)];
    PersistentCamPos persistentCamPos[static_cast<size_t>(GameViewMode::Count)];

    glm::vec2 scissorRegionPosition;
    glm::vec2 scissorRegionSize;
    bool scissorRegionEnabled;
    int texWidth;
    int texHeight;
    const bgfx::ViewId kWorldView = 0;
    const bgfx::ViewId kUiView = 1;
    glm::mat4 geomTransformMatrix;

    bgfx::TransientVertexBuffer tvbGen;
    bgfx::TransientIndexBuffer tibGen;
    uint32_t trsIndCnt = 0;
    uint32_t trsVertCnt = 0;
    uint32_t trsLayoutHash = 0;  // 0: no buffer
    long lastBufferWarning = 0;

    DrawQueue<TexRectData> drawQueue;
    size_t maxTexPerDrawCall = 1024;

    bool hasShutdown = false;
    const def::WorldShape* worldShape = nullptr;
    int32_t sectorOffsetX = 0;
    int32_t sectorOffsetY = 0;
    int32_t activeSectorX = 0;
    int32_t activeSectorY = 0;
    StarParallax starParallax;
    void drawDustLayers(bool front,
                        const glm::dvec2& camera,
                        float metersPerPx,
                        float strength);

    float distantAsteroids = 1.0f;          // brightness, 0: off
    float distantAsteroidsSize = 90000.0f;  // of the belts [m]
    float spaceDustStrength = 1.0f;
    float spaceDustSize = 6000.0f;  // [m]
    // Of the current frame
    glm::dvec2 cameraGlobal = {0.0, 0.0};
    float metersPerPixel = 1.0f;

    GameViewMode viewMode = GameViewMode::ThirdPerson;
};

}  // namespace gfx

EXT_FMT(gfx::GameViewMode, "{}", magic_enum::enum_name(o));

#endif
