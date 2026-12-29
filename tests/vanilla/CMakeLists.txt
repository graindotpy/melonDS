# Tests that play the real game, which isn't here: see README.md

# The features of the original Platinum, without the emulator around them
set(VANILLA ${CMAKE_SOURCE_DIR}/src/frontend/qt_sdl/vanilla)
file(GLOB VANILLA_SOURCES CONFIGURE_DEPENDS ${VANILLA}/*.cpp)

add_library(vanilla-runner SHARED Runner.cpp LinkRunner.cpp ${VANILLA_SOURCES})
target_include_directories(vanilla-runner PRIVATE ${VANILLA})
target_link_libraries(vanilla-runner PRIVATE core)
