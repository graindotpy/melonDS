# Tests that play the real game, which isn't here: see README.md

add_library(vanilla-runner SHARED Runner.cpp)
target_link_libraries(vanilla-runner PRIVATE core)
