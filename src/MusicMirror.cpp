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

// See MusicMirror.h for what this does.
//
// The sequencer below follows the behaviour of the NitroSDK sound driver that runs
// on the ARM7 (sequence commands, envelopes, LFO, sweeps, channel allocation, and
// the volume/pitch tables), so that music played here sounds like the emulated
// game's. Struct offsets used to read the emulated driver's state are those of
// NitroSDK 4.x/5.x.

#include <algorithm>
#include <cmath>
#include <cstring>

#include "MusicMirror.h"
#include "NDS.h"
#include "NDSCart.h"
#include "SPU.h"
#include "CRC32.h"
#include "Platform.h"

namespace melonDS
{
using Platform::Log;
using Platform::LogLevel;

struct MusicMirror::Wave
{
    std::vector<s16> Pcm;
    u32 LoopStart = 0;
    u32 End = 0;
    bool Loop = false;
    u16 Timer = 0;
    u32 SamplesAddr = 0;
};

struct MusicMirror::Bank
{
    std::vector<u8> Data;
    std::unordered_map<u32, std::shared_ptr<const Wave>> ByArc;     // (arc << 16) | index
    std::unordered_map<u32, std::shared_ptr<const Wave>> ByAddr;    // address of the wave header
    std::unordered_map<u32, std::shared_ptr<const Wave>> BySamples; // address of the sample data
};

struct MusicMirror::Seq
{
    std::vector<u8> Data; // starts at the sequence base
    u32 Base = 0;
};

namespace
{
// command IDs (NitroSDK snd/common/command.h)
enum
{
    CMD_START_SEQ = 0,
    CMD_STOP_SEQ,
    CMD_PREPARE_SEQ,
    CMD_START_PREPARED_SEQ,
    CMD_PAUSE_SEQ,
    CMD_SKIP_SEQ,
    CMD_PLAYER_PARAM,
    CMD_TRACK_PARAM,
    CMD_MUTE_TRACK,
    CMD_ALLOCATABLE_CHANNEL,
    CMD_PLAYER_LOCAL_VAR,
    CMD_PLAYER_GLOBAL_VAR,
    CMD_MASTER_VOLUME = 23,
    CMD_LOCK_CHANNEL = 26,
    CMD_UNLOCK_CHANNEL,
    CMD_STOP_UNLOCKED_CHANNEL,
    CMD_SHARED_WORK,
};

constexpr int PxiTagSound = 7;

constexpr int VolumeDBMin = -723;
constexpr int TimerClock = 33513982 / 2;
constexpr double TickSeconds = (2728.0 * 64.0) / 33513982.0;
constexpr u16 PsgTimerC4 = (u16)(TimerClock / (8 * 261.6255653));

enum { ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };
enum { LFO_PITCH, LFO_VOLUME, LFO_PAN };
enum { SYNC_START = 1, SYNC_STOP = 2, SYNC_TIMER = 4, SYNC_VOLUME = 8, SYNC_PAN = 16 };
enum { INST_PCM = 1, INST_PSG, INST_NOISE, INST_DIRECTPCM, INST_NULL, INST_DRUMSET = 0x10, INST_KEYSPLIT };

// emulated driver work area layout (SNDWork)
constexpr u32 ExChannelSize = 0x54;
constexpr u32 PlayerSize = 0x24;
constexpr u32 TrackSize = 0x40;
constexpr u32 PlayersOffset = 16 * ExChannelSize;
constexpr u32 TracksOffset = PlayersOffset + 16 * PlayerSize;
constexpr u32 WorkSize = TracksOffset + 32 * TrackSize;

struct Tables
{
    u16 Pitch[768];
    u8 Volume[724];
    s16 Decibel[128];
    s16 DecibelSquare[128];

