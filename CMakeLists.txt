cmake_minimum_required(VERSION 3.14...4.1)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Backend selection
option(USE_WAYLAND "Enable Wayland backend for GLFW" OFF)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/03597a01ee50ed33e9dfd640b249b4be3799d395.zip
)

# GLFW backend configuration
if(USE_WAYLAND)
    set(GLFW_BUILD_X11 OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_WAYLAND ON CACHE BOOL "" FORCE)
else()
    set(GLFW_BUILD_X11 ON CACHE BOOL "" FORCE)
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
endif()

project(
    SHPY-2d
    VERSION 1.0
    LANGUAGES CXX)

# Debug | Release | Profile — usage: see cmake/SphyBuildTypes.cmake
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SphyBuildTypes.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SphyTargetKind.cmake")

# Define DEBUG only for Debug configuration.
add_compile_definitions($<$<CONFIG:Debug>:DEBUG>)

set(GAME_NAME "sphy2d" CACHE STRING "Game name used for save files and binaries")

if(APPLE AND EXISTS "/opt/homebrew/opt/icu4c")
    set(ICU_ROOT "/opt/homebrew/opt/icu4c")

    set(ICU_INCLUDE_DIR
        "${ICU_ROOT}/include"
        CACHE PATH "ICU include directory"
    )

    set(ICU_LIBRARY
        "${ICU_ROOT}/lib/libicuuc.dylib"
        CACHE FILEPATH "ICU uc library"
    )

    set(ICU_I18N_LIBRARY
        "${ICU_ROOT}/lib/libicui18n.dylib"
        CACHE FILEPATH "ICU i18n library"
    )
endif()

find_package(Boost REQUIRED COMPONENTS regex thread chrono program_options)
find_package(GTest REQUIRED)
find_package(ICU REQUIRED COMPONENTS uc i18n)

include(FetchContent)
FetchContent_Declare(
   spine-cpp
   GIT_REPOSITORY https://github.com/esotericsoftware/spine-runtimes.git
   GIT_TAG 4.3
   SOURCE_SUBDIR spine-cpp
)
FetchContent_MakeAvailable(spine-cpp)

if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(spine-cpp PRIVATE -frtti)
elseif (MSVC)
    target_compile_options(spine-cpp PRIVATE /GR)
endif()

# add third party libraries
add_subdirectory(thirdparty/yaml-cpp yaml-cpp)
add_subdirectory(thirdparty/spdlog spdlog)
add_subdirectory(thirdparty/concurrentqueue concurrentqueue)
add_subdirectory(thirdparty/bitsery bitsery)
add_subdirectory(thirdparty/glfw)
if(TARGET glfw)
    add_library(glfw::glfw ALIAS glfw)
endif()
add_subdirectory(thirdparty/freetype)
if(TARGET freetype)
    add_library(Freetype::Freetype ALIAS freetype)
endif()
add_subdirectory(thirdparty/rmlui)
add_subdirectory(thirdparty/rectpack2D)
add_subdirectory(thirdparty/entt)
add_subdirectory(thirdparty/magic_enum)
# daScript as subproject: disable optional modules that expect standalone
# `${CMAKE_SOURCE_DIR}/modules/...` layout.
set(DAS_GLFW_DISABLED ON CACHE BOOL "" FORCE)
set(DAS_AUDIO_DISABLED ON CACHE BOOL "" FORCE)
set(DAS_STDDLG_DISABLED ON CACHE BOOL "" FORCE)
set(DAS_STBIMAGE_DISABLED ON CACHE BOOL "" FORCE)
set(DAS_TOOLS_DISABLED OFF CACHE BOOL "" FORCE)
set(DAS_TUTORIAL_DISABLED ON CACHE BOOL "" FORCE)
set(DAS_TESTS_DISABLED ON CACHE BOOL "" FORCE)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SphyDaScript.cmake")
sphy_add_dascript_subdirectory()
add_subdirectory(src)

set(DEPLOY_SCRIPT ${CMAKE_SOURCE_DIR}/scripts/deploy.sh)
set(DEPLOY_DIR ${CMAKE_SOURCE_DIR}/deploy)
set(RUN_SERVER_SAVE_DIR ${CMAKE_SOURCE_DIR}/saves)

