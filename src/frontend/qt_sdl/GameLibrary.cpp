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
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QListWidget>
#include <QSet>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cstring>

#include "GameLibrary.h"
#include "Theme.h"
#include "NDS_Header.h"

using namespace melonDS;
using Theme::Colors::Window;
using Theme::Colors::Surface;
using Theme::Colors::SurfaceHigh;
using Theme::Colors::Border;
using Theme::Colors::Text;
using Theme::Colors::TextDim;
using Theme::Colors::Accent;
using Theme::Colors::AccentAlt;

namespace
{

const QStringList kRomFilters = {"*.nds", "*.dsi", "*.srl", "*.ids"};
const int kMaxScannedFiles = 5000;
const int kMaxRecent = 6;

// decodes the 4bpp tiled 32x32 banner icon, same as EmuInstance::romIcon
QImage decodeIcon(const u8 (&data)[512], const u16 (&palette)[16])
{
    QImage img(32, 32, QImage::Format_RGBA8888);
    u32 pal[16];
    for (int i = 0; i < 16; i++)
    {
        u8 r = ((palette[i] >> 0)  & 0x1F) * 255 / 31;
        u8 g = ((palette[i] >> 5)  & 0x1F) * 255 / 31;
        u8 b = ((palette[i] >> 10) & 0x1F) * 255 / 31;
        u8 a = i ? 255 : 0;
        pal[i] = r | (g << 8) | (b << 16) | (a << 24);
    }

    int count = 0;
    for (int ytile = 0; ytile < 4; ytile++)
    for (int xtile = 0; xtile < 4; xtile++)
    for (int ypixel = 0; ypixel < 8; ypixel++)
    for (int xpixel = 0; xpixel < 8; xpixel++)
    {
        u8 idx = (count & 1) ? (data[count >> 1] >> 4) : (data[count >> 1] & 0xF);
        u32 col = pal[idx];
        u8* dst = img.scanLine(ytile*8 + ypixel) + (xtile*8 + xpixel) * 4;
        memcpy(dst, &col, 4);
        count++;
    }
    return img;
}

QString fallbackTitle(const QString& path)
{
    // "a.zip|b.nds" -> "b"
    QString name = path.section('|', -1);
    return QFileInfo(name).completeBaseName();
}

std::vector<GameEntry> scanFolders(const QStringList& folders)
{
    std::vector<GameEntry> entries;
    QSet<QString> seen; // folders may overlap (one inside another)

    int n = 0;
    for (const QString& folder : folders)
    {
        QDirIterator it(folder, kRomFilters, QDir::Files | QDir::Readable,
                        QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);

        while (it.hasNext() && n < kMaxScannedFiles)
        {
            QString path = it.next();
            QString canon = QFileInfo(path).canonicalFilePath();
            if (seen.contains(canon)) continue;
            seen.insert(canon);
            n++;

            GameEntry entry;
            if (readGameEntry(path, entry))
                entries.push_back(std::move(entry));
        }
    }

    std::sort(entries.begin(), entries.end(), [](const GameEntry& a, const GameEntry& b)
    {
        int c = QString::localeAwareCompare(a.title, b.title);
        if (c != 0) return c < 0;
        return a.path < b.path;
    });
    return entries;
}

QPainterPath roundedRect(const QRectF& r, qreal radius)
{
    QPainterPath p;
    p.addRoundedRect(r, radius, radius);
    return p;
}

}

bool readGameEntry(const QString& path, GameEntry& out)
{
    out = GameEntry();
    out.path = path;
    out.title = fallbackTitle(path);

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;

    out.size = f.size();

    NDSHeader header;
    if (f.read(reinterpret_cast<char*>(&header), sizeof(header)) != sizeof(header))
        return false;

    out.gameCode = QString::fromLatin1(header.GameCode, 4).trimmed();
    if (!out.gameCode.isEmpty() && !out.gameCode.at(0).isPrint())
        out.gameCode.clear();
    out.dsi = (header.UnitCode & 0x02) != 0;

    if (header.BannerOffset == 0 || header.BannerOffset + 0x840 > (u64)out.size)
        return true;

    NDSBanner banner;
    memset(&banner, 0, sizeof(banner));
    if (!f.seek(header.BannerOffset))
        return true;
    qint64 len = f.read(reinterpret_cast<char*>(&banner), sizeof(banner));
    if (len < 0x840)
        return true;

    gameEntryFromBanner(&banner, out);
    return true;
}


