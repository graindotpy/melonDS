# Features for the original Platinum

These add things to the unmodified US Rev 1 game while it runs. The game file is
never written to. When it is opened, the copy in the emulator's memory gets a few
redirected calls, and our own code goes into memory the game never uses. With
every feature off, or any other game, nothing is touched.

Each feature has two halves:

- **In the game**: `guest/<name>.c`, ARM code that the game calls. See `guest/vp.h`.
- **In the emulator**: a `Vanilla::Feature` (`Feature.h`), which exchanges a
  struct with the other half and talks to the other player.

`Link` runs them. It knows nothing of Qt, sockets or files, so a test can use it
with only the core: give it a `Vanilla::Host` and call `Open`, `Restarted`,
`Frame`, and `Service` and `Receive` for the link. `VanillaHost` is the one the
emulator uses.

## Adding a feature

1. `guest/<name>.c`. The names, IDs and memory blocks are set in `vp.h`.

       #include "vp.h"
       #include "rules.h"                      // the shared struct, used by both halves
       static RulesBox box VP_SECTION(".vpshared");

       static int myFunction(void* mon) { ... return ((int (*)(void*))VP_FN(0x02012345))(mon); }
       VP_CALL(0x02054321, VP_STATIC, 0x02012345, myFunction);     // or an overlay's number

       static void frame(void) { ... }
       VP_FEATURE(VP_ID_RULES, &box, sizeof(box), 0, frame, 0);

   Data must be zeroed or `const`. All of it is zeroed again whenever the game
   starts, also after L+R+Start+Select, and then `boot` is called.
   Extra files are named `<name>_something.c`.
2. `python3 guest/build.py <name>` writes `blobs/<name>.h`. Commit both. It needs
   `gcc-arm-none-eabi`. `--check` tells whether they still match.
3. `<Name>.cpp` with the `Feature`, a line each in `Features.h` and `Features.cpp`,
   and the file in `../CMakeLists.txt`. `Multiplayer.cpp` is an example. The switch and
   options show up in the menu by themselves, also an option that is a file (`Option::file`).

An option can bring its own changes to the game, so that they are only there when
it is on: put them in a part with `VP_CALL_PART(n, ...)` and name the parts that
the settings ask for in `Feature::Parts`. `guest/items.c` does this.

## The quick menu

Select opens it wherever the X menu would open, except while a road sign is being
shown. `guest/menu.c` runs it as a field
task of the game, so it can't come up in battles, conversations or scenes. What a
player should know:

- **Infinite Repel** follows the rule of a normal Repel: wild Pokemon weaker than
  the first one that can fight stay away. It is remembered in `<save>.menu`. The
  Repel steps in the save aren't touched, so a normal Repel still says when it ends.
- **PC** has the four ways into the boxes, and the Mailbox, the Ball Capsules and,
  for a Champion, the Hall of Fame. Reading and giving Mail puts the picture of the PC
  on the map away and back, which only happens if the player stands at one: without
  that the game crashes anywhere else.
- **Give a status** follows the game's immunities. The turns of sleep are those the
  Pokemon can't move in battle. Only for the party: in a box there is no status.
- **Max happiness** sets a Pokemon to 255, the most there is. Those that evolve by
  happiness can then do so with **Evolve**, or at their next level.
- **Level all** raises party and boxes to the cap of the "items" feature, and never
  lowers anyone. Without a cap it does nothing. It then offers the evolutions the
  party skipped. Those in the boxes are in the list of **Evolve**.
- **Edge party Exp.** brings everyone in the party to one point before the next level.
  Nobody's level changes, so it goes together with the level cap.