    Tables()
    {
        for (int i = 0; i < 768; i++)
            Pitch[i] = (u16)std::lround(65536.0 * (std::pow(2.0, i / 768.0) - 1.0));

        for (int i = 0; i < 724; i++)
        {
            int db = i + VolumeDBMin;
            int shift = db < -240 ? 16 : db < -120 ? 4 : db < -60 ? 2 : 1;
            long v = std::lround(128.0 * std::pow(10.0, db / 200.0) * shift);
            if (v > 127) v = 127;
            if (db == -1 || db == -61 || db == -121) v = 126;
            Volume[i] = (u8)v;
        }

        Decibel[0] = DecibelSquare[0] = -32768;
        for (int i = 1; i < 128; i++)
        {
            Decibel[i] = (s16)std::lround(200.0 * std::log10(i / 127.0));
            DecibelSquare[i] = (s16)std::max(-722L, std::lround(400.0 * std::log10(i / 127.0)));
        }
    }
};

const Tables& T()
{
    static const Tables tables;
    return tables;
}

const s8 SinTable[33] =
{
    0, 6, 12, 19, 25, 31, 37, 43, 49, 54, 60, 65, 71, 76, 81, 85,
    90, 94, 98, 102, 106, 109, 112, 115, 117, 120, 122, 123, 125, 126, 126, 127, 127
};

int SinIdx(int index)
{
    if (index < 32) return SinTable[index];
    if (index < 64) return SinTable[32 - (index - 32)];
    if (index < 96) return -SinTable[index - 64];
    return -SinTable[32 - (index - 96)];
}

s32 DecibelSquare(int x)
{
    return T().DecibelSquare[std::clamp(x, 0, 127)];
}

u16 CalcTimer(int baseTimer, int pitch)
{
    int shift = 0;
    pitch = -pitch;
    while (pitch < 0) { shift--; pitch += 768; }
    while (pitch >= 768) { shift++; pitch -= 768; }

    u64 timer = (u64)T().Pitch[pitch] + 0x10000;
    timer *= (u64)baseTimer;
    shift -= 16;
    if (shift <= 0)
        timer >>= -shift;
    else if (shift < 32)
    {
        if (timer & (~0ULL << (32 - shift))) return 0xFFFF;
        timer <<= shift;
    }
    else
        return 0xFFFF;

    return (u16)std::clamp<u64>(timer, 0x10, 0xFFFF);
}

u16 CalcChannelVolume(int db)
{
    db = std::clamp(db, VolumeDBMin, 0);
    u8 vol = T().Volume[db - VolumeDBMin];
    int shift = db < -240 ? 3 : db < -120 ? 2 : db < -60 ? 1 : 0;
    return (u16)((shift << 8) | vol);
}

u16 CalcRelease(int release)
{
    if (release == 127) return 0xFFFF;
    if (release == 126) return 120 << 7;
    if (release < 50) return (release << 1) + 1;
    return (60 << 7) / (126 - release);
}

int CompareVolume(u16 a, u16 b)
{
    static const u8 shift[4] = {0, 1, 2, 4};
    int v1 = ((a & 0xFF) << 4) >> shift[(a >> 8) & 3];
    int v2 = ((b & 0xFF) << 4) >> shift[(b >> 8) & 3];
    if (v1 != v2) return v1 < v2 ? 1 : -1;
    return 0;
}

const s8 ADPCMIndexTable[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const u16 ADPCMTable[89] =
{
    0x0007, 0x0008, 0x0009, 0x000A, 0x000B, 0x000C, 0x000D, 0x000E,
    0x0010, 0x0011, 0x0013, 0x0015, 0x0017, 0x0019, 0x001C, 0x001F,
    0x0022, 0x0025, 0x0029, 0x002D, 0x0032, 0x0037, 0x003C, 0x0042,
    0x0049, 0x0050, 0x0058, 0x0061, 0x006B, 0x0076, 0x0082, 0x008F,
    0x009D, 0x00AD, 0x00BE, 0x00D1, 0x00E6, 0x00FD, 0x0117, 0x0133,
    0x0151, 0x0173, 0x0198, 0x01C1, 0x01EE, 0x0220, 0x0256, 0x0292,
    0x02D4, 0x031C, 0x036C, 0x03C3, 0x0424, 0x048E, 0x0502, 0x0583,
    0x0610, 0x06AB, 0x0756, 0x0812, 0x08E0, 0x09C3, 0x0ABD, 0x0BD0,
    0x0CFF, 0x0E4C, 0x0FBA, 0x114C, 0x1307, 0x14EE, 0x1706, 0x1954,
    0x1BDC, 0x1EA5, 0x21B6, 0x2515, 0x28CA, 0x2CDF, 0x315B, 0x364B,
    0x3BB9, 0x41B2, 0x4844, 0x4F7E, 0x5771, 0x602F, 0x69CE, 0x7462,
    0x7FFF
};

const s16 PSGTable[8][8] =
{
    {-0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF,  0x7FFF},
    {-0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF,  0x7FFF,  0x7FFF},
    {-0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF},
    {-0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF},
    {-0x7FFF, -0x7FFF, -0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF},
    {-0x7FFF, -0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF},
    {-0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF,  0x7FFF},
    {-0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF, -0x7FFF}
};

const u8 ChannelOrder[16] = {4, 5, 6, 7, 2, 0, 3, 1, 8, 9, 10, 11, 14, 12, 15, 13};

u32 Get32(const u8* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
u16 Get16(const u8* p) { return p[0] | (p[1] << 8); }

bool IsSoundEffectName(const std::string& name)
{
    std::string n = name;
    for (char& c : n) c = (char)toupper((unsigned char)c);
    return n.find("_SE") != std::string::npos ||
           n.find("SE_") != std::string::npos ||
           n.find("PV") != std::string::npos ||
           n.find("VOICE") != std::string::npos;
}
}


MusicMirror::MusicMirror(melonDS::NDS& nds) : NDS(nds)
{
    ClearAll();
}

MusicMirror::~MusicMirror() = default;

void MusicMirror::ClearAll()
{
    for (auto& p : Players)
    {
        p = Player();
        memset(p.Tracks, 0xFF, sizeof(p.Tracks));
        for (auto& v : p.Vars) v = -1;
    }
    for (auto& t : Tracks) t = Track();
    for (auto& c : Channels) c = ExChannel();
    for (auto& h : Hw) h = HwChannel();
    for (auto& v : GlobalVars) v = -1;
    LockedChannels = 0;
    WeakLockedChannels = 0;
    ActivePlayers = 0;
    TickAccum = 0;
}

void MusicMirror::Reset()
{
    std::lock_guard<std::mutex> guard(Lock);
    ClearAll();
    memset(GameAllocMask, 0, sizeof(GameAllocMask));
    GameStarted = 0;
    SDATScanned = false;
    SeqFiles.clear();
    WorkMem = nullptr;
    DriverSearchWait = 0;
    SharedWorkAddr = 0;
    MasterVolume = 127;
    NDS.SPU.SetMuteMask(0);
}

void MusicMirror::OnSavestateLoaded()
{
    std::lock_guard<std::mutex> guard(Lock);
    ClearAll();
    GameStarted = 0;
    NDS.SPU.SetMuteMask(0);

    // the game may already be in fast-forward: pick up what is playing now
    if (Enabled && FastForward)
        SyncFromGame();
}

void MusicMirror::SetEnabled(bool enable)
{
    std::lock_guard<std::mutex> guard(Lock);
    if (Enabled == enable) return;
    Enabled = enable;
    if (!enable)
    {
        ClearAll();
        NDS.SPU.SetMuteMask(0);
    }
}

void MusicMirror::SetFastForward(bool ff)
{
    std::lock_guard<std::mutex> guard(Lock);
    if (ff == FastForward) return;
    FastForward = ff;

    // Fast-forward just started: take over the music that's playing.
    // When it ends, the mirror keeps playing each song until the game changes it,
    // so the music doesn't jump ahead to where the emulated driver has got to.
    if (ff && Enabled)
        SyncFromGame();
}


// --- memory access ----------------------------------------------------------

bool MusicMirror::InMainRAM(u32 addr, u32 len) const
{
    return addr >= 0x02000000 && addr < 0x03000000 && len <= 0x1000000 && (addr + len) <= 0x03000000;
}

u8 MusicMirror::Read8(u32 addr) const
{
    if (!InMainRAM(addr)) return 0;
    return NDS.MainRAM[addr & NDS.MainRAMMask];
}

u16 MusicMirror::Read16(u32 addr) const
{
    return Read8(addr) | (Read8(addr + 1) << 8);
}

u32 MusicMirror::Read32(u32 addr) const
{
    return Read16(addr) | ((u32)Read16(addr + 2) << 16);
}


// --- sound archive index ----------------------------------------------------

void MusicMirror::ScanSDAT()
{
    SDATScanned = true;
    SeqFiles.clear();

    const NDSCart::CartCommon* cart = NDS.GetNDSCart();
    if (!cart || !cart->GetROM()) return;

    const u8* rom = cart->GetROM();
    u32 romlen = cart->GetROMLength();
    int numSDAT = 0;

    for (u32 pos = 0; pos + 0x40 <= romlen; pos += 4)
    {
        if (memcmp(&rom[pos], "SDAT\xFF\xFE\x00\x01", 8) != 0) continue;

        const u8* s = &rom[pos];
        u32 size = Get32(s + 8);
        if (size < 0x40 || pos + size > romlen) continue;

        u32 symbOff = Get32(s + 0x10), symbSize = Get32(s + 0x14);
        u32 infoOff = Get32(s + 0x18), infoSize = Get32(s + 0x1C);
        u32 fatOff = Get32(s + 0x20), fatSize = Get32(s + 0x24);
        if (infoOff + infoSize > size || fatOff + fatSize > size || infoSize < 0x28 || fatSize < 12) continue;
        if (symbOff + symbSize > size) symbOff = symbSize = 0;
        if (memcmp(s + infoOff, "INFO", 4) || memcmp(s + fatOff, "FAT ", 4)) continue;

        auto in = [&](u32 off, u32 len, u32 blk, u32 blksize) { return off >= blk && off + len <= blk + blksize; };

        auto symbName = [&](int rec, u32 idx) -> std::string
        {
            if (!symbSize || symbSize < 0x28) return "";
            u32 tbl = symbOff + Get32(s + symbOff + 8 + rec * 4);
            if (!in(tbl, 4, symbOff, symbSize)) return "";
            u32 count = Get32(s + tbl);
            if (idx >= count || !in(tbl + 4 + idx * 4, 4, symbOff, symbSize)) return "";
            u32 nameOff = Get32(s + tbl + 4 + idx * 4);
            if (!nameOff) return "";
            u32 n = symbOff + nameOff;
            std::string name;
            while (in(n, 1, symbOff, symbSize) && s[n] && name.size() < 64) name += (char)s[n++];
            return name;
        };

        auto infoRecord = [&](int rec, u32& count) -> u32
        {
            u32 tbl = infoOff + Get32(s + infoOff + 8 + rec * 4);
            if (!in(tbl, 4, infoOff, infoSize)) { count = 0; return 0; }
            count = Get32(s + tbl);
            if (!in(tbl, 4 + count * 4, infoOff, infoSize)) count = 0;
            return tbl;
        };

        // players: which ones carry music
        u32 numPlayers;
        u32 playerTbl = infoRecord(4, numPlayers);
        std::vector<bool> playerMusic(numPlayers, false);
        for (u32 i = 0; i < numPlayers; i++)
        {
            u32 e = Get32(s + playerTbl + 4 + i * 4);
            if (!e || !in(infoOff + e, 8, infoOff, infoSize)) continue;
            u16 chmask = Get16(s + infoOff + e + 2);
            std::string name = symbName(4, i);
            if (!name.empty())
                playerMusic[i] = !IsSoundEffectName(name);
            else
                playerMusic[i] = __builtin_popcount(chmask) >= 6;
        }

        u32 numFiles = Get32(s + fatOff + 8);
        if (!in(fatOff + 12, numFiles * 16, fatOff, fatSize)) continue;

        std::unordered_map<u32, u32> fileCRC;
        u32 numSeqs;
        u32 seqTbl = infoRecord(0, numSeqs);
        int numMusic = 0;
        for (u32 i = 0; i < numSeqs; i++)
        {
            u32 e = Get32(s + seqTbl + 4 + i * 4);
            if (!e || !in(infoOff + e, 12, infoOff, infoSize)) continue;
            const u8* info = s + infoOff + e;
            u32 fileID = Get16(info);
            u8 player = info[9];
            if (fileID >= numFiles) continue;

            u32 crc;
            auto it = fileCRC.find(fileID);
            if (it != fileCRC.end())
                crc = it->second;
            else
            {
                const u8* fe = s + fatOff + 12 + fileID * 16;
                u32 foff = Get32(fe), fsize = Get32(fe + 4);
                if (foff + fsize > size || fsize < 0x1C || memcmp(s + foff, "SSEQ", 4)) continue;
                crc = CRC32(s + foff, fsize);
                fileCRC[fileID] = crc;
            }

            std::string name = symbName(0, i);
            bool music = player < numPlayers && playerMusic[player];
            if (!name.empty() && IsSoundEffectName(name)) music = false;

            // a file shared by several entries only counts as music if all of them are
            auto sf = SeqFiles.find(crc);
            if (sf == SeqFiles.end())
                SeqFiles[crc] = {music, name};
            else if (!music)
                sf->second.Music = false;

            if (music) numMusic++;
        }

        numSDAT++;
        Log(LogLevel::Info, "MusicMirror: sound archive at %08X, %u sequences, %d music\n", pos, numSeqs, numMusic);
        pos += size - 4;
    }

    if (!numSDAT)
        Log(LogLevel::Info, "MusicMirror: no sound archive found in this ROM\n");
}

bool MusicMirror::ClassifySeq(u32 base, std::string* name)
{
    if (!SDATScanned) ScanSDAT();

    bool music = false;
    // the driver is given the address of the sequence data; the SSEQ header is just before it
    for (u32 back = 0x1C; back <= 0x40; back += 4)
    {
        u32 hdr = base - back;
        if (!InMainRAM(hdr, 0x20)) break;
        if (Read32(hdr) != 0x51455353) continue; // 'SSEQ'
        if (Read32(hdr + 0x18) != back) continue;

        u32 size = Read32(hdr + 8);
        if (size < 0x1C || size > 0x100000 || !InMainRAM(hdr, size)) break;

        std::vector<u8> file(size);
        for (u32 i = 0; i < size; i++) file[i] = Read8(hdr + i);
        auto it = SeqFiles.find(CRC32(file.data(), size));
        if (it != SeqFiles.end())
        {
            music = it->second.Music;
            if (name) *name = it->second.Name;
        }
        break;
    }

    return music;
}


// --- snapshots of the game's sound data ---------------------------------------

std::shared_ptr<const MusicMirror::Seq> MusicMirror::SnapshotSeq(u32 base)
{
    auto seq = std::make_shared<Seq>();
    seq->Base = base;

    u32 end = base + 0x40000;
    for (u32 back = 0x1C; back <= 0x40; back += 4)
    {
        u32 hdr = base - back;
        if (Read32(hdr) == 0x51455353 && Read32(hdr + 0x18) == back)
        {
            u32 size = Read32(hdr + 8);
            if (size >= back && size <= 0x100000) end = hdr + size;
            break;
        }
    }
    if (end > 0x03000000) end = 0x03000000;
    if (end <= base) return seq;

    seq->Data.resize(end - base);
    for (u32 i = 0; i < end - base; i++) seq->Data[i] = Read8(base + i);
    return seq;
}

std::shared_ptr<const MusicMirror::Wave> MusicMirror::SnapshotWave(u32 addr)
{
    if (!InMainRAM(addr, 12)) return nullptr;

    u8 format = Read8(addr);
    bool loop = Read8(addr + 1) != 0;
    u16 timer = Read16(addr + 4);
    u32 loopStart = Read16(addr + 6);
    u32 loopLen = Read32(addr + 8);
    u32 samples = addr + 12;
    u32 bytes = (loopStart + loopLen) * 4;
    if (format > 2 || bytes > 0x400000 || !InMainRAM(samples, bytes)) return nullptr;

    auto wave = std::make_shared<Wave>();
    wave->Loop = loop;
    wave->Timer = timer ? timer : 0x10;
    wave->SamplesAddr = samples;

    switch (format)
    {
    case 0: // PCM8
        wave->Pcm.resize(bytes);
        for (u32 i = 0; i < bytes; i++) wave->Pcm[i] = (s16)((s8)Read8(samples + i) << 8);
        wave->LoopStart = loopStart * 4;
        break;

    case 1: // PCM16
        wave->Pcm.resize(bytes / 2);
        for (u32 i = 0; i < bytes / 2; i++) wave->Pcm[i] = (s16)Read16(samples + i * 2);
        wave->LoopStart = loopStart * 2;
        break;

    case 2: // IMA-ADPCM
        {
            if (bytes < 4) return nullptr;
            u32 header = Read32(samples);
            s32 val = (s16)(header & 0xFFFF);
            s32 index = std::min<s32>((header >> 16) & 0x7F, 88);
            wave->Pcm.resize((bytes - 4) * 2);
            for (u32 i = 0; i < (bytes - 4) * 2; i++)
            {
                u8 nib = Read8(samples + 4 + (i >> 1));
                if (i & 1) nib >>= 4;
                u16 step = ADPCMTable[index];
                u16 diff = step >> 3;
                if (nib & 1) diff += step >> 2;
                if (nib & 2) diff += step >> 1;
                if (nib & 4) diff += step;
                if (nib & 8) val = std::max(val - diff, -0x7FFF);
                else val = std::min(val + diff, 0x7FFF);
                index = std::clamp(index + ADPCMIndexTable[nib & 7], 0, 88);
                wave->Pcm[i] = (s16)val;
            }
            wave->LoopStart = loopStart ? (loopStart * 4 - 4) * 2 : 0;
        }
        break;
    }

    wave->End = (u32)wave->Pcm.size();
    if (wave->LoopStart >= wave->End) wave->Loop = false;
    return wave;
}

std::shared_ptr<const MusicMirror::Bank> MusicMirror::SnapshotBank(u32 addr)
{
    auto bank = std::make_shared<Bank>();
    if (!InMainRAM(addr, 0x3C) || Read32(addr) != 0x4B4E4253) // 'SBNK'
        return bank;

    u32 size = Read32(addr + 8);
    if (size < 0x3C || size > 0x100000 || !InMainRAM(addr, size)) return bank;
    bank->Data.resize(size);
    for (u32 i = 0; i < size; i++) bank->Data[i] = Read8(addr + i);

    auto addWave = [&](const u8* param, u8 type)
    {
        u16 w0 = Get16(param), w1 = Get16(param + 2);
        if (type == INST_PCM)
        {
            if (w1 >= 4) return;
            u32 key = (w1 << 16) | w0;
            if (bank->ByArc.count(key)) return;
            u32 arc = Read32(addr + 0x18 + w1 * 8);
            if (!InMainRAM(arc, 0x3C)) return;
            if (w0 >= Read32(arc + 0x38)) return;
            u32 off = Read32(arc + 0x3C + w0 * 4);
            if (!off) return;
            u32 waddr = off < 0x02000000 ? arc + off : off;
            auto it = bank->ByAddr.find(waddr);
            std::shared_ptr<const Wave> wave = it != bank->ByAddr.end() ? it->second : SnapshotWave(waddr);
            if (!wave) return;
            bank->ByArc[key] = wave;
            bank->ByAddr[waddr] = wave;
            bank->BySamples[wave->SamplesAddr] = wave;
        }
        else if (type == INST_DIRECTPCM)
        {
            u32 waddr = (w1 << 16) | w0;
            if (bank->ByAddr.count(waddr)) return;
            auto wave = SnapshotWave(waddr);
            if (!wave) return;
            bank->ByAddr[waddr] = wave;
            bank->BySamples[wave->SamplesAddr] = wave;
        }
    };

    const u8* d = bank->Data.data();
    u32 count = Get32(d + 0x38);
    if (0x3C + count * 4 > size) count = (size - 0x3C) / 4;
    for (u32 i = 0; i < count; i++)
    {
        u32 entry = Get32(d + 0x3C + i * 4);
        u8 type = entry & 0xFF;
        u32 off = entry >> 8;
        if (type == INST_PCM || type == INST_DIRECTPCM)
        {
            if (off + 10 <= size) addWave(d + off, type);
        }
        else if (type == INST_DRUMSET)
        {
            if (off + 2 > size) continue;
            int n = d[off + 1] - d[off] + 1;
            for (int k = 0; k < n && off + 2 + k * 12 + 12 <= size; k++)
                addWave(d + off + 2 + k * 12 + 2, d[off + 2 + k * 12]);
        }
        else if (type == INST_KEYSPLIT)
        {
            for (int k = 0; k < 8 && off + 8 + k * 12 + 12 <= size; k++)
            {
                if (k > 0 && d[off + k] == 0) break;
                addWave(d + off + 8 + k * 12 + 2, d[off + 8 + k * 12]);
            }
        }
    }

    return bank;
}


// --- the emulated driver's state ------------------------------------------------

u8 MusicMirror::W8(u32 off) const { return WorkMem[(WorkOffset + off) % WorkMemSize]; }
u16 MusicMirror::W16(u32 off) const { return W8(off) | (W8(off + 1) << 8); }
u32 MusicMirror::W32(u32 off) const { return W16(off) | ((u32)W16(off + 2) << 16); }

bool MusicMirror::CheckDriverWork() const
{
    if (!WorkMem || WorkOffset + WorkSize > WorkMemSize) return false;
    for (int i = 0; i < 16; i++)
    {
        if (W8(i * ExChannelSize) != i) return false;
        if (W8(PlayersOffset + i * PlayerSize + 1) != i) return false;
        if (W8(PlayersOffset + i * PlayerSize) & 0xF8) return false;
    }
    return true;
}

bool MusicMirror::FindDriverWork()
{
    if (CheckDriverWork()) return true;

    struct Region { u8* mem; u32 size; u32 addr; };
    const Region regions[] =
    {
        {NDS.ARM7WRAM, NDS.ARM7WRAMSize, 0x03800000},
        {NDS.SharedWRAM, NDS.SharedWRAMSize, 0x037F8000},
        {NDS.MainRAM, std::min<u32>(NDS.MainRAMMask + 1, 0x400000), 0x02000000},
    };

    for (const Region& r : regions)
    {
        if (!r.mem || r.size < WorkSize) continue;
        WorkMem = r.mem;
        WorkMemSize = r.size;
        for (u32 off = 0; off + WorkSize <= r.size; off += 4)
        {
            // quick reject before the full check
            if (r.mem[off] != 0 || r.mem[off + ExChannelSize] != 1 || r.mem[off + PlayersOffset + 1] != 0)
                continue;
            WorkOffset = off;
            if (!CheckDriverWork()) continue;

            WorkAddr = r.addr + off;
            Log(LogLevel::Info, "MusicMirror: sound driver state found at %08X\n", WorkAddr);
            return true;
        }
    }

    WorkMem = nullptr;
    return false;
}

int MusicMirror::WorkTrackIndex(u32 addr) const
{
    u32 base = WorkAddr + TracksOffset;
    if (addr < base || addr >= base + 32 * TrackSize || ((addr - base) % TrackSize)) return -1;
    return (addr - base) / TrackSize;
}

int MusicMirror::WorkChannelIndex(u32 addr) const
{
    if (addr < WorkAddr || addr >= WorkAddr + 16 * ExChannelSize || ((addr - WorkAddr) % ExChannelSize)) return -1;
    return (addr - WorkAddr) / ExChannelSize;
}

void MusicMirror::SyncFromGame()
{
    if (!FindDriverWork()) return;

    for (int p = 0; p < 16; p++)
    {
        if (ActivePlayers & (1 << p)) continue; // already ours
        u8 flags = W8(PlayersOffset + p * PlayerSize);
        if (!(flags & 1)) continue;
        if (SyncPlayer(p))
        {
            std::string name;
            ClassifySeq(Players[p].SeqData->Base, &name);
            Log(LogLevel::Info, "MusicMirror: took over %s on player %d\n", name.c_str(), p);
        }
    }
}

bool MusicMirror::SyncPlayer(int p)
{
    u32 pw = PlayersOffset + p * PlayerSize;

    // the sequence base is shared by all of the player's tracks
    u32 seqBase = 0;
    for (int i = 0; i < 16 && !seqBase; i++)
    {
        u8 t = W8(pw + 8 + i);
        if (t >= 32) continue;
        seqBase = W32(TracksOffset + t * TrackSize + 36);
    }
    if (!seqBase || !ClassifySeq(seqBase)) return false;

    auto seq = SnapshotSeq(seqBase);
    auto bank = SnapshotBank(W32(pw + 0x20));
    if (seq->Data.empty() || bank->Data.empty()) return false;

    for (int i = 0; i < 16; i++)
        if (Players[p].Tracks[i] != 0xFF) ClosePlayerTrack(p, i);

    Player& player = Players[p];
    u8 flags = W8(pw);
    player.Active = true;
    player.Prepared = (flags & 2) != 0;
    player.Paused = (flags & 4) != 0;
    player.Prio = W8(pw + 4);
    player.Volume = W8(pw + 5);
    player.ExtFader = (s16)W16(pw + 6);
    player.Tempo = W16(pw + 0x18);
    player.TempoRatio = W16(pw + 0x1A);
    player.TempoCounter = W16(pw + 0x1C);
    player.SeqData = seq;
    player.BankData = bank;
    for (int v = 0; v < 16; v++)
        player.Vars[v] = SharedWorkAddr ? (s16)Read16(SharedWorkAddr + 32 + p * 36 + v * 2) : -1;
    if (SharedWorkAddr)
        for (int v = 0; v < 16; v++) GlobalVars[v] = (s16)Read16(SharedWorkAddr + 608 + v * 2);

    auto toOffset = [&](u32 ptr) -> s32
    {
        if (!ptr) return -1;
        return (s32)(ptr - seqBase);
    };

    int gameTrackToOurs[32];
    for (int& x : gameTrackToOurs) x = -1;

    for (int i = 0; i < 16; i++)
    {
        player.Tracks[i] = 0xFF;
        u8 gt = W8(pw + 8 + i);
        if (gt >= 32) continue;

        int t = AllocTrack();
        if (t < 0) break;
        player.Tracks[i] = (u8)t;
        gameTrackToOurs[gt] = t;

        u32 tw = TracksOffset + gt * TrackSize;
        Track& track = Tracks[t];
        u8 tf = W8(tw);
        track.Active = true;
        track.NoteWait = tf & 0x02;
        track.Mute = tf & 0x04;
        track.Tie = tf & 0x08;
        track.NoteFinishWait = tf & 0x10;
        track.Porta = tf & 0x20;
        track.Cmp = tf & 0x40;
        track.ChannelMaskFlag = tf & 0x80;
        track.PanRange = W8(tw + 1);
        track.PrgNo = W16(tw + 2);
        track.Volume = W8(tw + 4);
        track.Volume2 = W8(tw + 5);
        track.PitchBend = (s8)W8(tw + 6);
        track.BendRange = W8(tw + 7);
        track.Pan = (s8)W8(tw + 8);
        track.ExtPan = (s8)W8(tw + 9);
        track.ExtFader = (s16)W16(tw + 10);
        track.ExtPitch = (s16)W16(tw + 12);
        track.Attack = W8(tw + 14);
        track.Decay = W8(tw + 15);
        track.Sustain = W8(tw + 16);
        track.Release = W8(tw + 17);
        track.Prio = W8(tw + 18);
        track.Transpose = (s8)W8(tw + 19);
        track.PortaKey = W8(tw + 20);
        track.PortaTime = W8(tw + 21);
        track.SweepPitch = (s16)W16(tw + 22);
        track.Mod.Target = W8(tw + 24);
        track.Mod.Speed = W8(tw + 25);
        track.Mod.Depth = W8(tw + 26);
        track.Mod.Range = W8(tw + 27);
        track.Mod.Delay = W16(tw + 28);
        track.ChannelMask = W16(tw + 30);
        track.Wait = (s32)W32(tw + 32);
        track.Cur = toOffset(W32(tw + 40));
        for (int k = 0; k < 3; k++)
        {
            track.CallStack[k] = toOffset(W32(tw + 44 + k * 4));
            track.LoopCount[k] = W8(tw + 56 + k);
        }
        track.CallDepth = std::min<u8>(W8(tw + 59), 3);
        track.ChannelList = -1;
    }

    // notes that are sounding right now, so the takeover doesn't cut them off
    for (int gt = 0; gt < 32; gt++)
    {
        int t = gameTrackToOurs[gt];
        if (t < 0) continue;

        u32 tw = TracksOffset + gt * TrackSize;
        int* link = &Tracks[t].ChannelList;
        u32 chaddr = W32(tw + 60);
        for (int guard = 0; chaddr && guard < 16; guard++)
        {
            int c = WorkChannelIndex(chaddr);
            if (c < 0) break;
            u32 cw = c * ExChannelSize;
            chaddr = W32(cw + 80);

            u8 cf = W8(cw + 3);
            if (!(cf & 1)) continue;
            if (Channels[c].Active && Channels[c].Owner >= 0) continue; // already used

            ExChannel& ch = Channels[c];
            ch = ExChannel();
            ch.Active = true;
            ch.StartFlag = cf & 2;
            ch.AutoSweep = cf & 4;
            ch.Type = W8(cw + 1);
            ch.EnvStatus = W8(cw + 2);
            ch.PanRange = W8(cw + 4);
            ch.OriginalKey = W8(cw + 5);
            ch.UserDecay2 = (s16)W16(cw + 6);
            ch.Key = W8(cw + 8);
            ch.Velocity = W8(cw + 9);
            ch.InitPan = (s8)W8(cw + 10);
            ch.UserPan = (s8)W8(cw + 11);
            ch.UserDecay = (s16)W16(cw + 12);
            ch.UserPitch = (s16)W16(cw + 14);
            ch.EnvDecay = (s32)W32(cw + 16);
            ch.SweepCounter = (s32)W32(cw + 20);
            ch.SweepLength = (s32)W32(cw + 24);
            ch.Attack = W8(cw + 28);
            ch.Sustain = W8(cw + 29);
            ch.Decay = W16(cw + 30);
            ch.Release = W16(cw + 32);
            ch.Prio = W8(cw + 34);
            ch.Pan = W8(cw + 35);
            ch.Volume = W16(cw + 36);
            ch.Timer = W16(cw + 38);
            ch.Lfo.Target = W8(cw + 40);
            ch.Lfo.Speed = W8(cw + 41);
            ch.Lfo.Depth = W8(cw + 42);
            ch.Lfo.Range = W8(cw + 43);
            ch.Lfo.Delay = W16(cw + 44);
            ch.LfoDelayCounter = W16(cw + 46);
            ch.LfoCounter = W16(cw + 48);
            ch.SweepPitch = (s16)W16(cw + 50);
            ch.Length = (s32)W32(cw + 52);
            ch.WaveTimer = W16(cw + 60);
            u32 data = W32(cw + 68);
            if (ch.Type == 0)
            {
                auto it = bank->BySamples.find(data);
                if (it == bank->BySamples.end()) { ch.Active = false; continue; }
                ch.WaveData = it->second;
            }
            else
                ch.Duty = data & 7;
            ch.Owner = t;
            ch.NextLink = -1;
            *link = c;
            link = &ch.NextLink;

            // the hardware channel, at the position the emulated one has reached
            HwChannel& hw = Hw[c];
            hw = HwChannel();
            if (!ch.StartFlag)
            {
                s32 pos = 0;
                bool on = false;
                NDS.SPU.GetChannelPosition(c, on, pos);
                hw.Enabled = on;
                hw.Type = ch.Type;
                hw.WaveData = ch.WaveData;
                hw.Timer = ch.Timer;
                hw.Vol = ch.Volume & 0xFF;
                hw.Shift = ch.Volume >> 8;
                hw.Pan = ch.Pan;
                hw.Duty = ch.Duty;
                if (ch.Type == 0 && ch.WaveData)
                {
                    u8 fmt = NDS.SPU.GetChannelFormat(c);
                    if (fmt == 2) pos -= 8;
                    const Wave& w = *ch.WaveData;
                    if (pos < 0) pos = 0;
                    if ((u32)pos >= w.End)
                    {
                        if (w.Loop && w.End > w.LoopStart)
                            pos = w.LoopStart + (pos - w.LoopStart) % (w.End - w.LoopStart);
                        else
                            hw.Enabled = false;
                    }
                    hw.Pos = pos;
                }
            }
        }
    }

    ActivePlayers |= (1 << p);
    return true;
}


// --- commands from the ARM9 ------------------------------------------------------

void MusicMirror::OnIPCSend9(u32 val)
{
    if ((val & 0x1F) != PxiTagSound) return;
    u32 ptr = val >> 6;
    if (ptr < 0x02000000) return;

    std::lock_guard<std::mutex> guard(Lock);
    if (!Enabled) return;

    for (int n = 0; n < 256 && InMainRAM(ptr, 0x18); n++)
    {
        u32 arg[4];
        u32 next = Read32(ptr);
        u32 id = Read32(ptr + 4);
        for (int i = 0; i < 4; i++) arg[i] = Read32(ptr + 8 + i * 4);
        ProcessCommand(id, arg);
        ptr = next;
    }

    UpdateMuteMask();
}

void MusicMirror::StopPlayer(int p)
{
    if (!(ActivePlayers & (1 << p))) return;
    if (Players[p].Active) FinishPlayer(p);
    Players[p].SeqData = nullptr;
    Players[p].BankData = nullptr;
    ActivePlayers &= ~(1 << p);
}

void MusicMirror::ProcessCommand(u32 id, const u32* arg)
{
    int p = arg[0] & 0xF;
    bool ours = arg[0] < 16 && (ActivePlayers & (1 << p));

    switch (id)
    {
    case CMD_START_SEQ:
    case CMD_PREPARE_SEQ:
        if (arg[0] >= 16) return;
        GameStarted |= (1 << p);
        GameAllocMask[p] = 0xFFFF;
        StopPlayer(p);
        if (FastForward && ClassifySeq(arg[1]))
        {
            auto seq = SnapshotSeq(arg[1]);
            auto bank = SnapshotBank(arg[3]);
            if (seq->Data.empty() || bank->Data.empty()) return;
            std::string name;
            ClassifySeq(arg[1], &name);
            Log(LogLevel::Info, "MusicMirror: playing %s on player %d\n", name.c_str(), p);
            ActivePlayers |= (1 << p);
            PrepareSeq(p, seq, arg[2], bank);
            if (id == CMD_START_SEQ) Players[p].Prepared = true;
        }
        return;

    case CMD_STOP_SEQ:
        if (arg[0] >= 16) return;
        GameStarted &= ~(1 << p);
        StopPlayer(p);
        return;

    case CMD_START_PREPARED_SEQ:
        if (ours && Players[p].Active) Players[p].Prepared = true;
        return;

    case CMD_PAUSE_SEQ:
        if (!ours) return;
        Players[p].Paused = arg[1] != 0;
        if (arg[1])
        {
            for (int i = 0; i < 16; i++)
            {
                if (Players[p].Tracks[i] == 0xFF) continue;
                ReleaseTrackChannelAll(Players[p].Tracks[i], p, 127);
                FreeTrackChannelAll(Players[p].Tracks[i]);
            }
        }
        return;

    case CMD_SKIP_SEQ:
        if (!ours) return;
        for (int i = 0; i < 16; i++)
        {
            if (Players[p].Tracks[i] == 0xFF) continue;
            ReleaseTrackChannelAll(Players[p].Tracks[i], p, 127);
            FreeTrackChannelAll(Players[p].Tracks[i]);
        }
        for (u32 i = 0; i < arg[1] && i < 0x100000; i++)
        {
            if (PlayerSeqMain(p, false))
            {
                FinishPlayer(p);
                break;
            }
        }
        return;

    case CMD_PLAYER_PARAM:
        if (!ours) return;
        {
            Player& pl = Players[p];
            switch (arg[1])
            {
            case 0x04: pl.Prio = arg[2]; break;
            case 0x05: pl.Volume = arg[2]; break;
            case 0x06: pl.ExtFader = (s16)arg[2]; break;
            case 0x18: pl.Tempo = arg[2]; break;
            case 0x1A: pl.TempoRatio = arg[2]; break;
            }
        }
        return;

    case CMD_TRACK_PARAM:
        {
            int pn = arg[0] & 0xFFFFFF;
            if (pn >= 16 || !(ActivePlayers & (1 << pn))) return;
            u32 mask = arg[1];
            for (int i = 0; i < 16 && mask; i++, mask >>= 1)
            {
                if (!(mask & 1)) continue;
                Track* t = GetPlayerTrack(pn, i);
                if (!t) continue;
                u32 v = arg[3];
                switch (arg[2])
                {
                case 1: t->PanRange = v; break;
                case 9: t->ExtPan = (s8)v; break;
                case 10: t->ExtFader = (s16)v; break;
                case 12: t->ExtPitch = (s16)v; break;
                case 24: t->Mod.Target = v; break;
                case 25: t->Mod.Speed = v; break;
                case 26: t->Mod.Depth = v; break;
                case 27: t->Mod.Range = v; break;
                case 28: t->Mod.Delay = v; break;
                }
            }
        }
        return;

    case CMD_MUTE_TRACK:
        if (!ours) return;
        {
            u32 mask = arg[1];
            for (int i = 0; i < 16 && mask; i++, mask >>= 1)
                if ((mask & 1) && Players[p].Tracks[i] != 0xFF)
                    SetTrackMute(Players[p].Tracks[i], p, arg[2]);
        }
        return;

    case CMD_ALLOCATABLE_CHANNEL:
        if (arg[0] >= 16) return;
        GameAllocMask[p] = arg[2];
        if (!ours) return;
        {
            u32 mask = arg[1];
            for (int i = 0; i < 16 && mask; i++, mask >>= 1)
            {
                if (!(mask & 1)) continue;
                Track* t = GetPlayerTrack(p, i);
                if (!t) continue;
                t->ChannelMask = arg[2];
                t->ChannelMaskFlag = true;
            }
        }
        return;

    case CMD_PLAYER_LOCAL_VAR:
        if (arg[0] < 16 && arg[1] < 16) Players[p].Vars[arg[1]] = (s16)arg[2];
        return;

    case CMD_PLAYER_GLOBAL_VAR:
        if (arg[0] < 16) GlobalVars[arg[0]] = (s16)arg[1];
        return;

    case CMD_MASTER_VOLUME:
        MasterVolume = std::min<u32>(arg[0], 127);
        return;

    case CMD_LOCK_CHANNEL:
    case CMD_STOP_UNLOCKED_CHANNEL:
        for (int c = 0; c < 16; c++)
        {
            if (!(arg[0] & (1 << c)) || (LockedChannels & (1 << c))) continue;
            if (Channels[c].Owner >= 0) ChannelFinished(c, false);
            Hw[c].Enabled = false;
            Channels[c].Prio = 0;
            FreeExChannel(c);
            Channels[c].SyncFlag = 0;
            Channels[c].Active = false;
        }
        if (id == CMD_STOP_UNLOCKED_CHANNEL) return;
        if (arg[1] & 1) WeakLockedChannels |= arg[0];
        else LockedChannels |= arg[0];
        return;

    case CMD_UNLOCK_CHANNEL:
        if (arg[1] & 1) WeakLockedChannels &= ~arg[0];
        else LockedChannels &= ~arg[0];
        return;

    case CMD_SHARED_WORK:
        SharedWorkAddr = arg[0];
        return;
    }
}

void MusicMirror::OnFrameEnd()
{
    std::lock_guard<std::mutex> guard(Lock);
    UpdateMuteMask();
}

bool MusicMirror::GamePlaysOurSeq(int p) const
{
    if (!Players[p].SeqData) return false;
    u32 pw = PlayersOffset + p * PlayerSize;
    if (!(W8(pw) & 1)) return false;
    for (int i = 0; i < 16; i++)
    {
        u8 t = W8(pw + 8 + i);
        if (t < 32) return W32(TracksOffset + t * TrackSize + 36) == Players[p].SeqData->Base;
    }
    return false;
}

void MusicMirror::UpdateMuteMask()
{
    u16 mask = 0;
    if (Enabled && ActivePlayers)
    {
        u16 music = 0, other = 0;
        bool haveWork = CheckDriverWork();

        // If fast-forward started before the game's sound driver was set up, the first
        // search failed. Look again now and then, so muting can use the driver's state.
        if (!haveWork)
        {
            if (DriverSearchWait == 0)
            {
                haveWork = FindDriverWork();
                DriverSearchWait = 30;
            }
            else
                DriverSearchWait--;
        }

        if (haveWork)
        {
            // which channels each of the game's players may use, from its driver state
            for (int p = 0; p < 16; p++)
            {
                u32 pw = PlayersOffset + p * PlayerSize;
                if (!(W8(pw) & 1)) continue;
                u16 m = 0;
                for (int i = 0; i < 16; i++)
                {
                    u8 t = W8(pw + 8 + i);
                    if (t >= 32) continue;
                    u32 tw = TracksOffset + t * TrackSize;
                    m |= (W8(tw) & 0x80) ? W16(tw + 30) : 0xFFFF;
                }
                if ((ActivePlayers & (1 << p)) && GamePlaysOurSeq(p)) music |= m;
                else other |= m;
            }
        }
        else
        {
            for (int p = 0; p < 16; p++)
            {
                if (!(GameStarted & (1 << p))) continue;
                if (ActivePlayers & (1 << p)) music |= GameAllocMask[p];
                else other |= GameAllocMask[p];
            }
        }
        // a song the game has only just asked for isn't in the driver state yet
        for (int p = 0; p < 16; p++)
            if ((ActivePlayers & GameStarted & (1 << p)) && GameAllocMask[p] != 0xFFFF)
                music |= GameAllocMask[p];

        mask = music & ~other;

        // channels the game's driver has given to a player we are playing,
        // which covers channels that sound effects may also use
        if (haveWork)
        {
            for (int c = 0; c < 16; c++)
            {
                u32 cw = c * ExChannelSize;
                if (!(W8(cw + 3) & 1)) continue;
                int t = WorkTrackIndex(W32(cw + 76));
                if (t < 0) continue;
                for (int p = 0; p < 16; p++)
                {
                    if (!(ActivePlayers & (1 << p)) || !GamePlaysOurSeq(p)) continue;
                    for (int i = 0; i < 16; i++)
                        if (W8(PlayersOffset + p * PlayerSize + 8 + i) == t) mask |= (1 << c);
                }
            }
        }
    }

    NDS.SPU.SetMuteMask(mask);
}


// --- sequencer ----------------------------------------------------------------------

u16 MusicMirror::CalcRandom()
{
    RandomState = RandomState * 1664525 + 1013904223;
    return (u16)(RandomState >> 16);
}

void MusicMirror::InitPlayer(Player& player)
{
    player.Paused = false;
    player.Tempo = 120;
    player.TempoRatio = 256;
    player.TempoCounter = 240;
    player.Volume = 127;
    player.ExtFader = 0;
    player.Prio = 64;
    memset(player.Tracks, 0xFF, sizeof(player.Tracks));
    for (auto& v : player.Vars) v = -1;
}

void MusicMirror::InitTrack(Track& track)
{
    bool active = track.Active;
    track = Track();
    track.Active = active;
}

int MusicMirror::AllocTrack()
{
    for (int i = 0; i < 32; i++)
    {
        if (!Tracks[i].Active)
        {
            Tracks[i].Active = true;
            return i;
        }
    }
    return -1;
}

MusicMirror::Track* MusicMirror::GetPlayerTrack(int p, int trackNo)
{
    if (trackNo > 15) return nullptr;
    u8 t = Players[p].Tracks[trackNo];
    if (t >= 32) return nullptr;
    return &Tracks[t];
}

void MusicMirror::PrepareSeq(int p, std::shared_ptr<const Seq> seq, u32 offset, std::shared_ptr<const Bank> bank)
{
    Player& player = Players[p];
    if (player.Active) FinishPlayer(p);

    InitPlayer(player);
    player.SeqData = seq;
    player.BankData = bank;

    int t = AllocTrack();
    if (t < 0) return;
    InitTrack(Tracks[t]);
    Tracks[t].Cur = offset;
    player.Tracks[0] = t;

    s32 pos = offset;
    if (SeqRead8(p, pos) == 0xFE)
    {
        u16 mask = SeqRead8(p, pos);
        mask |= SeqRead8(p, pos) << 8;
        Tracks[t].Cur = pos;
        mask >>= 1;
        for (int n = 1; mask; n++, mask >>= 1)
        {
            if (!(mask & 1)) continue;
            int nt = AllocTrack();
            if (nt < 0) break;
            InitTrack(Tracks[nt]);
            player.Tracks[n] = nt;
        }
    }

    player.Active = true;
    player.Prepared = false;
}

void MusicMirror::FinishPlayer(int p)
{
    for (int i = 0; i < 16; i++)
        ClosePlayerTrack(p, i);
    Players[p].Active = false;
}

void MusicMirror::ClosePlayerTrack(int p, int trackNo)
{
    u8 t = Players[p].Tracks[trackNo];
    if (t >= 32) return;
    ReleaseTrackChannelAll(t, p, -1);
    FreeTrackChannelAll(t);
    Tracks[t].Active = false;
    Players[p].Tracks[trackNo] = 0xFF;
}

void MusicMirror::ReleaseTrackChannelAll(int t, int p, int release)
{
    UpdateTrackChannel(t, p, false);
    for (int c = Tracks[t].ChannelList; c >= 0; c = Channels[c].NextLink)
    {
        ExChannel& ch = Channels[c];
        if (!ch.Active) continue;
        if (release >= 0) SetRelease(ch, release);
        ch.Prio = 1;
        ch.EnvStatus = ENV_RELEASE;
    }
}

void MusicMirror::FreeTrackChannelAll(int t)
{
    for (int c = Tracks[t].ChannelList; c >= 0; )
    {
        int next = Channels[c].NextLink;
        FreeExChannel(c);
        c = next;
    }
    Tracks[t].ChannelList = -1;
}

void MusicMirror::UpdateTrackChannel(int t, int p, bool doRelease)
{
    Track& track = Tracks[t];
    Player& player = Players[p];

    s32 decay = DecibelSquare(track.Volume) + DecibelSquare(track.Volume2) + DecibelSquare(player.Volume);
    s32 decay2 = track.ExtFader + player.ExtFader;
    s32 pitch = ((s32)track.PitchBend * (track.BendRange << 6)) >> 7;
    pitch += track.ExtPitch;
    s32 pan = track.Pan;
    if (track.PanRange != 127) pan = (pan * track.PanRange + 64) >> 7;
    pan += track.ExtPan;

    decay = std::max(decay, -32768);
    decay2 = std::max(decay2, -32768);
    pan = std::clamp(pan, -128, 127);

    for (int c = track.ChannelList; c >= 0; c = Channels[c].NextLink)
    {
        ExChannel& ch = Channels[c];
        ch.UserDecay2 = decay2;
        if (ch.EnvStatus == ENV_RELEASE) continue;
        ch.UserDecay = decay;
        ch.UserPitch = pitch;
        ch.UserPan = pan;
        ch.PanRange = track.PanRange;
        ch.Lfo = track.Mod;
        if (ch.Length == 0 && doRelease)
        {
            ch.Prio = 1;
            ch.EnvStatus = ENV_RELEASE;
        }
    }
}

void MusicMirror::SetTrackMute(int t, int p, int mute)
{
    switch (mute)
    {
    case 0: Tracks[t].Mute = false; break;
    case 1: Tracks[t].Mute = true; break;
    case 2:
        Tracks[t].Mute = true;
        ReleaseTrackChannelAll(t, p, -1);
        break;
    case 3:
        Tracks[t].Mute = true;
        ReleaseTrackChannelAll(t, p, 127);
        FreeTrackChannelAll(t);
        break;
    }
}

s16* MusicMirror::GetVariable(int p, int varNo)
{
    if (varNo < 16) return &Players[p].Vars[varNo];
    if (varNo < 32) return &GlobalVars[varNo - 16];
    return nullptr;
}

u8 MusicMirror::SeqRead8(int p, s32& pos) const
{
    const Seq* seq = Players[p].SeqData.get();
    s32 at = pos++;
    if (!seq || at < 0 || at >= (s32)seq->Data.size()) return 0xFF; // reads past the end finish the track
    return seq->Data[at];
}

void MusicMirror::SeqMain()
{
    for (int p = 0; p < 16; p++)
    {
        Player& player = Players[p];
        if (!player.Active) continue;
        if (player.Prepared)
        {
            if (!player.Paused)
            {
                int ticks = 0;
                while (player.TempoCounter >= 240)
                {
                    player.TempoCounter -= 240;
                    ticks++;
                }
                for (int i = 0; i < ticks; i++)
                {
                    if (PlayerSeqMain(p, true))
                    {
                        FinishPlayer(p);
                        break;
                    }
                }
                player.TempoCounter += (player.Tempo * player.TempoRatio) >> 8;
            }

            for (int i = 0; i < 16; i++)
                if (player.Tracks[i] != 0xFF)
                    UpdateTrackChannel(player.Tracks[i], p, true);
        }
    }
}

int MusicMirror::PlayerSeqMain(int p, bool doNoteOn)
{
    bool active = false;
    for (int i = 0; i < 16; i++)
    {
        u8 t = Players[p].Tracks[i];
        if (t >= 32 || Tracks[t].Cur < 0) continue;
        if (TrackSeqMain(t, p, doNoteOn) == 0)
            active = true;
        else
            ClosePlayerTrack(p, i);
    }
    return active ? 0 : 1;
}

int MusicMirror::TrackSeqMain(int t, int p, bool doNoteOn)
{
    Track& track = Tracks[t];
    Player& player = Players[p];

    for (int c = track.ChannelList; c >= 0; c = Channels[c].NextLink)
    {
        ExChannel& ch = Channels[c];
        if (ch.Length > 0) ch.Length--;
        if (!ch.AutoSweep && ch.SweepCounter < ch.SweepLength) ch.SweepCounter++;
    }

    if (track.NoteFinishWait)
    {
        if (track.ChannelList >= 0) return 0;
        track.NoteFinishWait = false;
    }

    if (track.Wait > 0)
    {
        track.Wait--;
        if (track.Wait > 0) return 0;
    }

    auto read8 = [&]() -> u8 { return SeqRead8(p, track.Cur); };
    auto read16 = [&]() -> u16 { u16 v = read8(); return v | (read8() << 8); };
    auto read24 = [&]() -> u32 { u32 v = read8(); v |= read8() << 8; return v | (read8() << 16); };
    auto readVar = [&]() -> s32
    {
        s32 v = 0;
        for (int i = 0; i < 5; i++)
        {
            u8 b = read8();
            v = (v << 7) | (b & 0x7F);
            if (!(b & 0x80)) break;
        }
        return v;
    };
    enum { ARG_U8, ARG_S16, ARG_VMIDI, ARG_RANDOM, ARG_VARIABLE };
    auto readArg = [&](int type) -> s32
    {
        switch (type)
        {
        case ARG_U8: return read8();
        case ARG_S16: return read16();
        case ARG_VMIDI: return readVar();
        case ARG_VARIABLE:
            {
                s16* var = GetVariable(p, read8());
                return var ? *var : 0;
            }
        case ARG_RANDOM:
            {
                s16 min = read16();
                s16 max = read16();
                s32 r = CalcRandom();
                r *= (max - min) + 1;
                r >>= 16;
                return r + min;
            }
        }
        return 0;
    };

    for (int guard = 0; track.Wait == 0 && !track.NoteFinishWait; guard++)
    {
        // a sequence that loops without ever waiting would hang the audio thread
        if (guard > 10000) return -1;

        int argType = -1;
        bool exec = true;
        u8 cmd = read8();
        if (cmd == 0xA2) { cmd = read8(); exec = track.Cmp; }
        if (cmd == 0xA0) { cmd = read8(); argType = ARG_RANDOM; }
        if (cmd == 0xA1) { cmd = read8(); argType = ARG_VARIABLE; }

        if (!(cmd & 0x80))
        {
            u8 velocity = read8();
            s32 length = readArg(argType >= 0 ? argType : ARG_VMIDI);
            int key = cmd + track.Transpose;
            if (!exec) continue;
            key = std::clamp(key, 0, 127);
            if (!track.Mute && doNoteOn)
                NoteOn(t, p, key, velocity, length > 0 ? length : -1);
            track.PortaKey = key;
            if (track.NoteWait)
            {
                track.Wait = length;
                if (length == 0) track.NoteFinishWait = true;
            }
            continue;
        }

        switch (cmd & 0xF0)
        {
        case 0x80:
            {
                s32 arg = readArg(argType >= 0 ? argType : ARG_VMIDI);
                if (!exec) break;
                if (cmd == 0x80) track.Wait = arg;
                else if (cmd == 0x81 && arg < 0x10000) track.PrgNo = arg;
            }
            break;

        case 0x90:
            if (cmd == 0x93)
            {
                u8 trackNo = read8();
                u32 offset = read24();
                if (!exec) break;
                Track* nt = GetPlayerTrack(p, trackNo);
                if (!nt || nt == &track) break;
                int ntIdx = (int)(nt - Tracks.data());
                ReleaseTrackChannelAll(ntIdx, p, -1);
                FreeTrackChannelAll(ntIdx);
                nt->Cur = offset;
            }
            else if (cmd == 0x94)
            {
                u32 offset = read24();
                if (exec) track.Cur = offset;
            }
            else if (cmd == 0x95)
            {
                u32 offset = read24();
                if (!exec || track.CallDepth >= 3) break;
                track.CallStack[track.CallDepth++] = track.Cur;
                track.Cur = offset;
            }
            break;

        case 0xC0:
        case 0xD0:
            {
                u8 arg = (u8)readArg(argType >= 0 ? argType : ARG_U8);
                if (!exec) break;
                switch (cmd)
                {
                case 0xC1: track.Volume = arg; break;
                case 0xD5: track.Volume2 = arg; break;
                case 0xC2: player.Volume = arg; break;
                case 0xC5: track.BendRange = arg; break;
                case 0xC6: track.Prio = arg; break;
                case 0xC7: track.NoteWait = arg != 0; break;
                case 0xCF: track.PortaTime = arg; break;
                case 0xCA: track.Mod.Depth = arg; break;
                case 0xCB: track.Mod.Speed = arg; break;
                case 0xCC: track.Mod.Target = arg; break;
                case 0xCD: track.Mod.Range = arg; break;
                case 0xD0: track.Attack = arg; break;
                case 0xD1: track.Decay = arg; break;
                case 0xD2: track.Sustain = arg; break;
                case 0xD3: track.Release = arg; break;
                case 0xD4:
                    if (track.CallDepth >= 3) break;
                    track.CallStack[track.CallDepth] = track.Cur;
                    track.LoopCount[track.CallDepth] = arg;
                    track.CallDepth++;
                    break;
                case 0xC8:
                    track.Tie = arg != 0;
                    ReleaseTrackChannelAll(t, p, -1);
                    FreeTrackChannelAll(t);
                    break;
                case 0xD7: SetTrackMute(t, p, arg); break;
                case 0xC9:
                    track.PortaKey = arg + track.Transpose;
                    track.Porta = true;
                    break;
                case 0xCE: track.Porta = arg != 0; break;
                case 0xC3: track.Transpose = (s8)arg; break;
                case 0xC4: track.PitchBend = (s8)arg; break;
                case 0xC0: track.Pan = (s8)(arg - 64); break;
                }
            }
            break;

        case 0xE0:
            {
                s16 arg = (s16)readArg(argType >= 0 ? argType : ARG_S16);
                if (!exec) break;
                switch (cmd)
                {
                case 0xE1: player.Tempo = arg; break;
                case 0xE0: track.Mod.Delay = arg; break;
                case 0xE3: track.SweepPitch = arg; break;
                }
            }
            break;

        case 0xB0:
            {
                u8 varNo = read8();
                s16 arg = (s16)readArg(argType >= 0 ? argType : ARG_S16);
                s16* var = GetVariable(p, varNo);
                if (!exec || !var) break;
                switch (cmd)
                {
                case 0xB0: *var = arg; break;
                case 0xB1: *var += arg; break;
                case 0xB2: *var -= arg; break;
                case 0xB3: *var *= arg; break;
                case 0xB4: if (arg != 0) *var /= arg; break;
                case 0xB5:
                    if (arg >= 0) *var = (s16)(*var << arg);
                    else *var >>= -arg;
                    break;
                case 0xB6:
                    {
                        bool neg = arg < 0;
                        s32 a = neg ? -arg : arg;
                        s32 r = CalcRandom();
                        r = (r * (a + 1)) >> 16;
                        *var = (s16)(neg ? -r : r);
                    }
                    break;
                case 0xB8: track.Cmp = *var == arg; break;
                case 0xB9: track.Cmp = *var >= arg; break;
                case 0xBA: track.Cmp = *var > arg; break;
                case 0xBB: track.Cmp = *var <= arg; break;
                case 0xBC: track.Cmp = *var < arg; break;
                case 0xBD: track.Cmp = *var != arg; break;
                }
            }
            break;

        case 0xF0:
            if (!exec) break;
            switch (cmd)
            {
            case 0xFD:
                if (track.CallDepth == 0) break;
                track.CallDepth--;
                track.Cur = track.CallStack[track.CallDepth];
                break;
            case 0xFC:
                {
                    if (track.CallDepth == 0) break;
                    u8 count = track.LoopCount[track.CallDepth - 1];
                    if (count > 0)
                    {
                        count--;
                        if (count == 0)
                        {
                            track.CallDepth--;
                            break;
                        }
                    }
                    track.LoopCount[track.CallDepth - 1] = count;
                    track.Cur = track.CallStack[track.CallDepth - 1];
                }
                break;
            case 0xFF:
                return -1;
            }
            break;
        }
    }

    return 0;
}

void MusicMirror::NoteOn(int t, int p, int key, int velocity, s32 length)
{
    Track& track = Tracks[t];
    Player& player = Players[p];
    int c = -1;

    if (track.Tie && track.ChannelList >= 0)
    {
        c = track.ChannelList;
        Channels[c].Key = key;
        Channels[c].Velocity = velocity;
    }

    if (c < 0)
    {
        if (!player.BankData) return;
        const Bank& bank = *player.BankData;

        // read the instrument for this program and key
        const std::vector<u8>& d = bank.Data;
        if (d.size() < 0x3C || track.PrgNo >= Get32(&d[0x38]) || 0x3C + track.PrgNo * 4 + 4 > d.size()) return;
        u32 entry = Get32(&d[0x3C + track.PrgNo * 4]);
        u8 inst[12];
        inst[0] = entry & 0xFF;
        u32 off = entry >> 8;
        switch (inst[0])
        {
        case INST_PCM: case INST_PSG: case INST_NOISE: case INST_DIRECTPCM: case INST_NULL:
            if (off + 10 > d.size()) return;
            memcpy(&inst[2], &d[off], 10);
            break;
        case INST_DRUMSET:
            {
                if (off + 2 > d.size()) return;
                if (key < d[off] || key > d[off + 1]) return;
                u32 e = off + 2 + (key - d[off]) * 12;
                if (e + 12 > d.size()) return;
                memcpy(inst, &d[e], 12);
            }
            break;
        case INST_KEYSPLIT:
            {
                if (off + 8 > d.size()) return;
                int idx = 0;
                while (key > d[off + idx])
                {
                    if (++idx >= 8) return;
                }
                u32 e = off + 8 + idx * 12;
                if (e + 12 > d.size()) return;
                memcpy(inst, &d[e], 12);
            }
            break;
        default:
            return;
        }

        u32 allocMask;
        switch (inst[0])
        {
        case INST_PCM: case INST_DIRECTPCM: allocMask = 0xFFFF; break;
        case INST_PSG: allocMask = 0x3F00; break;
        case INST_NOISE: allocMask = 0xC000; break;
        default: return;
        }
        allocMask &= track.ChannelMask;

        c = AllocExChannel(allocMask, player.Prio + track.Prio, track.ChannelMaskFlag, t);
        if (c < 0) return;
        if (!BankNoteOn(c, key, velocity, track.Tie ? -1 : length, bank, inst))
        {
            Channels[c].Prio = 0;
            FreeExChannel(c);
            return;
        }
        Channels[c].NextLink = track.ChannelList;
        track.ChannelList = c;
    }

    ExChannel& ch = Channels[c];
    if (track.Attack != 0xFF) SetAttack(ch, track.Attack);
    if (track.Decay != 0xFF) SetDecay(ch, track.Decay);
    if (track.Sustain != 0xFF) ch.Sustain = track.Sustain;
    if (track.Release != 0xFF) SetRelease(ch, track.Release);

    ch.SweepPitch = track.SweepPitch;
    if (track.Porta) ch.SweepPitch += (s16)((track.PortaKey - key) << 6);
    if (track.PortaTime == 0)
    {
        ch.SweepLength = length;
        ch.AutoSweep = false;
    }
    else
    {
        int len = track.PortaTime * track.PortaTime;
        len *= ch.SweepPitch >= 0 ? ch.SweepPitch : -ch.SweepPitch;
        len >>= 11;
        ch.SweepLength = len;
    }
    ch.SweepCounter = 0;
}


// --- channels ------------------------------------------------------------------------

void MusicMirror::SetAttack(ExChannel& ch, int attack)
{
    static const u8 table[19] = {0, 1, 5, 14, 26, 38, 51, 63, 73, 84, 92, 100, 109, 116, 123, 127, 132, 137, 143};
    attack = std::clamp(attack, 0, 127);
    ch.Attack = attack < 109 ? (u8)(255 - attack) : table[127 - attack];
}

void MusicMirror::SetDecay(ExChannel& ch, int decay)
{
    ch.Decay = CalcRelease(std::clamp(decay, 0, 127));
}

void MusicMirror::SetRelease(ExChannel& ch, int release)
{
    ch.Release = CalcRelease(std::clamp(release, 0, 127));
}

int MusicMirror::AllocExChannel(u32 chMask, int prio, bool strong, int owner)
{
    chMask &= ~LockedChannels;
    if (!strong) chMask &= ~WeakLockedChannels;

    int best = -1;
    for (int i = 0; i < 16; i++)
    {
        int c = ChannelOrder[i];
        if (!(chMask & (1 << c))) continue;
        if (best < 0) { best = c; continue; }
        if (Channels[c].Prio > Channels[best].Prio) continue;
        if (Channels[c].Prio == Channels[best].Prio && CompareVolume(Channels[best].Volume, Channels[c].Volume) >= 0)
            continue;
        best = c;
    }

    if (best < 0 || prio < Channels[best].Prio) return -1;

    if (Channels[best].Owner >= 0) ChannelFinished(best, false);

    ExChannel& ch = Channels[best];
    ch = ExChannel();
    ch.SyncFlag = SYNC_STOP;
    ch.Owner = owner;
    ch.Prio = prio;
    ch.Volume = 127;
    SetAttack(ch, 127);
    SetDecay(ch, 127);
    ch.Sustain = 127;
    SetRelease(ch, 127);
    return best;
}

void MusicMirror::FreeExChannel(int c)
{
    Channels[c].Owner = -1;
}

void MusicMirror::ChannelFinished(int c, bool finish)
{
    ExChannel& ch = Channels[c];
    int t = ch.Owner;
    if (finish)
    {
        ch.Prio = 0;
        FreeExChannel(c);
    }
    if (t < 0) return;

    // unlink from the track
    Track& track = Tracks[t];
    if (track.ChannelList == c)
    {
        track.ChannelList = ch.NextLink;
        return;
    }
    for (int x = track.ChannelList; x >= 0; x = Channels[x].NextLink)
    {
        if (Channels[x].NextLink == c)
        {
            Channels[x].NextLink = ch.NextLink;
            return;
        }
    }
}

bool MusicMirror::BankNoteOn(int c, int key, int velocity, s32 length, const Bank& bank, const u8* inst)
{
    ExChannel& ch = Channels[c];
    const u8* param = inst + 2;
    u16 w0 = Get16(param), w1 = Get16(param + 2);
    int release = param[8];
    if (release == 255)
    {
        length = -1;
        release = 0;
    }

    switch (inst[0])
    {
    case INST_PCM:
    case INST_DIRECTPCM:
        {
            std::shared_ptr<const Wave> wave;
            if (inst[0] == INST_PCM)
            {
                auto it = bank.ByArc.find((w1 << 16) | w0);
                if (it != bank.ByArc.end()) wave = it->second;
            }
            else
            {
                auto it = bank.ByAddr.find((w1 << 16) | w0);
                if (it != bank.ByAddr.end()) wave = it->second;
            }
            if (!wave) return false;
            ch.Type = 0;
            ch.WaveData = wave;
            ch.WaveTimer = wave->Timer;
        }
        break;

    case INST_PSG:
        if (c < 8 || c > 13) return false;
        ch.Type = 1;
        ch.Duty = w0 & 7;
        ch.WaveTimer = PsgTimerC4;
        break;

    case INST_NOISE:
        if (c < 14) return false;
        ch.Type = 2;
        ch.WaveTimer = PsgTimerC4;
        break;

    default:
        return false;
    }

    ch.EnvDecay = VolumeDBMin << 7;
    ch.EnvStatus = ENV_ATTACK;
    ch.Length = length;
    ch.LfoCounter = 0;
    ch.LfoDelayCounter = 0;
    ch.StartFlag = true;
    ch.Active = true;

    ch.Key = key;
    ch.OriginalKey = param[4];
    ch.Velocity = velocity;
    SetAttack(ch, param[5]);
    SetDecay(ch, param[6]);
    ch.Sustain = param[7];
    SetRelease(ch, release);
    ch.InitPan = (s8)(param[9] - 64);
    return true;
}

s32 MusicMirror::UpdateEnvelope(ExChannel& ch)
{
    switch (ch.EnvStatus)
    {
    case ENV_ATTACK:
        ch.EnvDecay = -((-ch.EnvDecay * ch.Attack) >> 8);
        if (ch.EnvDecay == 0) ch.EnvStatus = ENV_DECAY;
        break;
    case ENV_DECAY:
        {
            s32 sustain = DecibelSquare(ch.Sustain) << 7;
            ch.EnvDecay -= ch.Decay;
            if (ch.EnvDecay > sustain) break;
            ch.EnvDecay = sustain;
            ch.EnvStatus = ENV_SUSTAIN;
        }
        break;
    case ENV_RELEASE:
        ch.EnvDecay -= ch.Release;
        break;
    }
    return ch.EnvDecay >> 7;
}

s32 MusicMirror::SweepMain(ExChannel& ch)
{
    if (ch.SweepPitch == 0 || ch.SweepCounter >= ch.SweepLength) return 0;
    s64 sweep = (s64)ch.SweepPitch * (ch.SweepLength - ch.SweepCounter) / ch.SweepLength;
    if (ch.AutoSweep) ch.SweepCounter++;
    return (s32)sweep;
}

s32 MusicMirror::LfoMain(ExChannel& ch)
{
    s64 value = 0;
    if (ch.Lfo.Depth != 0 && ch.LfoDelayCounter >= ch.Lfo.Delay)
        value = (s64)SinIdx(ch.LfoCounter >> 8) * ch.Lfo.Depth * ch.Lfo.Range;

    if (value != 0)
    {
        switch (ch.Lfo.Target)
        {
        case LFO_VOLUME: value *= 60; break;
        case LFO_PITCH: value <<= 6; break;
        case LFO_PAN: value *= 64; break;
        }
        value >>= 14;
    }

    // advance the LFO
    if (ch.LfoDelayCounter < ch.Lfo.Delay)
        ch.LfoDelayCounter++;
    else
    {
        u32 offset = (ch.LfoCounter + (ch.Lfo.Speed << 6)) >> 8;
        while (offset >= 128) offset -= 128;
        ch.LfoCounter += ch.Lfo.Speed << 6;
        ch.LfoCounter &= 0xFF;
        ch.LfoCounter |= offset << 8;
    }

    return (s32)value;
}

void MusicMirror::ExChannelMain()
{
    for (int c = 0; c < 16; c++)
    {
        ExChannel& ch = Channels[c];
        if (!ch.Active) continue;

        if (ch.StartFlag)
        {
            ch.SyncFlag |= SYNC_START;
            ch.StartFlag = false;
        }
        else if (!Hw[c].Enabled)
        {
            if (ch.Owner >= 0) ChannelFinished(c, true);
            else ch.Prio = 0;
            ch.Volume = 0;
            ch.Active = false;
            continue;
        }

        s32 decay = DecibelSquare(ch.Velocity);
        s32 pitch = (ch.Key - ch.OriginalKey) << 6;
        s32 pan = 0;
        decay += UpdateEnvelope(ch);
        pitch += SweepMain(ch);
        decay += ch.UserDecay;
        decay += ch.UserDecay2;
        pitch += ch.UserPitch;

        s32 lfo = LfoMain(ch);
        switch (ch.Lfo.Target)
        {
        case LFO_VOLUME: if (decay > -32768) decay += lfo; break;
        case LFO_PITCH: pitch += lfo; break;
        case LFO_PAN: pan += lfo; break;
        }

        pan += ch.InitPan;
        if (ch.PanRange != 127) pan = (pan * ch.PanRange + 64) >> 7;
        pan += ch.UserPan;

        if (ch.EnvStatus == ENV_RELEASE && decay <= VolumeDBMin)
        {
            ch.SyncFlag = SYNC_STOP;
            if (ch.Owner >= 0) ChannelFinished(c, true);
            else ch.Prio = 0;
            ch.Volume = 0;
            ch.Active = false;
            continue;
        }

        u16 volume = CalcChannelVolume(decay);
        u16 timer = CalcTimer(ch.WaveTimer, pitch);
        if (ch.Type == 1) timer &= 0xFFFC;
        pan = std::clamp(pan + 64, 0, 127);

        if (volume != ch.Volume) { ch.Volume = volume; ch.SyncFlag |= SYNC_VOLUME; }
        if (timer != ch.Timer) { ch.Timer = timer; ch.SyncFlag |= SYNC_TIMER; }
        if (pan != ch.Pan) { ch.Pan = pan; ch.SyncFlag |= SYNC_PAN; }
    }
}

void MusicMirror::UpdateHw()
{
    for (int c = 0; c < 16; c++)
    {
        ExChannel& ch = Channels[c];
        HwChannel& hw = Hw[c];
        if (!ch.SyncFlag) continue;

        if (ch.SyncFlag & SYNC_STOP) hw.Enabled = false;

        if (ch.SyncFlag & SYNC_START)
        {
            hw = HwChannel();
            hw.Type = ch.Type;
            hw.WaveData = ch.WaveData;
            hw.Duty = ch.Duty;
            hw.Enabled = ch.Type != 0 || (ch.WaveData && ch.WaveData->End > 0);
        }
        hw.Timer = std::max<u16>(ch.Timer, 0x10);
        hw.Vol = ch.Volume & 0xFF;
        hw.Shift = (ch.Volume >> 8) & 3;
        hw.Pan = ch.Pan;
        ch.SyncFlag = 0;
    }
}

void MusicMirror::DriverTick()
{
    UpdateHw();
    SeqMain();
    ExChannelMain();
    CalcRandom();

    // songs that reached their end are done; their notes keep releasing
    for (int p = 0; p < 16; p++)
        if ((ActivePlayers & (1 << p)) && !Players[p].Active)
            ActivePlayers &= ~(1 << p);
}


// --- output ----------------------------------------------------------------------------

void MusicMirror::RenderSample(s32& left, s32& right, int freq)
{
    static const u8 volShift[4] = {4, 3, 2, 0};
    s64 l = 0, r = 0;

    for (int c = 0; c < 16; c++)
    {
        HwChannel& hw = Hw[c];
        if (!hw.Enabled) continue;

        double step = (double)TimerClock / hw.Timer / freq;
        s32 val = 0;

        if (hw.Type == 0)
        {
            const Wave& w = *hw.WaveData;
            u32 i = (u32)hw.Pos;
            if (i >= w.End)
            {
                hw.Enabled = false;
                continue;
            }
            double frac = hw.Pos - i;
            u32 next = i + 1;
            if (next >= w.End) next = w.Loop ? w.LoopStart : i;
            val = (s32)(w.Pcm[i] + (w.Pcm[next] - w.Pcm[i]) * frac);

            hw.Pos += step;
            while (hw.Pos >= w.End)
            {
                if (!w.Loop || w.End <= w.LoopStart)
                {
                    hw.Enabled = false;
                    break;
                }
                hw.Pos -= (w.End - w.LoopStart);
            }
        }
        else if (hw.Type == 1)
        {
            val = PSGTable[hw.Duty][hw.Steps & 7];
            hw.Pos += step;
            while (hw.Pos >= 1.0) { hw.Pos -= 1.0; hw.Steps++; }
        }
        else
        {
            val = hw.NoiseOut;
            hw.Pos += step;
            while (hw.Pos >= 1.0)
            {
                hw.Pos -= 1.0;
                if (hw.Lfsr & 1) { hw.Lfsr = (hw.Lfsr >> 1) ^ 0x6000; hw.NoiseOut = -0x7FFF; }
                else { hw.Lfsr >>= 1; hw.NoiseOut = 0x7FFF; }
            }
        }

        s32 vol = hw.Vol == 127 ? 128 : hw.Vol;
        s32 pan = hw.Pan == 127 ? 128 : hw.Pan;
        s64 chval = ((s64)val << volShift[hw.Shift]) * vol;
        l += (chval * (128 - pan)) >> 10;
        r += (chval * pan) >> 10;
    }

    l = ((l * MasterVolume) >> 7) >> 8;
    r = ((r * MasterVolume) >> 7) >> 8;
    left = (s32)l;
    right = (s32)r;
}

void MusicMirror::Render(s16* buffer, int frames, int freq, int volume)
{
    if (freq <= 0) return;
    std::lock_guard<std::mutex> guard(Lock);
    if (!Enabled) return;
    if (!ActivePlayers)
    {
        bool sounding = false;
        for (int c = 0; c < 16; c++)
            if (Channels[c].Active || Hw[c].Enabled) sounding = true;
        if (!sounding) return;
    }

    const double samplesPerTick = TickSeconds * freq;
    for (int i = 0; i < frames; i++)
    {
        TickAccum += 1.0;
        if (TickAccum >= samplesPerTick)
        {
            TickAccum -= samplesPerTick;
            DriverTick();
        }

        s32 l, r;
        RenderSample(l, r, freq);
        l = (l * volume) >> 8;
        r = (r * volume) >> 8;
        buffer[i * 2] = (s16)std::clamp(buffer[i * 2] + l, -0x8000, 0x7FFF);
        buffer[i * 2 + 1] = (s16)std::clamp(buffer[i * 2 + 1] + r, -0x8000, 0x7FFF);
    }
}

}
