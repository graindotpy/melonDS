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

#ifndef CONTROLLERNAV_H
#define CONTROLLERNAV_H

#include <QObject>
#include <QTimer>
#include <QElapsedTimer>

#include "types.h"

class EmuInstance;
class MainWindow;
class QWidget;

// Lets a controller drive the UI whenever the game isn't in control: the
// library, the in-game menu, and every Qt dialog. It polls the controller
// with the player's own DS button mapping and turns presses into the key
// presses a keyboard user would make, sent to the focused widget:
//
//   D-pad     arrows (moves between controls on buttons/checkboxes)
//   A         activate (Space on buttons/checkboxes/combo boxes, else Enter)
//   B         back (Escape)
//   Start     confirm (Enter, i.e. the dialog's default button)
//   L / R     previous / next tab, or previous / next control
// Dynamic property (bool) of a window that stays open while the game is played
inline constexpr const char* kSessionWindow = "sessionWindow";

class ControllerNav : public QObject
{
    Q_OBJECT

public:
    ControllerNav(EmuInstance* inst, MainWindow* win);

    // true while any navigation button is still held, so the window can
    // wait before handing control back to the game
    bool anyHeld() const { return heldMask != 0; }

    // for when the window closes
    void stop();

private slots:
    void poll();

private:
    bool shouldNavigate() const;
    QWidget* target() const;
    void handlePress(int button, bool repeat);
    void updateInputHold(bool nav);
    void sendKey(QWidget* to, int key, Qt::KeyboardModifiers mods = Qt::NoModifier);

    EmuInstance* emuInstance;
    MainWindow* window;
    QTimer timer;

    melonDS::u32 heldMask = 0;
    bool active = false;
    bool holdsInput = false;
    int releasePolls = 0;

    int repeatButton = -1;
    QElapsedTimer repeatTimer;
    qint64 nextRepeat = 0;
};

#endif // CONTROLLERNAV_H
