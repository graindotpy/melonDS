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

// Drives the real emulator from a test: one command per line on stdin, one
// reply per line on stdout, starting with "@". Everything else on stdout is
// the emulator's own log. Linked into soul-link-testapp only, never into the
// melonDS that people play with.

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QImage>
#include <QMetaObject>
#include <QStringList>
#include <QWidget>

#include <cstdio>
#include <iostream>
#include <string>
#include <thread>

#include <SDL2/SDL.h>

#include "EmuInstance.h"
#include "MpOnline.h"
#include "NDS.h"
#include "Window.h"

extern EmuInstance* emuInstances[];

static QString hex(const void* data, int len)
{
    return QString::fromLatin1(QByteArray((const char*)data, len).toHex());
}

static QString runCommand(const QStringList& a)
{
    EmuInstance* inst = emuInstances[0];
    if (!inst || a.isEmpty()) return "ERR not ready";
    MainWindow* win = inst->getMainWindow();
    EmuThread* thread = inst->getEmuThread();
    const QString cmd = a[0];

    if (cmd == "ping") return thread->emuIsActive() ? "active" : "idle";

    // ---- the online game, as the menu starts it ----
    if ((cmd == "host" && a.size() == 3) || (cmd == "join" && a.size() == 4))
    {
        MpOnlineTarget t;
        if (!MpOnlineResolve(a[1].toUtf8().constData(), MpOnlineDefaultPort, &t))
            return "ERR resolve";
        if (cmd == "host") MpOnlineHost(t, a[2].toUtf8().constData());
        else MpOnlineJoin(t, a[2].toUtf8().constData(), a[3].toUtf8().constData());
        return "ok";
    }
    if (cmd == "leave") { MpOnlineStop(); return "ok"; }
    // a LAN lobby hands its session over with these. The address is as the LAN code has it
    if (cmd == "lanhost") { MpLanHost(); return "ok"; }
    if (cmd == "lanjoin") { MpLanJoin(0x0100007F); return "ok"; }       // 127.0.0.1
    if (cmd == "lanstop") { MpLanStop(); return "ok"; }
    if (cmd == "status")
    {
        MpOnlineStatus st;
        MpOnlineGetStatus(&st);
        QStringList names;
        for (int r = 1; r <= 8; r++) names << st.roster[r];
        return QString("%1|%2|%3|%4|%5|%6").arg(st.mode).arg(st.peers).arg(st.myRole)
            .arg(st.code, st.text, names.join(','));
    }

    // ---- main RAM, where the game's mailboxes are ----
    if (cmd == "peek" && a.size() == 3)
    {
        melonDS::NDS* nds = inst->getNDS();
        const unsigned off = a[1].toUInt(nullptr, 16) & nds->MainRAMMask;
        const unsigned len = a[2].toUInt();
        if (off + len > nds->MainRAMMask + 1) return "ERR range";
        return hex(&nds->MainRAM[off], len);
    }
    if (cmd == "poke" && a.size() == 3)
    {
        melonDS::NDS* nds = inst->getNDS();
        const unsigned off = a[1].toUInt(nullptr, 16) & nds->MainRAMMask;
        const QByteArray data = QByteArray::fromHex(a[2].toLatin1());
        if (off + data.size() > nds->MainRAMMask + 1) return "ERR range";
        memcpy(&nds->MainRAM[off], data.constData(), data.size());
        return "ok";
    }

    // ---- what a player does in the emulator ----
    if (cmd == "action" && a.size() >= 2)
    {
        const QString text = a.mid(1).join(' ');
        for (QAction* act : win->findChildren<QAction*>())
        {
            if (act->text().remove('&') != text) continue;
            if (!act->isEnabled()) return "disabled";
            act->trigger();
            return "ok";
        }
        return "ERR no such action";
    }
    if (cmd == "open" && a.size() == 2)
    {
        QString error;
        if (!thread->bootROM(QStringList{a[1]}, error)) return "ERR " + error;
        thread->emuRun();
        return "ok";
    }
    if (cmd == "hasaction" && a.size() >= 2)
    {
        const QString text = a.mid(1).join(' ');
        for (QAction* act : win->findChildren<QAction*>())
            if (act->text().remove('&') == text) return "1";
        return "0";
    }
    if (cmd == "enabled" && a.size() >= 2)
    {
        const QString text = a.mid(1).join(' ');
        for (QAction* act : win->findChildren<QAction*>())
            if (act->text().remove('&') == text) return act->isEnabled() ? "1" : "0";
        return "ERR no such action";
    }
    if (cmd == "menukey") { QMetaObject::invokeMethod(win, "onMenuHotkey"); return "ok"; }
    if (cmd == "overlay") return win->isOverlayActive() ? "1" : "0";
    if (cmd == "running") return thread->emuIsRunning() ? "1" : "0";
    if (cmd == "fastforward" && a.size() == 2)
    {
        inst->fastForwardToggled = (a[1] == "1");
        return "ok";
    }
    if (cmd == "pad" && a.size() == 3)
    {
        // a pretend controller, plugged in on first use
        static SDL_Joystick* pad = nullptr;
        if (!pad)
        {
            int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 0, 12, 0);
            if (index < 0 || !(pad = SDL_JoystickOpen(index))) return "ERR no controller";
        }
        SDL_JoystickSetVirtualButton(pad, a[1].toInt(), a[2] == "1" ? SDL_PRESSED : SDL_RELEASED);
        return "ok";
    }
    if (cmd == "shot" && a.size() == 2)
    {
        // both screens, as the software renderer has them
        void *top, *bottom;
        if (!inst->getNDS()->GPU.GetFramebuffers(&top, &bottom)) return "ERR no picture";
        QImage image(256, 384, QImage::Format_RGB32);
        memcpy(image.scanLine(0), top, 256 * 192 * 4);
        memcpy(image.scanLine(192), bottom, 256 * 192 * 4);
        return image.save(a[1]) ? "ok" : "ERR not saved";
    }
    if (cmd == "changes")
    {
        // what our features changed in the original Platinum
        return QString::fromStdString(inst->getVanilla().link.ChangesAsText()).replace('\n', '|');
    }
    if (cmd == "gameinput") return QString::number(0x3FF & ~inst->getNDS()->KeyInput, 16);
    if (cmd == "activate" && a.size() >= 2)
    {
        for (QWidget* w : QApplication::topLevelWidgets())
        {
            if (!w->isVisible() || w->windowTitle() != a.mid(1).join(' ')) continue;
            w->activateWindow();
            return "ok";
        }
        return "ERR no such window";
    }
    if (cmd == "grab" && a.size() >= 3)
    {
        // a picture of one of our windows: the file, then the title
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w->isVisible() && w->windowTitle() == a.mid(2).join(' ')) return w->grab().save(a[1]) ? "ok" : "ERR not saved";
        return "ERR no such window";
    }
    if (cmd == "closewindow" && a.size() >= 2)
    {
        for (QWidget* w : QApplication::topLevelWidgets())
        {
            if (!w->isVisible() || w->windowTitle() != a.mid(1).join(' ')) continue;
            w->close();
            return "ok";
        }
        return "ERR no such window";
    }
    if (cmd == "closegame")     // the X of the emulator's own window
    {
        // our own thread still waits for commands, which would keep the program from ending
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, []() { _Exit(0); });
        QMetaObject::invokeMethod(win, "close", Qt::QueuedConnection);
        return "ok";
    }
    if (cmd == "active")
        return QApplication::activeWindow() ? QApplication::activeWindow()->windowTitle() : "";
    if (cmd == "windows")
    {
        QStringList out;
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w->isVisible()) out << w->windowTitle();
        return out.join('|');
    }
    return "ERR unknown command";
}

static void startControl()
{
    std::thread([]()
    {
        std::string line;
        while (std::getline(std::cin, line))
        {
            const QStringList args = QString::fromStdString(line).split(' ', Qt::SkipEmptyParts);
            QString reply;
            QMetaObject::invokeMethod(qApp, [&]() { reply = runCommand(args); },
                Qt::BlockingQueuedConnection);
            printf("@%s\n", reply.toUtf8().constData());
            fflush(stdout);
        }
        // the test went away
        _Exit(0);
    }).detach();
}
Q_COREAPP_STARTUP_FUNCTION(startControl)
