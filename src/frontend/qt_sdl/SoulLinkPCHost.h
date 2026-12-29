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

#ifndef SOULLINKPCHOST_H
#define SOULLINKPCHOST_H

#include <deque>
#include <functional>
#include <string>

#include "types.h"
#include "SoulLinkPC.h"

class EmuInstance;

// Connects the soul link rule for the PC (see SoulLinkPC.h) to the emulator:
// its files beside the save, messages on screen, and the link to the friend.
// Everything here belongs on the emulation thread.
class SoulLinkPCHost : private SoulLinkPC::Host
{
public:
    // Call once per frame, between frames. send passes a packet to the other
    // players, whose emulators give it to Receive.
    void Frame(EmuInstance& instance, bool partnerInGame, std::function<void(const melonDS::u8*, melonDS::u32)> send);
    void Receive(int role, const melonDS::u8* data, melonDS::u32 len);

private:
    uint64_t NowMs() override;
    void Send(const uint8_t* data, uint32_t len) override;
    bool BackupSave() override;
    ReadResult ReadRecord(std::string& text) override;
    bool WriteRecord(const std::string& text) override;
    void Message(const std::string& text) override;
    void Log(const std::string& text) override;

    void ShowMessages(EmuInstance& instance);

    SoulLinkPC Rule;

    // Only valid during a call from the emulator
    std::string SavePath;
    const melonDS::u8* SaveData = nullptr;
    melonDS::u32 SaveLength = 0;
    std::function<void(const melonDS::u8*, melonDS::u32)> SendFunc;

    std::deque<std::string> Messages;
    int TimesShown = 0;
    uint64_t NextShow = 0;
};

#endif // SOULLINKPCHOST_H
