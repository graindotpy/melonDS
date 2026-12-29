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

#include <QAction>
#include <QActionGroup>
#include <QIcon>
#include <QKeyEvent>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>

#include "GameMenu.h"
#include "Theme.h"

using namespace Theme::Colors;

namespace
{

const int kItemHeight = 46;
const int kSeparatorHeight = 15;
const int kHintBarHeight = 54;
const int kHeaderHeight = 78;

QString cleanText(QString text)
{
    // drop mnemonics ("&File" -> "File") but keep literal "&&" as "&"
    text.replace("&&", "\x01");
    text.remove('&');
    text.replace("\x01", "&");
    return text;
}

QPainterPath rounded(const QRectF& r, qreal radius)
{
    QPainterPath p;
    p.addRoundedRect(r, radius, radius);
    return p;
}

void drawButtonGlyph(QPainter& p, const QPointF& center, const QString& label, const QColor& color, const QFont& base)
{
    QFont f = base;
    f.setBold(true);
    f.setPixelSize(12);
    p.setFont(f);
    QRectF r(center.x() - 11, center.y() - 11, 22, 22);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(r);
    p.setPen(Qt::white);
    p.drawText(r, Qt::AlignCenter, label);
}

}

GameMenu::GameMenu(QMenuBar* source, QWidget* parent)
    : QWidget(parent), source(source)
{
    setObjectName("GameMenu");
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    open();
}

void GameMenu::setContext(bool game, bool gamePaused, const QPixmap& icon, const QString& title, const QString& subtitle)
{
    inGame = game;
    paused = gamePaused;
    gameIcon = icon;
    gameTitle = title;
    gameSubtitle = subtitle;
    update();
}

void GameMenu::open()
{
    stack.clear();
    stack.append(Level{nullptr, "Menu", 0, 0});
    hover = -1;

    // start on the first selectable entry
    QList<Item> list = items();
    for (int i = 0; i < list.size(); i++)
        if (selectable(list[i])) { stack.last().current = i; break; }
    update();
}

QList<GameMenu::Item> GameMenu::items() const
{
    return itemsFor(stack.last());
}

QList<GameMenu::Item> GameMenu::itemsFor(const Level& level) const
{
    QList<Item> list;
    QList<QAction*> actions;

    if (level.menu.isNull())
    {
        if (inGame)
        {
            list.append(Item{Item::Resume, nullptr, nullptr, "Resume game"});
            list.append(Item{Item::Separator, nullptr, nullptr, {}});
        }
        if (source)
            actions = source->actions();
    }
    else
    {
        actions = level.menu->actions();
    }

    for (QAction* act : actions)
    {
        if (!act->isVisible()) continue;
        if (act->property(kHideProperty).toBool()) continue;

        if (act->isSeparator())
        {
            if (!list.isEmpty() && list.last().kind != Item::Separator)
                list.append(Item{Item::Separator, nullptr, nullptr, {}});
            continue;
        }

        if (act->menu())
            list.append(Item{Item::Submenu, act, act->menu(), cleanText(act->text())});
        else
            list.append(Item{Item::Action, act, nullptr, cleanText(act->text())});
    }

    while (!list.isEmpty() && list.last().kind == Item::Separator)
        list.removeLast();
    return list;
}

bool GameMenu::selectable(const Item& item) const
{
    switch (item.kind)
    {
    case Item::Resume: return true;
    case Item::Separator: return false;
    default: return item.action && item.action->isEnabled();
    }
}

int GameMenu::itemHeight(const Item& item) const
{
    return item.kind == Item::Separator ? kSeparatorHeight : kItemHeight;
}

int GameMenu::listContentHeight(const QList<Item>& list) const
{
    int h = 0;
    for (const Item& it : list) h += itemHeight(it);
    return h;
}

QRect GameMenu::listRect() const
{
    const bool wide = width() >= 700;
    int left = wide ? std::clamp(int(width() * 0.38), 260, 440) : 0;
    int contentW = std::min(560, width() - left - 48);
    int x = left + (width() - left - contentW) / 2;
    return QRect(x, kHeaderHeight, contentW, height() - kHeaderHeight - kHintBarHeight - 10);
}

int GameMenu::indexAt(const QPoint& pos) const
{
    QRect lr = listRect();
    if (!lr.contains(pos)) return -1;

    QList<Item> list = items();
    int y = lr.top() - stack.last().scroll;
    for (int i = 0; i < list.size(); i++)
    {
        int h = itemHeight(list[i]);
        if (pos.y() >= y && pos.y() < y + h)
            return selectable(list[i]) ? i : -1;
        y += h;
    }
    return -1;
}

