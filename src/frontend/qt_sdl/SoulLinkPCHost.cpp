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

#include <chrono>

#include "Config.h"
#include "EmuInstance.h"
#include "NDS.h"
#include "Platform.h"
#include "Window.h"

#include "SoulLinkPCHost.h"

using namespace melonDS;

void SoulLinkPCHost::LoadSettings(EmuInstance& instance)
{
    Enabled = instance.getGlobalConfig().GetBool("SoulLink.WarnSplitPairs");
}

void SoulLinkPCHost::SetSession(u32 number)
{
    if (number != Session) Warning.NewLink();
    Session = number;
}

void SoulLinkPCHost::Update(EmuInstance& instance, const NDS* nds, std::function<void(const u8*, u32)> send)
{
    Instance = &instance;
    SendFunc = std::move(send);
    if (!nds)
        Warning.Frame(nullptr, 0, *this);
    else if (nds->NumFrames != LastFrame)
        Warning.Frame(nds->MainRAM, nds->MainRAMMask, *this);
    else
        Warning.Paused(*this);
    if (nds) LastFrame = nds->NumFrames;
    SendFunc = nullptr;
    Instance = nullptr;
}

uint64_t SoulLinkPCHost::NowMs()
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void SoulLinkPCHost::Send(const uint8_t* data, uint32_t len)
{
    SendFunc(data, len);
}

bool SoulLinkPCHost::CanShow()
{
    // When it's off here, the friend still gets what they need for theirs
    if (!Enabled) return false;
    // Not under the menu or the library, which cover the game
    MainWindow* window = Instance->getMainWindow();
    return !window || !window->isOverlayActive();
}

void SoulLinkPCHost::Show(const std::string& text)
{
    Instance->osdAddMessage(0xFFC040, "%s", text.c_str());
}

void SoulLinkPCHost::Log(const std::string& text)
{
    Platform::Log(Platform::LogLevel::Info, "SoulLinkPC: %s\n", text.c_str());
}
