#include "ui/summary_page.h"

#include "ui/destination_page.h"
#include "ui/history_chart.h"
#include "ui/percent_bar.h"
#include "ui/icons.h"
#include "ui/reading_style.h"

#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QDateTime>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace tmog::ui {

namespace {

// Shrinks a label font until the text fits, so painted captions never bleed
// into their neighbours at any text scale.
QFont fittedFont(QFont base, const QString &text, int width)
{
    for (int px : {12, 11, 10}) {
        base.setPixelSize(px);
        if (QFontMetrics(base).horizontalAdvance(text) <= width - 8) {
            break;
        }
    }
    return base;
}

int processRowHeight(const QTableWidget *table)
{
    // Clamped: fontMetrics at construction time (pre-stylesheet) can report a
    // stale, oversized line height that would dwarf the rows.
    return qBound(24, table->fontMetrics().height() + 6, 34);
}

} // namespace

class VerticalGauge : public QWidget
{
public:
    explicit VerticalGauge(QWidget *parent = nullptr)
        : QWidget(parent)
        , m_accent(QColor("#70e06a"))
    {
        setMinimumWidth(44);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setReading(const QString &label,
                    const QString &valueText,
                    double fraction,
                    bool available,
                    const QColor &accent)
    {
        m_label = label;
        m_valueText = valueText;
        m_fraction = std::clamp(fraction, 0.0, 1.0);
        m_available = available;
        m_accent = accent;
        setAccessibleName(QStringLiteral("%1 %2").arg(label, valueText));
        update();
    }

    void setAccent(const QColor &color)
    {
        m_accent = color;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        QFont labelBase = font();
        labelBase.setWeight(QFont::DemiBold);
        painter.setFont(fittedFont(labelBase, m_label, width()));
        painter.setPen(m_available ? m_accent : palette().color(QPalette::PlaceholderText));
        painter.drawText(QRectF(0, 2, width(), 18), Qt::AlignHCenter | Qt::AlignTop, m_label);

        const int top = 28;
        const int bottom = height() - 28;
        constexpr int gap = 4;
        const int segmentWidth = qBound(10, width() - 18, 22);
        const int usable = qMax(40, bottom - top);
        // Segments shrink with the card so the gauge fits short windows.
        const int segmentCount = qBound(8, usable / (3 + gap), 26);
        const int segmentHeight =
            qMax(1, (usable - gap * (segmentCount - 1)) / segmentCount);
        const int totalHeight = segmentCount * segmentHeight + gap * (segmentCount - 1);
        const int startY = top + qMax(0, (usable - totalHeight) / 2);
        const int x = (width() - segmentWidth) / 2;
        const int litCount = qRound(m_fraction * segmentCount);

        for (int index = 0; index < segmentCount; ++index) {
            const int y = startY + (segmentCount - 1 - index) * (segmentHeight + gap);
            const QRectF segment(x, y, segmentWidth, segmentHeight);
            const bool lit = m_available && index < litCount;

            if (lit) {
                QColor glow = m_accent;
                glow.setAlpha(38);
                painter.setPen(Qt::NoPen);
                painter.setBrush(glow);
                painter.drawRoundedRect(segment.adjusted(-2, -1, 2, 1), 3, 3);
            }

            QColor color = m_accent;
            color.setAlpha(lit ? 238 : (m_available ? 38 : 16));
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawRoundedRect(segment, 2, 2);
        }

        QFont valueBase = font();
        valueBase.setFamily(QStringLiteral("SF Mono"));
        valueBase.setStyleHint(QFont::Monospace);
        painter.setFont(fittedFont(valueBase, m_valueText, width()));
        painter.setPen(m_available ? m_accent : palette().color(QPalette::PlaceholderText));
        painter.drawText(QRectF(0, height() - 22, width(), 18),
                         Qt::AlignHCenter | Qt::AlignTop,
                         m_valueText);
    }

private:
    QString m_label = QStringLiteral("—");
    QString m_valueText = QStringLiteral("—");
    QColor m_accent;
    double m_fraction = 0.0;
    bool m_available = false;
};

class TaxonomyBar : public QWidget
{
public:
    explicit TaxonomyBar(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedHeight(12);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setTheme(const ThemeTokens &theme)
    {
        m_theme = theme;
        update();
    }

    void setTaxonomy(const MemoryTaxonomy &taxonomy)
    {
        m_taxonomy = taxonomy;
        const bool show = taxonomy.complete && taxonomy.totalBytes > 0;
        setVisible(show);
        if (show) {
            setAccessibleName(
                QStringLiteral("Memory composition: wired %1, apps %2, compressed %3, cached %4, free %5")
                    .arg(formatBytes(taxonomy.wiredBytes),
                         formatBytes(taxonomy.appBytes),
                         formatBytes(taxonomy.compressedBytes),
                         formatBytes(taxonomy.cachedBytes),
                         formatBytes(taxonomy.freeBytes)));
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!m_taxonomy.complete || m_taxonomy.totalBytes == 0) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, 0, width(), height()), 6, 6);
        painter.setClipPath(clip);

