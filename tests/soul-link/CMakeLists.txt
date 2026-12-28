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
