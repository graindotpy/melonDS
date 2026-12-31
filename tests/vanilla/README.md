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
  `start_battle()` and `call("AnyFunctionOfTheGame", ...)` make other ones.
  `save()` and `continue_game()` go through the save chip. `quiet()` keeps the
  story, wild Pokemon and trainers away, `become("CYCLING")`, `place()` and
  `fish()` act on the player, `characters()` lists who is on the map, and
  `free_memory()`, `sprites()` and `mounts()` help to find leaks
- `linked.py`: the same with our features on, and two games that are linked

A small example:

    from platinum import ready_to_travel
    game = ready_to_travel()
    game.start_battle(species=399, level=5)
    game.remove_agent()         # the test's own code is out of the game again
    game.run(900)
    game.screenshot("battle.png")

## With our features, and with two players

`LinkedPlatinum` is a `Platinum` with the features of `src/frontend/qt_sdl/vanilla`
in it, run in the same order as in the emulator. New ones are built in without a
change here. `Pair` links two of them, as players 1 and 2:

    from linked import LinkedPlatinum, Pair
    from platinum import ready_to_travel
    rules = {"Vanilla.Rules": 1}        # as in the menu; a feature not named here is off
    pair = Pair(ready_to_travel(1, LinkedPlatinum(rules)), ready_to_travel(2, LinkedPlatinum(rules)))
    pair.connect()
    pair.run(60, "up", "down")          # frames, and what each of them presses
    pair.a.start_battle(species=399, level=5)   # b goes on too, with no button down
    pair.delay = 20                     # frames that a message takes from now on
    pair.lose = lambda sender, message: sender is pair.a    # drops these. None: nothing is lost
    chip = pair.b.save_chip()
    pair.disconnect("b")                # or both, without a name
    pair.restart("b")                   # off and on. save=chip: with an older save
    print(pair.shown("a"), pair.a.changes(), pair.a.log())

The features' clock counts emulated frames, so runs with features are repeatable
too. `record_writes()` and `writes()` tell what the emulator's half of the features
wrote into the game.

`test_linked.py` tests all this and the link itself, in about a minute:

    cd tests/vanilla && python3 -m unittest -v test_linked

`test_rules.py` plays the soul link rules. It takes about 15 minutes, so give it a
class or a test, or run several at once:

    python3 -m unittest -v test_rules.Deaths

`test_tracker.py` checks what the soul link window is given to show:
`game.tracker()` is that, as in `vanilla/Tracker.h`. `game.soul_link()` is what the
local data server gives to other programs.

`test_multiplayer.py` lets two players see each other in the overworld, in about
five minutes, or one if its classes run side by side. For a long search for leaks:

    VANILLA_CHANGES=120 python3 -m unittest test_multiplayer.Leaks.test_many_map_changes

## Does a feature change the rest of the game?

`witness.py` plays the same random input with and without a feature and compares
what matters after each pass of the game's main loop: both random number
generators, the save data, the characters on the map and the player's place.

    from witness import compare
    result = compare(plain_game, game_with_feature, state, seed=1, loops=1000)
    print(result.difference)            # None, or (loop, what)

`test_vanilla.py` does that with all features on at once: walking in five places,
three battles, and next to a friend. It also checks that with all of them off the
whole memory is the original's. Run it after every change to the features, about
four minutes. `test_followers.py` uses `witness.py` too. To see the walking pictures as well, name a modded
copy in FOLLOWER_SPRITES; without one it uses the icons of the original game.
