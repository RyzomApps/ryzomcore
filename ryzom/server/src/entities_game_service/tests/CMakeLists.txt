# Tests of the fishing state machine and rules (game_share/fishing.h).

add_test_executable(ryzom_fishing_test
        fishing_session.test.cpp
)
target_link_libraries(ryzom_fishing_test
        PRIVATE
        Ryzom::gameshare
        NeL::misc
)