        const QColor colors[5] = {
            m_theme.thermal, m_theme.memory, m_theme.energy, m_theme.textMuted, m_theme.panelRaised,
        };
        const QVector<double> fractions = taxonomyFractions(m_taxonomy);
        double cursor = 0.0;
        for (int i = 0; i < 5; ++i) {
            const double start = cursor;
            cursor += fractions.at(i) * width();
            double end = (i == 4) ? width() : cursor - (fractions.at(i) > 0.0 ? 2.0 : 0.0);
            if (end > start) {
                painter.fillRect(QRectF(start, 0, end - start, height()), colors[i]);
            }
        }
        painter.setClipping(false);
        painter.setPen(QPen(m_theme.line, 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(0.5, 0.5, width() - 1.0, height() - 1.0), 6, 6);
    }

private:
    ThemeTokens m_theme = themeById(QStringLiteral("dark"));
    MemoryTaxonomy m_taxonomy;
};

// Single-line label that elides instead of wrapping, so fixed-height cards
// can never clip it. The full text stays available as a tooltip.
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(QWidget *parent = nullptr)
        : QLabel(parent)
    {
        setWordWrap(false);
    }

    void setFullText(const QString &text)
    {
        m_full = text;
        setToolTip(text);
        refresh();
    }

    QSize minimumSizeHint() const override
    {
        return {10, QLabel::minimumSizeHint().height()};
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        refresh();
    }

private:
    void refresh()
    {
        QLabel::setText(fontMetrics().elidedText(m_full, Qt::ElideRight, qMax(0, width())));
    }

    QString m_full;
};

namespace {

QLabel *label(const QString &text, const char *objectName, QWidget *parent)
{
    auto *item = new QLabel(text, parent);
    item->setObjectName(QString::fromLatin1(objectName));
    item->setWordWrap(true);
    return item;
}

QFrame *topPanel(QWidget *parent, QVBoxLayout **layoutOut)
{
    auto *frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("Card"));
    frame->setMinimumHeight(168);
    frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(18, 16, 18, 12);
    layout->setSpacing(6);
    if (layoutOut) {
        *layoutOut = layout;
    }
    return frame;
}

int bandMinimum(QWidget *first, QWidget *second = nullptr, QWidget *third = nullptr)
{
    int result = 0;
    const QWidget *widgets[3] = {first, second, third};
    for (const QWidget *widget : widgets) {
        if (!widget) {
            continue;
        }
        int local = widget->minimumHeight();
        if (const QLayout *layout = widget->layout()) {
            local = qMax(local, layout->totalMinimumSize().height());
        }
        result = qMax(result, local);
    }
    return result;
}

} // namespace

