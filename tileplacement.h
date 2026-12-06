#pragma once

#include "tile.h"

#include <QMap>
#include <QSize>

struct TilePlacement {
    int id = -1;
    int quarterTurns = 0;
    bool mirrored = false;
    bool rotated = false;
    int miniPalette = -1;

    // The placement mirrors the source horizontally, then rotates it clockwise.
    QPoint sourcePixel(QPoint pixel) const {
        for (int turn = 0; turn < quarterTurns; ++turn)
            pixel = {pixel.y(), tileSize - 1 - pixel.x()};
        if (mirrored)
            pixel.setX(tileSize - 1 - pixel.x());
        return pixel;
    }

    bool mirroredOnAxis(bool horizontal) const {
        const bool oddTurn = quarterTurns % 2;
        const bool flipBoth = quarterTurns >= 2;
        return flipBoth != (mirrored && (horizontal != oddTurn));
    }

    void rotate(int turns) {
        quarterTurns = (quarterTurns + turns + 4) % 4;
    }

    void mirror(bool horizontal) {
        mirrored = !mirrored;
        quarterTurns = ((horizontal ? 4 : 6) - quarterTurns) % 4;
    }
};

using TileGroup = QMap<QPoint, TilePlacement>;

inline QSize groupSize(const TileGroup &group) {
    QSize size(0, 0);
    for (auto it = group.cbegin(); it != group.cend(); ++it) {
        size.setWidth(qMax(size.width(), it.key().x() + 1));
        size.setHeight(qMax(size.height(), it.key().y() + 1));
    }
    return size;
}
