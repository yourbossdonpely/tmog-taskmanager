#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;

namespace tmog::ui {

class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(const QString &themeId,
                            int textScalePercent,
                            bool autoCheck,
                            QWidget *parent = nullptr);

    QString selectedTheme() const;
    int selectedTextScale() const;
    bool selectedAutoCheck() const;

private:
    QComboBox *m_theme = nullptr;
    QComboBox *m_scale = nullptr;
    QCheckBox *m_autoCheck = nullptr;
};

} // namespace tmog::ui
