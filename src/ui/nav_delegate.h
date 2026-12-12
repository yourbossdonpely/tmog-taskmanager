#pragma once

#include "ui/theme.h"

#include <QRect>
#include <QStyledItemDelegate>

class QTimer;

namespace tmog::ui {

// Rail fit budget: every destination and group header must be visible at the
// minimum window height without scrolling. The pitch shrinks from the 54px
// reference toward a 28px floor (scaled by text size) as the viewport
// shrinks; group headers track at 52% of the destination pitch.
inline int navScaled(int base, int percent)
{
    return qMax(8, (base * percent + 50) / 100);
}

inline int navHeaderPitch(int destinationPitch, int textScalePercent)
{
    return qBound(navScaled(15, textScalePercent),
                  qRound(destinationPitch * 0.52),
                  navScaled(28, textScalePercent));
}

inline int navDestinationPitch(int availableHeight,
                               int destinations,
                               int headers,
                               int textScalePercent)
{
    const int floorPitch = navScaled(28, textScalePercent);
    const int ceilingPitch = navScaled(54, textScalePercent);
    if (destinations <= 0) {
        return ceilingPitch;
    }
    const double denom = destinations + headers * 0.52;
    int pitch = qBound(floorPitch,
                       static_cast<int>(availableHeight / denom),
                       ceilingPitch);
    const int hardFloor = navScaled(24, textScalePercent);
    while (pitch > hardFloor
           && destinations * pitch + headers * navHeaderPitch(pitch, textScalePercent)
                  > availableHeight) {
        --pitch;
    }
    return pitch;
}

class NavDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    enum ItemType {
        Header = 0,
        Destination = 1,
    };

    static constexpr int TypeRole = Qt::UserRole + 20;
    static constexpr int IconRole = Qt::UserRole + 21;

    explicit NavDelegate(QObject *parent = nullptr);

    void setTheme(const ThemeTokens &theme, int textScalePercent);

    // Gold sheen sweep on the selected row (right to left, 2s cycle).
    // Disabled when the user prefers reduced motion.
    void setAnimated(bool animated);

    // Row pitches fitted to the rail viewport by MainWindow::fitNavigation.
    // A negative pitch means "use the scaled reference pitch".
    void setPitch(int destinationPitch, int headerPitch)
    {
        m_destinationPitch = destinationPitch;
        m_headerPitch = headerPitch;
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void paint(QPainter *painter,
               const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

private:
    ThemeTokens m_theme;
    int m_textScale = 100;
    int m_destinationPitch = -1;
    int m_headerPitch = -1;
    QTimer *m_animTimer = nullptr;
    qreal m_phase = 0.0;
    bool m_animated = true;
    mutable QRect m_selectedRect;
};

} // namespace tmog::ui