- **Moves and forms**:
  - **Relearn a move** has every move the Pokemon could have learned by levelling up
    so far, also as its earlier evolutions. The game doesn't keep a record of moves
    from TMs or as an Egg, so those aren't in it.
  - **Tutor moves** has what the move tutors of the whole region teach it, for nothing
    and from the start.
  - **Change Rotom's form** is there while there is a Rotom that can change. It does what
    the appliances in Rotom's room do, with the game's own function, but needs neither the
    room nor the Secret Key: the form's move takes the place of the last form's, and goes
    when Rotom is normal again. One that knows four other moves has to forget one of
    them, or stays as it is. Two of the same form are fine here.
- **Evolve** is for those that could evolve by a level at this moment.
- Pokemon are picked from a list on the map: a page for the party and one for each box
  that isn't empty, with Left and Right. **Evolve** begins with a page of everyone who can
  evolve now, wherever they are, and into what; Rotom's list has only the Rotoms. After each
  one the list is back where it was, and B leaves it.
- One from a box is worked on in a copy, as it has no stats there, and only its boxed form
  goes back. A Shedinja joins the party, as always.
- **Reopen this route** is there once the soul link rules have started in the save, see
  [RULES.md](RULES.md). The menu only passes the wish on: `rules` does the work.
- Eggs, and Pokemon that are dead by the soul link rules, are never healed, given a
  status, made happy, raised, evolved, taught a move or given another form, in the party
  or in a box. The list says "dead" next to them.
- It stays shut in Amity Square, Pal Park and the Battle Frontier, and its PC also
  in the Distortion World and the Safari Zone.

## Honey trees

An option of "items". Honey on a tree brings its Pokemon at once: the battle comes
right after "The bark was slathered with Honey", not six hours later. Trees that
already had honey on them have waited long enough too, so press A there. The game
picks the Pokemon when the honey goes on, so the species, the chances and the
random numbers are the original's, also the one in ten for no Pokemon at all. The
emulator says so then, because the game doesn't. Nothing new is in the save.

## Rotom

An option of "items". The television in the Old Chateau brings Rotom at any time of
day, not only from 8 in the evening to 4 in the morning. The rest is the original's:
the question, level 20, one try a day, and never again once it's caught. Only one number in
the television's script is different, in the emulator's copy of the game
(`Feature::FileChanges`). There is no code for it in the game's memory, so savestates
from before it still fit, and players with a version from before it can still be linked.

## Berries

An option of "items". The left clerk of the Poke Mart in Jubilife City also sells
Sitrus, Cheri, Chesto, Pecha, Rawst, Aspear, Persim and Lum Berries, for 100 each, after
the Air Mail and Heal Balls it always had. Selling one still brings 10, as in the
original. Like Rotom it is all in `Feature::FileChanges`: the list, where the list is, and
the function that knows a shop's prices. So here too savestates from before it still
fit, though the shop then is as it was until the game starts again, and players with a
version from before it can still be linked.

## Game Corner prizes

An option of "items". Every prize at the Prize Exchange in Veilstone City costs 0 Coins,
and the list says so. Neither Coins nor a Coin Case are needed, and Coins the player has
stay. It is still one prize at a time, as long as there is room in the Bag, and they sell
for what they always did. The slot machines, and buying Coins, are the original's. Like
Rotom, this only changes a script in the emulator's copy of the game. A savestate that was
made inside the building keeps the old prices until the player goes out and in again.

## Spiritomb

An option of "items". Spiritomb comes to the Hallowed Tower on Route 209 as soon as the
Odd Keystone is in it: press A once to put it in, and once more for the battle. The
original wants 32 meetings with other players in the Underground first. The rest is the
original's: the keystone is needed, level 25, and it's used up by the battle. It works in
a save where the keystone was already in the tower. Like Rotom it is one number in a
script (`Feature::FileChanges`), so savestates from before it still fit, and players with
a version from before it can still be linked. The count of meetings isn't touched.

By the soul link rules Spiritomb is an encounter of Route 209, like any other there.

## Forgetting HM moves

