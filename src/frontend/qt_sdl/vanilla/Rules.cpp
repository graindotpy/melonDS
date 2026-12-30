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

// The soul link rules. The game's half keeps this player's own record and
// carries out what we order; here the two records are compared.
//
// Everything follows from the two games' present states, never from news about
// a change: whatever happened while the players weren't connected, or while one
// of them went back to an older save, is put right as soon as they are.

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <map>

#include "Features.h"
#include "GameFiles.h"
#include "RulesPokemon.h"
#include "Tracker.h"
#include "blobs/rules.h"

namespace Vanilla
{

namespace
{

static_assert(sizeof(RulesSave) == RULES_SAVE_SIZE, "both halves must agree");

constexpr u32 kSaveData = 0x021C0794;       // SaveData*
constexpr u32 kLookMs = 500;                // between two looks at the party and the boxes
constexpr u32 kBusyMs = 2000;               // in a battle, a menu, or at the PC
constexpr u32 kSplitMs = 10000;             // how long a pair is apart before we say so
constexpr u32 kWaitMs = 10000;              // for the friend's Poke Balls, before we say so
constexpr u32 kOpenMs = 20000;             // to go on opening an area while the friend is away
constexpr u32 kReminderMs = 600000;
constexpr u32 kShowMs = 2400;               // a line on the screen is gone after 2.5 s,
constexpr u32 kResendMs = 3000;             // if they still don't have what we sent
constexpr int kShowTimes = 2;               // which is short for a whole sentence
constexpr u32 kNameMs = 3000;               // to wait for the name of an area
constexpr size_t kMaxNamed = 3;             // pairs in one line

constexpr const char* kWarnSplit = "Vanilla.RulesWarnSplit";
constexpr const char* kDupes = "Vanilla.RulesDupes";
constexpr const char* kNewFriend = "Vanilla.RulesNewFriend";

using Keys = std::array<u8, RULES_KEY_BYTES>;     // a bit for each RulesKey
bool Has(const u8* bits, int n) { return bits[n >> 3] >> (n & 7) & 1; }
void Add(u8* bits, int n) { bits[n >> 3] |= (u8)(1 << (n & 7)); }

// What a player tells the other one: this, and then a KeyName for each key they have
constexpr u32 kMagic = 0x32524C53;          // "SLR2". The number changes with the layout
enum { kArmed = 1, kBound = 2, kBusy = 4, kFree = 8 };    // kFree: bound, but would take a new friend
struct State
{
    u32 magic;
    u32 heard;                      // Hash of the last one that we got from them, 0 if none
    u32 trainer, friend_;
    u8 flags, names, unused[2];
    Keys party, box, dead;          // living in the party, living in a box, dead
    u8 used[RULES_BYTES], failed[RULES_BYTES], lost[RULES_BYTES];
    u8 open[RULES_BYTES];           // areas that are being opened again

    bool Lives(int key) const { return Has(party.data(), key) || Has(box.data(), key); }
    bool Failed(int key) const { return key < kKeyAreas && Has(failed, key); }
    // Whatever is linked with this one dies
    bool Gone(int key) const { return Has(dead.data(), key) || Failed(key); }
    bool IsOpen(int area) const { return !Gone(area) && !Has(lost, area); }
};
struct KeyName { u8 key; char name[10]; };

// And for the soul link window: the party, and whatever else has a key. In parts,
// if there are many. The rules themselves don't need any of it, and versions from
// before the window ignore it, so this alone is no reason for another MessageVersion:
// a player who has the new version can go on with a friend who doesn't yet.
constexpr u32 kDetailsMagic = 0x31444C53;   // "SLD1"
struct DetailsHead { u32 magic; u8 part, parts, count, unused; };
enum { kEgg = 1, kDead = 2, kShiny = 4, kSeveral = 8 };
struct Detail
{
    u32 ivs;                        // like SavedPokemon
    u16 species;
    u8 key;
    melonDS::s8 box;
    u8 level, form, flags, unused;
    char name[12];                  // padded with 0
};
static_assert(sizeof(DetailsHead) == 8 && sizeof(Detail) == 24, "the same on every computer");
constexpr size_t kDetailsInPart = (kMaxMessage - sizeof(DetailsHead)) / sizeof(Detail);

// What came from the other player, as far as it is plain text
std::string Plain(const char* text, size_t max)
{
    std::string name;
    for (size_t i = 0; i < max && text[i] >= ' ' && text[i] <= '~'; i++) name += text[i];
    return name;
}

// Of all but heard: that changes with every answer
u32 Hash(const u8* data, size_t len)
{
    u32 h = 0x811C9DC5;
    for (size_t i = offsetof(State, trainer); i < len; i++) h = (h ^ data[i]) * 0x01000193;
    return h | 1;
}


constexpr u32 kMaxState = sizeof(State) + kKeyCount * sizeof(KeyName);
static_assert(sizeof(KeyName) == 11 && kMaxState <= kMaxMessage, "it has to fit in one message");

using Names = std::map<int, std::string>;

std::string NameOr(const Names& names, int key, const char* other)
{
    const auto it = names.find(key);
    return it == names.end() || it->second.empty() ? other : it->second;
}

class Rules : public Feature
{
public:
    int Id() const override { return VP_ID_RULES; }
    const char* Label() const override { return "Soul link rules"; }
    const char* Key() const override { return "Vanilla.Rules"; }
    const u8* Code() const override { return VanillaBlobs::rules; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::rules); }
    std::vector<Option> Options() const override
    {
        return {
            {kWarnSplit, "Warn when a linked pair is split between party and PC", {}, 1},
            {kDupes, "Dupes clause: a wild Pokemon you already have isn't your encounter", {}, 1},
            {kNewFriend, "Link this save with a different friend", {}, 0},
        };
    }
    // Going back would bring back the dead. A savestate replaces the save, too, so
    // not before we know what is in it
    bool BlocksSavestates(const Link&) const override { return save != RULES_SAVE_PLAIN; }