SummaryPage::SummaryPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll = scroll;
    scroll->viewport()->setObjectName(QStringLiteral("ScrollViewport"));
    scroll->viewport()->setAutoFillBackground(false);

    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(22, 0, 16, 10);
    contentLayout->setSpacing(0);

    auto *top = new QHBoxLayout();
    top->setSpacing(12);

    auto *gaugeCard = new QFrame(content);
    gaugeCard->setObjectName(QStringLiteral("Card"));
    gaugeCard->setMinimumHeight(168);
    gaugeCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *gaugeLayout = new QHBoxLayout(gaugeCard);
    gaugeLayout->setContentsMargins(8, 12, 8, 10);
    gaugeLayout->setSpacing(0);
    m_cpuGauge = new VerticalGauge(gaugeCard);
    m_memoryGauge = new VerticalGauge(gaugeCard);
    m_storageGauge = new VerticalGauge(gaugeCard);
    m_pressureGauge = new VerticalGauge(gaugeCard);
    gaugeLayout->addWidget(m_cpuGauge, 1);
    gaugeLayout->addWidget(m_memoryGauge, 1);
    gaugeLayout->addWidget(m_storageGauge, 1);
    gaugeLayout->addWidget(m_pressureGauge, 1);
    m_topBand[0] = gaugeCard;
    top->addWidget(gaugeCard, 264);

    QVBoxLayout *cpuLayout = nullptr;
    auto *cpuCard = topPanel(content, &cpuLayout);
    auto *cpuTop = new QHBoxLayout();
    cpuTop->setSpacing(10);
    auto *cpuTitles = new QVBoxLayout();
    cpuTitles->setSpacing(2);
    cpuTitles->addWidget(label(QStringLiteral("CPU Overview"), "CardTitle", cpuCard));
    cpuTitles->addWidget(label(QStringLiteral("System-wide utilization"), "MetricDetail", cpuCard));
    cpuTop->addLayout(cpuTitles, 1);
    m_cpuState = label(QStringLiteral("WAITING"), "MetricState", cpuCard);
    cpuTop->addWidget(m_cpuState, 0, Qt::AlignTop);
    cpuLayout->addLayout(cpuTop);

    m_cpuValue = label(QStringLiteral("—"), "MetricValue", cpuCard);
    m_cpuValue->setWordWrap(false);
    m_cpuValue->setStyleSheet(QStringLiteral("color: %1;").arg(m_theme.cpu.name()));
    cpuLayout->addWidget(m_cpuValue);

    m_cpuChart = new HistoryChart(HistoryChart::Scale::Percent, cpuCard);
    m_cpuChart->setMinimumHeight(54);
    cpuLayout->addWidget(m_cpuChart, 1);

    m_cpuDetail = new ElidedLabel(cpuCard);
    m_cpuDetail->setObjectName(QStringLiteral("MetricDetail"));
    m_cpuDetail->setFullText(QStringLiteral("Waiting for the first CPU delta"));
    cpuLayout->addWidget(m_cpuDetail);
    m_topBand[1] = cpuCard;
    top->addWidget(cpuCard, 602);

    QVBoxLayout *processLayout = nullptr;
    auto *processCard = topPanel(content, &processLayout);
    auto *processTop = new QHBoxLayout();
    processTop->setSpacing(10);
    auto *processTitles = new QVBoxLayout();
    processTitles->setSpacing(2);
    processTitles->addWidget(label(QStringLiteral("Top CPU processes"), "CardTitle", processCard));
    processTitles->addWidget(label(QStringLiteral("Sorted by processor share"), "MetricDetail", processCard));
    processTop->addLayout(processTitles, 1);
    m_processTotal = label(QStringLiteral("— total"), "MetricDetail", processCard);
    processTop->addWidget(m_processTotal, 0, Qt::AlignTop);
    processLayout->addLayout(processTop);
    m_processTop = processTop;

    m_processTable = new QTableWidget(processCard);
    m_processTable->setObjectName(QStringLiteral("ProcessTable"));
    m_processTable->setColumnCount(4);
    m_processTable->setHorizontalHeaderLabels({QStringLiteral("Name"),
                                               QStringLiteral("PID"),
                                               QStringLiteral("CPU"),
                                               QStringLiteral("Memory")});
    m_processTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_processTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_processTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_processTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_processTable->horizontalHeader()->setSortIndicatorShown(false);
    m_processTable->horizontalHeader()->setSectionsClickable(false);
    m_processTable->verticalHeader()->setVisible(false);
    m_processTable->verticalHeader()->setDefaultSectionSize(
        processRowHeight(m_processTable));
    m_processTable->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_processTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_processTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_processTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_processTable->setTextElideMode(Qt::ElideRight);
    // The Name column elides (never a horizontal scrollbar); the list itself
    // scrolls inside its card so many more processes can be shown.
    m_processTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_processTable->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // With 30 fixed-height rows the table's size hint outgrows the card;
    // Ignored lets the card layout always hand it the full remaining height.
    m_processTable->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    m_processTable->setMinimumHeight(0);
    m_cpuDelegate = new PercentBarDelegate(m_processTable);
    m_cpuDelegate->setAccent(m_theme.cpu);
    m_processTable->setItemDelegateForColumn(2, m_cpuDelegate);
    processLayout->addWidget(m_processTable, 1);
    m_topBand[2] = processCard;
    top->addWidget(processCard, 523);

    contentLayout->addLayout(top, 480);
    contentLayout->addSpacing(10);

    auto *memoryCard = new QFrame(content);
    memoryCard->setObjectName(QStringLiteral("Card"));
    memoryCard->setMinimumHeight(116);
    memoryCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *memoryLayout = new QVBoxLayout(memoryCard);
    memoryLayout->setContentsMargins(18, 14, 18, 10);
    memoryLayout->setSpacing(4);
    auto *memoryTop = new QHBoxLayout();
    memoryTop->setSpacing(10);
    memoryTop->addWidget(label(QStringLiteral("Memory Utilization"), "CardTitle", memoryCard), 1);
    m_memoryValue = label(QStringLiteral("—"), "SignalValue", memoryCard);
    m_memoryValue->setWordWrap(false);
    memoryTop->addWidget(m_memoryValue, 0, Qt::AlignTop);
    memoryLayout->addLayout(memoryTop);

    m_memoryChart = new HistoryChart(HistoryChart::Scale::Percent, memoryCard);
    m_memoryChart->setMinimumHeight(44);
    memoryLayout->addWidget(m_memoryChart, 1);

    m_taxonomyBar = new TaxonomyBar(memoryCard);
    memoryLayout->addWidget(m_taxonomyBar);

    m_memoryDetail = new ElidedLabel(memoryCard);
    m_memoryDetail->setObjectName(QStringLiteral("MetricDetail"));
    m_memoryDetail->setFullText(QStringLiteral("Waiting for memory details"));
    memoryLayout->addWidget(m_memoryDetail);
    m_memoryBand = memoryCard;
    contentLayout->addWidget(memoryCard, 260);
    contentLayout->addSpacing(10);

    auto *gridTop = new QGridLayout();
    gridTop->setSpacing(11);
    gridTop->addWidget(createMini(QStringLiteral("Storage"),
                                  QStringLiteral("deep-space"),
                                  m_theme.disk,
                                  true,
                                  m_storageCard,
                                  content),
                       0,
                       0);
    gridTop->addWidget(createMini(QStringLiteral("Network"),
                                  QStringLiteral("connections"),
                                  m_theme.network,
                                  false,
                                  m_networkCard,
                                  content),
                       0,
                       1);
    gridTop->addWidget(createMini(QStringLiteral("Processes"),
                                  QStringLiteral("processes"),
                                  m_theme.gpu,
                                  true,
                                  m_processCard,
                                  content),
                       0,
                       2);
    contentLayout->addLayout(gridTop, 116);
    contentLayout->addSpacing(10);

    auto *gridBottom = new QGridLayout();
    gridBottom->setSpacing(11);
    gridBottom->addWidget(createMini(QStringLiteral("Pressure"),
                                     QStringLiteral("benchmarks"),
                                     m_theme.thermal,
                                     true,
                                     m_pressureCard,
                                     content),
                          0,
                          0);
    gridBottom->addWidget(createMini(QStringLiteral("CPU"),
                                     QStringLiteral("summary"),
                                     m_theme.cpu,
                                     true,
                                     m_cpuCard,
                                     content),
                          0,
                          1);
    gridBottom->addWidget(createMini(QStringLiteral("Memory"),
                                     QStringLiteral("app-history"),
                                     m_theme.memory,
                                     true,
                                     m_memoryCard,
                                     content),
                          0,
                          2);
    contentLayout->addLayout(gridBottom, 116);

    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    refreshCharts();
}