An option of "HMs need only the badge", because then no Pokemon has to know them. Where the
game asks which move to forget, it takes an HM move like any other: for TMs and HMs, move
tutors, new levels (also in a battle), evolutions, and in the quick menu for **Relearn a move** and
**Change Rotom's form**. HMs still aren't used up, and the rest of what the game knows about HM moves
stays, such as that the last Pokemon with Surf can't be released from a box. Like Rotom it is
all in `Feature::FileChanges`, two jumps in the game's code, so savestates from before it
still fit, though the game then refuses until it starts again, and players with a version
from before it can still be linked.

## Rules for the code

- Stay in your own block. The emulator half can't write anywhere else, except to
  places named in `GameWrites()`, with `Context::WriteGame`.
- Change as little of the game as possible, always through `VP_CALL` and the
  other hooks. They are checked against the ROM, listed in the log, and applied
  whenever the game loads the overlay. For a data file there is `Feature::FileChanges`. Not below `0x02004000`, which the DS menu
  checks. Two features can't change the same place.
- A feature that is off, or has nothing to do, leaves the game exactly as it was.
  Don't call the game's random number functions, and don't touch the save data
  unless that is what the feature is for.
- Characters added to the overworld need a local ID from `VP_LOCALID_FIRST` to
  `VP_LOCALID_LAST`. They are kept out of the save file then.
- Don't commit anything taken from the game, such as code, text or pictures.
  Addresses and names from pret/pokeplatinum are fine.

## Talking to the other player

`Context::Send` goes to every player with the same feature on and the same build.
Messages arrive in order. `PeerJoined` comes when a player appears, when their
game restarts and when anything was lost, so send the full state from there and
only changes after that. Keep a message under `kMaxMessage` bytes.

## The features

- `multiplayer`: players see each other in the overworld
- `rules`: the soul link rules, see [RULES.md](RULES.md)

## The soul link tracker

`SoulLinkWindow` shows both parties, every linked pair with the place it was met,
IVs, and which pairs are split. It is part of the `rules` feature and only looks:
nothing in the game or the save is written for it.

- `Rules.cpp` makes a `TrackerView` (`Tracker.h`) out of what it knows anyway, and
  gives it to `Host::Track` when something in it changes. `VanillaHost` keeps the
  newest one for the window, which is on another thread.
- `GameFiles` reads the names, the growth tables and the icons from the player's own
  game. None of that is in the source.
- The friend's levels, IVs and Pokemon without a partner come in messages of their own
  ("SLD1" in `Rules.cpp`). A version from before the tracker ignores them, and the
  tracker then shows the friend's linked Pokemon by name only. That's why they didn't
  raise the `MessageVersion`: only one of the two has to update for the rules to go on.
- It is as fresh as the rules' own look at the game: while a battle or a menu is open,
  it shows what was there before.
- The local data server gives the pairs to other programs, as JSON (`Json` in
  `Tracker.cpp`, `/soul-link` in `LOCAL_API.md`), along with the places that are lost
  without a Pokemon on either side, which the window doesn't show.

## Following Pokemon

The first Pokemon of the party that can fight walks behind its player, and the
others see it too. It isn't one of the game's characters but only a picture that
`guest/followers.c` draws along with them, so collisions, scripts, trainers and
the save file have nothing to notice. It goes where its player went, one tile
behind, or almost two for the biggest, which would hide the player. It isn't
there while the player surfs or cycles, in the Underground, in wireless rooms,
in the Distortion World and in the two gyms where the floor itself moves
(Canalave and Sunyshore), and it makes way when another character stands on its
tile. It has no reflection on shiny floors.

The original has walking pictures for only a few species. `FollowerArt` reads
all of them from a modded copy that the player picks in the menu, when the game
starts. Without that file it shows the icons of the party screen, which the
original has for every species. Each player's own files are used for both
Pokemon: only the species, form, gender and shininess go over the link. The
pictures go to video memory bank D, which the overworld leaves unused. If the
game itself claims that bank for a scene, the followers are gone until it is
free again. There is room for two, so with more than two players only the first
one nearby has a follower.
