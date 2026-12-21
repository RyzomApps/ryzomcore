# Tests of the fishing state machine and rules (game_share/fishing.h), and of the achievements
# definitions file (player_manager/achievement_defs.cpp).

add_test_executable(ryzom_fishing_test
        fishing_session.test.cpp
        fishing_spot_def.test.cpp
        fishing_stock.test.cpp
        fishing_weather_gate.test.cpp
        fishing_active_spots.test.cpp
)
target_link_libraries(ryzom_fishing_test
        PRIVATE
        Ryzom::gameshare
        NeL::misc
)

# The parser of the achievements definitions file: it is kept free of character code, so it is
# compiled here with its own sources (the fishing counters and the lines it must refuse).
add_test_executable(ryzom_achievement_defs_test
        achievement_defs.test.cpp
        ../player_manager/achievement_defs.cpp
)
target_include_directories(ryzom_achievement_defs_test
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/..
        ${RZ_SERVER_SRC_DIR}
)
target_link_libraries(ryzom_achievement_defs_test
        PRIVATE
        Ryzom::gameshare
        NeL::misc
)