QFrame *SummaryPage::createMini(const QString &title,
                                const QString &iconKey,
                                const QColor &accent,
                                bool hasBar,
                                MiniCard &card,
                                QWidget *parent)
{
    auto *frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("Card"));
    frame->setMinimumHeight(100);
    frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(14, 9, 14, 9);
    layout->setSpacing(3);

    auto *top = new QHBoxLayout();
    top->setSpacing(8);
    auto *icon = new LineIcon(iconKey, frame);
    icon->setIconSize(16);
    icon->setColor(accent);
    top->addWidget(icon, 0, Qt::AlignVCenter);
    auto *titleLabel = label(title, "MiniTitle", frame);
    titleLabel->setStyleSheet(QStringLiteral("color: %1;").arg(accent.name()));
    top->addWidget(titleLabel);
    top->addStretch();
    card.state = label(QStringLiteral("WAITING"), "MetricState", frame);
    top->addWidget(card.state, 0, Qt::AlignTop);
    layout->addLayout(top);

    card.value = label(QStringLiteral("—"), "MetricValueCompact", frame);
    card.value->setWordWrap(false);
    layout->addWidget(card.value);
    card.detail = new ElidedLabel(frame);
    card.detail->setObjectName(QStringLiteral("MetricDetail"));
    card.detail->setFullText(QStringLiteral("Waiting for samples"));
    layout->addWidget(card.detail);

    if (hasBar) {
        card.bar = new SegmentBar(frame);
        card.bar->setAccent(accent);
        card.bar->setReadingAvailable(false);
        layout->addWidget(card.bar);
    }

    card.frame = frame;
    card.accent = accent;
    styleMini(card);
    return frame;
}

