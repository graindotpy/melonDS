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

#ifndef THEME_H
#define THEME_H

#include <QString>
#include <QColor>

// App-wide look. "melonDS Dark" is our own theme (Fusion + a dark palette and
// a stylesheet); any other non-empty name is a stock Qt style, and an empty
// name means the system default style.
namespace Theme
{

extern const char* const kDarkThemeName;

// Colours shared by the theme and the game library screen.
namespace Colors
{
    const QColor Window      (0x16, 0x18, 0x1d);
    const QColor Surface     (0x1f, 0x22, 0x29);
    const QColor SurfaceHigh (0x2a, 0x2e, 0x37);
    const QColor Border      (0x34, 0x39, 0x44);
    const QColor Text        (0xe8, 0xea, 0xef);
    const QColor TextDim     (0x9a, 0xa1, 0xae);
    const QColor Accent      (0xf2, 0x5f, 0x6a); // melon red
    const QColor AccentAlt   (0x6c, 0xd0, 0x8a); // rind green
}

bool isDarkTheme(const QString& name);

// Applies the named theme to the whole application. systemStyle is the name
// of the style Qt picked at startup, used when name is empty.
void apply(const QString& name, const QString& systemStyle);

}

#endif // THEME_H
