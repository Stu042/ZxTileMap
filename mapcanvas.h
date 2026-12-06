#pragma once

#include "tileplacement.h"

#include <QtWidgets>
#include <functional>
#include <limits>
#include <optional>

class MapCanvas : public QAbstractScrollArea {
public:
    MapCanvas() {
        setAccessibleName("Tile Map Editor canvas");
        viewport()->setMouseTracking(true);
        connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
            horizontal.offset = qMin(horizontal.maximum, qint64(value) * horizontal.scale);
            viewport()->update();
        });
        connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
            vertical.offset = qMin(vertical.maximum, qint64(value) * vertical.scale);
            viewport()->update();
        });
    }

    std::function<QImage(const TilePlacement &)> image;
    std::function<const TileGroup &()> placements;
    std::function<TileGroup()> brushPreview;
    std::function<void(QPoint, QEvent::Type, Qt::MouseButton)> edit;
    std::function<void(QPoint)> hover;
    QRect selection;
    QRect rectanglePreview;

    QRect bounds() const { return {QPoint(), dimensions}; }

    void setDimensions(QSize size) {
        dimensions = size;
        updateScrollBars();
        viewport()->update();
    }

    void zoom(int steps) {
        zoomAt(steps, viewport()->rect().center());
    }

    void setGridVisible(bool visible) {
        gridVisible = visible;
        viewport()->update();
    }

protected:
    void wheelEvent(QWheelEvent *event) override {
        const int delta = event->angleDelta().y();
        const int pixels = event->pixelDelta().y();
        const int steps = delta ? (delta > 0 ? qMax(1, delta / 120) : qMin(-1, delta / 120))
                                : (pixels > 0) - (pixels < 0);
        if (steps != 0) {
            const QPoint position = event->position().toPoint();
            pointerPosition = position;
            zoomAt(steps, position);
            viewport()->update();
            hover(cellAt(position));
        }
        event->accept();
    }

private:
    bool gridVisible = true;
    void zoomAt(int steps, QPoint anchor) {
        const int previous = extent;
        extent = qBound(6, extent + steps * 4, 94);
        if (extent == previous)
            return;
        const auto rescale = [this, previous](qint64 offset, int position) {
            return qRound64(qreal(offset + position) * extent / previous) - position;
        };
        const qint64 x = rescale(horizontal.offset, anchor.x());
        const qint64 y = rescale(vertical.offset, anchor.y());
        updateScrollBars();
        setScrollOffset(horizontalScrollBar(), horizontal, x);
        setScrollOffset(verticalScrollBar(), vertical, y);
        if (panStart && pointerPosition)
            beginPan(*pointerPosition);
        viewport()->update();
    }

