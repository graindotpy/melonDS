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

#include "SoulLinkWindow.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QVBoxLayout>

#include "ControllerNav.h"
#include "EmuInstance.h"

using namespace Vanilla;

namespace
{

constexpr int kRowHeight = 48;
constexpr int kIconSize = 32;
constexpr int kMiddle = 176;        // width of the column between the two players
constexpr int kStat = 28;           // of one IV
constexpr int kPad = 10;
constexpr int kPollMs = 250;

bool isDark(const QPalette& p) { return p.color(QPalette::Window).lightness() < 128; }
QColor good(const QPalette& p) { return isDark(p) ? QColor(0x6c, 0xd0, 0x8a) : QColor(0x1c, 0x7a, 0x3e); }
QColor warn(const QPalette& p) { return isDark(p) ? QColor(0xf0, 0xb4, 0x4c) : QColor(0x9a, 0x5b, 0x00); }
QColor bad(const QPalette& p) { return isDark(p) ? QColor(0xf2, 0x6f, 0x78) : QColor(0xb0, 0x26, 0x30); }
QColor dim(const QPalette& p)
{
    QColor c = p.color(QPalette::WindowText);
    c.setAlphaF(0.65f);
    return c;
}

QFont smaller(QFont f, bool bold = false)
{
    if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 0.85);
    f.setBold(bold);
    return f;
}

QString stateText(const TrackedPair& p, bool party)
{
    switch (p.state)
    {
    case PairState::Together: return p.mine.InParty() ? (party ? "Linked" : "Both in the party") : "Both in the PC";
    case PairState::Split: return p.mine.InParty() ? "Friend's is in the PC" : "Yours is in the PC";
    case PairState::Dead: return "Dead";
    case PairState::Waiting: return p.hasMine ? "Friend has none yet" : "You have none yet";
    case PairState::Several: return "Not linked: more than one";
    case PairState::Unknown: return "Friend not seen yet";
    case PairState::None: return "Can't be linked";
    }
    return {};
}

// One pair: ours on the left, the friend's on the right, and in between what
// they have to do with each other
class PairRow : public QWidget
{
public:
    PairRow(TrackedPair which, bool inPartyList) : pair(std::move(which)), party(inPartyList)
    {
        setFixedHeight(kRowHeight);
        setMinimumWidth(2 * (kPad + kIconSize + 6 + 110 + 6 * kStat + kPad) + kMiddle);
        setAccessibleName(describe(pair.hasMine, pair.mine, pair.mineMissing) + ", " + QString::fromStdString(pair.place) + ", "
            + stateText(pair, party) + ", " + describe(pair.hasTheirs, pair.theirs, pair.theirsMissing));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        const QPalette& colors = palette();
        const bool split = pair.state == PairState::Split;

        QColor back = split ? warn(colors) : colors.color(QPalette::WindowText);
        back.setAlphaF(split ? 0.16f : 0.05f);
        g.setPen(split ? QPen(warn(colors), 1) : QPen(Qt::NoPen));
        g.setBrush(back);
        g.drawRoundedRect(QRectF(rect()).adjusted(0.5, 1.5, -0.5, -1.5), 6, 6);

        const int side = (width() - kMiddle) / 2;
        drawMon(g, QRect(0, 0, side, height()), pair.hasMine, pair.mine, pair.mineMissing);
        drawMon(g, QRect(width() - side, 0, side, height()), pair.hasTheirs, pair.theirs, pair.theirsMissing);

        const QRect middle(side, 0, width() - 2 * side, height());
        const QString place = QString::fromStdString(pair.place), state = stateText(pair, party);
        QColor color = dim(colors);
        if (split) color = warn(colors);
        else if (pair.state == PairState::Dead) color = bad(colors);
        else if (pair.state == PairState::Together) color = good(colors);
        const QFont big = bolder(font()), small = smaller(font(), split);
        const QRect top(middle.left(), 5, middle.width(), 20), bottom(middle.left(), 25, middle.width(), 17);
        if (place.isEmpty()) line(g, middle, Qt::AlignCenter, small, color, state);
        else
        {
            line(g, top, Qt::AlignCenter, big, colors.color(QPalette::WindowText), place);
            line(g, bottom, Qt::AlignCenter, small, color, state);
        }
    }

private:
    static QFont bolder(QFont f) { f.setBold(true); return f; }

    static QString nameOf(const TrackedPokemon& mon)
    {
        if (mon.egg) return "Egg";
        const QString name = QString::fromStdString(mon.name), species = QString::fromStdString(mon.speciesName);
        return name.isEmpty() || !name.compare(species, Qt::CaseInsensitive) ? (species.isEmpty() ? name : species) : name;
    }