void SummaryPage::styleMini(MiniCard &card)
{
    if (!card.frame) {
        return;
    }
    QColor tint = card.accent;
    tint.setAlphaF(m_theme.dark ? 0.06 : 0.05);
    QColor border = card.accent;
    border.setAlphaF(m_theme.dark ? 0.30 : 0.22);
    card.frame->setStyleSheet(
        QStringLiteral("QFrame#Card { background: rgba(%1,%2,%3,%4); border: 1px solid "
                       "rgba(%5,%6,%7,%8); border-radius: 18px; }")
            .arg(tint.red())
            .arg(tint.green())
            .arg(tint.blue())
            .arg(tint.alphaF(), 0, 'f', 3)
            .arg(border.red())
            .arg(border.green())
            .arg(border.blue())
            .arg(border.alphaF(), 0, 'f', 3));
    if (card.bar) {
        card.bar->setAccent(card.accent);
    }
}

void SummaryPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    appendTimedSample(m_cpuHistory, nowMs, snapshot.cpuPercent);
    appendTimedSample(m_memoryHistory, nowMs, snapshot.memoryPercent);
    applyReadings();
    refreshProcessTable();
}

void SummaryPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    m_cpuCard.accent = theme.cpu;
    m_memoryCard.accent = theme.memory;
    m_storageCard.accent = theme.disk;
    m_networkCard.accent = theme.network;
    m_processCard.accent = theme.gpu;
    m_pressureCard.accent = theme.thermal;
    for (MiniCard *card : {&m_cpuCard,
                           &m_memoryCard,
                           &m_storageCard,
                           &m_networkCard,
                           &m_processCard,
                           &m_pressureCard}) {
        styleMini(*card);
    }
    m_cpuValue->setStyleSheet(QStringLiteral("color: %1;").arg(theme.cpu.name()));
    m_cpuDelegate->setAccent(theme.cpu);
    if (m_processTable) {
        m_processTable->verticalHeader()->setDefaultSectionSize(
            processRowHeight(m_processTable));
    }
    if (m_cpuGauge) {
        m_cpuGauge->setAccent(theme.cpu);
        m_memoryGauge->setAccent(theme.memory);
        m_storageGauge->setAccent(theme.disk);
        m_pressureGauge->setAccent(theme.thermal);
    }
    if (m_taxonomyBar) {
        m_taxonomyBar->setTheme(theme);
    }
    refreshCharts();
    if (m_hasSnapshot) {
        applyReadings();
    }
    layoutBands();
}

