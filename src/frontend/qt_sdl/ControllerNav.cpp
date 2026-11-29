/*
    Copyright 2016-2025 melonDS team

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

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QRadioButton>
#include <QTabWidget>

#include "ControllerNav.h"
#include "EmuInstance.h"
#include "Window.h"

using namespace melonDS;

namespace
{

// bit positions, same order as EmuInstance::buttonNames
enum
{
    Btn_A = 0, Btn_B, Btn_Select, Btn_Start,
    Btn_Right, Btn_Left, Btn_Up, Btn_Down,
    Btn_R, Btn_L, Btn_X, Btn_Y,
};

const int kPollMs = 16;
const int kRepeatDelayMs = 380;
const int kRepeatRateMs = 85;

bool isDirection(int b)
{
    return b == Btn_Up || b == Btn_Down || b == Btn_Left || b == Btn_Right;
}

}

ControllerNav::ControllerNav(EmuInstance* inst, MainWindow* win)
    : QObject(win), emuInstance(inst), window(win)
{
    connect(&timer, &QTimer::timeout, this, &ControllerNav::poll);
    timer.start(kPollMs);
}

bool ControllerNav::shouldNavigate() const
{
    if (QGuiApplication::applicationState() != Qt::ApplicationActive)
        return false;

    if (QApplication::activePopupWidget() || QApplication::activeModalWidget())
        return true;

    QWidget* active = QApplication::activeWindow();
    if (!active)
        return false;

    if (active == window)
        return window->isOverlayActive();

    // other emulator windows are for playing, not navigating
    if (qobject_cast<MainWindow*>(active))
        return false;

    // any other top-level window of ours: a settings dialog, etc.
    return true;
}

QWidget* ControllerNav::target() const
{
    if (QWidget* popup = QApplication::activePopupWidget())
        return popup->focusWidget() ? popup->focusWidget() : popup;
    if (QWidget* w = QApplication::focusWidget())
        return w;
    return QApplication::activeWindow();
}

void ControllerNav::sendKey(QWidget* to, int key, Qt::KeyboardModifiers mods)
{
    if (!to) return;
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QCoreApplication::sendEvent(to, &press);
    // the press may have moved focus or closed the widget
    QWidget* rel = QApplication::focusWidget() ? QApplication::focusWidget() : to;
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QCoreApplication::sendEvent(rel, &release);
}

void ControllerNav::handlePress(int button, bool repeat)
{
    QWidget* w = target();
    if (!w) return;

    // in our own full-window screens (library, menu) arrows are handled
    // directly; in dialogs some controls ignore arrows, so those move focus
    const bool inDialog = w->window() != window;

    auto* button_ = qobject_cast<QAbstractButton*>(w);
    const bool isRadio = qobject_cast<QRadioButton*>(w) != nullptr;
    const bool isLineEdit = qobject_cast<QLineEdit*>(w) != nullptr;
    const bool isSpin = qobject_cast<QAbstractSpinBox*>(w) != nullptr;
    const bool isCombo = qobject_cast<QComboBox*>(w) != nullptr;

    switch (button)
    {
    case Btn_Up:
    case Btn_Down:
    {
        bool up = button == Btn_Up;
        if (inDialog && ((button_ && !isRadio) || isLineEdit))
            sendKey(w, up ? Qt::Key_Backtab : Qt::Key_Tab, up ? Qt::ShiftModifier : Qt::NoModifier);
        else
            sendKey(w, up ? Qt::Key_Up : Qt::Key_Down);
        break;
    }

    case Btn_Left:
    case Btn_Right:
    {
        bool left = button == Btn_Left;
        if (inDialog && ((button_ && !isRadio) || isLineEdit || isSpin || isCombo))
            sendKey(w, left ? Qt::Key_Backtab : Qt::Key_Tab, left ? Qt::ShiftModifier : Qt::NoModifier);
        else
            sendKey(w, left ? Qt::Key_Left : Qt::Key_Right);
        break;
    }

    case Btn_A:
        if (repeat) break;
        if (button_ || (isCombo && !QApplication::activePopupWidget()))
            sendKey(w, Qt::Key_Space);
        else
            sendKey(w, Qt::Key_Return);
        break;

    case Btn_B:
        if (repeat) break;
        sendKey(w, Qt::Key_Escape);
        break;

    case Btn_Start:
        if (repeat) break;
        // Select+Start is the default menu combo, don't also confirm
        if (heldMask & (1 << Btn_Select)) break;
        sendKey(w, Qt::Key_Return);
        break;

    case Btn_L:
    case Btn_R:
    {
        if (repeat) break;
        int dir = button == Btn_R ? 1 : -1;
        for (QWidget* p = w; p; p = p->parentWidget())
        {
            if (auto tabs = qobject_cast<QTabWidget*>(p))
            {
                int n = tabs->count();
                if (n > 0) tabs->setCurrentIndex((tabs->currentIndex() + dir + n) % n);
                return;
            }
            if (p->isWindow()) break;
        }
        sendKey(w, dir > 0 ? Qt::Key_Tab : Qt::Key_Backtab, dir > 0 ? Qt::NoModifier : Qt::ShiftModifier);
        break;
    }

    default:
        break;
    }
}

void ControllerNav::poll()
{
    u32 mask = emuInstance->pollMenuButtons();

    bool nav = shouldNavigate();
    if (!nav)
    {
        active = false;
        heldMask = mask;
        repeatButton = -1;
        return;
    }

    if (!active)
    {
        // whatever was held when we took over (e.g. the button that opened
        // the menu) doesn't count as a press
        active = true;
        heldMask = mask;
        repeatButton = -1;
        return;
    }

    u32 pressed = mask & ~heldMask;
    heldMask = mask;

    for (int b = 0; b < 12; b++)
    {
        if (!(pressed & (1 << b))) continue;

        if (isDirection(b))
        {
            repeatButton = b;
            repeatTimer.restart();
            nextRepeat = kRepeatDelayMs;
        }
        handlePress(b, false);

        // the press may have closed the overlay and handed control back
        if (!shouldNavigate()) return;
    }

    if (repeatButton >= 0)
    {
        if (!(mask & (1 << repeatButton)))
        {
            repeatButton = -1;
        }
        else if (repeatTimer.elapsed() >= nextRepeat)
        {
            nextRepeat += kRepeatRateMs;
            handlePress(repeatButton, true);
        }
    }
}
