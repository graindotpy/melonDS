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

#include <QApplication>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

#include "Theme.h"

namespace Theme
{

const char* const kDarkThemeName = "melonDS Dark";

bool isDarkTheme(const QString& name)
{
    return name.compare(kDarkThemeName, Qt::CaseInsensitive) == 0;
}

static QPalette darkPalette()
{
    using namespace Colors;

    QPalette p;
    p.setColor(QPalette::Window, Window);
    p.setColor(QPalette::WindowText, Text);
    p.setColor(QPalette::Base, Surface);
    p.setColor(QPalette::AlternateBase, SurfaceHigh);
    p.setColor(QPalette::ToolTipBase, SurfaceHigh);
    p.setColor(QPalette::ToolTipText, Text);
    p.setColor(QPalette::PlaceholderText, TextDim);
    p.setColor(QPalette::Text, Text);
    p.setColor(QPalette::Button, SurfaceHigh);
    p.setColor(QPalette::ButtonText, Text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Light, Border.lighter(130));
    p.setColor(QPalette::Midlight, Border);
    p.setColor(QPalette::Mid, Border.darker(120));
    p.setColor(QPalette::Dark, Window.darker(130));
    p.setColor(QPalette::Shadow, Qt::black);
    p.setColor(QPalette::Highlight, Accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, Accent.lighter(120));
    p.setColor(QPalette::LinkVisited, Accent);

    const QColor disabled = TextDim.darker(140);
    p.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    p.setColor(QPalette::Disabled, QPalette::Text, disabled);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    p.setColor(QPalette::Disabled, QPalette::Highlight, Border);
    p.setColor(QPalette::Disabled, QPalette::HighlightedText, disabled);
    return p;
}

static QString darkStyleSheet()
{
    using namespace Colors;
    QString css = R"(
QMenuBar { background: %1; border-bottom: 1px solid %3; padding: 2px; }
QMenuBar::item { padding: 5px 10px; border-radius: 6px; background: transparent; }
QMenuBar::item:selected { background: %4; }
QMenu { background: %2; border: 1px solid %3; border-radius: 8px; padding: 6px; }
QMenu::item { padding: 6px 28px 6px 22px; border-radius: 5px; }
QMenu::item:selected { background: %5; color: white; }
QMenu::item:disabled { color: %6; }
QMenu::separator { height: 1px; background: %3; margin: 5px 8px; }
QToolTip { background: %4; color: %7; border: 1px solid %3; padding: 4px 6px; }
QPushButton { background: %4; border: 1px solid %3; border-radius: 6px; padding: 5px 14px; }
QPushButton:hover { border-color: %5; }
QPushButton:pressed { background: %2; }
QPushButton:default { border-color: %5; }
QPushButton:focus { border: 2px solid %5; padding: 4px 13px; }
QCheckBox:focus, QRadioButton:focus { color: %5; }
QSlider:focus, QListView:focus, QTreeView:focus, QTableView:focus { border: 1px solid %5; }
QPushButton:disabled { color: %6; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 6px;
    selection-background-color: %5;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: %5; }
QGroupBox { border: 1px solid %3; border-radius: 8px; margin-top: 14px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: %6; }
QTabWidget::pane { border: 1px solid %3; border-radius: 8px; top: -1px; }
QTabBar::tab { background: transparent; padding: 6px 14px; border-bottom: 2px solid transparent; color: %6; }
QTabBar::tab:selected { color: %7; border-bottom-color: %5; }
QTabBar::tab:hover { color: %7; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: %3; border-radius: 3px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: %6; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: %3; border-radius: 3px; min-width: 30px; }
QScrollBar::handle:horizontal:hover { background: %6; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";
    return css.arg(Window.name(), Surface.name(), Border.name(), SurfaceHigh.name(),
                   Accent.name(), TextDim.name(), Text.name());
}

static bool darkApplied = false;

void apply(const QString& name, const QString& systemStyle)
{
    if (isDarkTheme(name))
    {
        darkApplied = true;
        qApp->setStyle(QStyleFactory::create("Fusion"));
        qApp->setPalette(darkPalette());
        qApp->setStyleSheet(darkStyleSheet());
        return;
    }

    QStyle* style = QStyleFactory::create(name.isEmpty() ? systemStyle : name);
    if (!style) return;

    qApp->setStyle(style);

    // only touch the palette when switching away from the dark theme, so the
    // stock styles look exactly as they did before (e.g. Windows dark mode)
    if (darkApplied)
    {
        darkApplied = false;
        qApp->setStyleSheet(QString());
        qApp->setPalette(style->standardPalette());
    }
}

}
