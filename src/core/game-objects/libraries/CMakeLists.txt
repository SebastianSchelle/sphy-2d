add_library(sphy_core_game_objects_libs INTERFACE)
target_sources(sphy_core_game_objects_libs INTERFACE
    lib-hull.cpp
    lib-textures.cpp
    lib-modules.cpp
    lib-collider.cpp
    lib-drone.cpp
    lib-station-part.cpp
    lib-projectile.cpp
    lib-item.cpp
    lib-asteroid.cpp
    lib-race.cpp
    lib-recipes.cpp
    lib-sfx.cpp
)

target_include_directories(sphy_core_game_objects_libs
    INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
