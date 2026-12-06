#pragma once

#include <QtWidgets>
#include <functional>
#include <utility>

class TileLibrary : public QListWidget {
public:
    explicit TileLibrary(const QString &type) : type(type) {
        setDragDropMode(QAbstractItemView::DragOnly);
    }

    void enableSlotCopy(std::function<void(int, int)> copy) {
        copySlot = std::move(copy);
        setDragDropMode(QAbstractItemView::DragDrop);
        viewport()->setAcceptDrops(true);
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (copySlot && event->source() == this)
            event->acceptProposedAction();
    }

    void dragMoveEvent(QDragMoveEvent *event) override {
        if (copySlot && event->source() == this && itemAt(event->position().toPoint()))
            event->acceptProposedAction();
        else
            event->ignore();
    }

    void dropEvent(QDropEvent *event) override {
        if (!copySlot || event->source() != this)
            return;
        const int destination = row(itemAt(event->position().toPoint()));
        if (destination >= 0) {
            copySlot(event->mimeData()->data(type).toInt(), destination);
            event->acceptProposedAction();
        }
    }

    void startDrag(Qt::DropActions) override {
        if (currentRow() < 0)
            return;
        QDrag drag(this);
        auto *mime = new QMimeData;
        mime->setData(type, QByteArray::number(currentRow()));
        drag.setMimeData(mime);
        drag.setPixmap(currentItem()->icon().pixmap(48));
        drag.exec(Qt::CopyAction);
    }

private:
    QString type;
    std::function<void(int, int)> copySlot;
};
