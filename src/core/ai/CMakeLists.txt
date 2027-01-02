
add_library(sphy_misc_ai INTERFACE)

target_sources(sphy_misc_ai INTERFACE
    task-details.cpp
    task-nodes.cpp
    task-system.cpp
    basic/task-basic.cpp
    basic/target-tracker.cpp
    combat/enemy-search.cpp
    combat/reaction.cpp
    combat/task-attack.cpp
    combat/task-defend.cpp
    combat/task-escort.cpp
    combat/task-hunt.cpp
    industry/task-collect.cpp
    industry/task-mine.cpp
    industry/task-salvage.cpp
    module/task-turret.cpp
    module/turret-groups.cpp
    module/turret-orders.cpp
    subordinates.cpp
    support/support.cpp
    support/task-support.cpp
)

target_include_directories(sphy_misc_ai INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    basic
    combat
    industry
    module
    support
)

target_link_libraries(sphy_misc_ai
    INTERFACE
    helper
    sphy_misc_data_definitions
    sphy_misc_containers
    EnTT::EnTT
    magic_enum::magic_enum
    sphy_core_ecs
    sphy_core_ecs_components
)
