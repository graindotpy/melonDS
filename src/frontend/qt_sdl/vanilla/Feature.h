/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

#ifndef VANILLA_FEATURE_H
#define VANILLA_FEATURE_H

// One thing we add to the original Platinum: what the emulator's half of it
// looks like. The other half runs inside the game, see guest/vp.h. README.md
// explains how to add one. No Qt, sockets or files in here, so that a test can
// run the same code without the emulator's window.

#include <functional>
#include <string>
#include <vector>

#include "types.h"
#include "guest/vp.h"

namespace melonDS { class NDS; }

namespace Vanilla
{

using melonDS::u8;
using melonDS::u16;
using melonDS::u32;

class Link;
struct TrackerView;

struct Peer
{
    int role = 0;           // 1 is the host, 2 to 8 the others
    bool inGame = false;    // has the original Platinum running
    bool original = false;  // has it open, maybe without any feature or not started yet
    u32 features = 0;       // bit n: feature n is on over there
    u32 build = 0;          // differs if their code isn't the same as ours
    u32 seenMs = 0;
};

// A setting in the menu, next to the feature's own switch. Read with
// Context::Setting. Like the switch, a change counts from the next reset.
struct Option
{
    std::string key;                    // in melonDS.toml, such as "Vanilla.LevelCap"
    std::string label;
    std::vector<std::string> choices;   // empty for a plain on/off
    int def = 0;
    // A file the player picks instead: what to show in the file dialog, such as
    // "DS games (*.nds)". Read with Context::FilePath, and choices and def don't count.
    std::string file = {};
};

// A place outside its own block that a feature's emulator half writes to.
struct GameWrite
{
    std::string name;       // what it is, in words: this ends up in the list of changes
    u32 maxLen = 0;
};

// A change to one of the game's data files, such as a script, in the emulator's copy
// of the game. The game reads the file as usual, so nothing of ours is in memory.
// Also for a place in the game's code, if it is fine that a savestate brings the old one
// back: that isn't put right, as it is for a hook.
struct FileChange
{
    std::string name;       // what it is, in words: this ends up in the list of changes
    u32 part = 0;           // only with this part, see Parts
    u32 romOffset = 0;      // in the original
    std::vector<u8> before, after;      // of the same length
    u32 beforeSum = 0;      // if `before` is empty: the FNV-1a of what is there, so that no code of the game is in here
};

// What a feature may use while one of its functions runs. Don't keep it.
class Context
{
public:
    Context(Link& link, int feature, melonDS::NDS* nds) : link(link), feature(feature), nds(nds) {}

    // ---- the game's memory (main RAM), between two frames ----
    // The game may be anywhere in its code then, so don't assume that a struct
    // it is filling in is complete: have the game's half write a counter last.
    bool Valid(u32 addr, u32 len) const;
    bool Read(u32 addr, void* out, u32 len) const;      // false, and zeroes, if out of range
    u8 Read8(u32 addr) const;
    u16 Read16(u32 addr) const;
    u32 Read32(u32 addr) const;

    // Inside the feature's own block. Refused, and logged, anywhere else.
    bool Write(u32 addr, const void* data, u32 len);
    bool Write8(u32 addr, u8 v) { return Write(addr, &v, 1); }
    bool Write16(u32 addr, u16 v) { return Write(addr, &v, 2); }
    bool Write32(u32 addr, u32 v) { return Write(addr, &v, 4); }
    // Anywhere else, named in the feature's GameWrites()
    bool WriteGame(const char* name, u32 addr, const void* data, u32 len);

    // The struct the feature's VP_FEATURE line named. 0 if it has none.
    u32 Mailbox() const;
    template<typename T> T ReadMailbox() const { T t; Read(Mailbox(), &t, sizeof(T)); return t; }
    template<typename T> bool WriteMailbox(const T& t) { return Write(Mailbox(), &t, sizeof(T)); }

    // ---- the other players ----
    bool Linked() const;                    // at least one other player is there, with this feature on
    int MyRole() const;
    std::vector<Peer> Peers() const;        // those with this feature on
    // To every player with this feature on. Arrives in order. If anything gets
    // lost, PeerJoined comes again on this side: send the full state from there.
    bool Send(const void* data, u32 len);

    // ---- the rest ----
    int Setting(const std::string& key) const;  // as it was at the last reset
    std::string FilePath(const std::string& key) const;     // UTF-8. "" if none was picked
    // The game file, as it is in the emulator's memory
    u32 GameSize() const;
    bool ReadGame(u32 offset, void* out, u32 len) const;    // false if that is beyond its end
    u32 NowMs() const;                          // real time, also while paused
    void Show(const std::string& text) const;   // a line on the player's screen
    void Log(const std::string& text) const;
    void Track(const TrackerView& view) const;  // for the soul link window
    std::string SavePath() const;               // of the game's .sav, "" if none
    bool FeatureOn(int id) const;

private:
    Link& link;
    int feature;
    melonDS::NDS* nds;
};

constexpr u32 kMaxMessage = 1900;   // bytes for one Send

class Feature
{
public:
    virtual ~Feature() = default;

    // ---- what it is ----
    virtual int Id() const = 0;                 // VP_ID_...
    virtual const char* Label() const = 0;      // its switch in the menu
    virtual const char* Key() const = 0;        // and in melonDS.toml, such as "Vanilla.Multiplayer"
    virtual bool OnByDefault() const { return true; }
    virtual std::vector<Option> Options() const { return {}; }
    // Which parts of its changes to the game are wanted with these settings: bit n
    // is VP_PART(n), and changes without a part always come along. 0 if there is
    // nothing to do at all: then the feature counts as off.
    virtual u32 Parts(const std::function<int(const std::string& key)>& /*setting*/) const { return ~0u; }
    virtual const u8* Code() const = 0;         // VanillaBlobs::...
    virtual u32 CodeSize() const = 0;
    // Raise it whenever Send's messages change: players with different numbers don't
    // talk. A change to the code inside the game is noticed without it.
    virtual u32 MessageVersion() const { return 1; }
    virtual std::vector<GameWrite> GameWrites() const { return {}; }
    // Not part of the build that players compare: what it changes must not matter to the others
    virtual std::vector<FileChange> FileChanges() const { return {}; }
    // While this feature is on, going back with a savestate would be cheating or break the link
    virtual bool BlocksSavestates(const Link&) const { return false; }

    // ---- when it runs, only while it is on and the game's half has started ----
    // The game was opened, was reset (also with L+R+Start+Select) or came back
    // from a savestate. The game's half has just run its boot function. The
    // players who are there already come next, each with PeerJoined.
    virtual void Reset(Context&) {}
    virtual void Frame(Context&) {}             // after every emulated frame
    virtual void Receive(Context&, int /*role*/, const u8* /*data*/, u32 /*len*/) {}
    // They are there with this feature on. Send them what they need to know.
    // Comes again when their game restarted, or when something was lost on the way.
    virtual void PeerJoined(Context&, int /*role*/) {}
    virtual void PeerLeft(Context&, int /*role*/) {}
};

}

#endif // VANILLA_FEATURE_H