void GameMenu::moveSelection(int dir)
{
    QList<Item> list = items();
    if (list.isEmpty()) return;

    Level& lv = stack.last();
    int n = list.size();
    int i = std::clamp(lv.current, 0, n - 1);
    for (int step = 0; step < n; step++)
    {
        i = (i + dir + n) % n;
        if (selectable(list[i]))
        {
            lv.current = i;
            break;
        }
    }
    ensureVisible();
    update();
}

void GameMenu::ensureVisible()
{
    QList<Item> list = items();
    Level& lv = stack.last();
    QRect lr = listRect();

    int y = 0;
    for (int i = 0; i < lv.current && i < list.size(); i++) y += itemHeight(list[i]);
    int h = kItemHeight;

    if (y - 8 < lv.scroll) lv.scroll = std::max(0, y - 8);
    if (y + h + 8 > lv.scroll + lr.height()) lv.scroll = y + h + 8 - lr.height();

    int maxScroll = std::max(0, listContentHeight(list) - lr.height());
    lv.scroll = std::clamp(lv.scroll, 0, maxScroll);
}

void GameMenu::activate(int index)
{
    QList<Item> list = items();
    if (index < 0 || index >= list.size()) return;
    const Item& item = list[index];
    if (!selectable(item)) return;

    switch (item.kind)
    {
    case Item::Resume:
        emit closeRequested();
        break;

    case Item::Submenu:
    {
        Level lv{item.menu, item.text, 0, 0};
        QList<Item> sub = itemsFor(lv);
        lv.current = 0;
        for (int i = 0; i < sub.size(); i++)
            if (selectable(sub[i])) { lv.current = i; break; }
        stack.append(lv);
        hover = -1;
        update();
        break;
    }

    case Item::Action:
        if (item.action->isCheckable())
        {
            // toggles and radio choices apply in place, like a settings page
            item.action->trigger();
            update();
        }
        else
        {
            emit actionChosen(item.action);
        }
        break;

    default:
        break;
    }
}

void GameMenu::back()
{
    if (stack.size() > 1)
    {
        stack.removeLast();
        hover = -1;
        update();
    }
    else
    {
        emit closeRequested();
    }
}

void GameMenu::keyPressEvent(QKeyEvent* event)
{
    switch (event->key())
    {
    case Qt::Key_Up:
        moveSelection(-1);
        break;
    case Qt::Key_Down:
        moveSelection(1);
        break;
    case Qt::Key_PageUp:
        for (int i = 0; i < 5; i++) moveSelection(-1);
        break;
    case Qt::Key_PageDown:
        for (int i = 0; i < 5; i++) moveSelection(1);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        activate(stack.last().current);
        break;
    case Qt::Key_Right:
    {
        QList<Item> list = items();
        int cur = stack.last().current;
        if (cur >= 0 && cur < list.size() && list[cur].kind == Item::Submenu)
            activate(cur);
        break;
    }
    case Qt::Key_Left:
        if (stack.size() > 1) back();
        break;
    case Qt::Key_Escape:
    case Qt::Key_Backspace:
        back();
        break;
    default:
        break;
    }
    // swallow everything so keys don't reach the emulator behind us
    event->accept();
}

void GameMenu::mouseMoveEvent(QMouseEvent* event)
{
    int idx = indexAt(event->pos());
    if (idx != hover)
    {
        hover = idx;
        if (idx >= 0) stack.last().current = idx;
        update();
    }
}

void GameMenu::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
    {
        int idx = indexAt(event->pos());
        if (idx >= 0)
        {
            stack.last().current = idx;
            activate(idx);
            return;
        }
        // clicking the breadcrumb goes back
        if (event->pos().y() < kHeaderHeight && stack.size() > 1)
            back();
    }
    else if (event->button() == Qt::RightButton || event->button() == Qt::BackButton)
    {
        back();
    }
}

void GameMenu::wheelEvent(QWheelEvent* event)
{
    QList<Item> list = items();
    Level& lv = stack.last();
    int maxScroll = std::max(0, listContentHeight(list) - listRect().height());
    lv.scroll = std::clamp(lv.scroll - event->angleDelta().y() / 2, 0, maxScroll);
    update();
}

bool GameMenu::focusNextPrevChild(bool next)
{
    for (int i = 0; i < 5; i++) moveSelection(next ? 1 : -1);
    return true;
}

void GameMenu::leaveEvent(QEvent*)
{
    hover = -1;
}

