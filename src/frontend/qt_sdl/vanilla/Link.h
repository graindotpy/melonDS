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

#ifndef VANILLA_LINK_H
#define VANILLA_LINK_H

// Adds our features to the original US Rev 1 Platinum without changing the
// game file. When the game is opened, its copy in the emulator's memory gets a
// few redirected calls, and the code they lead to is put in memory the game
// never uses. With every feature off, or any other game, nothing is touched.

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Feature.h"

namespace Vanilla
{

// What the features need from the emulator around the game
struct Host
{
    virtual ~Host() = default;
    virtual u32 NowMs() = 0;
    virtual void Send(const u8* data, u32 len) = 0;     // to every other player, if any
    virtual void Show(const std::string& text) = 0;
    virtual void Log(const std::string& text) = 0;
    virtual std::string SavePath() = 0;
    virtual void Track(const TrackerView& /*view*/) {}  // from the rules, whenever something in it changes
    virtual std::string FilePath(const std::string& /*key*/) { return {}; }     // of an Option that is a file
};

constexpr u32 kInFile = 0xFFFFFFFE;     // for a change to a data file, which has no fixed place in memory

// One change to the game's own code or data
struct Change
{
    int feature = 0;
    u32 kind = 0;           // VP_HOOK_..., without the part
    u32 part = 0;           // VP_PART
    u32 address = 0;        // in memory
    u32 overlay = 0;        // or VP_STATIC, or kInFile
    std::string name;       // of a FileChange
    u32 romOffset = 0;      // in the game file, which itself stays as it was
    std::vector<u8> before, after;
};

struct WriteRecord
{
    int feature = 0;
    std::string name;       // empty inside the feature's own block
    u32 address = 0;
    std::vector<u8> before, after;
};

bool IsOriginalPlatinum(const u8* rom, u32 len);    // reads the whole ROM if the header fits

class Link
{
public:
    using Settings = std::function<int(const std::string& key, int def)>;

    explicit Link(Host& host);
    // Another set of features than the usual ones, for tests
    Link(Host& host, std::vector<std::unique_ptr<Feature>> features);
    ~Link();

    static std::vector<std::unique_ptr<Feature>> AllFeatures();     // Features.cpp

    // ---- the game ----
    // A cartridge was put in. rom is its copy in memory, which must stay valid
    // until Detach or the next Open. Applies what the settings ask for. False if
    // this isn't the game or no feature is on.
    bool Open(u8* rom, u32 len, const Settings& settings);
    bool Apply(const Settings& settings);       // the settings may have changed: before each reset
    void Detach();                              // the cartridge is gone
    void Restarted(melonDS::NDS& nds);          // right after a reset, before the first frame
    // Right after loading a savestate. Fits tells whether it was made with the same
    // features on. If not, it's best taken back: characters of ours could be left in
    // it, and it doesn't bring its copy of the save along. StateLoaded makes such a
    // state run anyway.
    bool Fits(const melonDS::NDS& nds) const;
    void StateLoaded(melonDS::NDS& nds);
    void Frame(melonDS::NDS& nds);              // after every emulated frame

    bool IsGame() const { return isGame; }      // it is the original Platinum
    bool Active() const { return active; }      // and at least one feature is on
    const u8* ROM() const { return rom; }
    u32 Enabled() const { return enabled; }
    bool On(int id) const { return active && (enabled & (1u << id)) != 0; }
    bool BlocksSavestates() const;
    const std::vector<std::unique_ptr<Feature>>& Features() const { return features; }

    // ---- the other players ----
    // Regularly, also while paused. session changes with every new online game;
    // myRole is 0 without one. nds is null when no game runs.
    void Service(melonDS::NDS* nds, u32 session, int myRole);
    void Receive(melonDS::NDS* nds, int role, const u8* data, u32 len);
    std::vector<Peer> Peers() const;            // everyone in the original game
    bool SameBuild(const Peer& peer) const { return peer.build == build; }

    // ---- for the check that the rest of the game is as it was ----
    const std::vector<Change>& Changes() const { return changes; }
    std::string ChangesAsText() const;
    void RecordWrites(bool on) { recordWrites = on; writes.clear(); }
    const std::vector<WriteRecord>& Writes() const { return writes; }
    u32 RefusedWrites() const { return refused; }

private:
    friend class Context;
    struct Block { u32 base = 0, size = 0; };
    static Block BlockOf(int id);

    Feature* Find(int id) const;
    bool AddHooks(int id, const u8* code, u32 len);
    bool AddFileChanges(const Feature& feature);
    bool Wanted(const Change& hook) const;
    void Install(melonDS::NDS& nds);
    bool GameLoaded(const melonDS::NDS& nds) const;
    bool CodeInPlace(const melonDS::NDS& nds) const;
    bool PatchMemory(melonDS::NDS& nds);
    bool DoWrite(melonDS::NDS& nds, int feature, const char* name, u32 addr, const void* data, u32 len);
    bool Usable(const Peer& peer, int id) const;    // feature id works between us and them
    void Hello();
    void HelloFrom(melonDS::NDS* nds, int role, const u8* data, u32 len);
    void SendTagged(int id, const void* data, u32 len);
    void Joined(melonDS::NDS& nds, int role);
    void Left(melonDS::NDS* nds, int role);
    void Compare(int role);

    struct RemotePeer : Peer { u32 epoch = 0; u16 nextSeq = 0; };

    Host& host;
    std::vector<std::unique_ptr<Feature>> features;

    // The menus read these three from another thread
    std::atomic<bool> isGame { false }, active { false };
    std::atomic<u32> enabled { 0 };     // bit n: feature n
    bool running = false;       // and the game has started them
    bool gameOpen = false;      // it is the game, and an emulator runs it
    u32 build = 0;              // of all our code
    std::map<int, u32> parts;   // of each feature that is on, bit n is VP_PART(n)
    std::map<std::string, int> settings;
    u8* rom = nullptr;          // the cartridge's, with the changes in it
    u32 romLen = 0;
    std::vector<Change> changes;                            // made to the ROM in memory
    std::vector<Change> hooks;                              // of every feature, on or off
    std::vector<Change> fileChanges;                        // the same, for data files
    std::vector<std::pair<u32, std::vector<u8>>> blocks;    // the code in memory: address, bytes
    u32 bootsSeen = 0;          // the core's count, 0 before the first start

    u32 session = 0;
    int myRole = 0;
    u32 epoch = 0;              // changes when the others must send everything again
    u16 sendSeq = 0;
    u32 lastHello = 0;
    bool helloDue = true;
    std::map<int, RemotePeer> peers;
    bool compareDue = false;    // with no feature on, nothing else looks at the differences
    std::string told;           // the last warning about a difference, so it's shown once

    bool recordWrites = false;
    std::vector<WriteRecord> writes;
    u32 refused = 0;
};

}

#endif // VANILLA_LINK_H
