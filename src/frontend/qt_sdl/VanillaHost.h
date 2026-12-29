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

#ifndef VANILLAHOST_H
#define VANILLAHOST_H

#include <functional>
#include <map>
#include <mutex>
#include <string>

#include "vanilla/Link.h"
#include "vanilla/Tracker.h"

class EmuInstance;

// Connects the features we add to the original Platinum (vanilla/) to the
// emulator: settings, messages on screen, and the link to the friend. Apart
// from the settings and Tracked, everything here belongs on the emulation thread.
class VanillaHost : private Vanilla::Host
{
public:
    explicit VanillaHost(EmuInstance& instance);

    // ---- settings, from the menu ----
    // On/off is 1 or 0, a choice is its place in the list. They count from the next reset.
    int Setting(const std::string& key);
    void SetSetting(const std::string& key, int value);
    std::string FilePath(const std::string& key) override;      // for an option that is a file
    void SetFilePath(const std::string& key, const std::string& path);

    // ---- the game ----
    void Opened(melonDS::u8* rom, melonDS::u32 len);
    void BeforeReset(melonDS::u8* rom, melonDS::u32 len);     // of the cartridge that is in now

    // ---- the link ----
    void Service(melonDS::NDS* nds, melonDS::u32 session, int myRole,
        std::function<void(const melonDS::u8*, melonDS::u32)> send);

    // ---- the soul link window, on its own thread ----
    // The newest view, and its number in seen. False if that is the one seen already.
    bool Tracked(melonDS::u32& seen, Vanilla::TrackerView& view);

    Vanilla::Link link;

private:
    struct Known { std::vector<std::string> names; int def = 0, value = 0; };

    melonDS::u32 NowMs() override;
    void Send(const melonDS::u8* data, melonDS::u32 len) override { if (SendFunc) SendFunc(data, len); }
    void Show(const std::string& text) override;
    void Log(const std::string& text) override;
    std::string SavePath() override;
    void Track(const Vanilla::TrackerView& view) override;
    int Get(const std::string& key, int def);

    EmuInstance& Instance;
    std::mutex Lock;
    std::map<std::string, Known> Settings;
    std::map<std::string, std::string> Files;
    std::mutex TrackerLock;
    Vanilla::TrackerView Tracker;
    melonDS::u32 TrackerNumber = 1;
    std::function<void(const melonDS::u8*, melonDS::u32)> SendFunc;
};

#endif // VANILLAHOST_H
