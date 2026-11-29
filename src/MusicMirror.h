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

#ifndef MUSICMIRROR_H
#define MUSICMIRROR_H

// Plays a game's sequenced music at normal speed while the emulator fast-forwards.
//
// Most DS games play music through Nintendo's NitroSystem sound driver, which runs
// on the ARM7 and is driven by command lists the ARM9 sends over the IPC FIFO
// (start/stop/pause a sequence, change volume, tempo, ...). The music itself is
// sequence data (SSEQ) played with an instrument bank (SBNK) and its wave archives
// (SWAR), all loaded into main RAM.
//
// MusicMirror watches those commands. While fast-forward is on, it runs its own
// copy of the driver's sequencer for the players that carry music, in real time,
// on the audio thread, and the emulated SPU mutes the channels those players use.
// When fast-forward starts in the middle of a song, the copy is seeded from the
// emulated driver's own state, so the song carries on from where it was.
//
// Which sequences count as music comes from the game's sound archive (SDAT):
// sequences assigned to sound-effect or voice players are left alone.

#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "types.h"

namespace melonDS
{
class NDS;

class MusicMirror
{
public:
    explicit MusicMirror(melonDS::NDS& nds);
    ~MusicMirror();

    // console reset or new cart: forget everything
    void Reset();
    // a savestate was loaded: stop what is playing, keep what we learned about the game
    void OnSavestateLoaded();

    // frontend: turn the feature on or off
    void SetEnabled(bool enable);
    bool IsEnabled() const { return Enabled; }

    // emu thread, once per frame: whether the emulator is fast-forwarding
    void SetFastForward(bool ff);

    // emu thread: the ARM9 wrote a word to the IPC send FIFO
    void OnIPCSend9(u32 val);

    // emu thread, end of each frame: refresh the SPU mute mask
    void OnFrameEnd();

    // audio thread: mix the mirrored music into an interleaved stereo buffer
    void Render(s16* buffer, int frames, int freq, int volume);

    // true while some music player is being played by the mirror
    bool IsActive() const { return ActivePlayers != 0; }

    struct Wave;
    struct Bank;
    struct Seq;

private:
    struct LfoParam
    {
        u8 Target = 0, Speed = 16, Depth = 0, Range = 1;
        u16 Delay = 0;
    };

    struct ExChannel
    {
        bool Active = false;
        bool StartFlag = false;
        bool AutoSweep = true;
        u8 SyncFlag = 0;
        u8 Type = 0; // 0=PCM 1=PSG 2=noise
        u8 EnvStatus = 0;
        u8 PanRange = 127;
        u8 OriginalKey = 60;
        s16 UserDecay2 = 0;
        u8 Key = 60;
        u8 Velocity = 127;
        s8 InitPan = 0;
        s8 UserPan = 0;
        s16 UserDecay = 0;
        s16 UserPitch = 0;
        s32 EnvDecay = 0;
        s32 SweepCounter = 0;
        s32 SweepLength = 0;
        u8 Attack = 0;
        u8 Sustain = 0;
        u16 Decay = 0;
        u16 Release = 0;
        u8 Prio = 0;
        u8 Pan = 64;
        u16 Volume = 0;
        u16 Timer = 0;
        LfoParam Lfo;
        u16 LfoDelayCounter = 0;
        u16 LfoCounter = 0;
        s16 SweepPitch = 0;
        s32 Length = 0;
        u16 WaveTimer = 0;
        u8 Duty = 0;
        std::shared_ptr<const Wave> WaveData;
        int Owner = -1;     // track index, or -1 (no callback)
        int NextLink = -1;  // next channel of the same track
    };

    struct HwChannel
    {
        bool Enabled = false;
        u8 Type = 0;
        std::shared_ptr<const Wave> WaveData;
        double Pos = 0;     // sample position (PCM) or step counter (PSG/noise)
        u32 Steps = 0;
        u16 Timer = 0x10;
        u8 Vol = 0;
        u8 Shift = 0;
        u8 Pan = 64;
        u8 Duty = 0;
        u16 Lfsr = 0x7FFF;
        s16 NoiseOut = 0;
    };

    struct Track
    {
        bool Active = false;
        bool NoteWait = true;
        bool Mute = false;
        bool Tie = false;
        bool NoteFinishWait = false;
        bool Porta = false;
        bool Cmp = true;
        bool ChannelMaskFlag = false;
        u8 PanRange = 127;
        u16 PrgNo = 0;
        u8 Volume = 127;
        u8 Volume2 = 127;
        s8 PitchBend = 0;
        u8 BendRange = 2;
        s8 Pan = 0;
        s8 ExtPan = 0;
        s16 ExtFader = 0;
        s16 ExtPitch = 0;
        u8 Attack = 0xFF;
        u8 Decay = 0xFF;
        u8 Sustain = 0xFF;
        u8 Release = 0xFF;
        u8 Prio = 64;
        s8 Transpose = 0;
        u8 PortaKey = 60;
        u8 PortaTime = 0;
        s16 SweepPitch = 0;
        LfoParam Mod;
        u16 ChannelMask = 0xFFFF;
        s32 Wait = 0;
        s32 Cur = -1; // offset from the sequence base, -1 when the track has no data
        s32 CallStack[3] = {};
        u8 LoopCount[3] = {};
        u8 CallDepth = 0;
        int ChannelList = -1;
    };