void GameMenu::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // background
    QRadialGradient bg(QPointF(width() * 0.25, height() * 0.35), std::max(width(), height()) * 0.9);
    bg.setColorAt(0, Window.lighter(135));
    bg.setColorAt(1, Window.darker(115));
    p.fillRect(rect(), bg);

    const QRect lr = listRect();
    const bool wide = width() >= 700;

    // left panel: what's running
    if (wide)
    {
        int panelW = lr.left() - 24;
        QRectF panel(0, 0, std::clamp(int(width() * 0.38), 260, 440), height());
        p.fillRect(panel, QColor(0, 0, 0, 60));
        p.setPen(QPen(Border, 1));
        p.drawLine(panel.topRight(), panel.bottomRight());
        Q_UNUSED(panelW);

        const int iconSize = 128;
        QRectF tile(panel.center().x() - (iconSize + 24) / 2.0, height() * 0.5 - iconSize - 40,
                    iconSize + 24, iconSize + 24);
        QLinearGradient tg(tile.topLeft(), tile.bottomRight());
        tg.setColorAt(0, SurfaceHigh);
        tg.setColorAt(1, Surface);
        p.fillPath(rounded(tile, 16), tg);

        QRectF iconRect(tile.center().x() - iconSize / 2.0, tile.center().y() - iconSize / 2.0, iconSize, iconSize);
        if (!gameIcon.isNull())
        {
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);
            p.drawPixmap(iconRect.toRect(), gameIcon);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        }
        else
        {
            p.drawPixmap(iconRect.toRect(), QIcon(":/melon-icon").pixmap(iconSize, iconSize));
        }

        QRectF textR(panel.left() + 28, tile.bottom() + 22, panel.width() - 56, 200);
        QFont tf = font();
        tf.setPixelSize(22);
        tf.setBold(true);
        p.setFont(tf);
        p.setPen(Text);
        QRectF used;
        QString title = gameTitle.isEmpty() ? QString("melonDS") : gameTitle;
        p.drawText(textR, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, title, &used);

        QFont sf = font();
        sf.setPixelSize(14);
        p.setFont(sf);
        p.setPen(TextDim);
        QRectF subR(textR.left(), used.bottom() + 4, textR.width(), 40);
        p.drawText(subR, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, gameSubtitle, &used);

        // status pill
        QFont pf = font();
        pf.setPixelSize(11);
        pf.setBold(true);
        pf.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
        p.setFont(pf);
        QString status = !inGame ? "MENU" : paused ? "PAUSED" : "RUNNING";
        int pw = QFontMetrics(pf).horizontalAdvance(status) + 26;
        QRectF pill(panel.center().x() - pw / 2.0, std::max(used.bottom(), subR.top()) + 16, pw, 24);
        p.fillPath(rounded(pill, 12), inGame ? Accent : Border);
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, status);
    }

    // breadcrumb header
    {
        QFont hf = font();
        hf.setPixelSize(13);
        hf.setBold(true);
        hf.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
        p.setFont(hf);

        QString crumb;
        for (int i = 0; i < stack.size(); i++)
        {
            if (i) crumb += "  ›  ";
            crumb += stack[i].title.toUpper();
        }
        p.setPen(TextDim);
        QRect hr(lr.left() + 4, 0, lr.width(), kHeaderHeight - 14);
        p.drawText(hr, Qt::AlignLeft | Qt::AlignBottom,
                   QFontMetrics(hf).elidedText(crumb, Qt::ElideLeft, hr.width()));
    }

    // items
    QList<Item> list = items();
    Level& lv = stack.last();
    if (lv.current >= list.size()) lv.current = std::max(0, int(list.size()) - 1);

    p.save();
    p.setClipRect(lr.adjusted(-4, 0, 4, 0));

    QFont itemFont = font();
    itemFont.setPixelSize(16);
    QFont shortcutFont = font();
    shortcutFont.setPixelSize(12);

    int y = lr.top() - lv.scroll;
    for (int i = 0; i < list.size(); i++)
    {
        const Item& it = list[i];
        int h = itemHeight(it);
        QRect r(lr.left(), y, lr.width(), h);
        y += h;
        if (r.bottom() < lr.top() || r.top() > lr.bottom()) continue;

        if (it.kind == Item::Separator)
        {
            p.setPen(QPen(Border, 1));
            p.drawLine(QPointF(r.left() + 14, r.center().y() + 0.5), QPointF(r.right() - 14, r.center().y() + 0.5));
            continue;
        }

        const bool enabled = selectable(it);
        const bool current = (i == lv.current) && enabled;

        if (current)
        {
            QRectF hl = QRectF(r).adjusted(0, 3, 0, -3);
            p.fillPath(rounded(hl, 10), SurfaceHigh);
            p.fillPath(rounded(QRectF(hl.left(), hl.top() + 8, 4, hl.height() - 16), 2), Accent);
        }

        QColor textCol = !enabled ? TextDim.darker(150) : (current ? Qt::white : Text);
        QRect textR = r.adjusted(22, 0, -20, 0);

        // right side: submenu arrow, toggle, radio, or shortcut
        int rightW = 0;
        if (it.kind == Item::Submenu)
        {
            QFont af = itemFont;
            af.setPixelSize(20);
            p.setFont(af);
            p.setPen(current ? Accent : TextDim);
            p.drawText(textR, Qt::AlignRight | Qt::AlignVCenter, "›");
            rightW = 24;
        }
        else if (it.kind == Item::Action && it.action->isCheckable())
        {
            bool on = it.action->isChecked();
            bool radio = it.action->actionGroup() && it.action->actionGroup()->isExclusive();
            if (radio)
            {
                QRectF c(textR.right() - 18, r.center().y() - 9, 18, 18);
                p.setPen(QPen(on ? Accent : TextDim, 2));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(c.adjusted(1, 1, -1, -1));
                if (on)
                {
                    p.setPen(Qt::NoPen);
                    p.setBrush(Accent);
                    p.drawEllipse(c.adjusted(5, 5, -5, -5));
                }
                rightW = 30;
            }
            else
            {
                QRectF sw(textR.right() - 38, r.center().y() - 11, 38, 22);
                p.setPen(Qt::NoPen);
                p.setBrush(on ? Accent : Border);
                p.drawRoundedRect(sw, 11, 11);
                p.setBrush(enabled ? QColor(Qt::white) : TextDim);
                qreal kx = on ? sw.right() - 19 : sw.left() + 3;
                p.drawEllipse(QRectF(kx, sw.top() + 3, 16, 16));
                rightW = 50;
            }
        }
        else if (it.kind == Item::Action && !it.action->shortcut().isEmpty())
        {
            p.setFont(shortcutFont);
            p.setPen(TextDim);
            QString sc = it.action->shortcut().toString(QKeySequence::NativeText);
            p.drawText(textR, Qt::AlignRight | Qt::AlignVCenter, sc);
            rightW = QFontMetrics(shortcutFont).horizontalAdvance(sc) + 16;
        }

        QFont f = itemFont;
        if (it.kind == Item::Resume) f.setBold(true);
        p.setFont(f);
        p.setPen(it.kind == Item::Resume && !current ? Accent.lighter(115) : textCol);
        QRect labelR = textR.adjusted(0, 0, -rightW, 0);
        p.drawText(labelR, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(f).elidedText(it.text, Qt::ElideRight, labelR.width()));
    }
    p.restore();

    // scroll hints
    int maxScroll = std::max(0, listContentHeight(list) - lr.height());
    if (maxScroll > 0)
    {
        p.setPen(TextDim);
        QFont af = font();
        af.setPixelSize(14);
        p.setFont(af);
        if (lv.scroll > 0)
            p.drawText(QRect(lr.left(), lr.top() - 18, lr.width(), 16), Qt::AlignHCenter, "▲");
        if (lv.scroll < maxScroll)
            p.drawText(QRect(lr.left(), lr.bottom() + 2, lr.width(), 16), Qt::AlignHCenter, "▼");
    }

    // button hints
    {
        QRect bar(0, height() - kHintBarHeight, width(), kHintBarHeight);
        p.fillRect(bar, QColor(0, 0, 0, 70));
        p.setPen(QPen(Border, 1));
        p.drawLine(bar.topLeft(), bar.topRight());

        struct Hint { QString glyph; QColor color; QString text; };
        QList<Hint> hints = {
            {"A", AccentAlt.darker(130), "Select"},
            {"B", Accent.darker(115), stack.size() > 1 ? "Back" : (inGame ? "Resume" : "Close")},
            {"↕", Border.lighter(130), "Move"},
        };

        QFont tf = font();
        tf.setPixelSize(13);
        int x = lr.left() + 4;
        int cy = bar.center().y();
        for (const Hint& h : hints)
        {
            drawButtonGlyph(p, QPointF(x + 11, cy), h.glyph, h.color, font());
            p.setFont(tf);
            p.setPen(Text);
            int tw = QFontMetrics(tf).horizontalAdvance(h.text);
            p.drawText(QRect(x + 28, bar.top(), tw + 4, bar.height()), Qt::AlignVCenter | Qt::AlignLeft, h.text);
            x += 28 + tw + 26;
        }

        p.setFont(tf);
        p.setPen(TextDim);
        p.drawText(QRect(x, bar.top(), bar.right() - x - 20, bar.height()), Qt::AlignVCenter | Qt::AlignRight,
                   "Keyboard: arrows, Enter, Esc");
    }
}
