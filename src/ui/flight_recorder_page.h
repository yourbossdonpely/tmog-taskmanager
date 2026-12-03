#pragma once

#include "core/flight_recorder.h"
#include "core/metrics.h"
#include "ui/history_chart.h"
#include "ui/theme.h"

#include <QElapsedTimer>
#include <QWidget>

class QLabel;
class QPushButton;
class QSlider;
class QTimer;
class QTreeWidget;

namespace tmog::ui {

// Records the live snapshot stream, saves it as a .tmx trace, and replays a
// saved or in-memory trace by scrubbing the timeline. Everything stays local.
class FlightRecorderPage : public QWidget
{
    Q_OBJECT

public:
    explicit FlightRecorderPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

private slots:
    void toggleRecording();
    void saveTrace();
    void openTrace();
    void exportTrace();
    void togglePlayback();
    void scrubTo(int index);

private:
    void refreshTimeline();
    void showSample(int index);
    void setStatus(const QString &text);
    void updateButtons();

    QPushButton *m_recordButton = nullptr;
    QPushButton *m_saveButton = nullptr;
    QPushButton *m_openButton = nullptr;
    QPushButton *m_exportButton = nullptr;
    QPushButton *m_playButton = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_position = nullptr;
    QLabel *m_values = nullptr;
    HistoryChart *m_chart = nullptr;
    QSlider *m_slider = nullptr;
    QTreeWidget *m_processes = nullptr;
    QTimer *m_playTimer = nullptr;

    FlightTrace m_trace;
    bool m_recording = false;
    bool m_hasTrace = false;
    int m_selected = 0;
    QElapsedTimer m_elapsed;
    qint64 m_lastAppendMs = -1;
    ThemeTokens m_theme;
};

} // namespace tmog::ui