void gameEntryFromBanner(const NDSBanner* banner, GameEntry& out)
{
    if (!banner) return;

    out.icon = decodeIcon(banner->Icon, banner->Palette);

    // copy the titles so they're terminated even if the banner is garbage
    char16_t title[129];
    memcpy(title, banner->EnglishTitle, 128 * sizeof(char16_t));
    title[128] = 0;
    QString full = QString::fromUtf16(title).trimmed();
    if (full.isEmpty())
    {
        memcpy(title, banner->JapaneseTitle, 128 * sizeof(char16_t));
        title[128] = 0;
        full = QString::fromUtf16(title).trimmed();
    }

    QStringList lines = full.split('\n', Qt::SkipEmptyParts);
    for (QString& l : lines) l = l.trimmed();
    if (lines.size() >= 2)
    {
        out.publisher = lines.takeLast();
        out.title = lines.join(' ');
    }
    else if (lines.size() == 1)
    {
        out.title = lines[0];
    }
}


// ---- card delegate ---------------------------------------------------------

QSize GameCardDelegate::cardSize()
{
    return QSize(172, 186);
}

QSize GameCardDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const
{
    return cardSize();
}

void GameCardDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    const bool hover = option.state & QStyle::State_MouseOver;
    const bool selected = option.state & QStyle::State_Selected;
    const bool focus = option.state & QStyle::State_HasFocus;

    QRectF card = QRectF(option.rect).adjusted(4, 4, -4, -4);

    // card body
    QColor body = hover || selected ? SurfaceHigh : Surface;
    p->fillPath(roundedRect(card, 12), body);
    if (selected || focus)
    {
        QPen pen(Accent, 2);
        p->setPen(pen);
        p->drawPath(roundedRect(card.adjusted(1, 1, -1, -1), 11));
    }

    // icon tile
    const int iconSize = 96;
    QRectF tile(card.center().x() - (iconSize + 16) / 2.0, card.top() + 12, iconSize + 16, iconSize + 16);
    QLinearGradient grad(tile.topLeft(), tile.bottomRight());
    grad.setColorAt(0, Window.lighter(hover ? 135 : 120));
    grad.setColorAt(1, Window);
    p->fillPath(roundedRect(tile, 10), grad);

    QRect iconRect(int(tile.center().x() - iconSize / 2.0), int(tile.center().y() - iconSize / 2.0),
                   iconSize, iconSize);
    QPixmap icon = index.data(Qt::DecorationRole).value<QPixmap>();
    if (!icon.isNull())
    {
        // keep the pixel art crisp
        p->setRenderHint(QPainter::SmoothPixmapTransform, false);
        p->drawPixmap(iconRect, icon);
    }
    else
    {
        // no banner (archive, homebrew without icon...): draw a cartridge
        QRectF cart = QRectF(iconRect).adjusted(18, 10, -18, -10);
        p->fillPath(roundedRect(cart, 6), Border);
        p->fillPath(roundedRect(QRectF(cart.left() + 8, cart.top() + 8, cart.width() - 16, cart.height() * 0.45), 3),
                    SurfaceHigh);
        QFont f = option.font;
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 1.6);
        p->setFont(f);
        p->setPen(TextDim);
        QString title = index.data(Qt::DisplayRole).toString();
        p->drawText(cart.adjusted(0, cart.height() * 0.45, 0, 0), Qt::AlignCenter, title.left(1).toUpper());
    }

    if (index.data(GameLibrary::DSiRole).toBool())
    {
        QFont f = option.font;
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 0.75);
        p->setFont(f);
        QRectF badge(tile.right() - 34, tile.top() + 6, 28, 16);
        p->fillPath(roundedRect(badge, 8), AccentAlt.darker(140));
        p->setPen(Qt::white);
        p->drawText(badge, Qt::AlignCenter, "DSi");
    }

    // title, up to two lines
    QRectF textArea(card.left() + 10, tile.bottom() + 8, card.width() - 20, card.bottom() - tile.bottom() - 12);
    QFont titleFont = option.font;
    titleFont.setBold(true);
    p->setFont(titleFont);
    QFontMetrics fm(titleFont);

    QString title = index.data(Qt::DisplayRole).toString();
    QString line1 = title, line2;
    if (fm.horizontalAdvance(title) > textArea.width())
    {
        // break at the last space that fits
        int cut = title.length();
        while (cut > 0 && fm.horizontalAdvance(title.left(cut)) > textArea.width()) cut--;
        int space = title.lastIndexOf(' ', cut);
        if (space > 0) cut = space;
        line1 = title.left(cut).trimmed();
        line2 = fm.elidedText(title.mid(cut).trimmed(), Qt::ElideRight, int(textArea.width()));
    }

    p->setPen(Text);
    QRectF r1(textArea.left(), textArea.top(), textArea.width(), fm.height());
    p->drawText(r1, Qt::AlignHCenter | Qt::AlignTop, fm.elidedText(line1, Qt::ElideRight, int(textArea.width())));
    qreal y = r1.bottom();
    if (!line2.isEmpty())
    {
        p->drawText(QRectF(textArea.left(), y, textArea.width(), fm.height()), Qt::AlignHCenter | Qt::AlignTop, line2);
        y += fm.height();
    }

    QString publisher = index.data(GameLibrary::PublisherRole).toString();
    if (!publisher.isEmpty() && line2.isEmpty())
    {
        QFont small = option.font;
        small.setPointSizeF(small.pointSizeF() * 0.9);
        p->setFont(small);
        QFontMetrics sfm(small);
        p->setPen(TextDim);
        p->drawText(QRectF(textArea.left(), y + 1, textArea.width(), sfm.height()), Qt::AlignHCenter | Qt::AlignTop,
                    sfm.elidedText(publisher, Qt::ElideRight, int(textArea.width())));
    }

    p->restore();
}