    static QString whereOf(const TrackedPokemon& mon)
    {
        QStringList parts;
        if (mon.level) parts << QString("Lv %1").arg(mon.level);
        const QString species = QString::fromStdString(mon.speciesName);
        if (!mon.egg && !species.isEmpty() && nameOf(mon) != species) parts << species;
        if (mon.dead && mon.InParty()) parts << "dead";
        if (!mon.InParty()) parts << (mon.details ? QString("PC box %1").arg(mon.box + 1) : QString("PC"));
        return parts.join(", ");
    }

    static QString missingText(Missing why)
    {
        switch (why)
        {
        case Missing::NoCatch: return "No catch";
        case Missing::Died: return "Died";
        case Missing::Lost: return "Lost";
        default: return "Nothing yet";
        }
    }

    static QString describe(bool has, const TrackedPokemon& mon, Missing why)
    {
        if (!has) return missingText(why);
        QString text = nameOf(mon) + " " + whereOf(mon);
        if (mon.details)
            for (int iv : mon.ivs) text += " " + QString::number(iv);
        return text;
    }

    void line(QPainter& g, const QRect& where, int align, const QFont& f, const QColor& color, const QString& text)
    {
        g.setFont(f);
        g.setPen(color);
        g.drawText(where, align | Qt::TextSingleLine, QFontMetrics(f).elidedText(text, Qt::ElideRight, where.width()));
    }

    void drawMon(QPainter& g, const QRect& area, bool has, const TrackedPokemon& mon, Missing why)
    {
        const QPalette& colors = palette();
        const QColor text = colors.color(QPalette::WindowText);
        if (!has)
        {
            // nothing belongs there if it can't be linked
            if (pair.state != PairState::None && pair.state != PairState::Several && pair.state != PairState::Unknown)
                line(g, area, Qt::AlignCenter, smaller(font()), dim(colors), missingText(why));
            return;
        }

        // In the list of parties, one that is in the PC is only there for its partner
        const bool faint = mon.dead || (party && !mon.InParty());
        g.save();
        if (faint) g.setOpacity(0.55);

        const QRect icon(area.left() + kPad, (height() - kIconSize) / 2 - 2, kIconSize, kIconSize);
        if (mon.icon && mon.icon->size() == 32 * 32)
        {
            QImage image(32, 32, QImage::Format_ARGB32);
            for (int y = 0; y < 32; y++)
            {
                for (int x = 0; x < 32; x++)
                {
                    const melonDS::u16 c = (*mon.icon)[y * 32 + x];
                    const auto part = [c](int shift) { const int v = c >> shift & 31; return v << 3 | v >> 2; };
                    image.setPixelColor(x, y, c & 0x8000 ? QColor(part(0), part(5), part(10)) : QColor(0, 0, 0, 0));
                }
            }
            // sharp, unless the screen's scale would make some pixels wider than others
            const qreal scale = devicePixelRatioF();
            g.setRenderHint(QPainter::SmoothPixmapTransform, scale != (int)scale);
            g.drawImage(icon, image);
        }

        const int stats = area.right() - kPad - 6 * kStat;
        const QRect words(icon.right() + 7, 0, stats - icon.right() - 11, height());
        line(g, QRect(words.left(), 5, words.width(), 20), Qt::AlignLeft | Qt::AlignVCenter, bolder(font()), text,
            nameOf(mon) + (mon.shiny ? QString(" ") + QChar(0x2605) : QString()));
        const bool here = pair.state == PairState::Split && !mon.InParty();
        line(g, QRect(words.left(), 25, words.width(), 17), Qt::AlignLeft | Qt::AlignVCenter, smaller(font()),
            here ? warn(colors) : dim(colors), whereOf(mon));

        static const char* const names[6] = {"HP", "Atk", "Def", "SpA", "SpD", "Spe"};
        for (int i = 0; i < 6; i++)
        {
            const int left = stats + i * kStat;
            const bool best = mon.details && mon.ivs[i] == 31;
            line(g, QRect(left, 6, kStat, 15), Qt::AlignCenter, smaller(font()), dim(colors), names[i]);
            line(g, QRect(left, 23, kStat, 18), Qt::AlignCenter, best ? bolder(font()) : font(), best ? good(colors) : text,
                mon.details ? QString::number(mon.ivs[i]) : QString("?"));
        }
        g.restore();
    }

    TrackedPair pair;
    bool party;
};

QLabel* heading(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    QFont f = label->font();
    f.setBold(true);
    if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 1.2);
    label->setFont(f);
    return label;
}

}

