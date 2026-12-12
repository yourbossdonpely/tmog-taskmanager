#include "ui/nav_delegate.h"

#include "ui/icons.h"

#include <QApplication>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionViewItem>
#include <QTimer>

namespace tmog::ui {

namespace {

int scaled(int base, int percent)
{
    return qMax(8, (base * percent + 50) / 100);
}

} // namespace

NavDelegate::NavDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(33);
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        m_phase += 33.0 / 2000.0;
        if (m_phase >= 1.0) {
            m_phase -= 1.0;
        }
        if (auto *view = qobject_cast<QListWidget *>(this->parent())) {
            if (view->viewport()->isVisible() && m_selectedRect.isValid()) {
                view->viewport()->update(m_selectedRect.adjusted(-2, -2, 2, 2));
            }
        }
    });
    m_animTimer->start();
}

void NavDelegate::setAnimated(bool animated)
{
    if (m_animated == animated) {
        return;
    }
    m_animated = animated;
    if (animated) {
        m_animTimer->start();
    } else {
        m_animTimer->stop();
        if (auto *view = qobject_cast<QListWidget *>(parent())) {
            view->viewport()->update();
        }
    }
}

void NavDelegate::setTheme(const ThemeTokens &theme, int textScalePercent)
{
    m_theme = theme;
    m_textScale = textScalePercent;
}

QSize NavDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const int type = index.data(TypeRole).toInt();
    const int fitted = type == Header ? m_headerPitch : m_destinationPitch;
    const int height = fitted > 0 ? fitted
                                  : (type == Header ? scaled(28, m_textScale)
                                                    : scaled(54, m_textScale));
    return {option.rect.width(), height};
}

void NavDelegate::paint(QPainter *painter,
                        const QStyleOptionViewItem &option,
                        const QModelIndex &index) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setClipRect(option.rect);

    const int type = index.data(TypeRole).toInt();
    const bool selected = option.state & QStyle::State_Selected;
    const bool hovered = option.state & QStyle::State_MouseOver;

    if (type == Header) {
        const QString label = index.data(Qt::DisplayRole).toString();
        QFont font = QApplication::font();
        font.setPixelSize(scaled(10, m_textScale));
        font.setWeight(QFont::DemiBold);
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0.9);
        painter->setFont(font);

        const QRect textRect(option.rect.left() + 26,
                             option.rect.top(),
                             option.rect.width() - 52,
                             option.rect.height());
        const int textWidth = QFontMetrics(font).horizontalAdvance(label);
        const int textY = textRect.center().y() + QFontMetrics(font).ascent() / 2 - 1;
        painter->setPen(m_theme.accent);
        painter->drawText(option.rect.left() + 26, textY, label);

        const int lineStart = option.rect.left() + 26 + textWidth + 12;
        const int lineEnd = option.rect.right() - 22;
        if (lineEnd > lineStart) {
            QColor line = m_theme.line;
            line.setAlpha(170);
            painter->setPen(QPen(line, 1.0));
            painter->drawLine(lineStart, textRect.center().y(), lineEnd, textRect.center().y());
        }
        painter->restore();
        return;
    }

    const QRectF row = QRectF(option.rect).adjusted(10.0, 1.0, -16.0, -1.0);
    const qreal radius = 12.0;
    if (selected) {
        // Gold selector with a sheen sweeping right to left every 2 seconds.
        m_selectedRect = row.toRect();
        QPainterPath pill;
        pill.addRoundedRect(row, radius, radius);
        QLinearGradient gold(row.left(), 0.0, row.right(), 0.0);
        gold.setColorAt(0.0, QColor("#a87f24"));
        gold.setColorAt(0.38, QColor("#dcb34a"));
        gold.setColorAt(0.62, QColor("#f2d67c"));
        gold.setColorAt(1.0, QColor("#9a741f"));
        painter->fillPath(pill, gold);
        if (m_animated) {
            const qreal band = row.width() * 0.45;
            const qreal center = row.right() + band * 0.5 - m_phase * (row.width() + band);
            QLinearGradient sheen(center - band * 0.5, 0.0, center + band * 0.5, 0.0);
            sheen.setColorAt(0.0, QColor(255, 255, 255, 0));
            sheen.setColorAt(0.5, QColor(255, 248, 220, 110));
            sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter->save();
            painter->setClipPath(pill);
            painter->fillRect(row, sheen);
            painter->restore();
        }
        painter->setPen(QPen(QColor("#7a5c18"), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->strokePath(pill, QPen(QColor("#7a5c18"), 1.0));
    } else if (hovered) {
        QColor hover = m_theme.text;
        hover.setAlpha(m_theme.dark ? 16 : 10);
        painter->setPen(Qt::NoPen);
        painter->setBrush(hover);
        painter->drawRoundedRect(row, radius, radius);
    }

    const QColor foreground = selected ? QColor("#241a04")
                                       : (hovered ? m_theme.text : m_theme.textMuted);
    const qreal iconSize = 20.0;
    const QRectF iconRect(row.left() + 26.0,
                          row.center().y() - iconSize / 2.0,
                          iconSize,
                          iconSize);
    const QPixmap iconPixmap = colorIconPixmap(index.data(IconRole).toString());
    if (!selected && !iconPixmap.isNull()) {
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawPixmap(iconRect.toRect(), iconPixmap);
    } else {
        // On the gold pill the multicolored PNG turns muddy; a dark glyph
        // stays crisp, like the reference's dark glyph on its white pill.
        drawLineIcon(*painter,
                     index.data(IconRole).toString(),
                     iconRect,
                     selected ? QColor("#241a04")
                              : (hovered ? m_theme.text : m_theme.textMuted),
                     1.45);
    }

    QFont font = QApplication::font();
    font.setPixelSize(scaled(16, m_textScale));
    font.setWeight(QFont::Medium);
    painter->setFont(font);
    painter->setPen(foreground);

    const QRectF textRect(row.left() + 64.0,
                          row.top(),
                          row.width() - 76.0,
                          row.height());
    const QString label = QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(),
                                                        Qt::ElideRight,
                                                        qRound(textRect.width()));
    painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, label);

    if (option.state & QStyle::State_HasFocus) {
        QColor focus = m_theme.accent;
        focus.setAlpha(150);
        painter->setPen(QPen(focus, 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(row.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }

    painter->restore();
}

} // namespace tmog::ui