# Find bash
find_program(BASH_EXECUTABLE bash)
if(NOT BASH_EXECUTABLE)
    message(FATAL_ERROR "bash not found")
endif()
# Custom target to run deploy script
# Pass build directory and executable paths to the script
add_custom_target(deploy
    COMMAND ${BASH_EXECUTABLE} ${DEPLOY_SCRIPT} ${DEPLOY_DIR} ${CMAKE_BINARY_DIR} "$<TARGET_FILE:game-client>" "$<TARGET_FILE:game-server>"
    DEPENDS game-client game-server shaders
    COMMENT "Deploying modules and executables to ${DEPLOY_DIR}"
)

add_custom_target(
    run-server
    COMMAND ${DEPLOY_DIR}/game-server -s "${RUN_SERVER_SAVE_DIR}/test"
    DEPENDS deploy
    COMMENT "Running server (save: ${RUN_SERVER_SAVE_DIR})"
)

add_custom_target(
    run-client
    COMMAND ${DEPLOY_DIR}/game-client
    DEPENDS deploy
    COMMENT "Running client"
)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SphyProfiling.cmake")

enable_testing()

set(TEST_LIBS
    GTest::gtest_main
    sphy_misc_containers
    sphy_misc_data_definitions
    Boost::chrono
    Boost::thread
    Boost::program_options
)

add_executable(
    test-shelf-allocator
    test/test-shelf-allocator.cpp
)
target_link_libraries(
    test-shelf-allocator
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-shelf-allocator
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-draw-queue
    test/test-draw-queue.cpp
)
target_link_libraries(
    test-draw-queue
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-draw-queue
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/client/render
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-coll-sweep
    test/test-coll-sweep.cpp
)
target_link_libraries(
    test-coll-sweep
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-coll-sweep
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/networking
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs/systems
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-collision
    test/test-collision.cpp
)
target_link_libraries(
    test-collision
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-collision
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/game-objects/libraries
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/obj-pool
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/magic_enum/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs-comp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/networking
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs/systems
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-navigation
    test/test-navigation.cpp
)
target_link_libraries(
    test-navigation
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-navigation
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/networking
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs/systems
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ai/combat
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs-comp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/world
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/containers
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/magic_enum/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-client-sync
    test/test-client-sync.cpp
    src/core/client/render/particle-system.cpp
    src/core/client/render/thruster-fire.cpp
    src/core/client/render/muzzle-fire.cpp
    src/core/client/render/impact-fx.cpp
    src/core/game-objects/libraries/lib-race.cpp
    src/core/game-objects/libraries/lib-hull.cpp
)
target_link_libraries(
    test-client-sync
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-client-sync
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/networking
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/client
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/client/render
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs-comp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/game-objects/libraries
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/obj-pool
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/opool-client
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/magic_enum/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-world-setup
    test/test-world-setup.cpp
    src/core/server/world-setup.cpp
)
target_link_libraries(
    test-world-setup
    PRIVATE
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-world-setup
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/server
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/faction
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs-comp
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/magic_enum/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-audio
    test/test-audio.cpp
    src/core/game-objects/libraries/lib-sfx.cpp
)
target_link_libraries(
    test-audio
    PRIVATE
    sphy_client_audio
    helper
    ${TEST_LIBS}
)
target_include_directories(
    test-audio
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/game-objects/libraries
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/magic_enum/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

add_executable(
    test-user-input
    test/test-user-input.cpp
    src/core/client/ui/user-input.cpp
    src/core/client/ui/gamepad.cpp
    src/core/client/ui/crosshair.cpp
)
target_link_libraries(
    test-user-input
    PRIVATE
    helper
    glfw
    ${TEST_LIBS}
)
target_include_directories(
    test-user-input
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/helper
    ${CMAKE_CURRENT_SOURCE_DIR}/src/misc/data-definitions
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ai
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ecs-comp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/client/ui
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/magic_enum/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/bitsery/include
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/entt/src
)

include(GoogleTest)
gtest_discover_tests(test-shelf-allocator)
gtest_discover_tests(test-draw-queue)
gtest_discover_tests(test-coll-sweep)
gtest_discover_tests(test-collision)
gtest_discover_tests(test-navigation)
gtest_discover_tests(test-client-sync)
gtest_discover_tests(test-world-setup)
gtest_discover_tests(test-audio)
gtest_discover_tests(test-user-input)
