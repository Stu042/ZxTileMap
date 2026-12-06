#pragma once

#include <QPoint>
#include <array>

inline constexpr int tileSize = 8;

struct Tile {
    std::array<std::array<int, tileSize>, tileSize> pixels{};
    int miniPalette = 0;
};

inline bool operator<(QPoint a, QPoint b) {
    return a.y() == b.y() ? a.x() < b.x() : a.y() < b.y();
}
