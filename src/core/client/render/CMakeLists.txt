add_library(sphy_client_render INTERFACE)

target_sources(sphy_client_render INTERFACE
    render-engine.cpp
    texture.cpp
    particle-system.cpp
    thruster-fire.cpp
    muzzle-fire.cpp
    impact-fx.cpp
    shader.cpp
)

target_include_directories(sphy_client_render
    INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
