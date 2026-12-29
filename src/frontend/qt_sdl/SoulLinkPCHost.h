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

#include <functional>
#include <string>

#include "types.h"
#include "SoulLinkPC.h"

class EmuInstance;

namespace melonDS { class NDS; }

// Connects the soul link's PC warning (see SoulLinkPC.h) to the emulator:
// messages on screen, and the link to the friend. Everything here belongs on
// the emulation thread.
class SoulLinkPCHost : private SoulLinkPC::Host
{
public:
    // Call once, before the emulation thread runs: settings aren't safe to add
    // while another thread reads them
    void LoadSettings(EmuInstance& instance);
    // Call before Update, with a number that changes whenever the link is set up again
    void SetSession(melonDS::u32 number);
    // Call between frames, and now and then while paused. nds is null if no
    // game is running. send passes a packet to the other players, whose
    // emulators give it to Receive.
    void Update(EmuInstance& instance, const melonDS::NDS* nds, std::function<void(const melonDS::u8*, melonDS::u32)> send);
    void Receive(int role, const melonDS::u8* data, melonDS::u32 len) { Warning.Receive(role, data, len, *this); }

private:
    uint64_t NowMs() override;
    void Send(const uint8_t* data, uint32_t len) override;
    bool CanShow() override;
    void Show(const std::string& text) override;
    void Log(const std::string& text) override;

    SoulLinkPC Warning;
    bool Enabled = true;
    melonDS::u32 Session = 0, LastFrame = 0;

    // Only during Update
    EmuInstance* Instance = nullptr;
    std::function<void(const melonDS::u8*, melonDS::u32)> SendFunc;
};

#endif // SOULLINKPCHOST_H