// ---- library widget --------------------------------------------------------

namespace
{

QListView* makeCardView(QWidget* parent, bool horizontal)
{
    auto view = new QListView(parent);
    view->setViewMode(QListView::IconMode);
    view->setMovement(QListView::Static);
    view->setResizeMode(QListView::Adjust);
    view->setUniformItemSizes(true);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setMouseTracking(true);
    view->setGridSize(GameCardDelegate::cardSize());
    view->setItemDelegate(new GameCardDelegate(view));
    view->setFrameShape(QFrame::NoFrame);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->verticalScrollBar()->setSingleStep(24);
    view->setAttribute(Qt::WA_MacShowFocusRect, false);
    if (horizontal)
    {
        view->setFlow(QListView::LeftToRight);
        view->setWrapping(false);
        view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        view->setFixedHeight(GameCardDelegate::cardSize().height() + 14);
    }
    return view;
}

}

GameLibrary::GameLibrary(QWidget* parent) : QWidget(parent)
{
    setObjectName("GameLibrary");
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);

    // the library always uses the dark look, whatever the app theme is
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Window);
    pal.setColor(QPalette::Base, Window);
    pal.setColor(QPalette::WindowText, Text);
    pal.setColor(QPalette::Text, Text);
    pal.setColor(QPalette::Highlight, Accent);
    pal.setColor(QPalette::PlaceholderText, TextDim);
    setPalette(pal);

    setStyleSheet(QString(R"(
#GameLibrary { background: %1; }
#GameLibrary QLabel { color: %3; background: transparent; }
#libHeader { background: %2; border-bottom: 1px solid %4; }
#libTitle { font-size: 18px; font-weight: 600; }
#libSubtitle, #libCount { color: %5; }
#libSection { color: %5; font-weight: 600; letter-spacing: 1px; }
#libEmptyTitle { font-size: 20px; font-weight: 600; }
#libEmptyText { color: %5; }
#GameLibrary QListView { background: transparent; border: none; outline: none; }
#GameLibrary QLineEdit {
    background: %1; color: %3; border: 1px solid %4; border-radius: 15px;
    padding: 5px 12px; min-width: 150px; selection-background-color: %6;
}
#GameLibrary QLineEdit:focus { border-color: %6; }
#GameLibrary QPushButton {
    background: %7; color: %3; border: 1px solid %4; border-radius: 15px; padding: 6px 14px;
}
#GameLibrary QPushButton:hover { border-color: %6; }
#GameLibrary QPushButton:pressed { background: %1; }
#GameLibrary QPushButton#libPrimary { background: %6; border-color: %6; color: white; font-weight: 600; }
#GameLibrary QPushButton#libPrimary:hover { background: %8; }
#GameLibrary QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
#GameLibrary QScrollBar::handle:vertical { background: %4; border-radius: 3px; min-height: 30px; }
#GameLibrary QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
#GameLibrary QScrollBar::handle:horizontal { background: %4; border-radius: 3px; min-width: 30px; }
#GameLibrary QScrollBar::add-line, #GameLibrary QScrollBar::sub-line { width: 0; height: 0; }
#GameLibrary QScrollBar::add-page, #GameLibrary QScrollBar::sub-page { background: transparent; }
)").arg(Window.name(), Surface.name(), Text.name(), Border.name(), TextDim.name(),
        Accent.name(), SurfaceHigh.name(), Accent.lighter(112).name()));

    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // header
    auto header = new QWidget(this);
    header->setObjectName("libHeader");
    header->setAttribute(Qt::WA_StyledBackground, true);
    auto hl = new QHBoxLayout(header);
    hl->setContentsMargins(18, 12, 18, 12);
    hl->setSpacing(10);

    auto logo = new QLabel(header);
    logo->setPixmap(QIcon(":/melon-icon").pixmap(34, 34));
    hl->addWidget(logo);

    auto titles = new QVBoxLayout();
    titles->setSpacing(0);
    auto title = new QLabel("Game Library", header);
    title->setObjectName("libTitle");
    folderLabel = new QLabel(header);
    folderLabel->setObjectName("libSubtitle");
    folderLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    titles->addWidget(title);
    titles->addWidget(folderLabel);
    hl->addLayout(titles);
    hl->addStretch(1);

    btnResume = new QPushButton("Resume game", header);
    btnResume->setObjectName("libPrimary");
    btnResume->setVisible(false);
    connect(btnResume, &QPushButton::clicked, this, &GameLibrary::resumeRequested);
    hl->addWidget(btnResume);

    auto btnMenu = new QPushButton("Menu", header);
    btnMenu->setToolTip("Settings and everything else (Esc, or Select+Start on a controller)");
    connect(btnMenu, &QPushButton::clicked, this, &GameLibrary::menuRequested);
    hl->addWidget(btnMenu);

    searchBox = new QLineEdit(header);
    searchBox->setPlaceholderText("Search games");
    searchBox->setClearButtonEnabled(true);
    connect(searchBox, &QLineEdit::textChanged, this, &GameLibrary::onSearchChanged);
    hl->addWidget(searchBox);

    auto btnOpen = new QPushButton("Open file…", header);
    btnOpen->setToolTip("Boot a ROM from anywhere on disk");
    connect(btnOpen, &QPushButton::clicked, this, &GameLibrary::openFileRequested);
    hl->addWidget(btnOpen);

    auto btnFolder = new QPushButton("ROM folders…", header);
    btnFolder->setToolTip("Add or remove the folders the library shows");
    connect(btnFolder, &QPushButton::clicked, this, &GameLibrary::onManageFolders);
    hl->addWidget(btnFolder);

    auto btnRefresh = new QPushButton("Refresh", header);
    btnRefresh->setToolTip("Scan the ROM folder again (F5)");
    connect(btnRefresh, &QPushButton::clicked, this, &GameLibrary::refresh);
    hl->addWidget(btnRefresh);

    root->addWidget(header);

    pages = new QStackedWidget(this);
    root->addWidget(pages, 1);

    // page 0: the library itself
    auto content = new QWidget(pages);
    auto cl = new QVBoxLayout(content);
    cl->setContentsMargins(18, 14, 18, 10);
    cl->setSpacing(6);

    recentSection = new QWidget(content);
    auto rl = new QVBoxLayout(recentSection);
    rl->setContentsMargins(0, 0, 0, 6);
    rl->setSpacing(4);
    auto recentTitle = new QLabel("CONTINUE PLAYING", recentSection);
    recentTitle->setObjectName("libSection");
    rl->addWidget(recentTitle);
    recentModel = new QStandardItemModel(this);
    recentView = makeCardView(recentSection, true);
    recentView->setModel(recentModel);
    rl->addWidget(recentView);
    cl->addWidget(recentSection);

    auto gridHeader = new QHBoxLayout();
    gridTitle = new QLabel("ALL GAMES", content);
    gridTitle->setObjectName("libSection");
    countLabel = new QLabel(content);
    countLabel->setObjectName("libCount");
    gridHeader->addWidget(gridTitle);
    gridHeader->addStretch(1);
    gridHeader->addWidget(countLabel);
    cl->addLayout(gridHeader);

    gamesModel = new QStandardItemModel(this);
    filterModel = new QSortFilterProxyModel(this);
    filterModel->setSourceModel(gamesModel);
    filterModel->setFilterRole(SearchRole);
    filterModel->setFilterCaseSensitivity(Qt::CaseInsensitive);
    gridView = makeCardView(content, false);
    gridView->setModel(filterModel);
    cl->addWidget(gridView, 1);

    pages->addWidget(content);

    // page 1: empty / first-run state
    auto empty = new QWidget(pages);
    auto el = new QVBoxLayout(empty);
    el->addStretch(1);
    auto bigLogo = new QLabel(empty);
    bigLogo->setPixmap(QIcon(":/melon-icon").pixmap(96, 96));
    bigLogo->setAlignment(Qt::AlignCenter);
    el->addWidget(bigLogo);
    el->addSpacing(10);
    emptyTitle = new QLabel(empty);
    emptyTitle->setObjectName("libEmptyTitle");
    emptyTitle->setAlignment(Qt::AlignCenter);
    el->addWidget(emptyTitle);
    emptyText = new QLabel(empty);
    emptyText->setObjectName("libEmptyText");
    emptyText->setAlignment(Qt::AlignCenter);
    emptyText->setWordWrap(true);
    el->addWidget(emptyText);
    el->addSpacing(14);
    auto emptyButtons = new QHBoxLayout();
    emptyButtons->addStretch(1);
    auto btnPick = new QPushButton("Choose ROM folder", empty);
    btnPick->setObjectName("libPrimary");
    connect(btnPick, &QPushButton::clicked, this, &GameLibrary::onChooseFolder);
    emptyButtons->addWidget(btnPick);
    auto btnOpen2 = new QPushButton("Open a single file…", empty);
    connect(btnOpen2, &QPushButton::clicked, this, &GameLibrary::openFileRequested);
    emptyButtons->addWidget(btnOpen2);
    emptyButtons->addStretch(1);
    el->addLayout(emptyButtons);
    el->addStretch(2);
    pages->addWidget(empty);

    for (QListView* view : {recentView, gridView})
    {
        connect(view, &QListView::activated, this, &GameLibrary::onActivated);
        connect(view, &QListView::customContextMenuRequested, this, &GameLibrary::onContextMenu);
    }

    updateState();
}

