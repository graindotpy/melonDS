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

#ifndef GAMELIBRARY_H
#define GAMELIBRARY_H

#include <QWidget>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QStyledItemDelegate>

#include <vector>

class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QStackedWidget;
class QStandardItemModel;
class QSortFilterProxyModel;
class QThread;

// What the library knows about one ROM, read from its header and banner.
struct GameEntry
{
    QString path;
    QString title;      // banner title without the publisher line
    QString publisher;  // last banner line, if the banner has more than one
    QString gameCode;   // 4-character code from the header, e.g. CPUE
    QImage icon;        // 32x32 RGBA, null if the ROM has no banner
    bool dsi = false;   // DSi-enhanced or DSi-exclusive
    qint64 size = 0;
};

// Reads the header and banner of a .nds/.dsi file. Only reads the few KB it
// needs, so it is cheap enough to run over a whole folder.
bool readGameEntry(const QString& path, GameEntry& out);

namespace melonDS { struct NDSBanner; }

// Fills icon/title/publisher from an already loaded banner (may be null).
void gameEntryFromBanner(const melonDS::NDSBanner* banner, GameEntry& out);

class GameCardDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit GameCardDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    static QSize cardSize();

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

// The home screen: a grid of the games in the ROM folder, plus a row of
// recently played ones. MainWindow overlays it on the screen panel while no
// game is running.
class GameLibrary : public QWidget
{
    Q_OBJECT

public:
    enum Roles
    {
        PathRole = Qt::UserRole + 1,
        PublisherRole,
        GameCodeRole,
        DSiRole,
        SearchRole,
    };

    explicit GameLibrary(QWidget* parent = nullptr);
    ~GameLibrary();

    QStringList folders() const { return romFolders; }
    void setFolders(const QStringList& folders);
    void setRecent(const QStringList& recent);

    // shows a "Resume" button when the library was opened over a paused game
    void setResumeAvailable(bool available);

    void focusGrid();

signals:
    void launchRequested(const QString& path);
    void openFileRequested();
    void foldersChanged(const QStringList& folders);
    void resumeRequested();
    void menuRequested();

public slots:
    void refresh();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void onChooseFolder();
    void onManageFolders();
    void onActivated(const QModelIndex& index);
    void onContextMenu(const QPoint& pos);
    void onSearchChanged(const QString& text);

private:
    void scanFinished(int generation, std::vector<GameEntry> entries);
    void addFolder(const QString& dir);
    void removeFolder(const QString& dir);
    void rebuildRecent();
    void updateState();
    static void addEntry(QStandardItemModel* model, const GameEntry& entry);

    QStringList romFolders;
    QStringList recentFiles;
    int scanGeneration = 0;
    bool scanning = false;
    QThread* scanThread = nullptr;

    QLabel* folderLabel;
    QLabel* countLabel;
    QLineEdit* searchBox;
    QPushButton* btnResume;
    QStackedWidget* pages;
    QWidget* recentSection;
    QListView* recentView;
    QListView* gridView;
    QLabel* gridTitle;
    QLabel* emptyTitle;
    QLabel* emptyText;
    QStandardItemModel* gamesModel;
    QStandardItemModel* recentModel;
    QSortFilterProxyModel* filterModel;
};

#endif // GAMELIBRARY_H
