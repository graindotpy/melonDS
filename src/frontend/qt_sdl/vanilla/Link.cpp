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

#include "Link.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>

#include "NDS.h"
#include "sha1/sha1.hpp"
#include "blobs/core.h"

using namespace melonDS;

namespace Vanilla
{

namespace
{

constexpr u8 kProtocol = 1;
constexpr u32 kHelloMs = 500;
constexpr u32 kGoneMs = 5000;

constexpr u32 kSecureStart = 0x4000, kSecureEnd = 0x4800;   // dumps have it encrypted or not
constexpr u32 kArm9Start = 0x02000000;
// The start-up code checks a checksum over the ROM up to here
constexpr u32 kFirstHook = 0x02004000;
constexpr u8 kNothing[64] = {};

u16 Get16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
u32 Get32(const u8* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
void Put16(u8* p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
void Put32(u8* p, u32 v) { Put16(p, v); Put16(p + 2, v >> 16); }

u32 Fnv(u32 h, const u8* p, u32 n)
{
    for (u32 i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

// Where the code or data at an address in memory is in the ROM. Nothing in
// Platinum is compressed. 0 if it isn't in there.
u32 RomOffset(const u8* rom, u32 romLen, u32 overlay, u32 addr, u32 len)
{
    u32 start, size, offset;
    if (overlay == VP_STATIC)
    {
        offset = Get32(rom + 0x20);
        start = Get32(rom + 0x28);
        size = Get32(rom + 0x2C);
    }
    else
    {
        const u32 table = Get32(rom + 0x50), tableLen = Get32(rom + 0x54), fat = Get32(rom + 0x48);
        if (overlay >= tableLen / 32) return 0;
        const u8* entry = rom + table + overlay * 32;
        start = Get32(entry + 4);
        size = Get32(entry + 8);
        offset = Get32(rom + fat + Get32(entry + 24) * 8);
    }
    if (addr < start || addr - start > size || len > size - (addr - start)) return 0;
    offset += addr - start;
    return (offset + len <= romLen) ? offset : 0;
}

// A Thumb BL from one address to another, both ways
bool EncodeCall(u32 from, u32 to, u8* out)
{
    const s32 d = (s32)((to & ~1u) - (from + 4));
    if (d < -0x400000 || d >= 0x400000) return false;
    Put16(out, 0xF000 | ((d >> 12) & 0x7FF));
    Put16(out + 2, 0xF800 | ((d >> 1) & 0x7FF));
    return true;
}

bool MakeHook(const VpHook& h, const u8* now, std::vector<u8>& after)
{
    switch (VP_HOOK_KIND(h.kind))
    {
    case VP_HOOK_CALL:
        {
            u8 expect[4];
            after.resize(4);
            return EncodeCall(h.site, h.expect, expect) && !memcmp(expect, now, 4)
                && EncodeCall(h.site, h.replace, after.data());
        }
    case VP_HOOK_WORD:
        after.resize(4);
        Put32(after.data(), h.replace);
        return Get32(now) == h.expect;
    case VP_HOOK_HALF:
        after.resize(2);
        Put16(after.data(), h.replace);
        return Get16(now) == h.expect;
    case VP_HOOK_ENTRY:
        {
            // bx pc / nop / ldr pc, [pc, #-4] / address: changes no registers
            const u32 pad = (h.site & 2) ? 2 : 0;
            after.resize(12 + pad);
            if (pad) Put16(after.data(), 0x46C0);
            Put16(after.data() + pad, 0x4778);
            Put16(after.data() + pad + 2, 0x46C0);
            Put32(after.data() + pad + 4, 0xE51FF004);
            Put32(after.data() + pad + 8, h.replace | 1);
            return Get32(now) == h.expect;
        }
    }
    return false;
}

u32 HookLength(const VpHook& h)
{
    if (VP_HOOK_KIND(h.kind) == VP_HOOK_ENTRY) return (h.site & 2) ? 14 : 12;
    return (VP_HOOK_KIND(h.kind) == VP_HOOK_HALF) ? 2 : 4;
}

std::string Hex(const std::vector<u8>& data)
{
    std::string s;
    char b[4];
    for (u8 v : data) { snprintf(b, sizeof(b), "%02x", v); s += b; }
    return s;
}

}


bool IsOriginalPlatinum(const u8* rom, u32 len)
{
    // The whole ROM apart from the part above and the padding at the end
    static const u8 want[20] = { 0xa7, 0x81, 0xf9, 0x6d, 0x34, 0xd1, 0xc2, 0xef, 0x20, 0x16, 0x95, 0xe4, 0x50, 0xb1, 0x11, 0x84, 0x84, 0xbf, 0xa5, 0x10 };

    if (!rom || len < 0x100000 || memcmp(rom + 0x0C, "CPUE", 4) != 0 || rom[0x1E] != 1) return false;
    const u32 used = Get32(rom + 0x80);
    if (used <= kSecureEnd || used > len) return false;

    SHA1_CTX sha;
    u8 got[20];
    SHA1Init(&sha);
    SHA1Update(&sha, rom, kSecureStart);
    SHA1Update(&sha, rom + kSecureEnd, used - kSecureEnd);
    SHA1Final(got, &sha);
    return !memcmp(got, want, 20);
}


Link::Link(Host& host) : Link(host, AllFeatures()) {}

Link::Link(Host& host, std::vector<std::unique_ptr<Feature>> list) : host(host), features(std::move(list))
{
    std::sort(features.begin(), features.end(),
        [](const auto& a, const auto& b) { return a->Id() < b->Id(); });
    std::random_device random;
    epoch = random();

    const u8 version[2] = { kProtocol, VP_ABI };
    build = Fnv(2166136261u, version, 2);
    build = Fnv(build, VanillaBlobs::core, sizeof(VanillaBlobs::core));
    for (const auto& f : features)
    {
        const u8 messages[2] = { (u8)f->Id(), (u8)f->MessageVersion() };
        build = Fnv(Fnv(build, f->Code(), f->CodeSize()), messages, 2);
    }
}

Link::~Link() = default;

Link::Block Link::BlockOf(int id)
{
    switch (id)
    {
    case VP_ID_CORE:        return { VP_CORE_BASE, VP_CORE_SIZE };
    case VP_ID_MULTIPLAYER: return { VP_MULTIPLAYER_BASE, VP_MULTIPLAYER_SIZE };
    case VP_ID_RULES:       return { VP_RULES_BASE, VP_RULES_SIZE };
    case VP_ID_ITEMS:       return { VP_ITEMS_BASE, VP_ITEMS_SIZE };
    case VP_ID_FOLLOWERS:   return { VP_FOLLOWERS_BASE, VP_FOLLOWERS_SIZE };
    case VP_ID_HMS:         return { VP_HMS_BASE, VP_HMS_SIZE };
    case VP_ID_MENU:        return { VP_MENU_BASE, VP_MENU_SIZE };
    }
    return {};
}

Feature* Link::Find(int id) const
{
    for (const auto& f : features) if (f->Id() == id) return f.get();
    return nullptr;
}


// ---- changing the cartridge's copy of the game ----

bool Link::Open(u8* newRom, u32 len, const Settings& get)
{
    changes.clear();
    rom = newRom;
    romLen = len;
    isGame = IsOriginalPlatinum(newRom, len);
    return Apply(get);
}

bool Link::Apply(const Settings& get)
{
    for (const Change& c : changes) memcpy(rom + c.romOffset, c.before.data(), c.before.size());
    changes.clear();
    hooks.clear();
    fileChanges.clear();
    blocks.clear();
    parts.clear();
    settings.clear();
    enabled = 0;
    active = false;
    running = false;
    bootsSeen = 0;
    helloDue = true;
    compareDue = true;
    if (!isGame) return false;

    u32 want = 0;
    for (const auto& f : features)
    {
        const int on = get(f->Key(), f->OnByDefault() ? 1 : 0);
        settings[f->Key()] = on;
        for (const Option& o : f->Options()) if (o.file.empty()) settings[o.key] = get(o.key, o.def);
        const u32 has = on ? f->Parts([this](const std::string& key) { return settings[key]; }) : 0;
        if (!has) continue;
        want |= 1u << f->Id();
        parts[f->Id()] = has | 1;
    }

    // Know every hook, so that a savestate made with other settings can be put right
    bool ok = AddHooks(VP_ID_CORE, VanillaBlobs::core, sizeof(VanillaBlobs::core));
    for (const auto& f : features) ok = AddHooks(f->Id(), f->Code(), f->CodeSize()) && AddFileChanges(*f) && ok;
    if (!ok || !want)
    {
        if (!ok) host.Show("Platinum's extra features couldn't be added");
        return false;
    }
    enabled = want | 1;

    for (const auto* list : { &hooks, &fileChanges })
        for (const Change& h : *list)
        {
            if (!Wanted(h)) continue;
            memcpy(rom + h.romOffset, h.after.data(), h.after.size());
            changes.push_back(h);
        }
    blocks.push_back({ VP_CORE_BASE, std::vector<u8>(VanillaBlobs::core, VanillaBlobs::core + sizeof(VanillaBlobs::core)) });
    for (const auto& f : features)
        if (want & (1u << f->Id()))
            blocks.push_back({ BlockOf(f->Id()).base, std::vector<u8>(f->Code(), f->Code() + f->CodeSize()) });

    active = true;
    host.Log(ChangesAsText());
    return true;
}

void Link::Detach()
{
    Open(nullptr, 0, [](const std::string&, int def) { return def; });
}

bool Link::AddHooks(int id, const u8* code, u32 len)
{
    const Block block = BlockOf(id);
    VpHeader head;
    auto refuse = [&](const char* why, u32 at)
    {
        char text[160];
        snprintf(text, sizeof(text), "[Vanilla] feature %d: %s (%08X)\n", id, why, at);
        host.Log(text);
        return false;
    };

    if (!block.size || len < sizeof(head)) return refuse("no code", len);
    memcpy(&head, code, sizeof(head));
    if (head.magic != VP_MAGIC || head.abi != VP_ABI || head.id != (u32)id) return refuse("bad header", head.magic);
    if (head.codeEnd != block.base + len || head.ramEnd < head.codeEnd || head.ramEnd > block.base + block.size)
        return refuse("doesn't fit its block", head.ramEnd);
    if (head.hooks < block.base || head.hooksEnd < head.hooks || head.hooksEnd > head.codeEnd)
        return refuse("bad hook list", head.hooks);

    for (u32 at = head.hooks; at + sizeof(VpHook) <= head.hooksEnd; at += sizeof(VpHook))
    {
        VpHook h;
        memcpy(&h, code + (at - block.base), sizeof(h));
        const u32 size = HookLength(h);
        const u32 offset = (h.site >= kFirstHook) ? RomOffset(rom, romLen, h.overlay, h.site, size) : 0;
        if (!offset) return refuse("a change is outside the game", h.site);

        Change c;
        c.feature = id;
        c.kind = VP_HOOK_KIND(h.kind);
        c.part = VP_HOOK_PART(h.kind);
        c.address = h.site;
        c.overlay = h.overlay;
        c.romOffset = offset;
        c.before.assign(rom + offset, rom + offset + size);
        for (const Change& other : hooks)
            if (offset < other.romOffset + other.before.size() && other.romOffset < offset + size)
                return refuse("two features change the same place", h.site);
        if (!MakeHook(h, rom + offset, c.after)) return refuse("the game isn't as expected", h.site);
        hooks.push_back(std::move(c));
    }
    return true;
}

bool Link::AddFileChanges(const Feature& feature)
{
    for (const FileChange& f : feature.FileChanges())
    {
        const size_t size = f.after.size();
        const bool inside = size && f.romOffset < romLen && size <= romLen - f.romOffset;
        const bool expected = inside && (f.before.empty() ? Fnv(2166136261u, rom + f.romOffset, (u32)size) == f.beforeSum
            : f.before.size() == size && !memcmp(rom + f.romOffset, f.before.data(), size));
        if (!expected)
        {
            host.Log("[Vanilla] feature " + std::to_string(feature.Id()) + ": the game isn't as expected (" + f.name + ")\n");
            return false;
        }
        Change c;
        c.feature = feature.Id();
        c.part = f.part;
        c.overlay = kInFile;
        c.name = f.name;
        c.romOffset = f.romOffset;
        c.before.assign(rom + f.romOffset, rom + f.romOffset + size);
        c.after = f.after;
        fileChanges.push_back(std::move(c));
    }
    return true;
}

bool Link::Wanted(const Change& hook) const
{
    if (!(enabled & (1u << hook.feature))) return false;
    const auto it = parts.find(hook.feature);
    return it == parts.end() || (it->second & (1u << hook.part)) != 0;
}

std::string Link::ChangesAsText() const
{
    std::string text;
    char line[160];
    for (const Change& c : changes)
    {
        if (c.overlay == kInFile)
        {
            snprintf(line, sizeof(line), " (ROM %07X): ", c.romOffset);
            text += "[Vanilla] feature " + std::to_string(c.feature) + " changes " + c.name + line + Hex(c.before) + " to " + Hex(c.after) + "\n";
            continue;
        }
        char where[24] = "always loaded";
        if (c.overlay != VP_STATIC) snprintf(where, sizeof(where), "overlay %u", c.overlay);
        snprintf(line, sizeof(line), "[Vanilla] feature %d changes %08X (%s, ROM %07X): ",
            c.feature, c.address, where, c.romOffset);
        text += line + Hex(c.before) + " to " + Hex(c.after) + "\n";
    }
    for (const auto& [address, code] : blocks)
    {
        snprintf(line, sizeof(line), "[Vanilla] adds %u bytes at %08X\n", (u32)code.size(), address);
        text += line;
    }
    return text;
}


// ---- the running game ----

// Our changes come along when the game's code is read from the cartridge. In the
// DS menu, or in another game with this one just inserted, they aren't there.
bool Link::GameLoaded(const NDS& nds) const
{
    for (const Change& c : changes)
        if (c.overlay == VP_STATIC && memcmp(&nds.MainRAM[c.address & nds.MainRAMMask], c.after.data(), c.after.size()) != 0)
            return false;
    return true;
}

bool Link::CodeInPlace(const NDS& nds) const
{
    for (const auto& [address, code] : blocks)
        if (memcmp(&nds.MainRAM[address & nds.MainRAMMask], code.data(), code.size()) != 0) return false;
    return true;
}

void Link::Install(NDS& nds)
{
    for (const auto& [address, code] : blocks)
        memcpy(&nds.MainRAM[address & nds.MainRAMMask], code.data(), code.size());
    VpCoreShared shared = {};
    shared.enabled = enabled;
    memcpy(&nds.MainRAM[VP_CORE_SHARED & nds.MainRAMMask], &shared, sizeof(shared));
    nds.JIT.ResetBlockCache();
    running = false;
    bootsSeen = 0;
}

void Link::Restarted(NDS& nds)
{
    if (active && GameLoaded(nds)) Install(nds);
}

// A savestate brings the game's code along as it was then: with other features,
// or none. Only what is loaded right now needs it, the rest comes from the ROM.
bool Link::PatchMemory(NDS& nds)
{
    constexpr u32 around = 32;
    bool changed = false;
    for (const Change& h : hooks)
    {
        const u32 size = (u32)h.before.size();
        bool same = true;       // is the game's code around it there?
        for (u32 i = 0; i < around * 2 + size && same; i++)
        {
            const u32 at = h.address - around + i, off = h.romOffset - around + i;
            if (!RomOffset(rom, romLen, h.overlay, at, 1)) continue;    // before the start of the overlay, or past its end
            bool ours = false;
            for (const Change& o : hooks) ours |= off >= o.romOffset && off < o.romOffset + o.before.size();
            if (!ours) same = nds.MainRAM[at & nds.MainRAMMask] == rom[off];
        }
        if (!same) continue;
        const std::vector<u8>& want = Wanted(h) ? h.after : h.before;
        u8* now = &nds.MainRAM[h.address & nds.MainRAMMask];
        if (!memcmp(now, want.data(), size)) continue;
        memcpy(now, want.data(), size);
        changed = true;
    }
    if (changed) nds.JIT.ResetBlockCache();
    return changed;
}

bool Link::Fits(const NDS& nds) const
{
    if (!isGame) return true;
    // Before the game itself was loaded there's nothing of ours to go wrong
    bool plain = true, same = true;
    for (const Change& h : hooks)
    {
        if (h.overlay != VP_STATIC) continue;
        const u8* now = &nds.MainRAM[h.address & nds.MainRAMMask];
        const bool isBefore = !memcmp(now, h.before.data(), h.before.size());
        plain = plain && isBefore;
        same = same && (Wanted(h) ? !memcmp(now, h.after.data(), h.after.size()) : isBefore);
    }
    if (!active) return plain || !memcmp(&nds.MainRAM[kFirstHook & nds.MainRAMMask], kNothing, sizeof(kNothing));
    if (!same) return !plain && !memcmp(&nds.MainRAM[kFirstHook & nds.MainRAMMask], kNothing, sizeof(kNothing));
    return CodeInPlace(nds) && *(const u32*)&nds.MainRAM[(VP_CORE_SHARED + offsetof(VpCoreShared, enabled)) & nds.MainRAMMask] == enabled;
}

void Link::StateLoaded(NDS& nds)
{
    if (!isGame) return;
    PatchMemory(nds);
    running = false;
    if (!active || !GameLoaded(nds)) return;
    if (!CodeInPlace(nds)) Install(nds);
    else nds.ARM9Write32(VP_CORE_SHARED + offsetof(VpCoreShared, enabled), enabled);
}

void Link::Frame(NDS& nds)
{
    if (!active || !GameLoaded(nds)) return;
    // Starting through the DS menu, or the game's own reset, may have cleared it
    if (!CodeInPlace(nds)) { Install(nds); return; }

    VpCoreShared shared;
    memcpy(&shared, &nds.MainRAM[VP_CORE_SHARED & nds.MainRAMMask], sizeof(shared));
    if (!shared.started) return;
    if (!running || shared.boots != bootsSeen)
    {
        running = true;
        bootsSeen = shared.boots;
        epoch++;
        Hello();
        for (const auto& f : features)
            if (On(f->Id())) { Context c(*this, f->Id(), &nds); f->Reset(c); }
        std::vector<int> roles;
        for (const auto& [role, peer] : peers) roles.push_back(role);
        for (int role : roles) { Compare(role); Joined(nds, role); }
    }
    for (const auto& f : features)
        if (On(f->Id())) { Context c(*this, f->Id(), &nds); f->Frame(c); }
}

bool Link::BlocksSavestates() const
{
    for (const auto& f : features) if (On(f->Id()) && f->BlocksSavestates(*this)) return true;
    return false;
}

bool Link::DoWrite(NDS& nds, int id, const char* name, u32 addr, const void* data, u32 len)
{
    bool allowed = addr >= kArm9Start && len <= 0x400000 && addr - kArm9Start <= 0x400000 - len;
    if (!name)
    {
        const Block block = BlockOf(id);
        const Feature* f = Find(id);
        const u32 start = block.base + (f ? f->CodeSize() : 0);
        allowed = allowed && addr >= start && addr - block.base <= block.size && len <= block.size - (addr - block.base);
    }
    else
    {
        bool declared = false;
        if (const Feature* f = Find(id))
            for (const GameWrite& w : f->GameWrites()) declared |= w.name == name && len <= w.maxLen;
        // not into another feature's block either
        allowed = allowed && declared && (addr + len <= VP_FREE_START || addr >= VP_FREE_END);
    }
    if (!allowed)
    {
        refused++;
        char text[160];
        snprintf(text, sizeof(text), "[Vanilla] feature %d may not write %u bytes at %08X (%s)\n",
            id, len, addr, name ? name : "its own block");
        host.Log(text);
        return false;
    }

    const u8* now = &nds.MainRAM[addr & nds.MainRAMMask];
    if (recordWrites)
    {
        WriteRecord r;
        r.feature = id;
        r.name = name ? name : "";
        r.address = addr;
        r.before.assign(now, now + len);
        r.after.assign((const u8*)data, (const u8*)data + len);
        writes.push_back(std::move(r));
    }
    const u8* p = (const u8*)data;
    for (u32 i = 0; i < len; )
    {
        if (!((addr + i) & 3) && len - i >= 4) { nds.ARM9Write32(addr + i, Get32(p + i)); i += 4; }
        else { nds.ARM9Write8(addr + i, p[i]); i++; }
    }
    return true;
}


// ---- the other players ----
// Every message starts with the feature's number, then a count of the messages
// sent so far. Feature 0 is the hello that says who is there and with what.

void Link::SendTagged(int id, const void* data, u32 len)
{
    std::vector<u8> out(3 + len);
    out[0] = (u8)id;
    if (id != 0) Put16(&out[1], sendSeq++);
    if (len) memcpy(&out[3], data, len);
    host.Send(out.data(), (u32)out.size());
}

void Link::Hello()
{
    if (!session || !myRole) return;
    u8 data[16] = { kProtocol, (u8)((running ? 1 : 0) | (gameOpen ? 2 : 0)) };
    Put16(data + 2, sendSeq);
    Put32(data + 4, gameOpen ? enabled.load() : 0);
    Put32(data + 8, build);
    Put32(data + 12, epoch);
    SendTagged(0, data, sizeof(data));
    lastHello = host.NowMs();
    helloDue = false;
}

bool Link::Usable(const Peer& peer, int id) const
{
    return running && On(id) && peer.inGame && peer.build == build && (peer.features & (1u << id)) != 0;
}

void Link::Joined(NDS& nds, int role)
{
    for (const auto& f : features)
    {
        const auto it = peers.find(role);
        if (it == peers.end() || !Usable(it->second, f->Id())) continue;
        Context c(*this, f->Id(), &nds);
        f->PeerJoined(c, role);
    }
}

void Link::Left(NDS* nds, int role)
{
    const auto it = peers.find(role);
    if (it == peers.end()) return;
    const RemotePeer old = it->second;
    peers.erase(it);
    if (!nds) return;
    for (const auto& f : features)
        if (Usable(old, f->Id())) { Context c(*this, f->Id(), nds); f->PeerLeft(c, role); }
}

void Link::Compare(int role)
{
    const RemotePeer& peer = peers[role];
    std::string text;
    // Without any feature on, there is nothing to wait for
    if (!(running || (gameOpen && !active)) || !peer.original || (!active && !peer.features)) return;
    if (peer.build != build)
        text = "The other player has a different melonDS version, so nothing is shared. Use the same one";
    else
    {
        const u32 differ[] = { enabled & ~peer.features, peer.features & ~enabled };
        const char* heads[] = { "Off for the other player: ", "Only on for the other player: " };
        for (int i = 0; i < 2; i++)
        {
            std::string names;
            for (const auto& f : features)
                if (differ[i] & (1u << f->Id())) names += (names.empty() ? "" : "; ") + std::string(f->Label());
            if (!names.empty()) text += (text.empty() ? "" : ". ") + std::string(heads[i]) + names;
        }
    }
    if (text == told) return;
    told = text;
    if (!text.empty()) host.Show(text);
}

void Link::HelloFrom(NDS* nds, int role, const u8* data, u32 len)
{
    if (len < 16) return;
    RemotePeer now;
    now.role = role;
    now.inGame = (data[1] & 1) != 0;
    now.original = (data[1] & 2) != 0;
    now.nextSeq = Get16(data + 2);
    now.features = Get32(data + 4);
    // a newer version may mean something else by all this
    now.build = (data[0] == kProtocol) ? Get32(data + 8) : 0;
    now.epoch = Get32(data + 12);
    now.seenMs = host.NowMs();

    const auto it = peers.find(role);
    const bool known = it != peers.end();
    if (known && it->second.epoch == now.epoch && it->second.inGame == now.inGame && it->second.original == now.original
        && it->second.features == now.features && it->second.build == now.build)
    {
        it->second.seenMs = now.seenMs;
        if (it->second.nextSeq != now.nextSeq)
        {
            // Some of theirs never came: a new epoch asks them for everything again
            it->second.nextSeq = now.nextSeq;
            epoch++;
            helloDue = true;
        }
        return;
    }

    // Someone new may have been here before without us noticing that they lost
    // us, and then wouldn't know to send everything again
    if (!known) epoch++;
    const RemotePeer old = known ? it->second : RemotePeer();
    peers[role] = now;
    if (nds)
        for (const auto& f : features)
            if (Usable(old, f->Id()) && !Usable(now, f->Id())) { Context c(*this, f->Id(), nds); f->PeerLeft(c, role); }
    Compare(role);
    // They drop what comes from someone they haven't heard of, so introduce us first
    Hello();
    if (nds && now.inGame) Joined(*nds, role);
}

void Link::Receive(NDS* nds, int role, const u8* data, u32 len)
{
    if (len < 3 || role < 1 || role > 8 || role == myRole) return;
    const int id = data[0];
    if (id == 0) { HelloFrom(active ? nds : nullptr, role, data + 3, len - 3); return; }

    const auto it = peers.find(role);
    if (it == peers.end()) return;
    const u16 seq = Get16(data + 1);
    if (seq != it->second.nextSeq) { epoch++; helloDue = true; }
    it->second.nextSeq = (u16)(seq + 1);

    Feature* f = Find(id);
    if (!nds || !f || !Usable(it->second, id)) return;
    Context c(*this, id, nds);
    f->Receive(c, role, data + 3, len - 3);
}

void Link::Service(NDS* nds, u32 newSession, int newRole)
{
    if (!nds || !active) { if (running) { running = false; helloDue = true; } }
    if (gameOpen != (nds && isGame)) { gameOpen = nds && isGame; helloDue = true; compareDue = true; }
    NDS* game = running ? nds : nullptr;

    if (newSession != session || newRole != myRole)
    {
        std::vector<int> roles;
        for (const auto& [role, peer] : peers) roles.push_back(role);
        for (int role : roles) Left(game, role);
        if (newSession != session) told.clear();
        session = newSession;
        myRole = newRole;
        helloDue = true;
    }
    if (!myRole) return;
    if (compareDue && gameOpen && !active) for (const auto& [role, peer] : peers) Compare(role);
    compareDue = false;

    const u32 now = host.NowMs();
    std::vector<int> gone;
    for (const auto& [role, peer] : peers)
        if ((s32)(now - peer.seenMs) > (s32)kGoneMs) gone.push_back(role);
    for (int role : gone) Left(game, role);

    if (helloDue || now - lastHello >= kHelloMs) Hello();
}

std::vector<Peer> Link::Peers() const
{
    std::vector<Peer> list;
    for (const auto& [role, peer] : peers) if (peer.inGame) list.push_back(peer);
    return list;
}


// ---- what a feature sees ----

bool Context::Valid(u32 addr, u32 len) const
{
    return nds && addr >= kArm9Start && len <= 0x400000 && addr - kArm9Start <= 0x400000 - len;
}

bool Context::Read(u32 addr, void* out, u32 len) const
{
    if (!Valid(addr, len)) { memset(out, 0, len); return false; }
    memcpy(out, &nds->MainRAM[addr & nds->MainRAMMask], len);
    return true;
}

u8 Context::Read8(u32 addr) const { u8 v; Read(addr, &v, 1); return v; }
u16 Context::Read16(u32 addr) const { u16 v; Read(addr, &v, 2); return v; }
u32 Context::Read32(u32 addr) const { u32 v; Read(addr, &v, 4); return v; }

bool Context::Write(u32 addr, const void* data, u32 len)
{
    return nds && link.DoWrite(*nds, feature, nullptr, addr, data, len);
}

bool Context::WriteGame(const char* name, u32 addr, const void* data, u32 len)
{
    return nds && link.DoWrite(*nds, feature, name, addr, data, len);
}

u32 Context::Mailbox() const
{
    const Feature* f = link.Find(feature);
    return f ? Get32(f->Code() + offsetof(VpHeader, mailbox)) : 0;
}

std::vector<Peer> Context::Peers() const
{
    std::vector<Peer> list;
    for (const auto& [role, peer] : link.peers) if (link.Usable(peer, feature)) list.push_back(peer);
    return list;
}

bool Context::Linked() const { return !Peers().empty(); }
int Context::MyRole() const { return link.myRole; }

bool Context::Send(const void* data, u32 len)
{
    if (len > kMaxMessage || !Linked()) return false;
    link.SendTagged(feature, data, len);
    return true;
}

int Context::Setting(const std::string& key) const
{
    const auto it = link.settings.find(key);
    return (it != link.settings.end()) ? it->second : 0;
}

std::string Context::FilePath(const std::string& key) const { return link.host.FilePath(key); }
u32 Context::GameSize() const { return link.rom ? link.romLen : 0; }
bool Context::ReadGame(u32 offset, void* out, u32 len) const
{
    const u32 size = GameSize();
    if (offset > size || len > size - offset) return false;
    memcpy(out, link.rom + offset, len);
    return true;
}
u32 Context::NowMs() const { return link.host.NowMs(); }
void Context::Show(const std::string& text) const { link.host.Show(text); }
void Context::Log(const std::string& text) const { link.host.Log(text); }
void Context::Track(const TrackerView& view) const { link.host.Track(view); }
std::string Context::SavePath() const { return link.host.SavePath(); }
bool Context::FeatureOn(int id) const { return link.On(id); }

}
