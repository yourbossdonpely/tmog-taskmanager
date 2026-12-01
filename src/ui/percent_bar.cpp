#include "ui/percent_bar.h"

#include <QPainter>

namespace tmog::ui {

PercentBarDelegate::PercentBarDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
    , m_accent(QColor("#69e06b"))
{
}

void PercentBarDelegate::setAccent(const QColor &color)
{
    m_accent = color;
}

void PercentBarDelegate::paint(QPainter *painter,
                               const QStyleOptionViewItem &option,
                               const QModelIndex &index) const
{
    painter->save();
    if (option.state & QStyle::State_Selected) {
        painter->fillRect(option.rect, option.palette.highlight());
    }
    const double fraction = qBound(0.0, index.data(Qt::UserRole + 1).toDouble(), 1.0);
    if (fraction > 0.0) {
        QColor bar = m_accent;
        bar.setAlpha(90);
        const int width = qRound(option.rect.width() * fraction);
        painter->fillRect(
            QRect(option.rect.left(), option.rect.top() + 2, width, option.rect.height() - 4), bar);
    }
    painter->setPen(option.palette.text().color());
    painter->drawText(option.rect.adjusted(8, 0, -8, 0),
                     Qt::AlignRight | Qt::AlignVCenter,
                     index.data(Qt::DisplayRole).toString());
    painter->restore();
}

} // namespace tmog::ui