    void Reset(Context& c) override
    {
        const auto keep = std::move(areaNames);
        const auto keepFiles = std::move(files);
        *this = Rules();
        areaNames = keep;       // the game's own, always the same
        files = keepFiles ? keepFiles : std::make_shared<GameFiles>();
        files->Open(c);
        c.Track(TrackerView());
        // 0, unless we come in the middle of a game
        box = c.Mailbox();
        seq = c.Read32(At(offsetof(RulesBox, orders)));
        events = c.Read32(At(offsetof(RulesBox, events)));
        asked = c.Read32(At(offsetof(RulesBox, asked)));
    }
    void PeerJoined(Context&, int role) override
    {
        PeerGone(role);
        resend = resendDetails = true;
    }
    void PeerLeft(Context&, int role) override { PeerGone(role); }
    void Receive(Context& c, int role, const u8* data, u32 len) override;
    void Frame(Context& c) override;

private:
    struct Friend
    {
        State state;
        Names names;
        u32 hash;
    };
    struct Line
    {
        std::string text;       // "{area}" stands for the name of the area
        int area;
        u32 since;
        int shown;
    };

    bool Look(Context& c);
    void SendState(Context& c);
    void Compare(Context& c, bool looked);
    enum class Relation { None, Bind, Switch, Waiting, Linked };
    Relation RelationTo(Context& c, const State& f);
    void GiveOrders(Context& c, const State* theirs, Relation relation);
    void Tell(Context& c, const Friend& theirs);
    void WarnSplit(Context& c, const Friend& theirs);
    void Events(Context& c);
    void Event(Context& c, const RulesEvent& e);
    void Say(Context& c, const std::string& text, int area = 0);
    void SayOnce(Context& c, const std::string& text);
    void ShowLines(Context& c);
    void AreaNames(Context& c);

    u32 At(u32 offset) const { return box + offset; }
    std::string NameOf(u32 pid, u32 species) const;
    bool PartnerDied(const SavedPokemon& p) const;
    void Reopen(Context& c, const State* theirs, Relation relation);
    // for the soul link window
    void PeerGone(int role) { others.erase(role); details.erase(role); compared = false; trackDue = true; }
    void SendDetails(Context& c);
    void ReceiveDetails(Context& c, int role, const u8* data, u32 len);
    void Track(Context& c);
    TrackedPokemon Tracked(Context& c, const Detail& d);
    std::string PlaceOf(int key) const;

    u32 box = 0;                // RulesBox
    u32 save = RULES_SAVE_UNKNOWN;
    bool toldBadSave = false;

    // us
    bool known = false;         // own and mons are complete
    State own = {};
    Names names;
    std::vector<SavedPokemon> mons;
    Keys died = {};             // of own.dead, those that the save's record has
    Keys deadTraded = {};       // of own.dead, those that came from the friend
    Keys several = {};          // more than one of ours, so nobody can say which is linked: none
    Keys toldSeveral = {};
    bool switched = false;
    u32 lookedAt = 0, changes = 0, freeFrames = 0, lastFree = 0;
    bool allDead = false;
    std::vector<u8> sent;
    bool resend = true;
    u32 sentAt = 0;

    // them, by role. Only what came since they were last connected
    std::map<int, Friend> others;
    bool compared = false;      // before is about these same two
    State before = {}, ownBefore = {};
    std::string said;           // the last SayOnce
    u32 waitingSince = 0;       // for Poke Balls, 0 if we don't

    u32 seq = 0;                // of the orders we last gave

    std::map<int, u32> splitSince;
    std::map<int, u32> splitTold;

    u32 events = 0;
    // Areas that are being opened again, on both sides. One is through when
    // neither save has anything against it any more
    std::array<u8, RULES_BYTES> opening = {};
    u32 openingWith = 0;        // the friend's trainer ID
    u32 linkedAt = 0;
    u32 asked = 0;

    std::vector<u32> toldArea;      // areas whose encounter we have said is over
    Keys toldLinked = {}, toldGone = {};
    std::deque<Line> lines;
    u32 nextShow = 0;
    std::map<int, std::string> areaNames;

