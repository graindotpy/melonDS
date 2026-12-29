# The soul link rules

The standard ones: https://nuzlockeuniversity.ca/nuzlocke-variants/soul-link-nuzlocke-rules/
`guest/rules.c` keeps this player's own record and carries out orders, `Rules.cpp`
compares both players' games and gives them. `RulesPokemon.cpp` reads the party
and the boxes.

## What happens

- Nothing counts before a player has had a Poke Ball. The rules act on the other
  player's game once both have.
- The first wild battle in an area (by the name on the map) is its encounter. No
  catch there, for whatever reason: the area is lost for both. After that the bag
  refuses balls there, without using one up, and Safari Balls miss.
- What both caught in the same area is linked. So are the starters, the Eevee, the
  Porygon, the Pokemon from Riley's and Cynthia's eggs, and those from the four
  trades inside the game. Eggs from the day care, fossils and event Pokemon aren't.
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

A save is linked with one other save, by trainer ID. With any other one, a copy of
itself or a third player the rules wait, and say so. The menu has a setting that
accepts one new friend.

## What is written to the save

All of it by `guest/rules.c`, in the overworld when the player could walk, or right
when a battle's outcome is copied to the save. Nothing at all with the rules off.
The emulator's half writes only into our own block.

| What | Where |
|---|---|
| `RulesSave`, 88 bytes | SaveData + 0x4428, the unused end of the Underground's part |
| The mark of the dead, 0xD1ED | on the Pokemon, in the unused field `MON_DATA_UNUSED_114` |
| HP 0 | a dead one that can't leave the party |
| The party and the boxes | moving a dead one, with the game's own functions |
| The mailbox | its mail, like the PC does it |
| Chatot's cry | reset if the last Chatot leaves the party, like the PC does it |

The 88 bytes are `Underground.padding` in pret/pokeplatinum. No code of the game
names them. Only `Underground_Init` and the clearing of a whole save write there, both
for a new game. They're inside the part that the save's checksum is about, so the game
loads such a save, with or without our emulator, and keeps them when it saves.
Anything there that isn't a sound record of ours is left alone, and the rules stay
off for that save.

Moving a Pokemon sets the game's flag for a full save. A power cut while saving thus
gives the old party with the old boxes, or the new with the new.

`tests/vanilla/test_rules.py` checks this in the real game, among others: the same
buttons with and without the rules give the same save and the same random numbers.
