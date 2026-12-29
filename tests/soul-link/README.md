# Soul link tests

These run two real copies of the emulator, without a screen, and connect them
through a stand-in relay on this machine. A tiny DS program takes the place of
the game. It has the same mailbox layout in memory as Project PM, and no game
code or data, so no ROM is needed.

    cmake -B build -DBUILD_SOUL_LINK_TESTS=ON
    cmake --build build
    ctest --test-dir build --output-on-failure

Linux only. A run takes about four minutes. To run one test:

    cd tests/soul-link
    SOUL_LINK_TESTAPP=../../build/soul-link-testapp \
        python3 -m unittest -v test_bridge.Connecting

`SOUL_LINK_MENU_SECONDS` sets how long the menu stays open in its test.

| File | What it is |
| --- | --- |
| `test_bridge.py` | The tests of the link itself |
| `test_pc_warning.py` | Those of the warning about a pair that is split between a party and the PC. Its rules are tested in `../../test/soul-link` |
| `standin.py` | Makes the stand-in program, and starts and controls an emulator |
| `relay.py` | The stand-in relay, which can also drop connections |
| `TestControl.cpp` | Lets the tests drive the emulator. It is not part of melonDS itself |

## What they can't show

Only a play test with the real game can confirm:

- anything the game or the soul link add-on decides: faints, encounters,
  linked pairs, the graveyard boxes, money and items
- that the real mailboxes match the layout the bridge expects
- shared battles, trades and what each player sees on screen
- the community relay, whose timeouts may differ from the stand-in's
- Windows: these tests build and run on Linux

## Known gaps

A test marked `@known_gap` describes how the build should behave but doesn't
yet. It is skipped while it fails in the way its mark says. Any other failure
counts, and so does passing: then remove the mark.