protected:
    bool viewportEvent(QEvent *event) override {
        if (event->type() == QEvent::Enter) {
            pointerPosition = static_cast<QEnterEvent *>(event)->position().toPoint();
            viewport()->update();
        } else if (event->type() == QEvent::Leave) {
            pointerPosition.reset();
            viewport()->update();
        }
        return QAbstractScrollArea::viewportEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override {
        QAbstractScrollArea::resizeEvent(event);
        updateScrollBars();
    }

    void paintEvent(QPaintEvent *event) override {
        QPainter painter(viewport());
        painter.fillRect(event->rect(), palette().base());
        const QRect visible = QRect(cellAt(event->rect().topLeft()),
                                    cellAt(event->rect().bottomRight())).intersected(bounds());
        const auto &map = placements();
        for (int y = visible.top(); y <= visible.bottom(); ++y) {
            for (int x = visible.left(); x <= visible.right(); ++x) {
                const QPoint cell(x, y);
                const QRect rect(pixelAt(cell), QSize(extent, extent));
                const auto placement = map.constFind(cell);
                if (placement != map.cend())
                    painter.drawImage(rect, image(placement.value()));
                if (gridVisible) {
                    painter.setPen(palette().mid().color());
                    painter.drawRect(rect.adjusted(0, 0, -1, -1));
                }
                if (selection.contains(cell)) {
                    QColor highlight = palette().highlight().color();
                    highlight.setAlpha(90);
                    painter.fillRect(rect.adjusted(1, 1, -1, -1), highlight);
                }
            }
        }

        if (panStart || selecting || !brushPreview)
            return;
        const TileGroup brush = brushPreview();
        if (brush.isEmpty())
            return;
        const QSize size = groupSize(brush);
        QRect area = rectanglePreview;
        if (area.isEmpty()) {
            if (!pointerPosition || !viewport()->rect().contains(*pointerPosition))
                return;
            const QPoint anchor = cellAt(*pointerPosition);
            if (!bounds().contains(anchor))
                return;
            const QSize available(dimensions.width() - anchor.x(), dimensions.height() - anchor.y());
            area = QRect(anchor, size.boundedTo(available));
        }

        const QRect preview = area.intersected(visible);
        painter.setPen(QPen(palette().highlight().color(), 1, Qt::DashLine));
        for (int y = preview.top(); y <= preview.bottom(); ++y) {
            for (int x = preview.left(); x <= preview.right(); ++x) {
                const QPoint offset((x - area.left()) % size.width(), (y - area.top()) % size.height());
                const auto tile = brush.constFind(offset);
                if (tile == brush.cend())
                    continue;
                const QRect rect(pixelAt({x, y}), QSize(extent, extent));
                painter.setOpacity(0.7);
                painter.drawImage(rect, image(tile.value()));
                painter.setOpacity(1.0);
                painter.drawRect(rect.adjusted(0, 0, -1, -1));
            }
        }
    }

    void mousePressEvent(QMouseEvent *event) override {
        pointerPosition = event->position().toPoint();
        if (event->button() == Qt::RightButton)
            selecting = true;
        viewport()->update();
        if (event->button() == Qt::MiddleButton) {
            beginPan(*pointerPosition);
            viewport()->setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        if (!panStart)
            edit(cellAt(event->position().toPoint()), event->type(), event->button());
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        const QPoint position = event->position().toPoint();
        const QPoint cell = cellAt(position);
        if (!pointerPosition || cellAt(*pointerPosition) != cell)
            viewport()->update();
        pointerPosition = position;
        if (panStart) {
            panTo(position);
            event->accept();
            return;
        }
        hover(cell);
        const auto button = event->buttons().testFlag(Qt::RightButton) ? Qt::RightButton
                          : event->buttons().testFlag(Qt::LeftButton) ? Qt::LeftButton : Qt::NoButton;
        if (button != Qt::NoButton)
            edit(cell, event->type(), button);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        pointerPosition = event->position().toPoint();
        if (event->button() == Qt::RightButton)
            selecting = false;
        viewport()->update();
        if (event->button() == Qt::MiddleButton && panStart) {
            panTo(event->position().toPoint());
            endPan();
            event->accept();
            return;
        }
        if (!panStart)
            edit(cellAt(event->position().toPoint()), event->type(), event->button());
    }

    void hideEvent(QHideEvent *event) override {
        endPan();
        pointerPosition.reset();
        selecting = false;
        QAbstractScrollArea::hideEvent(event);
    }

private:
    QSize dimensions{40, 32};
    int extent = 22;
    std::optional<QPoint> pointerPosition;
    bool selecting = false;
    std::optional<QPoint> panStart;
    struct ScrollAxis {
        qint64 offset = 0;
        qint64 maximum = 0;
        qint64 scale = 1;
        qint64 panStartOffset = 0;
    };
    ScrollAxis horizontal;
    ScrollAxis vertical;

    void beginPan(QPoint position) {
        panStart = position;
        horizontal.panStartOffset = horizontal.offset;
        vertical.panStartOffset = vertical.offset;
    }

    void panTo(QPoint position) {
        const QPoint delta = *panStart - position;
        setScrollOffset(horizontalScrollBar(), horizontal, horizontal.panStartOffset + delta.x());
        setScrollOffset(verticalScrollBar(), vertical, vertical.panStartOffset + delta.y());
        viewport()->update();
        hover(cellAt(position));
    }

    static void setScrollOffset(QScrollBar *bar, ScrollAxis &axis, qint64 offset) {
        const qint64 clamped = qBound(qint64(0), offset, axis.maximum);
        bar->setValue(clamped == axis.maximum ? bar->maximum() : int(clamped / axis.scale));
        axis.offset = clamped;
    }

    void endPan() {
        panStart.reset();
        viewport()->unsetCursor();
    }

    void updateScrollBars() {
        const auto setRange = [this](QScrollBar *bar, ScrollAxis &axis, int cells, int page) {
            const qint64 previous = axis.offset;
            axis.maximum = qMax(qint64(0), qint64(cells) * extent - page);
            // Qt scrollbars use int values. Scale the thumb for very large maps.
            constexpr qint64 limit = std::numeric_limits<int>::max();
            axis.scale = qMax(qint64(1), (axis.maximum + limit - 1) / limit);
            bar->setPageStep(int(qMax(qint64(1), page / axis.scale)));
            bar->setSingleStep(1);
            bar->setRange(0, int((axis.maximum + axis.scale - 1) / axis.scale));
            setScrollOffset(bar, axis, previous);
        };
        setRange(horizontalScrollBar(), horizontal, dimensions.width(), viewport()->width());
        setRange(verticalScrollBar(), vertical, dimensions.height(), viewport()->height());
    }

    QPoint cellAt(QPoint pixel) const {
        const auto cell = [this](qint64 position) {
            const qint64 index = position < 0 ? (position + 1) / extent - 1 : position / extent;
            return int(qBound(qint64(-1), index, qint64(std::numeric_limits<int>::max())));
        };
        return {cell(horizontal.offset + pixel.x()), cell(vertical.offset + pixel.y())};
    }

    QPoint pixelAt(QPoint cell) const {
        return {int(qint64(cell.x()) * extent - horizontal.offset),
                int(qint64(cell.y()) * extent - vertical.offset)};
    }
};
