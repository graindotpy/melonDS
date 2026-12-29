# Tests for the Project PM bridge. They run the real emulator, headless, with a
# small stand-in program instead of the game. See README.md.
# Linux only: the frontend's objects are reused as they are.

find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(soul-link-testapp
    TestControl.cpp
    $<TARGET_OBJECTS:melonDS>
)
add_dependencies(soul-link-testapp melonDS)

# The same settings the frontend itself is built with
target_include_directories(soul-link-testapp PRIVATE
    $<TARGET_PROPERTY:melonDS,INCLUDE_DIRECTORIES>)
target_compile_definitions(soul-link-testapp PRIVATE
    $<TARGET_PROPERTY:melonDS,COMPILE_DEFINITIONS>)
target_link_libraries(soul-link-testapp PRIVATE
    $<TARGET_PROPERTY:melonDS,LINK_LIBRARIES>)

add_test(NAME soul-link-bridge
    COMMAND ${Python3_EXECUTABLE} -m unittest -v test_bridge
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(soul-link-bridge PROPERTIES
    ENVIRONMENT "SOUL_LINK_TESTAPP=$<TARGET_FILE:soul-link-testapp>;PYTHONDONTWRITEBYTECODE=1"
    TIMEOUT 900)

# The warning about a pair that is split between a party and the PC: its rules
# with stand-in games, and then in the real emulator
set(PC_SOURCES ../../src/frontend/qt_sdl)
set(PC_TESTS ../../test/soul-link)
add_executable(soul-link-pc-game-test ${PC_TESTS}/pc_game_test.cpp ${PC_SOURCES}/SoulLinkPCGame.cpp)
add_executable(soul-link-pc-warning-test ${PC_TESTS}/pc_warning_test.cpp
    ${PC_SOURCES}/SoulLinkPC.cpp ${PC_SOURCES}/SoulLinkPCGame.cpp)
add_executable(soul-link-pc-images ${PC_TESTS}/pc_images.cpp)
foreach(pc_test soul-link-pc-game-test soul-link-pc-warning-test)
    target_include_directories(${pc_test} PRIVATE ${PC_SOURCES})
    target_compile_features(${pc_test} PRIVATE cxx_std_17)
    add_test(NAME ${pc_test} COMMAND ${pc_test})
endforeach()
target_compile_features(soul-link-pc-images PRIVATE cxx_std_17)

add_test(NAME soul-link-pc-warning
    COMMAND ${Python3_EXECUTABLE} -m unittest -v test_pc_warning.PCWarning
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(soul-link-pc-warning PROPERTIES
    ENVIRONMENT "SOUL_LINK_TESTAPP=$<TARGET_FILE:soul-link-testapp>;SOUL_LINK_PC_IMAGES=$<TARGET_FILE:soul-link-pc-images>;PYTHONDONTWRITEBYTECODE=1"
    TIMEOUT 600)
