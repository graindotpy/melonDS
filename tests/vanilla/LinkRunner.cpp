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

// The original Platinum with our features (src/frontend/qt_sdl/vanilla), run the
// way the emulator runs them, but without its window, settings file and network.
// What a console sends is kept until the test takes it, and the test decides
// if and when it reaches another one. linked.py is the other side of this.
// The ds_ functions of Runner.cpp work on these consoles too, apart from
// ds_frame: use link_frame.

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Console.h"
#include "Link.h"
#include "NDSCart.h"
#include "RTC.h"
#include "Tracker.h"

using namespace melonDS;

namespace
{

// A feature with nothing in the game but its shared struct, for tests of the
// link itself. It tells the other player the last thing the test put in Say.
class TestFeature : public Vanilla::Feature
{
public:
    struct Box
    {
        u32 Count, Say;             // from the test: raise Count to send Say
        u32 Heard;                  // what the other player's said last, 0 when they're gone
        u32 Messages, Resets, Joined, Left;     // since the console was opened
    };
    static constexpr u32 kBase = VP_FOLLOWERS_BASE, kEnd = kBase + sizeof(VpHeader);

    int Id() const override { return VP_ID_FOLLOWERS; }
    const char* Label() const override { return "Test"; }
    const char* Key() const override { return "Vanilla.Test"; }
    const u8* Code() const override { return (const u8*)&Header; }
    u32 CodeSize() const override { return sizeof(Header); }

    void Reset(Vanilla::Context& c) override { Now.Count = Now.Say = Now.Heard = 0; Now.Resets++; Store(c); }
    void Frame(Vanilla::Context& c) override
    {
        const Box box = c.ReadMailbox<Box>();
        if (box.Count == Now.Count) return;
        Now.Count = box.Count;
        Now.Say = box.Say;
        c.Send(&Now.Say, 4);
    }
    void Receive(Vanilla::Context& c, int, const u8* data, u32 len) override
    {
        if (len == 4) memcpy(&Now.Heard, data, 4);
        Now.Messages++;
        Store(c);
    }
    void PeerJoined(Vanilla::Context& c, int) override
    {
        if (Now.Say) c.Send(&Now.Say, 4);
        Now.Joined++;
        Store(c);
    }
    void PeerLeft(Vanilla::Context& c, int) override { Now.Heard = 0; Now.Left++; Store(c); }

private:
    void Store(Vanilla::Context& c)
    {
        c.Write(c.Mailbox() + offsetof(Box, Heard), &Now.Heard, sizeof(Box) - offsetof(Box, Heard));
    }

    const VpHeader Header = { VP_MAGIC, VP_ABI, VP_ID_FOLLOWERS, kEnd, kEnd + sizeof(Box), kEnd, kEnd,
        kEnd, sizeof(Box), 0, 0, 0 };
    Box Now = {};
};

using Settings = std::map<std::string, int>;

// "Vanilla.Rules=1", one per line
Settings Parse(const char* text)
{
    Settings list;
    std::string all = text ? text : "";
    for (size_t at = 0; at < all.size(); )
    {
        const size_t end = std::min(all.find('\n', at), all.size());
        const std::string line = all.substr(at, end - at);
        const size_t eq = line.find('=');
        if (eq != std::string::npos) list[line.substr(0, eq)] = atoi(line.c_str() + eq + 1);
        at = end + 1;
    }
    return list;
}

std::vector<std::unique_ptr<Vanilla::Feature>> FeaturesFor(const Settings& settings)
{
    if (!settings.count("Vanilla.Test")) return Vanilla::Link::AllFeatures();
    std::vector<std::unique_ptr<Vanilla::Feature>> list;
    list.push_back(std::make_unique<TestFeature>());
    return list;
}

struct Linked : Vanilla::Host
{
    explicit Linked(Settings s) : Set(std::move(s)), Link(*this, FeaturesFor(Set)) {}

    // Emulated time, so that every run is the same
    u32 NowMs() override { return (u32)(Frames * 1000 / 60) + AddedMs; }
    void Send(const u8* data, u32 len) override { Out.emplace_back(data, data + len); }
    void Show(const std::string& text) override { Shown.push_back(text); Log("[Vanilla] shown: " + text + "\n"); }
    void Log(const std::string& text) override { Logged.push_back(text); }
    std::string SavePath() override { return Path; }
    std::string FilePath(const std::string& key) override { return Files[key]; }
    void Track(const Vanilla::TrackerView& view) override { Tracked = view; Tracks++; }

