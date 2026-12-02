#pragma once

#include "core/deep_space.h"
#include "ui/theme.h"

#include <QWidget>

#include <atomic>

class QLabel;
class QLineEdit;
class QPushButton;
class QThread;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class PercentBarDelegate;

// Largest-folder and largest-file view over a local, cancellable scan. Nothing
// leaves the machine and no path is scanned until the user asks for it.
class DeepSpacePage : public QWidget
{
    Q_OBJECT

public:
    explicit DeepSpacePage(QWidget *parent = nullptr);
    ~DeepSpacePage() override;

    void setTheme(const ThemeTokens &theme);

private slots:
    void browse();
    void startScan();
    void cancelScan();
    void showContextMenu(const QPoint &position);

private:
    void updateButtons();
    void showResult(const DeepSpaceResult &result);
    void refreshDetail();
    const DiskSpaceEntry *selectedEntry() const;

    QLineEdit *m_root = nullptr;
    QPushButton *m_browseButton = nullptr;
    QPushButton *m_scanButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_detail = nullptr;
    QTreeWidget *m_tree = nullptr;
    PercentBarDelegate *m_bar = nullptr;

    QThread *m_thread = nullptr;
    std::atomic_bool m_cancel{false};
    DeepSpaceResult m_result;
    bool m_scanned = false;
    QString m_selectedPath;
    ThemeTokens m_theme;
};

} // namespace tmog::ui
