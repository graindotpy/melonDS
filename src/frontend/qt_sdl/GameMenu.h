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

#ifndef GAMEMENU_H
#define GAMEMENU_H

#include <QWidget>
#include <QPixmap>
#include <QPointer>
#include <QList>

class QAction;
class QMenu;
class QMenuBar;

// Full-window, console-style menu. It mirrors the window's menu bar: every
// top-level menu becomes a category and every submenu a page, read live from
// the QActions, so all existing options (and their checked/enabled state)
// are available without duplicating any logic. Works with keyboard, mouse,
// and (through ControllerNav's synthesized keys) a controller.
class GameMenu : public QWidget
{
    Q_OBJECT

public:
    explicit GameMenu(QMenuBar* source, QWidget* parent = nullptr);

    // what the left panel shows; inGame adds a "Resume game" entry
    void setContext(bool inGame, bool paused, const QPixmap& icon, const QString& title, const QString& subtitle);

    // resets to the top level
    void open();

    // actions with this dynamic property set to true are left out
    static constexpr const char* kHideProperty = "hideInGameMenu";

signals:
    void closeRequested();
    // a plain action was picked: the window closes the menu, then runs it
    void actionChosen(QAction* action);

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;
    // Tab / Shift+Tab (L/R on a controller) page through long lists
    bool focusNextPrevChild(bool next) override;

private:
    struct Item
    {
        enum Kind { Resume, Action, Submenu, Separator } kind;
        QAction* action = nullptr;
        QMenu* menu = nullptr;
        QString text;
    };

    struct Level
    {
        QPointer<QMenu> menu; // null for the top level
        QString title;
        int current = 0;
        int scroll = 0;
    };

    QList<Item> items() const;
    QList<Item> itemsFor(const Level& level) const;
    bool selectable(const Item& item) const;
    void moveSelection(int dir);
    void ensureVisible();
    void activate(int index);
    void back();

    QRect listRect() const;
    int itemHeight(const Item& item) const;
    int indexAt(const QPoint& pos) const;
    int listContentHeight(const QList<Item>& list) const;

    QMenuBar* source;
    QList<Level> stack;

    bool inGame = false;
    bool paused = false;
    QPixmap gameIcon;
    QString gameTitle;
    QString gameSubtitle;

    int hover = -1;
};

#endif // GAMEMENU_H