GameLibrary::~GameLibrary()
{
    if (scanThread)
    {
        scanThread->wait();
        delete scanThread;
    }
}

void GameLibrary::setFolders(const QStringList& folders)
{
    QStringList clean;
    for (const QString& f : folders)
        if (!f.isEmpty() && !clean.contains(f)) clean.append(f);

    if (clean == romFolders && (gamesModel->rowCount() > 0 || scanning))
        return;

    romFolders = clean;
    refresh();
}

void GameLibrary::addFolder(const QString& dir)
{
    if (dir.isEmpty() || romFolders.contains(dir)) return;
    romFolders.append(dir);
    refresh();
    emit foldersChanged(romFolders);
}

void GameLibrary::removeFolder(const QString& dir)
{
    if (!romFolders.removeAll(dir)) return;
    refresh();
    emit foldersChanged(romFolders);
}

void GameLibrary::setRecent(const QStringList& recent)
{
    recentFiles = recent;
    rebuildRecent();
    updateState();
}

void GameLibrary::setResumeAvailable(bool available)
{
    btnResume->setVisible(available);
}

void GameLibrary::focusGrid()
{
    QListView* view = recentSection->isVisible() && recentModel->rowCount() ? recentView : gridView;
    view->setFocus();
    if (!view->currentIndex().isValid() && view->model()->rowCount() > 0)
        view->setCurrentIndex(view->model()->index(0, 0));
}

