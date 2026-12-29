FILE(GLOB SRC *.cpp *.h)

# Local copy of the shared aissheets header (Ryzom::aissheets), not a target
# source.
LIST(REMOVE_ITEM SRC
        ${CMAKE_CURRENT_SOURCE_DIR}/sheets.h)

# Standalone performance harness (NPC-56), built as its own target below.
LIST(REMOVE_ITEM SRC
        ${CMAKE_CURRENT_SOURCE_DIR}/kai_bench.cpp)

ADD_EXECUTABLE(ryzom_kai_service WIN32 ${SRC})

TARGET_INCLUDE_DIRECTORIES(ryzom_kai_service PRIVATE ${RZ_SERVER_SRC_DIR} ${MYSQL_INCLUDE_DIR})

TARGET_LINK_LIBRARIES(ryzom_kai_service
        PRIVATE
        Ryzom::adminmodules
        Ryzom::aissheets
        Ryzom::gameshare
        Ryzom::servershare
        Ryzom::aishare
        NeL::misc
        NeL::net
        NeL::georges
        NeL::ligo
)

NL_DEFAULT_PROPS(ryzom_kai_service "Ryzom, Services: AI Service (KAI)")
NL_ADD_RUNTIME_FLAGS(ryzom_kai_service)

IF (WITH_PCH)
    target_precompile_headers(ryzom_kai_service PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/stdpch.h)
ENDIF ()

INSTALL(TARGETS ryzom_kai_service RUNTIME DESTINATION sbin COMPONENT services)

IF (WITH_TESTING)
    add_test_executable(ryzom_kai_schedule_test
            tests/kai_schedule_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_roles.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_world_state.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/ai_script_data_manager.cpp)
    target_include_directories(ryzom_kai_schedule_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_schedule_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_attraction_test
            tests/kai_attraction_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_attraction.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_attraction_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_attraction_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_gossip_test
            tests/kai_gossip_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_gossip.cpp)
    target_include_directories(ryzom_kai_gossip_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_gossip_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_freepoint_test
            tests/kai_freepoint_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_freepoint_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_freepoint_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_relief_test
            tests/kai_relief_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_relief.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_relief_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_relief_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_script_test
            tests/kai_script_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_script.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_script_semantic.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_script_compile.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_roles.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_hot_reload.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_script_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_script_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_stat_test
            tests/kai_stat_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_stat.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/ai_variables.cpp)
    target_include_directories(ryzom_kai_stat_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_stat_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_budget_test
            tests/kai_budget_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_budget.cpp)
    target_include_directories(ryzom_kai_budget_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_budget_test
            PRIVATE
            NeL::misc
            NeL::net
            NeL::ligo)

    # KAI performance harness (NPC-56): fixed 1000-group scene, prints a tick
    # time / work / memory report and asserts the scene counters. Run it with
    #   cmake --build build/ryzom --config Release --target ryzom_kai_bench
    #   ryzom_kai_bench.exe            (prints the report)
    # or through ctest: -R ryzom_kai_bench
    add_test_executable(ryzom_kai_bench
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_bench.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_budget.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_lod.cpp)
    target_include_directories(ryzom_kai_bench
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_bench
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_patrol_test
            tests/kai_patrol_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_patrol.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp)
    target_include_directories(ryzom_kai_patrol_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_patrol_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_guard_post_test
            tests/kai_guard_post_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_guard_post.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_guard_post_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_guard_post_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_reaction_test
            tests/kai_reaction_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_reaction.cpp)
    target_include_directories(ryzom_kai_reaction_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_reaction_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_scene_test
            tests/kai_scene_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_scene.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_scene_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_scene_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_event_chain_test
            tests/kai_event_chain_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_event_chain.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/ai_script_data_manager.cpp)
    target_include_directories(ryzom_kai_event_chain_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_event_chain_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc
            NeL::net
            NeL::ligo)
    add_test_executable(ryzom_kai_gathering_test
            tests/kai_gathering_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_gathering.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_attraction.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_gathering_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_gathering_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_danger_test
            tests/kai_danger_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_danger.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_schedule.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_danger_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_danger_test
            PRIVATE
            Ryzom::aishare
            Ryzom::gameshare
            NeL::misc)
    add_test_executable(ryzom_kai_ambient_test
            tests/kai_ambient_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_ambient.cpp)
    target_include_directories(ryzom_kai_ambient_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_ambient_test
            PRIVATE
            Ryzom::aissheets
            Ryzom::gameshare
            Ryzom::servershare
            Ryzom::aishare
            NeL::misc
            NeL::net
            NeL::georges
            NeL::ligo)

    add_test_executable(ryzom_kai_lod_test
            tests/kai_lod_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_lod.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_budget.cpp)
    target_include_directories(ryzom_kai_lod_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_lod_test
            PRIVATE
            NeL::misc)

    add_test_executable(ryzom_kai_roads_test
            tests/kai_roads_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_roads.cpp)
    target_include_directories(ryzom_kai_roads_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_roads_test
            PRIVATE
            NeL::misc)

    add_test_executable(ryzom_kai_relations_test
            tests/kai_relations_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_relations.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_scene.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_gossip.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/kai_freepoint.cpp)
    target_include_directories(ryzom_kai_relations_test
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${RZ_SERVER_SRC_DIR}
            ${CMAKE_SOURCE_DIR}/ryzom/common/src)
    target_link_libraries(ryzom_kai_relations_test
            PRIVATE
            Ryzom::gameshare
            NeL::misc)
ENDIF ()

