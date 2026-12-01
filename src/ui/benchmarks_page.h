#pragma once

#include "core/benchmark.h"
#include "core/metrics.h"
#include "ui/theme.h"

#include <QObject>
#include <QWidget>

#include <atomic>

class QLabel;
class QProgressBar;
class QPushButton;
class QThread;
class QTreeWidget;

namespace tmog::ui {

class BenchmarkWorker : public QObject
{
    Q_OBJECT

public:
    explicit BenchmarkWorker(QObject *parent = nullptr);

    void requestCancel();

public slots:
    void run();

signals:
    void testReady(const BenchmarkResult &result);
    void runFinished(bool cancelled);

private:
    std::atomic<bool> m_cancel{false};
};

class BenchmarksPage : public QWidget
{
    Q_OBJECT

public:
    explicit BenchmarksPage(QWidget *parent = nullptr);
    ~BenchmarksPage() override;

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

private slots:
    void startRun();
    void cancelRun();
    void onTestReady(const BenchmarkResult &result);
    void onRunFinished(bool cancelled);

private:
    void ensureWorker();
    void refreshResults();
    void refreshHistory();
    void setRunning(bool running);

    QPushButton *m_runButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_status = nullptr;
    QTreeWidget *m_results = nullptr;
    QTreeWidget *m_history = nullptr;

    QThread *m_thread = nullptr;
    BenchmarkWorker *m_worker = nullptr;
    bool m_running = false;
    QString m_startedIso;
    QVector<BenchmarkResult> m_current;
    QVector<BenchmarkRun> m_historyRuns;

    QString m_cpuModel;
    quint32 m_logicalCpus = 0;
    ThemeTokens m_theme;
};

} // namespace tmog::ui