void SummaryPage::refreshCharts()
{
    if (!m_cpuChart) {
        return;
    }
    m_cpuChart->setGridColor(m_theme.line);
    m_memoryChart->setGridColor(m_theme.line);
    m_cpuChart->setPrimary(m_cpuHistory, m_theme.cpu);
    m_memoryChart->setPrimary(m_memoryHistory, m_theme.memory);
}

void SummaryPage::applyMini(MiniCard &card,
                            const Reading &reading,
                            const QString &value,
                            const QString &detail,
                            double fraction)
{
    applyReadingState(card.state, reading, m_theme, card.accent);
    card.value->setText(reading.hasValue() ? value : QStringLiteral("—"));
    card.detail->setFullText(reading.hasValue() ? detail : reading.detail);
    if (card.bar) {
        card.bar->setReadingAvailable(reading.hasValue());
        card.bar->setValue(reading.hasValue() ? fraction : 0.0);
    }
}

void SummaryPage::applyReadings()
{
    const MetricsSnapshot &snapshot = m_snapshot;

    applyReadingState(m_cpuState, snapshot.cpuPercent, m_theme, m_theme.cpu);
    m_cpuValue->setText(snapshot.cpuPercent.hasValue()
                            ? formatPercent(snapshot.cpuPercent.value)
                            : QStringLiteral("—"));
    m_cpuValue->setStyleSheet(QStringLiteral("color: %1;")
                                  .arg(snapshot.cpuPercent.hasValue() ? m_theme.cpu.name()
                                                                      : m_theme.textMuted.name()));
    m_cpuDetail->setFullText(snapshot.cpuPercent.hasValue()
                                 ? QStringLiteral("%1 logical processors")
                                       .arg(snapshot.logicalCpus > 0 ? snapshot.logicalCpus : 0)
                                 : snapshot.cpuPercent.detail);

    m_memoryValue->setText(snapshot.memoryPercent.hasValue()
                               ? formatPercent(snapshot.memoryPercent.value)
                               : QStringLiteral("—"));
    m_taxonomyBar->setTaxonomy(snapshot.memoryTaxonomy);
    m_memoryDetail->setFullText(memoryDetailLine(snapshot));

    const bool cpuAvailable = snapshot.cpuPercent.hasValue();
    const bool memoryAvailable = snapshot.memoryPercent.hasValue();
    const bool storageAvailable = snapshot.storagePercent.hasValue();
    const bool pressureAvailable = snapshot.processPressure.hasValue();
    m_cpuGauge->setReading(QStringLiteral("CPU"),
                           cpuAvailable ? formatPercent(snapshot.cpuPercent.value)
                                        : QStringLiteral("—"),
                           cpuAvailable ? snapshot.cpuPercent.value / 100.0 : 0.0,
                           cpuAvailable,
                           m_theme.cpu);
    m_memoryGauge->setReading(QStringLiteral("Memory"),
                              memoryAvailable ? formatPercent(snapshot.memoryPercent.value)
                                              : QStringLiteral("—"),
                              memoryAvailable ? snapshot.memoryPercent.value / 100.0 : 0.0,
                              memoryAvailable,
                              m_theme.memory);
    m_storageGauge->setReading(QStringLiteral("Storage"),
                               storageAvailable ? formatPercent(snapshot.storagePercent.value)
                                                : QStringLiteral("—"),
                               storageAvailable ? snapshot.storagePercent.value / 100.0 : 0.0,
                               storageAvailable,
                               m_theme.disk);
    m_pressureGauge->setReading(QStringLiteral("Pressure"),
                                pressureAvailable ? formatRatio(snapshot.processPressure.value)
                                                  : QStringLiteral("—"),
                                pressureAvailable ? snapshot.processPressure.value : 0.0,
                                pressureAvailable,
                                m_theme.thermal);

    const Reading network =
        combineReadings(snapshot.networkDownPerSecond, snapshot.networkUpPerSecond);
    const QString networkValue = network.hasValue()
        ? QStringLiteral("↓ %1  ↑ %2")
              .arg(formatRate(snapshot.networkDownPerSecond.value),
                   formatRate(snapshot.networkUpPerSecond.value))
        : QStringLiteral("—");
    const QString networkDetail = network.hasValue()
        ? QStringLiteral("Session ↓ %1  ↑ %2")
              .arg(formatBytes(snapshot.networkDownTotalBytes),
                   formatBytes(snapshot.networkUpTotalBytes))
        : network.detail;

    QString storageDetail;
    if (snapshot.storagePercent.hasValue()) {
        storageDetail = snapshot.storagePercent.detail;
        if (!snapshot.storageName.isEmpty()) {
            storageDetail += QStringLiteral(" · ") + snapshot.storageName;
        }
        if (snapshot.diskReadPerSecond.hasValue() && snapshot.diskWritePerSecond.hasValue()) {
            storageDetail += QStringLiteral(" · ↓%1 ↑%2")
                                 .arg(formatRate(snapshot.diskReadPerSecond.value),
                                      formatRate(snapshot.diskWritePerSecond.value));
        }
    } else {
        storageDetail = snapshot.storagePercent.detail;
    }

    applyMini(m_storageCard,
              snapshot.storagePercent,
              formatPercent(snapshot.storagePercent.value),
              storageDetail,
              snapshot.storagePercent.value / 100.0);
    applyMini(m_networkCard, network, networkValue, networkDetail, 0.0);
    applyMini(m_processCard,
              snapshot.processPressure,
              QString::number(snapshot.processCount),
              snapshot.processPressure.hasValue()
                  ? QStringLiteral("%1 runnable / %2 CPUs")
                        .arg(snapshot.runnableCount)
                        .arg(snapshot.logicalCpus)
                  : snapshot.processPressure.detail,
              snapshot.processPressure.value);
    applyMini(m_pressureCard,
              snapshot.processPressure,
              formatRatio(snapshot.processPressure.value),
              snapshot.processPressure.detail,
              snapshot.processPressure.value);
    applyMini(m_cpuCard,
              snapshot.cpuPercent,
              formatPercent(snapshot.cpuPercent.value),
              snapshot.cpuPercent.hasValue() ? QStringLiteral("System-wide utilization")
                                             : snapshot.cpuPercent.detail,
              snapshot.cpuPercent.value / 100.0);
    applyMini(m_memoryCard,
              snapshot.memoryPercent,
              formatPercent(snapshot.memoryPercent.value),
              snapshot.memoryPercent.detail,
              snapshot.memoryPercent.value / 100.0);

    refreshCharts();
}

