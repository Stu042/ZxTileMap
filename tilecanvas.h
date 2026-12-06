#pragma once

#include "tileplacement.h"

#include <QtWidgets>
#include <functional>
#include <optional>

class TileCanvas : public QWidget {
public:
    int pixelSize() const { return zoomPixelSize; }
    int tileExtent() const { return tileSize * pixelSize(); }
    int margin() const { return tileExtent(); }

    void setPixelSize(int size) {
        zoomPixelSize = size;
        setMinimumSize(sizeHint());
        updateGeometry();
        update();
    }

    TileCanvas() {
        setAcceptDrops(true);
        setAccessibleName("Tile Editor canvas");
    }

    const TileGroup *layout = nullptr;
    std::optional<QPoint> selectedPlacement;
    std::function<QColor(const TilePlacement &, QPoint)> colour;
    std::function<void(QPoint)> togglePlacement;
    std::function<void(QPoint, QPoint)> copyPlacement;
    std::function<void(int, QPointF)> zoomAt;
    std::function<void(QWheelEvent *)> scrollWheel;
    std::function<void(QPoint, Qt::MouseButton, bool)> editPixel;
    std::function<TileGroup(const QMimeData *, QPoint)> snapTiles;
    std::function<void(const TileGroup &)> addTiles;

    QPoint contentOrigin() const {
        const QSize content = contentSize();
        return {(width() - content.width()) / 2, (height() - content.height()) / 2};
    }

    QSize sizeHint() const override {
        return contentSize() + QSize(2 * margin(), 2 * margin());
    }

    void setGridVisible(bool visible) {
        gridVisible = visible;
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override {
        QPainter painter(this);
        painter.fillRect(event->rect(), palette().base());
        const QPoint contentStart = contentOrigin();
        for (auto it = layout->cbegin(); it != layout->cend(); ++it) {
            const QPoint origin = it.key() * tileExtent() + contentStart;
            const QRect bounds(origin, QSize(tileExtent(), tileExtent()));
            if (!bounds.intersects(event->rect()))
                continue;
            for (int y = 0; y < tileSize; ++y) {
                for (int x = 0; x < tileSize; ++x) {
                    const QRect cell(origin + QPoint(x, y) * pixelSize(), QSize(pixelSize(), pixelSize()));
                    painter.fillRect(cell, colour(it.value(), {x, y}));
                    if (gridVisible) {
                        painter.setPen(QColor(128, 128, 128, 100));
                        painter.drawRect(cell.adjusted(0, 0, -1, -1));
                    }
                }
            }
            if (gridVisible) {
                painter.setPen(palette().mid().color());
                painter.drawRect(bounds.adjusted(0, 0, -1, -1));
            }
            if (selectedPlacement == it.key()) {
                painter.setPen(QPen(palette().highlight().color(), 3));
                painter.drawRect(bounds.adjusted(2, 2, -2, -2));
            }
        }
        painter.setPen(QPen(palette().highlight().color(), 3, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        for (auto it = preview.cbegin(); it != preview.cend(); ++it) {
            const QPoint origin = it.key() * tileExtent() + contentStart;
            painter.drawRect(QRect(origin, QSize(tileExtent(), tileExtent())).adjusted(2, 2, -2, -2));
        }
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::MiddleButton) {
            middlePressTile = tileAt(event->position());
            event->accept();
        } else if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton)
            editPixel(pixelAt(event->position()), event->button(), true);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() != Qt::MiddleButton || !middlePressTile)
            return;

        const QPoint source = *middlePressTile;
        middlePressTile.reset();
        const QPoint destination = tileAt(event->position());
        if (source == destination)
            togglePlacement(source);
        else
            copyPlacement(source, destination);
        event->accept();
    }

    void wheelEvent(QWheelEvent *event) override {
        const int delta = event->angleDelta().y();
        if (delta != 0 && layout->contains(tileAt(event->position()))) {
            zoomAt(delta, event->position());
            event->accept();
        } else {
            scrollWheel(event);
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (event->buttons().testFlag(Qt::LeftButton))
            editPixel(pixelAt(event->position()), Qt::LeftButton, false);
        else if (event->buttons().testFlag(Qt::RightButton))
            editPixel(pixelAt(event->position()), Qt::RightButton, false);
    }

    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasFormat("application/x-zxtilemap-tile") ||
            event->mimeData()->hasFormat("application/x-zxtilemap-group")) {
            preview = snappedAt(event->mimeData(), event->position());
            update();
            event->acceptProposedAction();
        }
    }

    void dragMoveEvent(QDragMoveEvent *event) override {
        preview = snappedAt(event->mimeData(), event->position());
        update();
        event->acceptProposedAction();
    }

    void dragLeaveEvent(QDragLeaveEvent *) override {
        preview.clear();
        update();
    }

    void dropEvent(QDropEvent *event) override {
        preview.clear();
        const auto placements = snappedAt(event->mimeData(), event->position());
        if (!placements.isEmpty()) {
            addTiles(placements);
            event->acceptProposedAction();
        }
        update();
    }

private:
    bool gridVisible = true;
    int zoomPixelSize = 22;
    std::optional<QPoint> middlePressTile;
    TileGroup preview;

    QSize contentSize() const {
        QSize size(1, 1);
        if (layout) {
            for (auto it = layout->cbegin(); it != layout->cend(); ++it) {
                size.setWidth(qMax(size.width(), it.key().x() + 1));
                size.setHeight(qMax(size.height(), it.key().y() + 1));
            }
        }
        return size * tileExtent();
    }

    QPoint tileAt(QPointF point) const {
        const QPointF relative = point - contentOrigin();
        return {qFloor(relative.x() / tileExtent()), qFloor(relative.y() / tileExtent())};
    }

    TileGroup snappedAt(const QMimeData *mime, QPointF position) const {
        return snapTiles(mime, position.toPoint() - contentOrigin());
    }

    QPoint pixelAt(QPointF point) const {
        const QPointF relative = point - contentOrigin();
        return {qFloor(relative.x() / pixelSize()), qFloor(relative.y() / pixelSize())};
    }
};
