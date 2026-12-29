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

#ifndef SOULLINKWINDOW_H
#define SOULLINKWINDOW_H

#include <QTimer>
#include <QWidget>

#include "vanilla/Tracker.h"

class QLabel;
class QVBoxLayout;
class EmuInstance;

// Both players' parties next to each other, every linked pair and where it was
// met, and what doesn't match. A window of its own, so that it can be on another
// screen and stays there when the game's window is minimized. It only looks.
class SoulLinkWindow : public QWidget
{
    Q_OBJECT

public:
    explicit SoulLinkWindow(EmuInstance* instance);

    // Without the emulator, for a look at it
    void show(const Vanilla::TrackerView& view, const QString& idle);
    using QWidget::show;

signals:
    void closed();      // by the player

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void refresh();

private:
    void fill(QVBoxLayout* list, const std::vector<Vanilla::TrackedPair>& pairs, bool party, const QString& empty);

    EmuInstance* emuInstance;
    QTimer timer;
    melonDS::u32 seen = 0;      // of VanillaHost::Tracked
    Vanilla::TrackerView view;
    QString idleText;

    QLabel* status;
    QLabel* notice;
    QWidget* content;
    QVBoxLayout* partyList;
    QVBoxLayout* pairList;
};

#endif // SOULLINKWINDOW_H