    // ---- the soul link window ----
    std::shared_ptr<GameFiles> files;
    struct Details { std::vector<Detail> list; int next = 0; bool complete = false; };
    std::map<int, Details> details;     // by role, while the parts come in
    std::vector<Detail> ownDetails, detailsSent;
    std::string trainerName;
    bool resendDetails = true;
    Relation relationNow = Relation::None;
    bool crowd = false;
    Friend last = {};                   // that we were linked with, for when they're away
    Details lastDetails;
    bool hasLast = false;
    bool trackDue = true;
    TrackerView view;
};

void Rules::Frame(Context& c)
{
    const u32 ready = c.Read32(At(offsetof(RulesBox, ready)));
    if (ready == RULES_BAD_SAVE && !toldBadSave)
    {
        toldBadSave = true;
        Say(c, "Soul link: the record in this save is damaged or from another version, so the rules are off.");
    }
    save = c.Read32(At(offsetof(RulesBox, save)));
    const u32 dupes = c.Setting(kDupes) != 0;
    if (c.Read32(At(offsetof(RulesBox, dupes))) != dupes) c.Write32(At(offsetof(RulesBox, dupes)), dupes);
    Events(c);
    if (ready == RULES_READY)
    {
        const u32 now = c.NowMs();
        bool looked = false;
        const u32 frames = c.Read32(At(offsetof(RulesBox, freeFrames)));
        if (frames != freeFrames)
        {
            freeFrames = frames;
            lastFree = now;
            const u32 count = c.Read32(At(offsetof(RulesBox, changes)));
            if (!known || count != changes || now - lookedAt >= kLookMs)
            {
                looked = Look(c);
                lookedAt = now;
                changes = count;
            }
        }
        if (known)
        {
            const u8 flags = now - lastFree > kBusyMs ? kBusy : 0;
            own.flags = (own.flags & ~kBusy) | flags;
            SendDetails(c);     // first, so that they have it when they look at the state
            SendState(c);
            Compare(c, looked);
            if (looked || trackDue) Track(c);
        }
        AreaNames(c);
    }
    ShowLines(c);
}

// ---- what we have ----

// Only after a frame in which the game's half found that nobody is at work on
// any of this
bool Rules::Look(Context& c)
{
    RulesSave save;             // all zero until the rules start in it
    const u32 at = c.Read32(kSaveData);
    if (!c.Read(at + RULES_SAVE_OFFSET, &save, sizeof(save)) || (save.magic && save.magic != RULES_SAVE_MAGIC)) return false;

    State s = {};
    std::vector<SavedPokemon> now;
    s.magic = kMagic;
    s.friend_ = (save.flags & RULES_BOUND) ? save.friend_ : 0;
    if (!ReadPokemon(c, s.friend_, now, s.trainer)) return false;
    s.flags = ((save.flags & RULES_ARMED) ? kArmed : 0) | ((save.flags & RULES_BOUND) ? kBound : 0);
    memcpy(s.used, save.used, RULES_BYTES);
    memcpy(s.failed, save.failed, RULES_BYTES);
    memcpy(s.lost, save.lost, RULES_BYTES);
    static_assert(sizeof(save.died) == sizeof(s.dead));
    memcpy(s.dead.data(), save.died, sizeof(save.died));
    died = s.dead;
    switched = save.flags & RULES_SWITCHED;
    if ((s.flags & kBound) && !switched && c.Setting(kNewFriend)) s.flags |= kFree;

    // Two that a player caught in the same area: from before the rules were on
    several = deadTraded = {};
    std::map<std::pair<u32, int>, u32> first;
    for (const SavedPokemon& p : now)
        if (p.key && first.emplace(std::make_pair(p.otid, p.key), p.pid).first->second != p.pid) Add(several.data(), p.key);

    names.clear();
    bool living = false, livingInBox = false, any = false;
    for (const SavedPokemon& p : now)
    {
        const bool inParty = p.box < 0, alive = !p.dead && !p.egg;
        any |= inParty && !p.egg;
        living |= inParty && alive;
        livingInBox |= !inParty && alive;
        if (!p.key || Has(several.data(), p.key)) continue;
        if (p.dead && p.otid != s.trainer) Add(deadTraded.data(), p.key);
        Add(p.dead ? s.dead.data() : inParty ? s.party.data() : s.box.data(), p.key);
        if (!p.dead || !names.count(p.key)) names[p.key] = p.name;
    }
    mons = std::move(now);
    own = s;
    ownDetails.clear();
    for (const SavedPokemon& p : mons)
    {
        if (p.box >= 0 && !p.key) continue;
        Detail d = {};
        d.ivs = p.ivs;
        d.species = (u16)p.species;
        d.key = (u8)p.key;
        d.box = (melonDS::s8)p.box;
        d.level = p.egg ? 0 : (u8)files->Level(p.species, p.exp);
        d.form = (u8)p.form;
        const u32 mix = p.pid ^ p.otid;
        d.flags = (p.egg ? kEgg : 0) | (p.dead ? kDead : 0) | (((mix >> 16) ^ (mix & 0xFFFF)) < 8 ? kShiny : 0)
            | (p.key && Has(several.data(), p.key) ? kSeveral : 0);
        memcpy(d.name, p.name.data(), std::min(p.name.size(), sizeof(d.name)));
        ownDetails.push_back(d);
    }
    trainerName = TrainerName(c);
    known = true;

    const bool dead = any && !living;
    if (dead && !allDead)
        Say(c, livingInBox ? "Soul link: every Pokemon in your party is dead. Take living ones from a PC before you go on."
            : "Soul link: every Pokemon in your party and your PC is dead.");
    allDead = dead;
    return true;
}

void Rules::SendState(Context& c)
{
    if (!c.Linked()) return;
    const Friend* to = others.size() == 1 ? &others.begin()->second : nullptr;
    State s = own;
    s.heard = to ? to->hash : 0;
    s.names = (u8)names.size();
    memcpy(s.open, opening.data(), RULES_BYTES);
    std::vector<u8> out(sizeof(s) + names.size() * sizeof(KeyName));
    memcpy(out.data(), &s, sizeof(s));
    u8* p = out.data() + sizeof(s);
    for (const auto& [key, name] : names)
    {
        KeyName n = {(u8)key, {}};
        memcpy(n.name, name.data(), std::min(name.size(), sizeof(n.name)));
        memcpy(p, &n, sizeof(n));
        p += sizeof(n);
    }
    // They may have missed the last one while the connection was away
    const bool missed = (!to || to->state.heard != Hash(sent.data(), sent.size())) && c.NowMs() - sentAt >= kResendMs;
    if ((resend || missed || out != sent) && c.Send(out.data(), (u32)out.size()))
    {
        sent = std::move(out);
        sentAt = c.NowMs();
        resend = false;
        if (missed) resendDetails = true;       // then they may have missed those, too
    }
}

void Rules::SendDetails(Context& c)
{
    const auto same = [](const Detail& a, const Detail& b) { return !memcmp(&a, &b, sizeof(a)); };
    if (!c.Linked() || (!resendDetails && ownDetails.size() == detailsSent.size()
        && std::equal(ownDetails.begin(), ownDetails.end(), detailsSent.begin(), same))) return;
    const size_t parts = std::max<size_t>(1, (ownDetails.size() + kDetailsInPart - 1) / kDetailsInPart);
    for (size_t part = 0; part < parts; part++)
    {
        const size_t first = part * kDetailsInPart, count = std::min(kDetailsInPart, ownDetails.size() - first);
        const DetailsHead head = {kDetailsMagic, (u8)part, (u8)parts, (u8)count, 0};
        std::vector<u8> out(sizeof(head) + count * sizeof(Detail));
        memcpy(out.data(), &head, sizeof(head));
        if (count) memcpy(out.data() + sizeof(head), &ownDetails[first], count * sizeof(Detail));
        if (!c.Send(out.data(), (u32)out.size())) return;
    }
    detailsSent = ownDetails;
    resendDetails = false;
}

void Rules::Receive(Context& c, int role, const u8* data, u32 len)
{
    u32 magic = 0;
    if (len >= sizeof(magic)) memcpy(&magic, data, sizeof(magic));
    if (magic == kDetailsMagic) { ReceiveDetails(c, role, data, len); return; }
    Friend f = {};
    if (len < sizeof(State)) return;
    memcpy(&f.state, data, sizeof(State));
    if (f.state.magic != kMagic || len != sizeof(State) + f.state.names * sizeof(KeyName))
    {
        c.Log("rules: ignored a message from player " + std::to_string(role));
        return;
    }
    for (u32 i = 0; i < f.state.names; i++)
    {
        KeyName n;
        memcpy(&n, data + sizeof(State) + i * sizeof(n), sizeof(n));
        if (n.key < kKeyCount) f.names[n.key] = Plain(n.name, sizeof(n.name));
    }
    f.hash = Hash(data, len);
    others[role] = std::move(f);
    trackDue = true;
}

void Rules::ReceiveDetails(Context& c, int role, const u8* data, u32 len)
{
    DetailsHead head;
    if (len < sizeof(head)) return;
    memcpy(&head, data, sizeof(head));
    Details& d = details[role];
    if (len != sizeof(head) + head.count * sizeof(Detail) || head.part >= head.parts || (head.part && head.part != d.next))
    {
        // One of its parts is missing. They send it all again once that is noticed
        c.Log("rules: ignored details from player " + std::to_string(role));
        d.next = 0;
        return;
    }
    if (!head.part) d.list.clear();
    for (u32 i = 0; i < head.count; i++)
    {
        Detail one;
        memcpy(&one, data + sizeof(head) + i * sizeof(one), sizeof(one));
        if (one.key < kKeyCount && one.species <= 493 && one.box >= -1 && one.box < 18) d.list.push_back(one);
    }
    d.next = head.part + 1;
    d.complete = d.next == head.parts;
    trackDue = true;
}

// ---- both of us ----

// Pokemon die for the friend's only once both saves name each other
Rules::Relation Rules::RelationTo(Context& c, const State& f)
{
    if (f.trainer == own.trainer)
    {
        SayOnce(c, "Soul link: your friend plays a copy of your own save, so the rules can't link you.");
        return Relation::None;
    }
    const bool bound = own.flags & kBound, theirsBound = f.flags & kBound;
    const bool armed = (own.flags & kArmed) && (f.flags & kArmed);      // or one has no Poke Balls yet
    const bool another = bound && own.friend_ != f.trainer;
    if (another && !(own.flags & kFree))
    {
        SayOnce(c, "Soul link: this save is linked with another friend's save, so the rules wait.");
        return Relation::None;
    }
    if (theirsBound && f.friend_ != own.trainer && !(f.flags & kFree))
    {
        SayOnce(c, "Soul link: your friend's save is linked with another player's, so the rules wait.");
        return Relation::None;
    }
    if (!armed) return Relation::Waiting;
    // The setting is good for one new friend. Then it has to be off once
    if (another) return Relation::Switch;
    if (!bound) return Relation::Bind;
    // Theirs may still name another one, if they're about to switch
    return theirsBound && f.friend_ == own.trainer ? Relation::Linked : Relation::Waiting;
}

// looked: own is as the game has it right now
void Rules::Compare(Context& c, bool looked)
{
    const std::vector<Peer> peers = c.Peers();
    const auto it = peers.size() == 1 ? others.find(peers[0].role) : others.end();
    Relation relation = Relation::None;
    if (peers.size() > 1)
        SayOnce(c, "Soul link: the rules are for two players, so they wait until only two are here.");
    else if (it != others.end())
        relation = RelationTo(c, it->second.state);

    if (relation != relationNow || crowd != (peers.size() > 1)) trackDue = true;
    relationNow = relation;
    crowd = peers.size() > 1;

    // The rules start in a save only with a friend that it can be linked with
    const u32 here = relation != Relation::None;
    if (c.Read32(At(offsetof(RulesBox, friendHere))) != here) c.Write32(At(offsetof(RulesBox, friendHere)), here);
    if (relation != Relation::Waiting || (own.flags & it->second.state.flags & kArmed)) waitingSince = 0;
    else if (!waitingSince) waitingSince = c.NowMs() | 1;
    else if ((int)(c.NowMs() - waitingSince) >= (int)kWaitMs)
        SayOnce(c, "Soul link: the rules start when you and your friend both have Poke Balls.");

    Reopen(c, it != others.end() ? &it->second.state : nullptr, relation);
    if (looked) GiveOrders(c, it != others.end() ? &it->second.state : nullptr, relation);
    if (relation != Relation::Linked)
    {
        compared = false;
        splitSince.clear();
        return;
    }
    Tell(c, it->second);
    if (c.Setting(kWarnSplit)) WarnSplit(c, it->second);
}

// For an area that was lost by mistake, such as by a Pokemon that the player had
// already. Both do the same: whoever is asked by their player tells the other one.
void Rules::Reopen(Context& c, const State* theirs, Relation relation)
{
    const bool linked = relation == Relation::Linked;
    const auto canOpen = [&](int area) -> u32
    {
        if (area < 1 || area >= RULES_AREAS || Has(several.data(), area)) return RULES_REOPEN_NOTHING;
        if (!linked) return own.IsOpen(area) ? RULES_REOPEN_NOTHING : RULES_REOPEN_APART;
        const State& f = *theirs;
        // Dead, and not because the other one caught nothing
        if ((Has(own.dead.data(), area) && !f.Failed(area)) || (Has(f.dead.data(), area) && !own.Failed(area)))
            return RULES_REOPEN_DIED;
        return own.Failed(area) || f.Failed(area) ? RULES_REOPEN_YES : RULES_REOPEN_NOTHING;
    };

    // By then something new may have happened there, and that has to count
    if (linked ? openingWith != theirs->trainer : c.NowMs() - linkedAt >= kOpenMs) opening = {};
    if (linked)
    {
        openingWith = theirs->trainer;
        linkedAt = c.NowMs();
    }
    const u32 count = c.Read32(At(offsetof(RulesBox, asked)));
    if (count != asked)
    {
        asked = count;
        const int area = (int)c.Read32(At(offsetof(RulesBox, askedArea)));
        if (canOpen(area) == RULES_REOPEN_YES) Add(opening.data(), area);
    }
    const u32 can = canOpen((int)c.Read32(At(offsetof(RulesBox, area))));
    if (c.Read32(At(offsetof(RulesBox, reopen))) != can) c.Write32(At(offsetof(RulesBox, reopen)), can);

    if (!linked) return;
    for (int area = 1; area < RULES_AREAS; area++)
    {
        const bool through = own.IsOpen(area) && theirs->IsOpen(area);
        if (Has(theirs->open, area) && !through) Add(opening.data(), area);
        if (!Has(opening.data(), area) || !through) continue;
        opening[area >> 3] &= ~(1 << (area & 7));
        // Whatever happens there now is news again
        toldLinked[area >> 3] &= ~(1 << (area & 7));
        toldGone[area >> 3] &= ~(1 << (area & 7));
        toldArea.erase(std::remove(toldArea.begin(), toldArea.end(), (u32)area), toldArea.end());
        Say(c, "Soul link: {area} is open again for you and your friend. Save the game now, both of you, before you catch anything there, or that catch can die.", area);
    }
}

// Both of a pair can be in the same save, after a trade
bool Rules::PartnerDied(const SavedPokemon& p) const
{
    return Has(p.otid == own.trainer ? deadTraded.data() : own.dead.data(), p.key);
}

void Rules::GiveOrders(Context& c, const State* theirs, Relation relation)
{
    if (!(own.flags & kArmed)) return;
    if (seq != c.Read32(At(offsetof(RulesBox, done)))) return;      // it's still busy with the last ones

    RulesOrders o = {};
    bool any = false;
    // What the record lacks, with a friend or without one
    for (const SavedPokemon& p : mons)
    {
        if (!p.key) continue;
        const bool opens = p.key < kKeyAreas && Has(opening.data(), p.key);
        if (p.dead && !opens && !Has(died.data(), p.key) && !Has(several.data(), p.key))
        {
            Add(o.died, p.key);
            any = true;
        }
        // Caught while the rules were off
        if (p.key < kKeyAreas && p.otid == own.trainer && !Has(own.used, p.key))
        {
            Add(o.used, p.key);
            any = true;
        }
    }
    if (switched && !c.Setting(kNewFriend))
    {
        o.switched = 2;
        any = true;
    }
    if (relation == Relation::Bind || relation == Relation::Switch)
    {
        o.bind = o.setLost = 1;         // and forget what another friend lost
        o.friend_ = theirs->trainer;
        if (relation == Relation::Switch) o.switched = 1;
        any = true;
    }
    if (relation == Relation::Linked)
    {
        const State& f = *theirs;
        int revives = 0;
        o.setLost = 1;
        for (int area = 1; area < RULES_AREAS; area++)
        {
            if (Has(opening.data(), area))
            {
                // Both at the same time, or one could lose something there again
                // while the other one is still in a battle
                if (own.IsOpen(area) || !Has(f.open, area) || (f.flags & kBusy))
                {
                    if (Has(own.lost, area)) Add(o.lost, area);     // still
                    continue;
                }
                Add(o.open, area);
                Add(o.unuse, area);         // unless we still have the one from there, see below
                any = true;
                continue;
            }
            // Lost for them. It stays so if they went back to an older save,
            // unless the one they had from there is alive again
            const bool lost = f.Gone(area) || (Has(own.lost, area) && !f.Lives(area));
            if (lost) Add(o.lost, area);
            any |= lost != Has(own.lost, area);
            // The same for us: they know that we lost it
            if (Has(f.lost, area) && !Has(own.used, area) && !own.Lives(area) && !own.Gone(area) && !f.Lives(area))
            {
                Add(o.failed, area);
                any = true;
            }
        }
        for (const SavedPokemon& p : mons)
        {
            if (p.key && p.key < kKeyAreas && Has(o.open, p.key))
            {
                if (p.otid == own.trainer) o.unuse[p.key >> 3] &= ~(1 << (p.key & 7));
                if (p.dead && revives < RULES_REVIVES) o.revive[revives++] = {p.pid, p.otid};
            }
            if (p.key && p.key < kKeyAreas && Has(opening.data(), p.key)) continue;
            if (!p.key || p.dead || p.egg || Has(several.data(), p.key) || o.kills == RULES_KILLS) continue;
            if (!f.Gone(p.key) && !PartnerDied(p)) continue;
            o.kill[o.kills++] = {p.pid, p.otid};
            any = true;
        }
    }
    if (!any) return;

    const u32 at = At(offsetof(RulesBox, orders));
    if (!c.Write(at + 4, (const u8*)&o + 4, sizeof(o) - 4)) return;
    c.Write32(at, ++seq);
}

std::string Rules::NameOf(u32 pid, u32 species) const
{
    std::string name = "A Pokemon";
    for (const SavedPokemon& p : mons)
    {
        if (p.pid != pid || p.name.empty()) continue;
        name = p.name;
        if (p.species == species) break;        // or it has just evolved
    }
    return name;
}

void Rules::Tell(Context& c, const Friend& theirs)
{
    const State& f = theirs.state;
    int count = 0, which = 0;
    for (int key = 1; key < kKeyCount; key++)
    {
        if (!Has(several.data(), key) || Has(toldSeveral.data(), key)) continue;
        Add(toldSeveral.data(), key);
        count++;
        which = key;
    }
    if (count == 1 && which < kKeyAreas)
        Say(c, "Soul link: you have more than one Pokemon from {area}, so those aren't linked.", which);
    else if (count)
        Say(c, "Soul link: you have more than one Pokemon from the same place, " + std::to_string(count)
            + (count == 1 ? " time" : " times") + ". Those aren't linked.");
    if (!compared)
    {
        SayOnce(c, "Soul link: you and your friend are linked.");
        before = f;
        ownBefore = own;
        compared = true;
        for (int key = 1; key < kKeyCount; key++) if (own.Lives(key) && f.Lives(key)) Add(toldLinked.data(), key);
        return;
    }
    for (int key = 1; key < kKeyCount; key++)
    {
        const int area = key < kKeyAreas ? key : 0;
        const std::string from = area ? " ({area})" : "";
        if (own.Lives(key) && f.Lives(key) && !(ownBefore.Lives(key) && before.Lives(key))
            && !Has(toldLinked.data(), key) && !own.Gone(key) && !f.Gone(key))
        {
            Add(toldLinked.data(), key);
            Say(c, "Soul link: your " + NameOr(names, key, "Pokemon") + " and your friend's "
                + NameOr(theirs.names, key, "Pokemon") + " are linked now" + from + ".", area);
        }
        if (Has(f.dead.data(), key) && !Has(before.dead.data(), key))
        {
            if (Has(own.dead.data(), key)) continue;
            if (own.Lives(key)) Add(toldGone.data(), key);
            Say(c, "Soul link: your friend's " + NameOr(theirs.names, key, "Pokemon") + " died"
                + (own.Lives(key) ? ", and your " + NameOr(names, key, "Pokemon") + " with it" : "") + from + ".", area);
        }
        else if (f.Failed(key) && !before.Failed(key) && !own.Gone(key))
        {
            if (own.Lives(key)) Add(toldGone.data(), key);
            Say(c, own.Lives(key) ? "Soul link: your friend caught nothing in {area}, so your "
                + NameOr(names, key, "Pokemon") + " is lost too."
                : std::string("Soul link: your friend caught nothing in {area}, so it's lost for both of you."), area);
        }
    }
    before = f;
    ownBefore = own;
}

void Rules::WarnSplit(Context& c, const Friend& theirs)
{
    const State& f = theirs.state;
    const u32 now = c.NowMs();
    // Whoever is at the PC may be about to put it right
    const bool certain = !(own.flags & kBusy) && !(f.flags & kBusy);
    std::vector<int> tell;
    size_t split = 0;
    for (int key = 1; key < kKeyCount; key++)
    {
        const bool ours = Has(own.party.data(), key);
        if (!own.Lives(key) || !f.Lives(key) || own.Gone(key) || f.Gone(key) || ours == Has(f.party.data(), key))
        {
            splitSince.erase(key);
            splitTold.erase(key);
            continue;
        }
        if (!certain || !splitSince.count(key)) splitSince[key] = now;
        if (now - splitSince[key] < kSplitMs) continue;
        split++;
        if (!splitTold.count(key) || now - splitTold[key] >= kReminderMs) tell.push_back(key);
    }
    if (tell.empty()) return;

    const auto place = [](bool party) { return std::string(party ? "party" : "PC"); };
    std::string text;
    if (tell.size() == 1)
    {
        const bool ours = Has(own.party.data(), tell[0]);
        text = "Soul link: " + NameOr(names, tell[0], "a Pokemon") + " is in your " + place(ours) + ", but its partner "
            + NameOr(theirs.names, tell[0], "") + " is in your friend's " + place(!ours) + ".";
    }
    else
    {
        text = "Soul link: " + std::to_string(tell.size()) + " pairs are split: ";
        for (size_t n = 0; n < std::min(tell.size(), kMaxNamed); n++)
        {
            const bool ours = Has(own.party.data(), tell[n]);
            text += (n ? ", your " : "your ") + NameOr(names, tell[n], "Pokemon") + " (" + place(ours) + ") and your friend's "
                + NameOr(theirs.names, tell[n], "Pokemon") + " (" + place(!ours) + ")";
        }
        if (tell.size() > kMaxNamed) text += " and " + std::to_string(tell.size() - kMaxNamed) + " more";
        text += ".";
    }
    for (int key : tell) splitTold[key] = now;
    Say(c, text);
}

// ---- the soul link window ----

std::string Rules::PlaceOf(int key) const
{
    const auto area = [this](int n)
    {
        const std::string name = files->Area(n);
        return name.empty() ? "Area " + std::to_string(n) : name;
    };
    switch (key)
    {
    case kKeyStarter: return "Starter, " + area(16);
    case kKeyEevee: return "Gift, " + area(10);
    case kKeyPorygon: return "Gift, " + area(12);
    case kKeyRiolu: return "Riley's egg";
    case kKeyTogepi: return "Cynthia's egg";
    case kKeyAbra: return "Trade for Abra";
    case kKeyChatot: return "Trade for Chatot";
    case kKeyHaunter: return "Trade for Haunter";
    case kKeyMagikarp: return "Trade for Magikarp";
    }
    return area(key);
}

TrackedPokemon Rules::Tracked(Context& c, const Detail& d)
{
    TrackedPokemon p;
    p.key = d.key;
    p.box = d.box;
    p.species = d.species;
    p.form = d.form;
    p.level = d.level;
    p.egg = d.flags & kEgg;
    p.dead = d.flags & kDead;
    p.shiny = d.flags & kShiny;
    p.several = d.flags & kSeveral;
    static constexpr int order[6] = {0, 1, 2, 4, 5, 3};     // the game has Speed in the middle
    for (int i = 0; i < 6; i++) p.ivs[i] = d.ivs >> (order[i] * 5) & 31;
    p.name = Plain(d.name, sizeof(d.name));
    p.speciesName = files->Species(d.species);
    p.icon = files->Picture(c, d.species, d.form, p.egg);
    return p;
}

void Rules::Track(Context& c)
{
    trackDue = false;
    TrackerView v;
    v.playing = true;
    v.trainer = trainerName;
    v.trainerId = own.trainer;
    v.friendId = own.friend_;

    const auto here = !crowd && others.size() == 1 ? others.begin() : others.end();
    const Friend* them = nullptr;
    const Details* known = nullptr;
    if (crowd) v.other = FriendState::Crowd;
    else if (here != others.end() && relationNow == Relation::None) v.other = FriendState::Stranger;
    else if (here != others.end())
    {
        v.other = relationNow == Relation::Linked ? FriendState::Linked : FriendState::Waiting;
        them = &here->second;
        const auto it = details.find(here->first);
        if (it != details.end() && it->second.complete) known = &it->second;
        if (relationNow == Relation::Linked)
        {
            last = *them;
            lastDetails = known ? *known : Details();
            hasLast = true;
        }
    }
    else if (hasLast && last.state.trainer == own.friend_)      // not after loading another save
    {
        v.other = FriendState::Away;
        them = &last;
        if (lastDetails.complete) known = &lastDetails;
    }

    TrackedPlayer us, other;
    const auto fill = [](TrackedPlayer& player, const State& s)
    {
        player.failed.resize(kKeyCount);
        player.died.resize(kKeyCount);
        player.lost.resize(kKeyCount);
        for (int key = 1; key < kKeyCount; key++)
        {
            player.failed[key] = s.Failed(key);
            player.died[key] = Has(s.dead.data(), key);
        }
    };
    fill(us, own);
    for (const Detail& d : ownDetails) us.mons.push_back(Tracked(c, d));
    fill(other, them ? them->state : State());
    // What the save knows of them
    for (int area = 1; area < RULES_AREAS; area++)
        other.lost[area] = Has(own.lost, area) && !(them && them->state.Lives(area));
    v.otherDetails = !them || known;
    if (known)
        for (const Detail& d : known->list) other.mons.push_back(Tracked(c, d));
    else if (them)
    {
        for (const auto& [key, name] : them->names)
        {
            TrackedPokemon p;
            p.key = key;
            p.name = name;
            p.details = false;
            p.box = Has(them->state.party.data(), key) ? -1 : 0;
            p.dead = !them->state.Lives(key);
            other.mons.push_back(std::move(p));
        }
    }
    Arrange(v, us, other, [this](int key) { return PlaceOf(key); });
    if (v == view) return;
    view = v;
    c.Track(view);
}

// ---- what the player sees ----

void Rules::Events(Context& c)
{
    const u32 count = c.Read32(At(offsetof(RulesBox, events)));
    if (count - events > RULES_EVENTS) events = count - RULES_EVENTS;
    for (; events != count; events++)
    {
        RulesEvent e;
        c.Read(At(offsetof(RulesBox, event) + events % RULES_EVENTS * sizeof(e)), &e, sizeof(e));
        Event(c, e);
    }
}

void Rules::Event(Context& c, const RulesEvent& e)
{
    c.Log("rules: event " + std::to_string(e.type) + ", area " + std::to_string(e.area) + ", " + std::to_string(e.value));
    switch (e.type)
    {
    case RULES_EV_BATTLE:
        if (e.value == RULES_ENCOUNTER) Say(c, "Soul link: this is your encounter for {area}.", e.area);
        // Every time: the player has to know whether this is the one
        if (e.value == RULES_DUPE) Say(c, "Soul link: you already have one of its family, so {area} is still open. If you catch it, it counts.", e.area);
        if (e.value != RULES_USED && e.value != RULES_LOST) break;
        // Once is enough: the game itself says it to those who try a ball
        if (std::find(toldArea.begin(), toldArea.end(), e.area) != toldArea.end()) break;
        toldArea.push_back(e.area);
        Say(c, e.value == RULES_USED ? "Soul link: you already had your encounter in {area}."
            : "Soul link: {area} is lost for you and your friend.", e.area);
        break;
    case RULES_EV_FAILED:
        Say(c, "Soul link: no catch, so {area} is lost for you and your friend.", e.area);
        break;
    case RULES_EV_FAINTED:
        Say(c, "Soul link: " + NameOf(e.pid, e.area) + " died.");
        break;
    case RULES_EV_KILLED:
        for (const SavedPokemon& p : mons)
        {
            if (p.pid != e.pid || !p.key || Has(toldGone.data(), p.key)) continue;
            Add(toldGone.data(), p.key);
            Say(c, "Soul link: your " + p.name + " is dead, because your friend lost its partner.");
        }
        break;
    case RULES_EV_BURIED:
        Say(c, "Soul link: " + NameOf(e.pid, e.area) + " is in PC box " + std::to_string(e.value + 1) + " now.");
        break;
    case RULES_EV_REVIVED:
        Say(c, "Soul link: your " + NameOf(e.pid, e.area) + " is alive again, in "
            + (e.value == 0xFFFFFFFF ? std::string("your party") : "PC box " + std::to_string(e.value + 1)) + ".");
        break;
    case RULES_EV_REFUSED:
        Say(c, "Soul link: no catching in {area} any more.", e.area);
        break;
    }
}

void Rules::Say(Context& c, const std::string& text, int area)
{
    for (const Line& line : lines) if (line.text == text && line.area == area) return;
    lines.push_back({text, area, c.NowMs(), 0});
}

void Rules::SayOnce(Context& c, const std::string& text)
{
    if (said != text) Say(c, text);
    said = text;
}

void Rules::ShowLines(Context& c)
{
    const u32 now = c.NowMs();
    if (lines.empty() || (nextShow && (int)(now - nextShow) < 0)) return;
    Line& line = lines.front();
    std::string text = line.text;
    const size_t at = text.find("{area}");
    if (at != std::string::npos)
    {
        const auto name = areaNames.find(line.area);
        if (name == areaNames.end() && now - line.since < kNameMs) return;
        text.replace(at, 6, name == areaNames.end() ? "this area" : name->second);
    }
    c.Show(text);
    if (line.shown == 0) c.Log(text);
    nextShow = (now + kShowMs) | 1;
    if (++line.shown >= kShowTimes) lines.pop_front();
}

// The game reads them for us, from its own text
void Rules::AreaNames(Context& c)
{
    const int have = (int)c.Read32(At(offsetof(RulesBox, nameOf)));
    if (have > 0 && have < RULES_AREAS && !areaNames.count(have))
    {
        u8 text[RULES_NAME * 2];
        c.Read(At(offsetof(RulesBox, name)), text, sizeof(text));
        areaNames[have] = FromGameText(text, RULES_NAME);
    }
    int want = (int)c.Read32(At(offsetof(RulesBox, area)));
    for (const Line& line : lines) if (line.area && !areaNames.count(line.area)) want = line.area;
    if (want <= 0 || want >= RULES_AREAS || areaNames.count(want)) return;
    if ((int)c.Read32(At(offsetof(RulesBox, nameWanted))) != want) c.Write32(At(offsetof(RulesBox, nameWanted)), (u32)want);
}

}

std::unique_ptr<Feature> MakeRules() { return std::make_unique<Rules>(); }

}
