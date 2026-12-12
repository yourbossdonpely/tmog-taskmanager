#pragma once

#include <QColor>
#include <QPixmap>
#include <QRectF>
#include <QString>
#include <QWidget>

class QPainter;

namespace tmog::ui {

void drawLineIcon(QPainter &painter,
                  const QString &key,
                  const QRectF &rect,
                  const QColor &color,
                  qreal strokeWidth = 1.5);

// Multicolored icon: the line glyph in a mid grey visible on both dark and
// light rails, with the destination accent clipped over the right portion
// (filled dots take the accent through the overlay pass).
void drawColorIcon(QPainter &painter,
                   const QString &key,
                   const QRectF &rect,
                   const QColor &accent);

// Baked multicolored PNG for a navigation key (:/icons/nav/<key>.png), or a
// null pixmap when the asset is missing (callers fall back to line icons).
QPixmap colorIconPixmap(const QString &key);

class LineIcon : public QWidget
{
    Q_OBJECT

public:
    explicit LineIcon(const QString &key = QStringLiteral("summary"), QWidget *parent = nullptr);

    void setIconKey(const QString &key);
    void setColor(const QColor &color);
    void setIconSize(int pixels);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_key;
    QColor m_color;
    int m_size = 22;
};

} // namespace tmog::ui
