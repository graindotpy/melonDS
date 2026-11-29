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

#include <stdio.h>
#include <string.h>

#include <algorithm>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include "SaveManager.h"
#include "Platform.h"

using namespace melonDS;
using namespace melonDS::Platform;

// How often a save that keeps being written gets backed up again
static constexpr double kBackupInterval = 30 * 60;

SaveManager::SaveManager(const std::string& path, int maxBackups) : QThread()
{
    MaxBackups = maxBackups;
    // The first write of a session always backs up what was there before
    BackupPending = true;
    TimeAtLastBackup = 0;

    SecondaryBuffer = nullptr;
    SecondaryBufferLength = 0;
    SecondaryBufferLock = new QMutex();

    Running = false;

    Path = path;

    Buffer = nullptr;
    Length = 0;
    FlushRequested = false;

    FlushVersion = 0;
    PreviousFlushVersion = 0;
    TimeAtLastFlushRequest = 0;

    if (!path.empty())
    {
        Running = true;
        start();
    }
}

SaveManager::~SaveManager()
{
    if (Running)
    {
        Running = false;
        wait();
        FlushSecondaryBuffer();
    }

    SecondaryBuffer = nullptr;

    delete SecondaryBufferLock;

    Buffer = nullptr;
}

std::string SaveManager::GetPath()
{
    return Path;
}

void SaveManager::SetPath(const std::string& path, bool reload)
{
    Path = path;

    if (reload)
    { // If we should load whatever file is at the new path...

        if (FileHandle* f = Platform::OpenFile(Path, FileMode::Read))
        {
            if (u32 length = Platform::FileLength(f); length != Length)
            { // If the new file is a different size, we need to re-allocate the buffer.
                Length = length;
                Buffer = std::make_unique<u8[]>(Length);
            }

            FileRead(Buffer.get(), 1, Length, f);
            CloseFile(f);
        }
    }
    else
        FlushRequested = true;
}

void SaveManager::RequestFlush(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen)
{
    if (Length != savelen)
    {
        Length = savelen;
        Buffer = std::make_unique<u8[]>(Length);

        memcpy(Buffer.get(), savedata, Length);
    }
    else
    {
        if ((writeoffset+writelen) > savelen)
        {
            u32 len = savelen - writeoffset;
            memcpy(&Buffer[writeoffset], &savedata[writeoffset], len);
            len = writelen - len;
            if (len > savelen) len = savelen;
            memcpy(&Buffer[0], &savedata[0], len);
        }
        else
        {
            memcpy(&Buffer[writeoffset], &savedata[writeoffset], writelen);
        }
    }

    FlushRequested = true;
}

void SaveManager::CheckFlush()
{
    if (!FlushRequested) return;

    SecondaryBufferLock->lock();

    Log(LogLevel::Info, "SaveManager: Flush requested\n");

    if (SecondaryBufferLength != Length)
    {
        SecondaryBufferLength = Length;
        SecondaryBuffer = std::make_unique<u8[]>(SecondaryBufferLength);
    }

    memcpy(SecondaryBuffer.get(), Buffer.get(), Length);

    FlushRequested = false;
    FlushVersion++;
    TimeAtLastFlushRequest = time(nullptr);

    SecondaryBufferLock->unlock();
}

void SaveManager::run()
{
    for (;;)
    {
        QThread::msleep(100);

        if (!Running) return;

        // We debounce for two seconds after last flush request to ensure that writing has finished.
        if (TimeAtLastFlushRequest == 0 || difftime(time(nullptr), TimeAtLastFlushRequest) < 2)
        {
            continue;
        }

        FlushSecondaryBuffer();
    }
}

void SaveManager::FlushSecondaryBuffer(u8* dst, u32 dstLength)
{
    if (!SecondaryBuffer) return;

    // When flushing to a file, there's no point in re-writing the exact same data.
    if (!dst && !NeedsFlush()) return;
    // When flushing to memory, we don't know if dst already has any data so we only check that we CAN flush.
    if (dst && dstLength < SecondaryBufferLength) return;

    SecondaryBufferLock->lock();
    if (dst)
    {
        memcpy(dst, SecondaryBuffer.get(), SecondaryBufferLength);
    }
    else
    {
        if (MaxBackups > 0 && (BackupPending || difftime(time(nullptr), TimeAtLastBackup) >= kBackupInterval))
            BackupFile();

        // Write to a temporary file and swap it in, so a crash or power cut
        // part way through leaves the old save intact instead of a broken one.
        QSaveFile f(QString::fromStdString(Path));
        if (f.open(QIODevice::WriteOnly)
            && f.write((const char*)SecondaryBuffer.get(), SecondaryBufferLength) == SecondaryBufferLength
            && f.commit())
        {
            Log(LogLevel::Info, "SaveManager: Wrote %u bytes to %s\n", SecondaryBufferLength, Path.c_str());
        }
        else
        {
            Log(LogLevel::Error, "SaveManager: Failed to write %s: %s\n", Path.c_str(), f.errorString().toUtf8().constData());
        }
    }
    PreviousFlushVersion = FlushVersion;
    TimeAtLastFlushRequest = 0;
    SecondaryBufferLock->unlock();
}

bool SaveManager::NeedsFlush()
{
    return FlushVersion != PreviousFlushVersion;
}

// Copies the file on disk to backups/<name> <date time>.<ext> beside it, and
// deletes the oldest copies beyond MaxBackups. Called with the lock held.
void SaveManager::BackupFile()
{
    BackupPending = false;
    TimeAtLastBackup = time(nullptr);

    QFileInfo info(QString::fromStdString(Path));
    if (!info.exists() || info.size() == 0) return;

    QDir dir = info.dir();
    if (!dir.mkpath("backups") || !dir.cd("backups"))
    {
        Log(LogLevel::Warn, "SaveManager: Could not make a backups folder beside %s\n", Path.c_str());
        return;
    }

    // "Game.sav" becomes "Game 2026-11-29 12-38-00.sav". The date sorts by name.
    QString base = info.completeBaseName() + " ";
    QString ext = info.suffix().isEmpty() ? QString() : "." + info.suffix();
    // Match the name literally: ROM names often hold wildcard characters, as in
    // "Game (USA) [!]", and a name filter would pick up other games' backups.
    QRegularExpression pattern("^" + QRegularExpression::escape(base)
                               + "\\d{4}-\\d{2}-\\d{2} \\d{2}-\\d{2}-\\d{2}"
                               + QRegularExpression::escape(ext) + "$");
    QStringList existing;
    for (const QString& file : dir.entryList(QDir::Files, QDir::Name))
        if (pattern.match(file).hasMatch())
            existing.append(file);

    QFile current(info.absoluteFilePath());
    if (!current.open(QIODevice::ReadOnly)) return;
    QByteArray data = current.readAll();
    current.close();

    // Nothing changed since the newest backup, so don't add another copy
    if (!existing.isEmpty())
    {
        QFile newest(dir.filePath(existing.last()));
        if (newest.open(QIODevice::ReadOnly) && newest.readAll() == data)
            return;
    }

    QString name = base + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") + ext;
    QSaveFile out(dir.filePath(name));
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
    {
        Log(LogLevel::Warn, "SaveManager: Could not back up %s\n", Path.c_str());
        return;
    }
    Log(LogLevel::Info, "SaveManager: Backed up %s to %s\n", Path.c_str(), dir.filePath(name).toUtf8().constData());

    if (!existing.contains(name)) existing.append(name);
    while (existing.size() > MaxBackups)
    {
        dir.remove(existing.first());
        existing.removeFirst();
    }
}