void GameLibrary::refresh()
{
    const int generation = ++scanGeneration;

    QStringList existing;
    for (const QString& f : romFolders)
        if (QDir(f).exists()) existing.append(f);

    if (existing.isEmpty())
    {
        gamesModel->clear();
        scanning = false;
        updateState();
        return;
    }

    scanning = true;
    updateState();

    // a previous scan may still be running: let it finish, its result is
    // dropped because the generation no longer matches
    if (scanThread)
    {
        scanThread->wait();
        delete scanThread;
        scanThread = nullptr;
    }

    QPointer<GameLibrary> self(this);
    scanThread = QThread::create([self, existing, generation]()
    {
        std::vector<GameEntry> entries = scanFolders(existing);
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, generation, entries = std::move(entries)]() mutable
        {
            if (self) self->scanFinished(generation, std::move(entries));
        }, Qt::QueuedConnection);
    });
    scanThread->start();
}

void GameLibrary::addEntry(QStandardItemModel* model, const GameEntry& e)
{
    auto item = new QStandardItem(e.title);
    if (!e.icon.isNull())
        item->setData(QPixmap::fromImage(e.icon), Qt::DecorationRole);
    item->setData(e.path, PathRole);
    item->setData(e.publisher, PublisherRole);
    item->setData(e.gameCode, GameCodeRole);
    item->setData(e.dsi, DSiRole);
    item->setData(QStringList{e.title, e.publisher, e.gameCode, QFileInfo(e.path).fileName()}.join(' '), SearchRole);

    QString tip = e.title;
    if (!e.publisher.isEmpty()) tip += "\n" + e.publisher;
    if (!e.gameCode.isEmpty()) tip += "\n" + e.gameCode;
    tip += "\n" + QDir::toNativeSeparators(e.path.section('|', 0, 0));
    item->setToolTip(tip);
    item->setEditable(false);
    model->appendRow(item);
}