void SummaryPage::refreshProcessTable()
{
    struct Row
    {
        QString name;
        quint32 pid = 0;
        double cpu = 0.0;
        quint64 rss = 0;
        bool hasCpu = false;
    };
    const QVector<ProcessInfo> &all = m_snapshot.processes;
    if (m_topBand[2]) {
        m_processTable->setColumnHidden(1, m_topBand[2]->width() < 380);
    }
    m_processTotal->setText(all.isEmpty() ? QStringLiteral("— total")
                                          : QStringLiteral("%1 total").arg(all.size()));
    QVector<Row> rows;
    rows.reserve(all.size());
    for (const ProcessInfo &process : all) {
        Row row;
        row.name = process.name;
        row.pid = process.pid;
        row.cpu = process.cpuPercent.value_or(-1.0);
        row.rss = process.rssBytes;
        row.hasCpu = process.cpuPercent.has_value();
        rows.append(row);
    }
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if (a.hasCpu != b.hasCpu) {
            return a.hasCpu;
        }
        if (a.cpu != b.cpu) {
            return a.cpu > b.cpu;
        }
        if (a.rss != b.rss) {
            return a.rss > b.rss;
        }
        return a.pid < b.pid;
    });
    const int shown = qMin(30, rows.size());
    m_processTable->verticalHeader()->setDefaultSectionSize(processRowHeight(m_processTable));
    double maxCpu = 0.0;
    for (int i = 0; i < shown; ++i) {
        maxCpu = std::max(maxCpu, rows.at(i).cpu);
    }
    m_processTable->setRowCount(0);
    m_processTable->setRowCount(shown);
    for (int i = 0; i < shown; ++i) {
        const Row &row = rows.at(i);
        auto *nameItem = new QTableWidgetItem(row.name);
        auto *pidItem = new QTableWidgetItem(QString::number(row.pid));
        pidItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto *cpuItem = new QTableWidgetItem(
            row.hasCpu ? formatPercent(row.cpu) : QStringLiteral("—"));
        cpuItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        cpuItem->setData(Qt::UserRole + 1, maxCpu > 0.0 ? row.cpu / maxCpu : 0.0);
        auto *memItem = new QTableWidgetItem(formatBytes(row.rss));
        memItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_processTable->setItem(i, 0, nameItem);
        m_processTable->setItem(i, 1, pidItem);
        m_processTable->setItem(i, 2, cpuItem);
        m_processTable->setItem(i, 3, memItem);
    }
}

