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

#include "VanillaHost.h"

#include <algorithm>
#include <cstdio>

#include <SDL2/SDL.h>

#include "EmuInstance.h"

using namespace melonDS;

VanillaHost::VanillaHost(EmuInstance& instance) : link(*this), Instance(instance)
{
    // Read once, here: the settings aren't safe to add to while another thread reads them
    Config::Table& cfg = instance.getGlobalConfig();
    auto add = [&](const std::string& key, std::vector<std::string> names, int def)
    {
        Known k;
        k.names = std::move(names);
        if (k.names.empty()) k.names = { "off", "on" };
        k.def = k.value = def;
        const auto it = std::find(k.names.begin(), k.names.end(), cfg.GetString(key));
        if (it != k.names.end()) k.value = (int)(it - k.names.begin());
        Settings[key] = std::move(k);
    };
    for (const auto& f : link.Features())
    {
        add(f->Key(), {}, f->OnByDefault() ? 1 : 0);
        for (const Vanilla::Option& o : f->Options())
        {
            if (o.file.empty()) add(o.key, o.choices, o.def);
            else Files[o.key] = cfg.GetString(o.key);
        }
    }
}

int VanillaHost::Get(const std::string& key, int def)
{
    std::lock_guard<std::mutex> lock(Lock);
    const auto it = Settings.find(key);
    return (it != Settings.end()) ? it->second.value : def;
}

int VanillaHost::Setting(const std::string& key) { return Get(key, 0); }

void VanillaHost::SetSetting(const std::string& key, int value)
{
    std::string name;
    {
        std::lock_guard<std::mutex> lock(Lock);
        const auto it = Settings.find(key);
        if (it == Settings.end() || value < 0 || value >= (int)it->second.names.size()) return;
        it->second.value = value;
        name = it->second.names[value];
    }
    Instance.getGlobalConfig().SetString(key, name);
    Config::Save();
}

std::string VanillaHost::FilePath(const std::string& key)
{
    std::lock_guard<std::mutex> lock(Lock);
    const auto it = Files.find(key);
    return (it != Files.end()) ? it->second : "";
}

void VanillaHost::SetFilePath(const std::string& key, const std::string& path)
{
    {
        std::lock_guard<std::mutex> lock(Lock);
        const auto it = Files.find(key);
        if (it == Files.end()) return;
        it->second = path;
    }
    Instance.getGlobalConfig().SetString(key, path);
    Config::Save();
}

void VanillaHost::Opened(u8* rom, u32 len)
{
    link.Open(rom, len, [this](const std::string& key, int def) { return Get(key, def); });
}

void VanillaHost::BeforeReset(u8* rom, u32 len)
{
    if (rom != link.ROM()) { Opened(rom, len); return; }
    link.Apply([this](const std::string& key, int def) { return Get(key, def); });
}

void VanillaHost::Service(NDS* nds, u32 session, int myRole, std::function<void(const u8*, u32)> send)
{
    SendFunc = std::move(send);
    link.Service(nds, session, myRole);
    // The rules can't say it themselves when their game is gone
    if (Tracker.playing && (!nds || !link.On(VP_ID_RULES))) Track(Vanilla::TrackerView());
}

void VanillaHost::Track(const Vanilla::TrackerView& view)
{
    std::lock_guard<std::mutex> lock(TrackerLock);
    Tracker = view;
    TrackerNumber++;
}

bool VanillaHost::Tracked(u32& seen, Vanilla::TrackerView& view)
{
    std::lock_guard<std::mutex> lock(TrackerLock);
    if (seen == TrackerNumber) return false;
    seen = TrackerNumber;
    view = Tracker;
    return true;
}

u32 VanillaHost::NowMs() { return SDL_GetTicks(); }

void VanillaHost::Show(const std::string& text)
{
    Instance.osdAddMessage(0, "%s", text.c_str());
    Log("[Vanilla] shown: " + text + "\n");
}

void VanillaHost::Log(const std::string& text)
{
    const bool ends = !text.empty() && text.back() == '\n';
    printf("%s%s", text.c_str(), ends ? "" : "\n");
    fflush(stdout);
}

std::string VanillaHost::SavePath() { return Instance.getSavePath(); }
