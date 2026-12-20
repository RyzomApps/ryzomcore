FILE(GLOB SRC *.cpp)

ADD_EXECUTABLE(saddle_merge ${SRC})

TARGET_LINK_LIBRARIES(saddle_merge PRIVATE NeL::misc NeL::3d nel_gltf)
NL_DEFAULT_PROPS(saddle_merge "NeL, Tools, 3D: saddle_merge")
NL_ADD_RUNTIME_FLAGS(saddle_merge)

INSTALL(TARGETS saddle_merge RUNTIME DESTINATION ${NL_BIN_PREFIX} COMPONENT tools3d)