void SummaryPage::setScrollEnabled(bool enabled)
{
    if (!m_scroll) {
        return;
    }
    const auto policy = enabled ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff;
    m_scroll->setVerticalScrollBarPolicy(policy);
    m_scroll->setHorizontalScrollBarPolicy(policy);
}

void SummaryPage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    layoutBands();
    if (m_processTable && m_topBand[2]) {
        // Narrow windows: give the Name column the PID column's room.
        m_processTable->setColumnHidden(1, m_topBand[2]->width() < 380);
    }
}

void SummaryPage::layoutBands()
{
    if (!m_topBand[0] || !m_topBand[1] || !m_topBand[2] || !m_memoryBand
        || !m_storageCard.frame || !m_pressureCard.frame) {
        return;
    }

    const int weights[4] = {480, 260, 116, 116};
    int minimums[4] = {
        bandMinimum(m_topBand[0], m_topBand[1], m_topBand[2]),
        bandMinimum(m_memoryBand),
        bandMinimum(m_storageCard.frame, m_networkCard.frame, m_processCard.frame),
        bandMinimum(m_pressureCard.frame, m_cpuCard.frame, m_memoryCard.frame),
    };

    // Must match the contentLayout construction: spacings 10/10/10, bottom
    // margin 10. The allocator is unit-tested in testSummaryBandFit.
    const int chrome = 10 + 10 + 10 + 10;
    const int budget = height() - chrome;
    int assigned[4] = {0, 0, 0, 0};
    assignBandHeights(budget, minimums, weights, assigned);

    for (QFrame *card : m_topBand) {
        card->setFixedHeight(assigned[0]);
    }
    if (m_processTable && m_processTop) {
        // The table fills whatever the fixed card leaves below its titles;
        // its own 30-row hint would otherwise shrink it in the layout.
        const int titles = m_processTop->sizeHint().height() + 34;
        m_processTable->setFixedHeight(qMax(90, assigned[0] - titles));
    }
    m_memoryBand->setFixedHeight(assigned[1]);
    m_storageCard.frame->setFixedHeight(assigned[2]);
    m_networkCard.frame->setFixedHeight(assigned[2]);
    m_processCard.frame->setFixedHeight(assigned[2]);
    m_pressureCard.frame->setFixedHeight(assigned[3]);
    m_cpuCard.frame->setFixedHeight(assigned[3]);
    m_memoryCard.frame->setFixedHeight(assigned[3]);
}

} // namespace tmog::ui
