#pragma once

#include <QStyledItemDelegate>

// Draws host rows as usual, then a small bullet over the bottom-left corner of
// the host's icon when its ping status is known: green when the host answers
// ping, red when it doesn't. The colors come from the active color scheme.
class HostItemDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};
