#include "hostitemdelegate.h"
#include "hosttreemodel.h"
#include "network/pingmonitor.h"

#include <QApplication>
#include <QPainter>
#include <QStyle>
#include <QWidget>

#include <KColorScheme>

#include <algorithm>

void HostItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyledItemDelegate::paint(painter, option, index);

    const QVariant value = index.data(HostTreeModel::PingStatusRole);
    if (!value.isValid()) {
        return;
    }
    const auto status = PingMonitor::Status(value.toInt());
    if (status == PingMonitor::Status::Unknown) {
        return;
    }

    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    if (!opt.features.testFlag(QStyleOptionViewItem::HasDecoration)) {
        return;
    }
    const QWidget *widget = opt.widget;
    const QStyle *style = widget ? widget->style() : QApplication::style();
    const QRect icon = style->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, widget);
    if (icon.isEmpty()) {
        return;
    }

    const QPalette::ColorGroup group = opt.state.testFlag(QStyle::State_Active) ? QPalette::Active : QPalette::Inactive;
    const KColorScheme scheme(group, KColorScheme::View);
    const QColor fill = scheme.foreground(status == PingMonitor::Status::Reachable ? KColorScheme::PositiveText : KColorScheme::NegativeText).color();
    // A ring in the row's background color keeps the bullet visible on any icon.
    const bool selected = opt.state.testFlag(QStyle::State_Selected);
    const QColor ring = opt.palette.color(group, selected ? QPalette::Highlight : QPalette::Base);

    const qreal diameter = std::max(8.0, icon.height() * 0.625);
    // The bullet hangs past the icon's bottom-left corner, but stays inside the
    // row, because the next row's background would cover anything below it.
    const qreal offset = diameter / 3;
    const QRectF row(opt.rect);
    const qreal left = std::max(row.left(), icon.left() - offset);
    const qreal bottom = std::min(row.bottom() + 1, icon.bottom() + 1 + offset);
    const QRectF bullet(left, bottom - diameter, diameter, diameter);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(ring, 1.5));
    painter->setBrush(fill);
    painter->drawEllipse(bullet.adjusted(0.75, 0.75, -0.75, -0.75));
    painter->restore();
}
