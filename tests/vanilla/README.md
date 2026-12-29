# Tests that play the real game

These run the original Pokemon Platinum (US, Rev 1) in the emulator's core,
without a window and as fast as it goes, about 400 frames a second. The same
input always gives the same result, so two runs can be compared byte by byte.

The game isn't here, and nothing taken from it may be added. The tests use a
build of [pret/pokeplatinum](https://github.com/pret/pokeplatinum), which gives
both the ROM (they check that it is the exact original) and the names and
addresses of its functions. If its build can't reach wrapdb.mesonbuild.com, put
`yyjson_0.12.0-1_patch.zip` from github.com/mesonbuild/wrapdb releases in
`subprojects/packagecache`.

    cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_VANILLA_TESTS=ON \
        -DBUILD_QT_SDL=OFF -DENABLE_OGLRENDERER=OFF
    ninja -C build
    export POKEPLATINUM=/path/to/pokeplatinum

- `ds.py`: input, memory, savestates and screenshots of any DS game
- `platinum.py`: this game. `ready_to_travel()` is a good start: a player on
  Route 202 with a few Pokemon. `warp()`, `give_mon()`, `give_item()`,
  `start_battle()` and `call("AnyFunctionOfTheGame", ...)` make other ones

A small example:

    from platinum import ready_to_travel
    game = ready_to_travel()
    game.start_battle(species=399, level=5)
    game.remove_agent()         # the test's own code is out of the game again
    game.run(900)
    game.screenshot("battle.png")
