# The soul link rules

The standard ones: https://nuzlockeuniversity.ca/nuzlocke-variants/soul-link-nuzlocke-rules/
`guest/rules.c` keeps this player's own record and carries out orders, `Rules.cpp`
compares both players' games and gives them. `RulesPokemon.cpp` reads the party
and the boxes.

## What happens

- The rules start in a save when a friend is there who has them on too, and the
  player has a Poke Ball. From then on everything counts, also without the friend.
  They act on the other player's game once both have started.
- Before that nothing in the save is touched, savestates work, and what faints or
  gets away doesn't count. So an old save that is played alone stays as it is,
  although the rules are on by default. A friend who can't be linked with this save,
  see below, doesn't start them either.
- The first wild battle in an area (by the name on the map) is its encounter. No
  catch there, for whatever reason: the area is lost for both. After that the bag
  refuses balls there, without using one up, and Safari Balls miss.
- The dupes clause: a wild Pokemon that the player already has isn't the encounter,
  and neither is any other of its evolution family. Run from it or beat it, and the
  area is still open for both. If it's caught all the same, it is the encounter. What
  counts is that player's party and PC, with the dead ones, but not Eggs or what the
  friend caught and traded over. When two come at once, one that is new is enough. A
  setting switches the clause off. It's about each player's own encounters, so it works
  even if the two have it set differently.
- What both caught in the same area is linked. So are the starters, the Eevee, the
  Porygon, the Pokemon from Riley's and Cynthia's eggs, and those from the four
  trades inside the game. Eggs from the day care, fossils and event Pokemon aren't.
- A Shedinja isn't linked. The Ninjask that it came along with is.
- A player who has two or more from one area, from before the rules started, is told
  so. None of those is linked, until there's only one.
- A lost area can be opened again, such as one that was used up by a dupe before there
  was a clause for that: "Reopen this route" in the quick menu, in that area and while
  both are connected. It works for both players, whoever asks, and waits until neither
  is in a battle or a menu. A Pokemon that was dead only because the friend caught
  nothing there lives again, and stays in the box it is in. If one from there has died
  on its own, the area stays closed. Both have to save before catching anything there:
  if one goes back to a save from before that, the area closes again, and a new catch of
  the other one can die. Without another bit in the save it looks the same as going back
  to a save where a dead one still lived.
- A Pokemon that faints in a battle is dead, also if it's revived in there. So is
  the one linked with it, wherever that is.
- The dead go to boxes 15 to 18, or to a lower one if those are full. One stays in
  the party with 0 HP if there's no place at all, if it's in Amity Square, the
  Battle Frontier or the Distortion World, or if nobody else there is alive. After
  losing with the whole party, the game goes on with them until there's a living one.
- A linked pair that is split between a party and a PC gets a warning, which can be
  switched off. Nothing is moved.
- Battles against the friend, in the Battle Frontier, in Pal Park and the tutorial
  don't count.

The players' present states are compared, not news about them. So it doesn't matter
when a connection drops or a console is switched off: it's put right the next time
they meet. If one goes back to an older save, their failed areas come back from the
other's record, and a Pokemon that is dead for the other dies again. One that lives
in that save isn't hurt.

Opening an area again works the same way: both keep at it until neither save has
anything against that area. The two have to save the game after that. If one goes back
to a save from before, the area is lost for both again.

A save is linked with one other save, by trainer ID. With any other one, a copy of
itself or a third player the rules wait, and say so. The menu has a setting that
accepts one new friend. Somebody who is linked with a third player can't be that one,
unless they have the setting on too.

Savestates can't be loaded once the rules have started, and not while the game is
still booting, because a savestate brings its own copy of the save. For the same reason
the emulator doesn't offer to resume where one left off while the rules are on.

Releasing a living Pokemon, or trading it away, does nothing to its partner.

## What is written to the save

All of it by `guest/rules.c`, in the overworld when the player could walk, or right
when a battle's outcome is copied to the save. Nothing at all with the rules off, or
before they started.
The emulator's half writes only into our own block.

| What | Where |
|---|---|
| `RulesSave`, 88 bytes | SaveData + 0x4428, the unused end of the Underground's part |
| The mark of the dead, 0xD1ED | on the Pokemon, in the unused field `MON_DATA_UNUSED_114`. Back to 0 if its area is opened again |
| HP 0 | a dead one that can't leave the party |
| The party and the boxes | moving a dead one, with the game's own functions |
| The mailbox | its mail, like the PC does it |
| Chatot's cry | reset if the last Chatot leaves the party, like the PC does it |

The 88 bytes are `Underground.padding` in pret/pokeplatinum. No code of the game
names them. Only `Underground_Init` and the clearing of a whole save write there, both
for a new game. They're inside the part that the save's checksum is about, so the game
loads such a save, with or without our emulator, and keeps them when it saves.
The dupes clause keeps nothing there: it looks at the party and the boxes when a
battle starts. So a save goes back and forth between the versions with and without it.

Anything there that isn't a sound record of ours is left alone, and the rules stay
off for that save.

Moving a Pokemon sets the game's flag for a full save. A power cut while saving thus
gives the old party with the old boxes, or the new with the new.

`tests/vanilla/test_rules.py` checks this in the real game, among others: the same
buttons with and without the rules give the same save and the same random numbers.