SoulLinkWindow::SoulLinkWindow(EmuInstance* instance) : QWidget(nullptr, Qt::Window), emuInstance(instance)
{
    setWindowTitle("Soul Link Tracker");
    // the game goes on next to it, and closing the game's window still ends melonDS
    setAttribute(Qt::WA_QuitOnClose, false);
    setProperty(kSessionWindow, true);

    QVBoxLayout* all = new QVBoxLayout(this);
    status = new QLabel(this);
    status->setWordWrap(true);
    status->setIndent(kPad);
    all->addWidget(status);
    notice = new QLabel(this);
    notice->setWordWrap(true);
    notice->setIndent(kPad);
    all->addWidget(notice);

    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    content = new QWidget(scroll);
    QVBoxLayout* page = new QVBoxLayout(content);
    page->setContentsMargins(0, 0, 4, 0);

    // each above its own side of the rows
    QHBoxLayout* columns = new QHBoxLayout();
    columns->setSpacing(0);
    columns->setContentsMargins(kPad, 0, 0, 0);
    columns->addWidget(heading("Your party", content), 1);
    columns->addSpacing(kMiddle);
    columns->addWidget(heading("Friend's party", content), 1);
    page->addLayout(columns);
    partyList = new QVBoxLayout();
    partyList->setSpacing(2);
    page->addLayout(partyList);

    page->addSpacing(14);
    QLabel* pairs = heading("All pairs, and where they were met", content);
    pairs->setIndent(kPad);
    page->addWidget(pairs);
    pairList = new QVBoxLayout();
    pairList->setSpacing(2);
    page->addLayout(pairList);
    page->addStretch(1);

    scroll->setWidget(content);
    all->addWidget(scroll, 1);
    resize(900, 720);

    show(TrackerView(), "");
    if (!emuInstance) return;
    connect(&timer, &QTimer::timeout, this, &SoulLinkWindow::refresh);
    timer.start(kPollMs);
    refresh();
}

void SoulLinkWindow::refresh()
{
    VanillaHost& host = emuInstance->getVanilla();
    QString idle;
    if (!host.link.IsGame()) idle = "Open the original Pokemon Platinum (US, Rev 1) to see your soul link here.";
    else if (!host.link.On(VP_ID_RULES)) idle = "The soul link rules are off. Switch them on under System > Platinum features, then reset the game.";
    else idle = "Load your save to see your soul link here.";

    if (!host.Tracked(seen, view) && idle == idleText) return;
    idleText = idle;
    show(view, idle);
}

void SoulLinkWindow::show(const TrackerView& view, const QString& idle)
{
    content->setVisible(view.playing);
    notice->setVisible(view.playing);
    if (!view.playing)
    {
        status->setText(idle);
        return;
    }

    switch (view.other)
    {
    case FriendState::Nobody: status->setText("Your friend isn't connected. Their Pokemon show up here once they are."); break;
    case FriendState::Away: status->setText("Your friend isn't connected. This is what they had when you last saw them."); break;
    case FriendState::Waiting: status->setText("Your friend is connected. The rules start when you both have Poke Balls."); break;
    case FriendState::Linked: status->setText("You and your friend are linked."); break;
    case FriendState::Stranger: status->setText("This save can't be linked with the other player's save, so only your side is shown."); break;
    case FriendState::Crowd: status->setText("The rules are for two players, so only your side is shown while there are more."); break;
    }
    if (!view.otherDetails)
        status->setText(status->text() + " Their melonDS is an older version that doesn't send levels, IVs or Pokemon that can't be linked.");

    int split = 0;
    for (const TrackedPair& p : view.pairs) split += p.state == PairState::Split;
    QPalette colors = palette();
    colors.setColor(QPalette::WindowText, split ? warn(colors) : good(colors));
    notice->setPalette(colors);
    QFont bold = font();
    bold.setBold(true);
    notice->setFont(bold);
    notice->setText(split == 1 ? QString("1 pair doesn't match: one is in a party, the other in a PC.")
        : split ? QString("%1 pairs don't match: one is in a party, the other in a PC.").arg(split)
        : QString("No mismatches."));
    notice->setVisible(view.HasFriend());

    content->setUpdatesEnabled(false);
    fill(partyList, view.party, true, "No Pokemon yet.");
    fill(pairList, view.pairs, false, "Nothing yet. What you catch shows up here with the place it was met.");
    content->setUpdatesEnabled(true);
}

void SoulLinkWindow::fill(QVBoxLayout* list, const std::vector<TrackedPair>& pairs, bool party, const QString& empty)
{
    while (QLayoutItem* item = list->takeAt(0))
    {
        delete item->widget();
        delete item;
    }
    for (const TrackedPair& p : pairs) list->addWidget(new PairRow(p, party));
    if (pairs.empty()) list->addWidget(new QLabel(empty));
}

void SoulLinkWindow::closeEvent(QCloseEvent* event)
{
    QWidget::closeEvent(event);
    emit closed();
}
