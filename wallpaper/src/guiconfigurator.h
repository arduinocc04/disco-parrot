#pragma once

#include "appconfig.h"
#include "quotes.h"

#include <QColor>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QList>
#include <QString>

class QComboBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimeEdit;
class QTimer;

namespace disco {

class ConfigDialog final : public QDialog {
public:
    ConfigDialog(const AppConfig &initialConfig,
                 const QList<Quote> &allQuotes,
                 const QString &configPath,
                 QWidget *parent = nullptr);

    AppConfig config() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *createGeneralTab();
    QWidget *createAppearanceTab();
    QWidget *createSpeakersTab();
    void connectSignals();
    void schedulePreview();
    void updatePreview();
    void updatePreviewPixmap();
    void setPreviewPlaceholder(const QString &message);
    void filterSpeakers(const QString &filter);
    void setSelectedSpeakers(bool checked);
    void chooseColor(bool quoteColor);
    void setColorButton(QPushButton *button, const QColor &color);
    void validateAndAccept();
    bool validateForSave(QString *error) const;

    QLineEdit *m_speakerFilter = nullptr;
    QListWidget *m_speakerList = nullptr;
    QLineEdit *m_backgroundEdit = nullptr;
    QTimeEdit *m_changeTimeEdit = nullptr;
    QListWidget *m_monitorList = nullptr;
    QSlider *m_overlaySlider = nullptr;
    QLabel *m_overlayValue = nullptr;
    QFontComboBox *m_quoteFontCombo = nullptr;
    QSpinBox *m_quoteSizeSpin = nullptr;
    QFontComboBox *m_speakerFontCombo = nullptr;
    QSpinBox *m_speakerSizeSpin = nullptr;
    QPushButton *m_quoteColorButton = nullptr;
    QPushButton *m_speakerColorButton = nullptr;
    QComboBox *m_alignmentCombo = nullptr;
    QLabel *m_previewLabel = nullptr;
    QLabel *m_previewMessage = nullptr;
    QTimer *m_previewTimer = nullptr;

    QColor m_quoteColor;
    QColor m_speakerColor;
    QList<Quote> m_allQuotes;
    QDir m_configDir;
    QString m_cachedBackgroundPath;
    QImage m_cachedBackground;
    QString m_cachedBackgroundWarning;
    QImage m_previewImage;
    bool m_previewIsImage = false;
};

} // namespace disco
