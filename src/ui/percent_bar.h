#pragma once

#include <QColor>
#include <QStyledItemDelegate>

namespace tmog::ui {

// Renders a background proportion bar behind right-aligned text. The cell's
// fraction comes from Qt::UserRole + 1 (0..1); DisplayRole carries the text.
class PercentBarDelegate : public QStyledItemDelegate
{
public:
    explicit PercentBarDelegate(QObject *parent = nullptr);

    void setAccent(const QColor &color);

protected:
    void paint(QPainter *painter,
               const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

private:
    QColor m_accent;
};

} // namespace tmog::ui