void GameLibrary::scanFinished(int generation, std::vector<GameEntry> entries)
{
    if (generation != scanGeneration)
        return;

    scanning = false;
    gamesModel->clear();
    for (const GameEntry& e : entries)
        addEntry(gamesModel, e);

    updateState();
}

void GameLibrary::rebuildRecent()
{
    recentModel->clear();

    int n = 0;
    for (const QString& item : recentFiles)
    {
        if (n >= kMaxRecent) break;

        // "archive.zip|member.nds" entries can't be peeked at cheaply, show
        // them with the placeholder art instead
        QString file = item.section('|', 0, 0);
        if (!QFileInfo::exists(file)) continue;

        GameEntry e;
        bool plain = !item.contains('|') &&
            kRomFilters.contains("*." + QFileInfo(file).suffix().toLower());
        if (!plain || !readGameEntry(item, e))
        {
            e = GameEntry();
            e.path = item;
            e.title = fallbackTitle(item);
        }
        e.path = item;
        addEntry(recentModel, e);
        n++;
    }
}

void GameLibrary::updateState()
{
    QString folderText;
    if (romFolders.isEmpty())
        folderText = "No ROM folder chosen";
    else if (romFolders.size() == 1)
        folderText = QDir::toNativeSeparators(romFolders[0]);
    else
        folderText = QString("%1 ROM folders").arg(romFolders.size());
    folderLabel->setText(folderLabel->fontMetrics().elidedText(folderText, Qt::ElideMiddle, 230));
    QStringList nativeFolders;
    for (const QString& f : romFolders) nativeFolders.append(QDir::toNativeSeparators(f));
    folderLabel->setToolTip(nativeFolders.join('\n'));

    const int total = gamesModel->rowCount();
    const int shown = filterModel->rowCount();
    const bool searching = !searchBox->text().isEmpty();

    if (scanning)
        countLabel->setText("Scanning…");
    else if (searching)
        countLabel->setText(QString("%1 of %2 games").arg(shown).arg(total));
    else
        countLabel->setText(total == 1 ? QString("1 game") : QString("%1 games").arg(total));

    recentSection->setVisible(recentModel->rowCount() > 0 && !searching);
    gridTitle->setText(searching ? "SEARCH RESULTS" : "ALL GAMES");

    bool haveFolder = false;
    for (const QString& f : romFolders)
        if (QDir(f).exists()) haveFolder = true;

    if (!haveFolder && recentModel->rowCount() == 0)
    {
        emptyTitle->setText(romFolders.isEmpty() ? "Welcome to melonDS"
                            : (romFolders.size() == 1 ? "ROM folder not found" : "ROM folders not found"));
        emptyText->setText(romFolders.isEmpty()
            ? "Pick the folder where you keep your DS games and they'll show up here,\n"
              "with their icons and titles. Subfolders are included."
            : QString("%1 doesn't exist any more. Choose another folder.")
                  .arg(romFolders.size() == 1 ? QDir::toNativeSeparators(romFolders[0]) : QString("None of your ROM folders")));
        pages->setCurrentIndex(1);
    }
    else if (haveFolder && !scanning && total == 0 && recentModel->rowCount() == 0)
    {
        emptyTitle->setText("No games found");
        emptyText->setText(romFolders.size() == 1
            ? QString("No .nds or .dsi files in %1.").arg(QDir::toNativeSeparators(romFolders[0]))
            : QString("No .nds or .dsi files in your %1 ROM folders.").arg(romFolders.size()));
        pages->setCurrentIndex(1);
    }
    else
    {
        pages->setCurrentIndex(0);
    }
}

