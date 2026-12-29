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

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QString>
#include <QStringList>

#include "Config.h"
#include "EmuInstance.h"
#include "NDS.h"
#include "Platform.h"
#include "Window.h"

#include "SoulLinkPCHost.h"

using namespace melonDS;

namespace
{
// A message on screen is gone after 2.5 seconds, which is short for a whole
// sentence. Showing it again just before that makes it last.
constexpr uint64_t kShowInterval = 2400;
constexpr int kShowTimes = 3;

constexpr int kMaxBackups = 20;
constexpr qint64 kMaxRecord = 256 * 1024;
constexpr qint64 kMaxLog = 256 * 1024;
}

void SoulLinkPCHost::Frame(EmuInstance& instance, bool partnerInGame, std::function<void(const u8*, u32)> send)
{
    NDS* nds = instance.getNDS();
    if (!nds) return;

    SavePath = instance.ndsSave ? instance.ndsSave->GetPath() : "";
    SaveData = nds->GetNDSSave();
    SaveLength = nds->GetNDSSaveLength();
    SendFunc = std::move(send);

    Rule.Frame(nds->MainRAM, nds->MainRAMMask, partnerInGame, instance.getGlobalConfig().GetBool("SoulLink.AutoBox"), *this);
    ShowMessages(instance);

    SaveData = nullptr;
    SaveLength = 0;
    SendFunc = nullptr;
}

void SoulLinkPCHost::Receive(int role, const u8* data, u32 len)
{
    Rule.Receive(role, data, len, *this);
}

uint64_t SoulLinkPCHost::NowMs()
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void SoulLinkPCHost::Send(const uint8_t* data, uint32_t len)
{
    if (SendFunc) SendFunc(data, len);
}

// Copies the save, as it is on the cartridge now, to the backups folder that
// SaveManager also uses, but under a name that it leaves alone.
bool SoulLinkPCHost::BackupSave()
{
    if (SavePath.empty() || !SaveData || SaveLength == 0) return false;
    QByteArray data((const char*)SaveData, (qsizetype)SaveLength);

    QFileInfo info(QString::fromStdString(SavePath));
    QDir dir = info.dir();
    if (!dir.mkpath("backups") || !dir.cd("backups"))
    {
        Log("could not make a backups folder");
        return false;
    }

    QString base = info.completeBaseName() + " before PC move ";
    QString ext = info.suffix().isEmpty() ? QString() : "." + info.suffix();
    QRegularExpression pattern("^" + QRegularExpression::escape(base)
                               + "\\d{4}-\\d{2}-\\d{2} \\d{2}-\\d{2}-\\d{2}"
                               + QRegularExpression::escape(ext) + "$");
    QStringList existing;   // oldest first
    for (const QString& file : dir.entryList(QDir::Files, QDir::Name))
        if (pattern.match(file).hasMatch())
            existing.append(file);

    // The game hasn't been saved since the last one
    if (!existing.isEmpty())
    {
        QFile newest(dir.filePath(existing.last()));
        if (newest.open(QIODevice::ReadOnly) && newest.readAll() == data) return true;
    }

    QString name = base + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") + ext;
    QSaveFile out(dir.filePath(name));
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
    {
        Log("could not back up the save: " + out.errorString().toStdString());
        return false;
    }
    Log("backed up the save to " + name.toStdString());

    if (!existing.contains(name)) existing.append(name);
    while (existing.size() > kMaxBackups) dir.remove(existing.takeFirst());
    return true;
}

SoulLinkPC::Host::ReadResult SoulLinkPCHost::ReadRecord(std::string& text)
{
    if (SavePath.empty()) return ReadResult::Missing;
    QFile f(QString::fromStdString(SavePath) + ".pc-rule.txt");
    if (!f.exists()) return ReadResult::Missing;
    if (!f.open(QIODevice::ReadOnly)) return ReadResult::Failed;
    QByteArray data = f.read(kMaxRecord);
    if (f.error() != QFileDevice::NoError) return ReadResult::Failed;
    text = data.toStdString();
    return ReadResult::Ok;
}

bool SoulLinkPCHost::WriteRecord(const std::string& text)
{
    if (SavePath.empty()) return false;
    QSaveFile f(QString::fromStdString(SavePath) + ".pc-rule.txt");
    return f.open(QIODevice::WriteOnly)
        && f.write(text.data(), (qint64)text.size()) == (qint64)text.size()
        && f.commit();
}

void SoulLinkPCHost::Message(const std::string& text)
{
    // Messages on screen can be turned off
    Log("told the player: " + text);
    Messages.push_back(text);
}

void SoulLinkPCHost::ShowMessages(EmuInstance& instance)
{
    if (Messages.empty()) return;
    uint64_t now = NowMs();
    if (now < NextShow) return;
    // The game may go on under the menu or the library, where nobody sees it
    if (instance.getMainWindow() && instance.getMainWindow()->isOverlayActive()) return;

    instance.osdAddMessage(0, "%s", Messages.front().c_str());
    NextShow = now + kShowInterval;
    if (++TimesShown < kShowTimes) return;
    TimesShown = 0;
    Messages.pop_front();
}

// Also to a file beside the save, as there usually is no console. It only gets
// a line when something happens.
void SoulLinkPCHost::Log(const std::string& text)
{
    Platform::Log(Platform::LogLevel::Info, "SoulLinkPC: %s\n", text.c_str());
    if (SavePath.empty()) return;

    QFile f(QString::fromStdString(SavePath) + ".pc-rule.log");
    if (f.size() > kMaxLog) f.remove();
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append)) return;
    f.write((QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss ") + QString::fromStdString(text) + "\n").toUtf8());
}