    // A feature that isn't named is off. An option that isn't is what it is for a new player.
    int Get(const std::string& key, int def) const
    {
        const auto it = Set.find(key);
        if (it != Set.end()) return it->second;
        for (const auto& f : Link.Features()) if (key == f->Key()) return 0;
        return def;
    }
    Vanilla::Link::Settings Getter() { return [this](const std::string& key, int def) { return Get(key, def); }; }

    void Service(NDS& nds)
    {
        Link.Service(&nds, Session, Role);
        std::vector<std::pair<int, std::vector<u8>>> in;
        in.swap(In);
        for (const auto& [role, data] : in) Link.Receive(&nds, role, data.data(), (u32)data.size());
    }

    Settings Set;
    Vanilla::Link Link;
    u64 Frames = 0;
    u32 AddedMs = 0;
    u32 Session = 0;
    int Role = 0;
    std::vector<std::pair<int, std::vector<u8>>> In;
    std::deque<std::vector<u8>> Out;
    std::vector<u8> Taken;          // the message link_message gave out last
    std::vector<std::string> Shown, Logged;
    std::string Path, Text;
    Vanilla::TrackerView Tracked;
    u32 Tracks = 0;
    std::map<std::string, std::string> Files;
};

Linked& Of(Console* con) { return *(Linked*)con->Linked.get(); }

}

// ---- the console ----

// Like ds_open. settings has a line like "Vanilla.Rules=1" for each one, a
// choice being its place in the list. With "Vanilla.Test" there is only TestFeature.
API Console* link_open(const u8* rom, u32 romLen, const u8* save, u32 saveLen, int jit, const char* settings)
{
    auto con = InsertCart(rom, romLen, save, saveLen, jit);
    if (!con) return nullptr;
    auto linked = std::make_shared<Linked>(Parse(settings));
    con->Linked = linked;
    const auto* cart = con->DS->GetNDSCart();
    linked->Link.Open(const_cast<u8*>(cart->GetROM()), cart->GetROMLength(), linked->Getter());
    PowerOn(*con, [&] { linked->Link.Restarted(*con->DS); });
    return con.release();
}

// Off and on again. The save chip and the clock go on, everything else is lost.
// save, if any, replaces what is on the chip. settings, if any, replaces all of them.
API void link_restart(Console* con, const u8* save, u32 saveLen, const char* settings)
{
    Linked& linked = Of(con);
    NDS& nds = *con->DS;
    if (settings) linked.Set = Parse(settings);
    if (save) nds.SetNDSSave(save, saveLen);
    int year, month, day, hour, minute, second;
    nds.RTC.GetDateTime(year, month, day, hour, minute, second);
    linked.Link.Apply(linked.Getter());
    PowerOn(*con, [&]
    {
        nds.RTC.SetDateTime(year, month, day, hour, minute, second);
        linked.Link.Restarted(nds);
    });
}

// ds_frame and the features' part, in the emulator's order
API void link_frame(Console* con, u32 keys, int x, int y)
{
    Linked& linked = Of(con);
    linked.Service(*con->DS);
    ds_frame(con, keys, x, y);
    linked.Frames++;
    linked.Link.Frame(*con->DS);
}

// Time that passes without a frame, as if the emulator were paused
API void link_wait(Console* con, u32 ms) { Of(con).AddedMs += ms; Of(con).Service(*con->DS); }

// Right after ds_load_state: whether the emulator would keep that state
API int link_fits(Console* con) { return Of(con).Link.Fits(*con->DS); }
// After ds_load_state
API void link_state_loaded(Console* con) { Of(con).Link.StateLoaded(*con->DS); }

API int link_active(Console* con) { return Of(con).Link.Active(); }
API int link_blocks_savestates(Console* con) { return Of(con).Link.BlocksSavestates(); }
API u32 link_time(Console* con) { return Of(con).NowMs(); }
// What the features get to know as the game's .sav. Empty unless set
API void link_save_path(Console* con, const char* path) { Of(con).Path = path; }

// The file that was picked for an option. Counts from the next reset
API void link_file(Console* con, const char* key, const char* path) { Of(con).Files[key] = path; }

// Whether there is a setting with that name
API int link_known(Console* con, const char* key)
{
    for (const auto& f : Of(con).Link.Features())
    {
        if (f->Key() == std::string(key)) return 1;
        for (const Vanilla::Option& o : f->Options()) if (o.key == key) return 1;
    }
    return 0;
}

// ---- the other players ----

// session changes with every new online game. 0 and role 0: none
API void link_session(Console* con, u32 session, int role)
{
    Linked& linked = Of(con);
    if (session != linked.Session) linked.In.clear();
    linked.Session = session;
    linked.Role = role;
}

