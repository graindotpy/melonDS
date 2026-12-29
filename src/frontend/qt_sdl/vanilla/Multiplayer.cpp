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

// Players see each other in the overworld. The game's half reports what its
// own player does and shows the others; this passes it on.

#include <cstring>
#include <deque>
#include <map>

#include "Features.h"
#include "blobs/multiplayer.h"
#include "guest/multiplayer.h"

namespace Vanilla
{

namespace
{

static_assert(sizeof(MpState) == 16 && sizeof(MpStep) == 12, "both halves must agree");

// A message is this, a number of steps, and that many MpStep
struct Message
{
    MpState state;
    u8 steps;
    u8 unused[3];
};

class Multiplayer : public Feature
{
public:
    int Id() const override { return VP_ID_MULTIPLAYER; }
    const char* Label() const override { return "See each other"; }
    const char* Key() const override { return "Vanilla.Multiplayer"; }
    const u8* Code() const override { return VanillaBlobs::multiplayer; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::multiplayer); }

    void Reset(Context&) override
    {
        others.clear();
        sentSteps = 0;
        sent = {};
        dirty = resend = true;
    }

    void Frame(Context& c) override
    {
        SendOwn(c);
        WriteOthers(c);
    }

    void PeerJoined(Context&, int role) override
    {
        others[role].waiting.clear();
        resend = true;
    }

    void PeerLeft(Context&, int role) override
    {
        others[role].here = false;      // but keep the count, which the game knows
        dirty = true;
    }

    void Receive(Context&, int role, const u8* data, u32 len) override
    {
        Message m;
        if (len < sizeof(m) || role < 1 || role > MP_PLAYERS) return;
        memcpy(&m, data, sizeof(m));
        if (m.steps > MP_STEPS || len != sizeof(m) + m.steps * sizeof(MpStep)) return;

        // The game checks these too, before it uses them
        if (m.state.space > MP_MARSH || m.state.dir > 3) return;

        Other& o = others[role];
        o.state = m.state;
        o.here = true;
        o.changed = dirty = true;
        for (u32 i = 0; i < m.steps; i++)
        {
            MpStep s;
            memcpy(&s, data + sizeof(m) + i * sizeof(s), sizeof(s));
            o.waiting.push_back(s);
        }
        while (o.waiting.size() > MP_STEPS) o.waiting.pop_front();
    }

private:
    struct Other
    {
        MpState state = {};
        std::deque<MpStep> waiting;     // not in the game's memory yet
        u32 count = 0;                  // put there so far
        bool here = false, changed = false;
    };

    void SendOwn(Context& c)
    {
        const u32 at = c.Mailbox();
        MpPlayer own;
        if (!c.Linked() || c.Read32(at + offsetof(MpBox, writing))) return;     // the next frame will do
        c.Read(at + offsetof(MpBox, own), &own, sizeof(own));

        u32 news = own.stepCount - sentSteps;
        if (!resend && !news && !memcmp(&own.state, &sent, sizeof(sent))) return;
        if (resend || news > MP_STEPS / 2) news = 0;    // they'll place us from the state

        Message m = {};
        m.state = own.state;
        m.steps = (u8)news;
        u8 out[sizeof(m) + MP_STEPS * sizeof(MpStep)];
        memcpy(out, &m, sizeof(m));
        for (u32 i = 0; i < news; i++)
            memcpy(out + sizeof(m) + i * sizeof(MpStep), &own.steps[(own.stepCount - news + i) % MP_STEPS], sizeof(MpStep));
        if (!c.Send(out, sizeof(m) + news * sizeof(MpStep))) return;
        sent = own.state;
        sentSteps = own.stepCount;
        resend = false;
    }

    void WriteOthers(Context& c)
    {
        const u32 at = c.Mailbox();
        if (!dirty || c.Read32(at + offsetof(MpBox, reading))) return;
        u32 present = 0;
        for (auto& [role, o] : others)
        {
            if (!o.here) continue;
            present |= 1u << (role - 1);
            if (!o.changed) continue;
            const u32 base = at + offsetof(MpBox, players) + (role - 1) * sizeof(MpPlayer);
            for (const MpStep& s : o.waiting)
                c.Write(base + offsetof(MpPlayer, steps) + (o.count++ % MP_STEPS) * sizeof(MpStep), &s, sizeof(s));
            o.waiting.clear();
            c.Write(base + offsetof(MpPlayer, state), &o.state, sizeof(o.state));
            c.Write32(base + offsetof(MpPlayer, stepCount), o.count);
            o.changed = false;
        }
        c.Write32(at + offsetof(MpBox, present), present);
        dirty = false;
    }

    std::map<int, Other> others;
    MpState sent = {};
    u32 sentSteps = 0;
    bool resend = true, dirty = true;
};

}

std::unique_ptr<Feature> MakeMultiplayer() { return std::make_unique<Multiplayer>(); }

}
