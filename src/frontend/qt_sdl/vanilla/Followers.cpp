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

// The first Pokemon of the party walks behind the player, and the other player
// sees it too. The game's half (guest/followers.c) decides where it goes and
// draws it. This gives it the pictures, from the player's own files, and tells
// the others which Pokemon it is.

#include <cstddef>
#include <cstring>
#include <map>

#include "Features.h"
#include "FollowerArt.h"
#include "blobs/followers.h"
#include "blobs/multiplayer.h"
#include "guest/followers.h"
#include "guest/multiplayer.h"

namespace Vanilla
{

namespace
{

static_assert(sizeof(FoPlace) == 12 && sizeof(FoBox) == 2 * 12 + 8 * 4 + FO_CHUNK, "both halves must agree");

constexpr const char* kFile = "Vanilla.FollowerSprites";

class Followers : public Feature
{
public:
    int Id() const override { return VP_ID_FOLLOWERS; }
    const char* Label() const override { return "Following Pokemon"; }
    const char* Key() const override { return "Vanilla.Followers"; }
    std::vector<Option> Options() const override
    {
        Option sprites;
        sprites.key = kFile;
        sprites.label = "Walking pictures from a modded copy";
        sprites.file = "DS games (*.nds)";
        return { sprites };
    }
    const u8* Code() const override { return VanillaBlobs::followers; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::followers); }

    void Reset(Context& c) override
    {
        OpenArt(c);
        others.clear();
        shown = 0;
        sent = {};
        resend = changed = true;
    }

    void Frame(Context& c) override
    {
        GivePictures(c);
        SendOwn(c);
        WriteOther(c);
    }

    void PeerJoined(Context&, int) override { resend = true; }
    void PeerLeft(Context&, int role) override { changed |= others.erase(role) != 0; }

    void Receive(Context&, int role, const u8* data, u32 len) override
    {
        FoPlace p;
        if (len != sizeof(p) || role < 1 || role > MP_PLAYERS) return;
        memcpy(&p, data, sizeof(p));
        others[role] = p;
        changed = true;
    }

private:
    void OpenArt(Context& c)
    {
        // Also called after loading a savestate: don't read it all again then,
        // unless it failed: the file may be in order by now
        const std::string path = c.FilePath(kFile);
        if (opened && path == spritesPath && c.GameSize() == gameSize) return;
        spritesPath = path;
        gameSize = c.GameSize();

        // The icons of the party screen are for players without that file.
        // The source is only used inside Frame, and the game is there for as long.
        FollowerArt::Source game;
        game.Size = gameSize;
        game.Read = [this](uint64_t offset, void* data, size_t len)
            { return now && offset <= 0xFFFFFFFF && len <= 0xFFFFFFFF && now->ReadGame((u32)offset, data, (u32)len); };
        now = &c;
        art = {};
        opened = art.OpenGame(std::move(game));
        if (!opened) c.Log("[Vanilla] followers: " + art.GetError() + "\n");
        if (path.empty())
            c.Show("Following Pokemon: showing party icons. Pick your modded copy in the menu for walking pictures");
        else if (!art.OpenSprites(path))
        {
            opened = false;
            c.Show("Following Pokemon: showing party icons. " + art.GetError());
        }
        now = nullptr;
    }

    // The game asks for the pictures of a Pokemon in parts, and says so again
    // until it has them. So nothing here has to know what is in its memory.
    void GivePictures(Context& c)
    {
        const u32 at = c.Mailbox();
        const u32 key = c.Read32(at + offsetof(FoBox, want)), chunk = c.Read32(at + offsetof(FoBox, wantChunk));
        if (!key || chunk >= FO_FRAMES) return;
        if (c.Read32(at + offsetof(FoBox, key)) == key && c.Read32(at + offsetof(FoBox, chunk)) == chunk) return;

        now = &c;
        const FollowerSprite* sprite = art.Get(FO_SPECIES(key), FO_FORM(key), (key & FO_FEMALE) != 0, (key & FO_SHINY) != 0);
        now = nullptr;
        u32 size = 0, frames = 0;
        if (sprite && (sprite->Size == 32 || sprite->Size == 64) && sprite->Frames.size() == (sprite->Walks ? FO_FRAMES : 2))
        {
            size = (u32)sprite->Size;
            frames = (u32)sprite->Frames.size();
        }

        c.Write32(at + offsetof(FoBox, key), 0);
        const u32 each = size * size * 2;
        for (u32 done = 0; size && done < FO_CHUNK; done += each)
        {
            const u32 n = (chunk * FO_CHUNK + done) / each;
            if (n < frames) c.Write(at + offsetof(FoBox, pixels) + done, sprite->Frames[n].data(), each);
        }
        c.Write32(at + offsetof(FoBox, chunk), chunk);
        c.Write32(at + offsetof(FoBox, size), size);
        c.Write32(at + offsetof(FoBox, frames), frames);
        c.Write32(at + offsetof(FoBox, key), key);
    }

    void SendOwn(Context& c)
    {
        FoPlace own;
        c.Read(c.Mailbox() + offsetof(FoBox, own), &own, sizeof(own));
        if (!c.Linked() || (!resend && !memcmp(&own, &sent, sizeof(own)))) return;
        if (!c.Send(&own, sizeof(own))) return;
        sent = own;
        resend = false;
    }

    // There is video memory for one more than our own: the first other player who is near
    void WriteOther(Context& c)
    {
        u32 near = 0;
        if (c.FeatureOn(VP_ID_MULTIPLAYER)) near = c.Read32(MultiplayerBox() + offsetof(MpBox, shown));
        if (near == shown && !changed) return;
        shown = near;
        changed = false;

        FoPlace place = {};
        u32 id = 0;
        for (const auto& [role, p] : others)
        {
            if (!(near & (1u << (role - 1)))) continue;
            place = p;
            id = VP_LOCALID_FIRST + role - 1;
            break;
        }
        const u32 at = c.Mailbox();
        c.Write(at + offsetof(FoBox, other), &place, sizeof(place));
        c.Write32(at + offsetof(FoBox, otherId), id);
    }

    // The struct of the multiplayer feature, which knows who is on screen
    static u32 MultiplayerBox()
    {
        VpHeader h;
        memcpy(&h, VanillaBlobs::multiplayer, sizeof(h));
        return h.mailbox;
    }

    FollowerArt art;
    std::string spritesPath;
    u32 gameSize = 0;
    bool opened = false;
    const Context* now = nullptr;       // while art may read the game

    std::map<int, FoPlace> others;
    FoPlace sent = {};
    u32 shown = 0;
    bool resend = true, changed = true;
};

}

std::unique_ptr<Feature> MakeFollowers() { return std::make_unique<Followers>(); }

}