// Takes the oldest message this console sent. 0 if there is none, otherwise
// its size, and its bytes in out until the next call
API u32 link_message(Console* con, const u8** out)
{
    Linked& linked = Of(con);
    if (linked.Out.empty()) return 0;
    linked.Taken = std::move(linked.Out.front());
    linked.Out.pop_front();
    *out = linked.Taken.data();
    return (u32)linked.Taken.size();
}

// A message from the player with that role. It is read at the start of the next frame.
API void link_deliver(Console* con, int role, const u8* data, u32 len)
{
    Of(con).In.emplace_back(role, std::vector<u8>(data, data + len));
}

// The players in the original game: role, features, build, 1 if that is the same as ours
API u32 link_peers(Console* con, u32* out, u32 max)
{
    u32 n = 0;
    for (const Vanilla::Peer& p : Of(con).Link.Peers())
    {
        if (n == max) break;
        const u32 row[4] = { (u32)p.role, p.features, p.build, Of(con).Link.SameBuild(p) };
        memcpy(out + 4 * n++, row, sizeof(row));
    }
    return n;
}

// ---- what happened ----

// Line n of those shown to the player, or of the log. Null after the last
API const char* link_shown(Console* con, u32 n) { return n < Of(con).Shown.size() ? Of(con).Shown[n].c_str() : nullptr; }
API const char* link_logged(Console* con, u32 n) { return n < Of(con).Logged.size() ? Of(con).Logged[n].c_str() : nullptr; }

API const char* link_changes(Console* con) { return (Of(con).Text = Of(con).Link.ChangesAsText()).c_str(); }

// What the soul link window would show, as JSON, and how often it got something new
API const char* link_tracker(Console* con)
{
    const Vanilla::TrackerView& view = Of(con).Tracked;
    const auto quoted = [](const std::string& s)
    {
        std::string out = "\"";
        for (char ch : s) { if (ch == '"' || ch == '\\') out += '\\'; out += ch; }
        return out + "\"";
    };
    const auto number = [](const char* name, int n) { return "\"" + std::string(name) + "\":" + std::to_string(n) + ","; };
    const auto mon = [&](bool has, const Vanilla::TrackedPokemon& p) -> std::string
    {
        if (!has) return "null";
        std::string ivs;
        for (int iv : p.ivs) ivs += (ivs.empty() ? "" : ",") + std::to_string(iv);
        return "{" + number("key", p.key) + number("box", p.box) + number("species", p.species) + number("form", p.form)
            + number("level", p.level) + number("egg", p.egg) + number("dead", p.dead) + number("shiny", p.shiny)
            + number("several", p.several) + number("details", p.details) + number("icon", p.icon ? (int)p.icon->size() : 0)
            + "\"ivs\":[" + ivs + "],\"name\":" + quoted(p.name) + ",\"species_name\":" + quoted(p.speciesName) + "}";
    };
    const auto pairs = [&](const std::vector<Vanilla::TrackedPair>& list)
    {
        std::string out;
        for (const Vanilla::TrackedPair& p : list)
            out += (out.empty() ? "{" : ",{") + number("key", p.key) + number("state", (int)p.state)
                + number("mine_missing", (int)p.mineMissing) + number("theirs_missing", (int)p.theirsMissing)
                + "\"place\":" + quoted(p.place) + ",\"mine\":" + mon(p.hasMine, p.mine) + ",\"theirs\":" + mon(p.hasTheirs, p.theirs) + "}";
        return "[" + out + "]";
    };
    return (Of(con).Text = "{" + number("playing", view.playing) + number("other", (int)view.other)
        + number("other_details", view.otherDetails) + number("updates", (int)Of(con).Tracks)
        + "\"party\":" + pairs(view.party) + ",\"pairs\":" + pairs(view.pairs) + "}").c_str();
}

// What the local data server would answer
API const char* link_soul_link(Console* con) { return (Of(con).Text = Vanilla::Json(Of(con).Tracked)).c_str(); }

// Starts over with an empty list, or stops
API void link_record_writes(Console* con, int on) { Of(con).Link.RecordWrites(on != 0); }
API u32 link_refused_writes(Console* con) { return Of(con).Link.RefusedWrites(); }
// Write n since link_record_writes: its size, or -1 after the last
API int link_write(Console* con, u32 n, int* feature, const char** name, u32* addr, const u8** before, const u8** after)
{
    const auto& writes = Of(con).Link.Writes();
    if (n >= writes.size()) return -1;
    const Vanilla::WriteRecord& w = writes[n];
    *feature = w.feature;
    *name = w.name.c_str();
    *addr = w.address;
    *before = w.before.data();
    *after = w.after.data();
    return (int)w.after.size();
}