    struct Player
    {
        bool Active = false;
        bool Prepared = false;
        bool Paused = false;
        u8 Prio = 64;
        u8 Volume = 127;
        s16 ExtFader = 0;
        u8 Tracks[16];
        u16 Tempo = 120;
        u16 TempoRatio = 256;
        u16 TempoCounter = 240;
        std::shared_ptr<const Bank> BankData;
        std::shared_ptr<const Seq> SeqData;
        s16 Vars[16];
    };

    struct SeqClass
    {
        bool Music;
        std::string Name;
    };

    melonDS::NDS& NDS;
    std::mutex Lock;

    bool Enabled = true;
    bool FastForward = false;
    u16 ActivePlayers = 0;      // players the mirror is playing (bit per SND player)
    u16 GameAllocMask[16] {};   // last channel mask the game gave each player
    u16 GameStarted = 0;        // players the game started and hasn't stopped (best guess)

    std::array<Player, 16> Players;
    std::array<Track, 32> Tracks;
    std::array<ExChannel, 16> Channels;
    std::array<HwChannel, 16> Hw;
    s16 GlobalVars[16];
    u32 LockedChannels = 0;
    u32 WeakLockedChannels = 0;
    u8 MasterVolume = 127;
    u32 RandomState = 0x12345678;
    double TickAccum = 0;

    // SDAT index, built from the ROM the first time we need it
    bool SDATScanned = false;
    std::unordered_map<u32, SeqClass> SeqFiles; // CRC32 of an SSEQ file -> class

    // the emulated driver's work area, found by a signature scan
    u8* WorkMem = nullptr;
    u32 WorkMemSize = 0;
    u32 WorkOffset = 0;
    u32 WorkAddr = 0;
    u32 SharedWorkAddr = 0;
    u32 DriverSearchWait = 0;   // frames until we look for the work area again

    // main RAM access
    u8 Read8(u32 addr) const;
    u16 Read16(u32 addr) const;
    u32 Read32(u32 addr) const;
    bool InMainRAM(u32 addr, u32 len = 1) const;

    // classification and snapshots (emu thread)
    void ScanSDAT();
    bool ClassifySeq(u32 base, std::string* name = nullptr);
    std::shared_ptr<const Seq> SnapshotSeq(u32 base);
    std::shared_ptr<const Bank> SnapshotBank(u32 addr);
    std::shared_ptr<const Wave> SnapshotWave(u32 addr);

    // the emulated driver's work area
    bool FindDriverWork();
    bool CheckDriverWork() const;
    u8 W8(u32 off) const;
    u16 W16(u32 off) const;
    u32 W32(u32 off) const;
    int WorkTrackIndex(u32 addr) const;
    int WorkChannelIndex(u32 addr) const;
    void SyncFromGame();
    bool SyncPlayer(int playerNo);

    // command handling (emu thread, under Lock)
    void ProcessCommand(u32 id, const u32* arg);
    void StopPlayer(int playerNo);
    void UpdateMuteMask();
    bool GamePlaysOurSeq(int playerNo) const;
    void ClearAll();

    // the sequencer, a reimplementation of the NitroSDK ARM7 driver (under Lock)
    void DriverTick();
    void UpdateHw();
    void SeqMain();
    void ExChannelMain();

    void PrepareSeq(int playerNo, std::shared_ptr<const Seq> seq, u32 offset, std::shared_ptr<const Bank> bank);
    void FinishPlayer(int playerNo);
    void InitPlayer(Player& player);
    void InitTrack(Track& track);
    int AllocTrack();
    Track* GetPlayerTrack(int playerNo, int trackNo);
    void ClosePlayerTrack(int playerNo, int trackNo);
    void ReleaseTrackChannelAll(int trackIdx, int playerNo, int release);
    void FreeTrackChannelAll(int trackIdx);
    void UpdateTrackChannel(int trackIdx, int playerNo, bool doRelease);
    void SetTrackMute(int trackIdx, int playerNo, int mute);
    int PlayerSeqMain(int playerNo, bool doNoteOn);
    int TrackSeqMain(int trackIdx, int playerNo, bool doNoteOn);
    void NoteOn(int trackIdx, int playerNo, int key, int velocity, s32 length);
    s16* GetVariable(int playerNo, int varNo);
    u16 CalcRandom();

    u8 SeqRead8(int playerNo, s32& pos) const;

    int AllocExChannel(u32 chMask, int prio, bool strong, int owner);
    void FreeExChannel(int ch);
    void ChannelFinished(int ch, bool finish);
    bool BankNoteOn(int ch, int key, int velocity, s32 length, const Bank& bank, const u8* inst);
    void SetAttack(ExChannel& ch, int attack);
    void SetDecay(ExChannel& ch, int decay);
    void SetRelease(ExChannel& ch, int release);
    s32 UpdateEnvelope(ExChannel& ch);
    s32 SweepMain(ExChannel& ch);
    s32 LfoMain(ExChannel& ch);

    void RenderSample(s32& left, s32& right, int freq);
};

}

#endif // MUSICMIRROR_H
