#include "ui/theme.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStringList>

namespace tmog::ui {

namespace {

ThemeTokens makeDark(const QString &id, const QString &name, const QColor &accent)
{
    return ThemeTokens{
        .id = id,
        .name = name,
        .dark = true,
        .surface = QColor("#1e1e1e"),
        .panel = QColor("#1e1e1e"),
        .panelRaised = QColor("#262724"),
        .line = QColor("#454952"),
        .text = QColor("#ecece7"),
        .textMuted = QColor("#a3a39c"),
        .accent = accent,
        .cpu = QColor("#70e06a"),
        .memory = QColor("#d178ff"),
        .disk = QColor("#59d98e"),
        .network = QColor("#5b9dff"),
        .energy = QColor("#ffe066"),
        .thermal = QColor("#ff9d5c"),
        .gpu = QColor("#7fa7ff"),
        .danger = QColor("#ff6b6b"),
    };
}

// Light frosted glass (NetMonitor design language): translucent panel over a
// soft gradient, white cards, macOS semantic colors.
ThemeTokens makeGlass()
{
    return ThemeTokens{
        .id = QStringLiteral("glass"),
        .name = QStringLiteral("Glass"),
        .dark = false,
        .surface = QColor("#ededf2"),
        .panel = QColor("#f2f2f5"),
        .panelRaised = QColor("#ffffff"),
        .line = QColor("#d9d9e1"),
        .text = QColor("#1d1d1f"),
        .textMuted = QColor("#55555c"),
        .accent = QColor("#0a84ff"),
        .cpu = QColor("#0a84ff"),
        .memory = QColor("#8a5cf6"),
        .disk = QColor("#178a4c"),
        .network = QColor("#0066cc"),
        .energy = QColor("#c77700"),
        .thermal = QColor("#d95d00"),
        .gpu = QColor("#5e5ce6"),
        .danger = QColor("#d70015"),
    };
}

ThemeTokens makeLight()
{
    return ThemeTokens{
        .id = QStringLiteral("light"),
        .name = QStringLiteral("Light"),
        .dark = false,
        .surface = QColor("#f1f2ee"),
        .panel = QColor("#eceee8"),
        .panelRaised = QColor("#ffffff"),
        .line = QColor("#d7dbd2"),
        .text = QColor("#171a16"),
        .textMuted = QColor("#667068"),
        .accent = QColor("#4d6dcc"),
        .cpu = QColor("#1d8a3a"),
        .memory = QColor("#8a2bb8"),
        .disk = QColor("#177a4a"),
        .network = QColor("#235fbf"),
        .energy = QColor("#8a6800"),
        .thermal = QColor("#b34d00"),
        .gpu = QColor("#3559b8"),
        .danger = QColor("#c02626"),
    };
}

QString rgba(const QColor &color, double alpha)
{
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(alpha, 0, 'f', 3);
}

int scaled(int base, int scalePercent)
{
    return qMax(8, (base * scalePercent + 50) / 100);
}

QString mixHex(const QColor &from, const QColor &to, double amount)
{
    const auto blend = [amount](int x, int y) {
        return qBound(0, qRound(x + (y - x) * amount), 255);
    };
    return QColor(blend(from.red(), to.red()),
                  blend(from.green(), to.green()),
                  blend(from.blue(), to.blue()))
        .name();
}

} // namespace

const std::array<ThemeTokens, 8> &themes()
{
    static const std::array<ThemeTokens, 8> value{
        makeGlass(),
        makeDark(QStringLiteral("gold"), QStringLiteral("Gold"), QColor("#eab308")),
        makeDark(QStringLiteral("dark"), QStringLiteral("Dark"), QColor("#6f8fde")),
        makeLight(),
        makeDark(QStringLiteral("green"), QStringLiteral("Green"), QColor("#70e06a")),
        makeDark(QStringLiteral("amber"), QStringLiteral("Amber"), QColor("#ffb257")),
        makeDark(QStringLiteral("blue"), QStringLiteral("Blue"), QColor("#5b9dff")),
        makeDark(QStringLiteral("mono"), QStringLiteral("Mono"), QColor("#c8d3df")),
    };
    return value;
}

const ThemeTokens &themeById(const QString &id)
{
    for (const auto &theme : themes()) {
        if (theme.id == id) {
            return theme;
        }
    }
    return themes().front();
}

QStringList themeIds()
{
    QStringList ids;
    for (const auto &theme : themes()) {
        ids.append(theme.id);
    }
    return ids;
}

QStringList themeNames()
{
    QStringList names;
    for (const auto &theme : themes()) {
        names.append(theme.name);
    }
    return names;
}

QString styleSheet(const ThemeTokens &theme, int textScalePercent)
{
    const int body = scaled(15, textScalePercent);
    const int small = scaled(13, textScalePercent);
    const int tiny = scaled(11, textScalePercent);
    const int heading = scaled(28, textScalePercent);
    const int subheading = scaled(22, textScalePercent);
    const int detailHeading = scaled(26, textScalePercent);
    const int brand = scaled(30, textScalePercent);
    const int metric = scaled(30, textScalePercent);
    const int metricCompact = scaled(22, textScalePercent);
    const int miniTitle = scaled(13, textScalePercent);
    const QString selection = theme.dark ? mixHex(theme.accent, theme.surface, 0.72)
                                           : QStringLiteral("#dce5fb");
    const QString hover = theme.dark ? QStringLiteral("rgba(255,255,255,0.055)")
                                     : QStringLiteral("rgba(0,0,0,0.045)");
    const QString accentSoft = rgba(theme.accent, theme.dark ? 0.12 : 0.08);
    const QString accentSofter = rgba(theme.accent, theme.dark ? 0.22 : 0.16);
    const QString thumb = mixHex(theme.line, theme.textMuted, theme.dark ? 0.45 : 0.25);
    const QString card = theme.panelRaised.name();
    // Frosted-glass material derived per theme: diagonal window sheen,
    // translucent card gradient (lighter at the top, like the reference
    // inset highlight), hairline edges and glass control fills.
    const QString winGrad = QStringLiteral("qlineargradient(x1:0, y1:0, x2:0.75, y2:1, stop:0 %1, stop:1 %2)")
                                .arg(theme.dark ? theme.surface.lighter(118).name()
                                                : theme.surface.lighter(105).name(),
                                     theme.dark ? theme.surface.darker(112).name()
                                                : theme.surface.darker(104).name());
    const QString cardGrad = theme.dark
        ? QStringLiteral("qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 rgba(255,255,255,0.11), stop:1 rgba(255,255,255,0.05))")
        : QStringLiteral("qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 rgba(255,255,255,0.92), stop:1 rgba(255,255,255,0.62))");
    const QString sidebarFill = theme.dark ? QStringLiteral("rgba(255,255,255,0.06)")
                                           : QStringLiteral("rgba(255,255,255,0.48)");
    const QString inputFill = theme.dark ? QStringLiteral("rgba(255,255,255,0.08)")
                                         : QStringLiteral("rgba(255,255,255,0.78)");
    const QString hairline = theme.dark ? QStringLiteral("rgba(255,255,255,0.14)")
                                        : QStringLiteral("rgba(0,0,0,0.08)");

    QString sheet = QStringLiteral(R"(
        QWidget {
            color: @text;
            font-family: "SF Pro Text", "Inter", "Segoe UI Variable Text", "Segoe UI", "Helvetica Neue", Arial, sans-serif;
            font-size: @bodypx;
            font-weight: 400;
        }
        QTreeWidget::item {
            font-weight: 400;
            padding: 3px 8px;
        }
        QTableWidget::item, QListWidget::item {
            font-weight: 400;
        }
        QMainWindow {
            background: transparent;
        }
        QDialog {
            background: @winGrad;
        }
        QToolTip {
            background: @panelRaised;
            color: @text;
            border: 1px solid @hairline;
            border-radius: 8px;
            padding: 6px 8px;
        }
        QMenuBar {
            background: transparent;
            color: @textMuted;
            border-bottom: none;
            padding: 2px 6px;
        }
        QMenuBar::item {
            background: transparent;
            padding: 5px 10px;
        }
        QMenuBar::item:selected {
            background: @hover;
            color: @text;
            border-radius: 5px;
        }
        QMenu {
            background: @panelRaised;
            color: @text;
            border: 1px solid @hairline;
            border-radius: 12px;
            padding: 6px;
        }
        QMenu::item {
            padding: 8px 26px 8px 14px;
            border-radius: 5px;
        }
        QMenu::item:selected {
            background: @selection;
        }
        #Sidebar {
            background: @sidebarFill;
            border: 1px solid @hairline;
            border-radius: 24px;
        }
        #BrandBlock {
            background: transparent;
        }
        #BrandMark {
            color: @accent;
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @brandpx;
            font-weight: 700;
        }
        #BrandLine {
            color: @text;
            font-size: @tinypx;
            font-weight: 600;
        }
        #BrandByline {
            color: @textMuted;
            font-size: @tinypx;
        }
        QListWidget#Nav {
            background: transparent;
            border: none;
            outline: 0;
            padding: 0;
        }
        QListWidget#Nav::item {
            background: transparent;
            border: none;
            padding: 0;
        }
        #SidebarFooter {
            background: transparent;
            border-top: 1px solid @hairline;
        }
        QPushButton#FooterButton {
            background: transparent;
            border: 1px solid transparent;
            color: @textMuted;
            text-align: left;
            padding: 0 14px;
            min-height: 44px;
            border-radius: 12px;
        }
        QPushButton#FooterButton:hover {
            background: @hover;
            color: @text;
        }
        QPushButton#FooterButton:pressed {
            background: @selection;
        }
        QToolButton#HeaderMenuButton {
            background: @inputFill;
            border: 1px solid @hairline;
            border-radius: 14px;
        }
        QToolButton#HeaderMenuButton:hover {
            background: @hover;
            border-color: @line;
        }
        #PageHeader {
            background: transparent;
        }
        #PageTitle {
            color: @text;
            font-family: "SF Pro Display", "Inter", "Segoe UI Variable Display", "Segoe UI", "Helvetica Neue", Arial, sans-serif;
            font-size: @headingpx;
            font-weight: 600;
        }
        #DetailTitle {
            color: @text;
            font-family: "SF Pro Display", "Inter", "Segoe UI Variable Display", "Segoe UI", "Helvetica Neue", Arial, sans-serif;
            font-size: @detailheadingpx;
            font-weight: 500;
        }
        #PageSubtitle {
            color: @textMuted;
            font-size: @smallpx;
        }
        #StatusPill {
            background: transparent;
            border: 1px solid @line;
            border-radius: 999px;
            color: @textMuted;
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @tinypx;
            padding: 4px 9px;
        }
        #Card, #FeatureCard, #ModuleHero {
            background: @cardGrad;
            border: 1px solid @hairline;
            border-radius: 18px;
        }
        #ModuleIconTile {
            background: @cardGrad;
            border: 1px solid @hairline;
            border-radius: 14px;
        }
        #SnapshotPanel {
            background: @cardGrad;
            border: 1px solid @hairline;
            border-radius: 16px;
        }
        #ModuleBadge {
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @tinypx;
            font-weight: 600;
        }
        #ModuleTitle {
            color: @text;
            font-size: @subheadingpx;
            font-weight: 600;
        }
        #ModuleBody {
            color: @textMuted;
            font-size: @smallpx;
        }
        #CardTitle {
            color: @text;
            font-size: @subheadingpx;
            font-weight: 600;
        }
        #CardBody {
            color: @textMuted;
            font-size: @smallpx;
        }
        #MiniTitle {
            font-size: @minititlepx;
            font-weight: 600;
        }
        #SignalLabel {
            color: @textMuted;
            font-size: @smallpx;
            font-weight: 600;
        }
        #SignalValue {
            color: @text;
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @subheadingpx;
            font-weight: 600;
        }
        #MetricValue {
            color: @text;
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @metricpx;
            font-weight: 500;
        }
        #MetricValueCompact {
            color: @text;
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @compactpx;
            font-weight: 500;
        }
        #MetricDetail {
            color: @textMuted;
            font-size: @smallpx;
        }
        #MetricState {
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @tinypx;
            font-weight: 600;
        }
        #ChartLegend {
            color: @textMuted;
            font-size: @tinypx;
        }
        #EmptyState {
            background: @cardGrad;
            border: 1px dashed @line;
            border-radius: 18px;
        }
        #EmptyTitle {
            color: @text;
            font-size: @subheadingpx;
            font-weight: 600;
        }
        #EmptyBody {
            color: @textMuted;
            font-size: @smallpx;
        }
        #SignalGrid {
            background: transparent;
        }
        QStatusBar {
            background: transparent;
            color: @textMuted;
            border-top: none;
            font-size: @smallpx;
        }
        QStatusBar::item {
            border: none;
        }
        #StatusText {
            color: @textMuted;
            font-family: "SF Mono", "Cascadia Mono", "JetBrains Mono", "IBM Plex Mono", Consolas, monospace;
            font-size: @smallpx;
        }
        QLineEdit, QComboBox {
            background: @inputFill;
            color: @text;
            border: 1px solid @hairline;
            border-radius: 10px;
            padding: 8px 12px;
            selection-background-color: @accent;
        }
        QLineEdit:focus, QComboBox:focus {
            border-color: @accent;
        }
        QComboBox QAbstractItemView {
            background: @panelRaised;
            color: @text;
            border: 1px solid @line;
            selection-background-color: @selection;
        }
        QPushButton {
            background: @inputFill;
            color: @text;
            border: 1px solid @hairline;
            border-radius: 12px;
            padding: 8px 16px;
            font-weight: 600;
        }
        QPushButton:hover {
            border-color: @accent;
        }
        QPushButton:focus {
            border-color: @accent;
        }
        QPushButton:pressed {
            background: @selection;
        }
        QPushButton:disabled {
            color: @textMuted;
            border-color: transparent;
            background: transparent;
        }
        QPushButton#GhostButton {
            background: transparent;
            border: 1px solid @line;
            color: @text;
            border-radius: 12px;
            padding: 8px 16px;
            font-weight: 600;
        }
        QPushButton#GhostButton:hover {
            border-color: @accent;
            color: @accent;
            background: @accentSoft;
        }
        QPushButton#GhostButton:focus {
            border-color: @accent;
        }
        QPushButton#GhostButton:pressed {
            background: @accentSofter;
        }
        QPushButton#GhostButton:disabled {
            color: @textMuted;
            border-color: @line;
            background: transparent;
        }
        QDialogButtonBox QPushButton {
            min-width: 84px;
        }
        QTableWidget#ProcessTable {
            background: transparent;
            border: none;
            outline: 0;
            gridline-color: @line;
        }
        QTableWidget#ProcessTable::item {
            border: none;
            padding: 3px 8px;
        }
        QTableWidget#ProcessTable::item:selected {
            background: @selection;
        }
        QTreeWidget, QTableWidget {
            background: transparent;
            color: @text;
            border: none;
            outline: 0;
        }
        QTabWidget::pane {
            background: transparent;
            border: none;
        }
        QTabBar::tab {
            background: transparent;
            color: @textMuted;
            border: none;
            border-radius: 9px;
            padding: 6px 14px;
            font-weight: 600;
        }
        QTabBar::tab:selected {
            background: @inputFill;
            color: @text;
        }
        QTabBar::tab:hover {
            color: @text;
        }
        QHeaderView::section {
            background: transparent;
            color: @textMuted;
            border: none;
            border-bottom: 1px solid @line;
            padding: 10px 10px;
            font-size: @smallpx;
            font-weight: 600;
        }
        QScrollArea {
            border: none;
            background: transparent;
        }
        QScrollArea > QWidget > QWidget, #ScrollViewport, #Pages {
            background: transparent;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 8px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: @thumb;
            min-height: 28px;
            border-radius: 3px;
        }
        QScrollBar::handle:vertical:hover {
            background: @textMuted;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0;
        }
        QScrollBar::handle:horizontal {
            background: @thumb;
            min-width: 28px;
            border-radius: 3px;
        }
        QScrollBar::handle:horizontal:hover {
            background: @textMuted;
        }
        QScrollBar:horizontal {
            background: transparent;
            height: 8px;
            margin: 2px;
        }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            width: 0;
        }
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
            background: transparent;
        }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: transparent;
        }
    )");

    sheet.replace(QStringLiteral("@surface"), theme.surface.name());
    sheet.replace(QStringLiteral("@panelRaised"), theme.panelRaised.name());
    sheet.replace(QStringLiteral("@panel"), theme.panel.name());
    sheet.replace(QStringLiteral("@line"), theme.line.name());
    sheet.replace(QStringLiteral("@textMuted"), theme.textMuted.name());
    sheet.replace(QStringLiteral("@text"), theme.text.name());
    sheet.replace(QStringLiteral("@accent"), theme.accent.name());
    sheet.replace(QStringLiteral("@selection"), selection);
    sheet.replace(QStringLiteral("@hover"), hover);
    sheet.replace(QStringLiteral("@accentSoft"), accentSoft);
    sheet.replace(QStringLiteral("@accentSofter"), accentSofter);
    sheet.replace(QStringLiteral("@thumb"), thumb);
    sheet.replace(QStringLiteral("@card"), card);
    sheet.replace(QStringLiteral("@winGrad"), winGrad);
    sheet.replace(QStringLiteral("@cardGrad"), cardGrad);
    sheet.replace(QStringLiteral("@sidebarFill"), sidebarFill);
    sheet.replace(QStringLiteral("@inputFill"), inputFill);
    sheet.replace(QStringLiteral("@hairline"), hairline);
    sheet.replace(QStringLiteral("@bodypx"), QStringLiteral("%1px").arg(body));
    sheet.replace(QStringLiteral("@smallpx"), QStringLiteral("%1px").arg(small));
    sheet.replace(QStringLiteral("@tinypx"), QStringLiteral("%1px").arg(tiny));
    sheet.replace(QStringLiteral("@headingpx"), QStringLiteral("%1px").arg(heading));
    sheet.replace(QStringLiteral("@subheadingpx"), QStringLiteral("%1px").arg(subheading));
    sheet.replace(QStringLiteral("@detailheadingpx"), QStringLiteral("%1px").arg(detailHeading));
    sheet.replace(QStringLiteral("@brandpx"), QStringLiteral("%1px").arg(brand));
    sheet.replace(QStringLiteral("@minititlepx"), QStringLiteral("%1px").arg(miniTitle));
    sheet.replace(QStringLiteral("@metricpx"), QStringLiteral("%1px").arg(metric));
    sheet.replace(QStringLiteral("@compactpx"), QStringLiteral("%1px").arg(metricCompact));
    return sheet;
}

void apply(QApplication &app, const QString &themeId, int textScalePercent)
{
    const ThemeTokens &theme = themeById(themeId);
    app.setStyleSheet(styleSheet(theme, textScalePercent));
    // Widgets without stylesheet coverage (tab pages, tree viewports, combo
    // popups) paint from the palette; without this they follow the OS light/
    // dark mode and clash with the active theme (the dark-box bug).
    QPalette palette = app.palette();
    palette.setColor(QPalette::Base, theme.panelRaised);
    palette.setColor(QPalette::Window, theme.surface);
    palette.setColor(QPalette::Button, theme.panelRaised);
    palette.setColor(QPalette::WindowText, theme.text);
    palette.setColor(QPalette::Text, theme.text);
    palette.setColor(QPalette::ButtonText, theme.text);
    palette.setColor(QPalette::PlaceholderText, theme.textMuted);
    app.setPalette(palette);
}

} // namespace tmog::ui
