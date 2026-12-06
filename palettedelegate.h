#pragma once

#include <QtWidgets>

class PaletteDelegate : public QStyledItemDelegate {
public:
    static constexpr int primaryColourRole = Qt::UserRole;
    static constexpr int secondaryColourRole = Qt::UserRole + 1;

    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        painter->fillRect(option.rect, index.data(Qt::BackgroundRole).value<QBrush>());
        if (option.state.testFlag(QStyle::State_Selected)) {
            drawBorder(painter, option.rect, Qt::black);
            drawBorder(painter, option.rect.adjusted(2, 2, -2, -2), Qt::white);
        }
        const bool primary = index.data(primaryColourRole).toBool();
        const bool secondary = index.data(secondaryColourRole).toBool();
        if (primary)
            drawBorder(painter, option.rect, Qt::white);
        if (secondary)
            drawBorder(painter, primary ? option.rect.adjusted(2, 2, -2, -2) : option.rect,
                       QColor("#808080"));
    }

private:
    static void drawBorder(QPainter *painter, const QRect &rect, const QColor &colour) {
        painter->save();
        painter->setPen(QPen(colour, 2));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(rect.adjusted(1, 1, -1, -1));
        painter->restore();
    }
};
