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

#include <QByteArray>
#include <QFile>
#include <QSaveFile>
#include <QString>

#include "NDS.h"
#include "Platform.h"

#include "SoulLinkAreasFile.h"

using namespace melonDS;
using Platform::Log;
using Platform::LogLevel;

namespace
{
class FileStorage : public SoulLinkAreas::Storage
{
public:
    explicit FileStorage(const std::string& savePath) : SavePath(savePath) {}

    ReadResult Read(std::string& text) override
    {
        QFile f(Path());
        if (!f.exists()) return ReadResult::Missing;
        if (!f.open(QIODevice::ReadOnly))
        {
            Log(LogLevel::Error, "SoulLinkAreas: Could not open %s: %s\n",
                f.fileName().toUtf8().constData(), f.errorString().toUtf8().constData());
            return ReadResult::Failed;
        }
        // The real thing is at most a few hundred kilobytes
        QByteArray data = f.read(8 * 1024 * 1024);
        if (f.error() != QFileDevice::NoError) return ReadResult::Failed;
        text = data.toStdString();
        return ReadResult::Ok;
    }

    bool Write(const std::string& text) override
    {
        QSaveFile f(Path());
        if (f.open(QIODevice::WriteOnly)
            && f.write(text.data(), (qint64)text.size()) == (qint64)text.size()
            && f.commit())
        {
            Log(LogLevel::Info, "SoulLinkAreas: Updated %s\n", f.fileName().toUtf8().constData());
            return true;
        }
        Log(LogLevel::Error, "SoulLinkAreas: Failed to write %s: %s\n",
            f.fileName().toUtf8().constData(), f.errorString().toUtf8().constData());
        return false;
    }

private:
    QString Path() const { return QString::fromStdString(SavePath) + ".failed-areas.txt"; }

    const std::string& SavePath;
};
}

std::string SoulLinkAreasFile::Frame(NDS& nds, const std::string& savePath)
{
    if (savePath.empty()) return "";

    FileStorage storage(savePath);
    switch (Areas.Frame(nds.MainRAM, nds.MainRAMMask, nds.GetNDSSave(), nds.GetNDSSaveLength(), storage))
    {
    case SoulLinkAreas::Event::None:
        return "";
    case SoulLinkAreas::Event::Restored:
    {
        int count = Areas.GetRestoredCount();
        Log(LogLevel::Info, "SoulLinkAreas: Restored %d failed area(s)\n", count);
        return "Soul link: remembered " + std::to_string(count) + (count == 1 ? " failed area" : " failed areas");
    }
    case SoulLinkAreas::Event::RecordDamaged:
        Log(LogLevel::Error, "SoulLinkAreas: Skipped damaged parts of the record beside %s\n", savePath.c_str());
        return "Soul link: part of the list of failed areas is damaged and was skipped";
    case SoulLinkAreas::Event::ReadFailed:
        return "Soul link: could not read the list of failed areas, trying again";
    case SoulLinkAreas::Event::WriteFailed:
        return "Soul link: could not save the list of failed areas, trying again";
    }
    return "";
}