void GameLibrary::onChooseFolder()
{
    QString dir = QFileDialog::getExistingDirectory(this, "Add ROM folder",
                                                    romFolders.isEmpty() ? QDir::homePath() : romFolders.last());
    if (dir.isEmpty())
        return;

    if (romFolders.contains(dir))
        refresh();
    else
        addFolder(dir);
}

void GameLibrary::onManageFolders()
{
    // nothing to manage yet: go straight to picking one
    if (romFolders.isEmpty())
    {
        onChooseFolder();
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("ROM folders");
    dlg.resize(560, 320);

    auto layout = new QVBoxLayout(&dlg);
    auto info = new QLabel("The library shows the games in all of these folders, including subfolders.", &dlg);
    info->setWordWrap(true);
    layout->addWidget(info);

    auto list = new QListWidget(&dlg);
    auto fill = [&]()
    {
        list->clear();
        for (const QString& f : romFolders)
        {
            auto item = new QListWidgetItem(QDir::toNativeSeparators(f), list);
            item->setData(Qt::UserRole, f);
            if (!QDir(f).exists())
                item->setText(item->text() + "   (not found)");
        }
        if (list->count() > 0) list->setCurrentRow(0);
    };
    fill();
    layout->addWidget(list, 1);

    auto buttons = new QHBoxLayout();
    auto btnAdd = new QPushButton("Add folder…", &dlg);
    auto btnRemove = new QPushButton("Remove", &dlg);
    auto btnDone = new QPushButton("Done", &dlg);
    btnDone->setDefault(true);
    buttons->addWidget(btnAdd);
    buttons->addWidget(btnRemove);
    buttons->addStretch(1);
    buttons->addWidget(btnDone);
    layout->addLayout(buttons);

    connect(btnAdd, &QPushButton::clicked, &dlg, [&]()
    {
        onChooseFolder();
        fill();
        list->setCurrentRow(list->count() - 1);
    });
    connect(btnRemove, &QPushButton::clicked, &dlg, [&]()
    {
        QListWidgetItem* item = list->currentItem();
        if (!item) return;
        int row = list->currentRow();
        removeFolder(item->data(Qt::UserRole).toString());
        fill();
        if (list->count() > 0) list->setCurrentRow(std::min(row, list->count() - 1));
    });
    connect(list, &QListWidget::currentRowChanged, &dlg, [&](int row) { btnRemove->setEnabled(row >= 0); });
    connect(btnDone, &QPushButton::clicked, &dlg, &QDialog::accept);

    list->setFocus();
    dlg.exec();
}

void GameLibrary::onActivated(const QModelIndex& index)
{
    if (!index.isValid()) return;
    QString path = index.data(PathRole).toString();
    if (!path.isEmpty())
        emit launchRequested(path);
}

void GameLibrary::onContextMenu(const QPoint& pos)
{
    auto view = qobject_cast<QListView*>(sender());
    if (!view) return;
    QModelIndex index = view->indexAt(pos);
    if (!index.isValid()) return;

    QString path = index.data(PathRole).toString();
    QString file = path.section('|', 0, 0);

    QMenu menu(this);
    QAction* play = menu.addAction("Play");
    QFont bold = play->font();
    bold.setBold(true);
    play->setFont(bold);
    QAction* show = menu.addAction("Show in folder");
    QAction* copy = menu.addAction("Copy path");

    QAction* res = menu.exec(view->viewport()->mapToGlobal(pos));
    if (res == play)
        emit launchRequested(path);
    else if (res == show)
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
    else if (res == copy)
        QApplication::clipboard()->setText(QDir::toNativeSeparators(file));
}

void GameLibrary::onSearchChanged(const QString& text)
{
    filterModel->setFilterFixedString(text.trimmed());
    updateState();
}

void GameLibrary::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_F5)
    {
        refresh();
        return;
    }
    if (event->matches(QKeySequence::Find))
    {
        searchBox->setFocus();
        searchBox->selectAll();
        return;
    }
    if (event->key() == Qt::Key_Escape && !searchBox->text().isEmpty())
    {
        searchBox->clear();
        gridView->setFocus();
        return;
    }
    if (event->key() == Qt::Key_Escape)
    {
        if (btnResume->isVisible()) emit resumeRequested();
        else emit menuRequested();
        return;
    }
    // arrows that a control didn't use move between the header and the rows
    if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Up)
    {
        QWidget* f = focusWidget();
        bool down = event->key() == Qt::Key_Down;
        bool inHeader = f && f != recentView && f != gridView;
        bool recentShown = recentSection->isVisible() && recentModel->rowCount() > 0;

        QListView* to = nullptr;
        if (inHeader && down)
            to = recentShown ? recentView : gridView;
        else if (f == recentView && down)
            to = gridView;
        else if (f == recentView && !down)
            searchBox->setFocus();
        else if (f == gridView && !down)
            to = recentShown ? recentView : nullptr;

        if (f == gridView && !down && !recentShown)
            searchBox->setFocus();

        if (to)
        {
            to->setFocus();
            if (!to->currentIndex().isValid() && to->model()->rowCount() > 0)
                to->setCurrentIndex(to->model()->index(0, 0));
        }
        return;
    }
    // swallow keys so they don't reach the emulator while the library is up
    event->accept();
}
