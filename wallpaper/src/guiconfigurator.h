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
class QAbstractListModel;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QPushButton;
class QSlider;
class QSortFilterProxyModel;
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
    QWidget *createQuotesTab();
    void connectSignals();
    void schedulePreview();
    void updatePreview();
    void showNextPreviewQuote();
    void renderPreview(bool advance);
    void updatePreviewPixmap();
    void setPreviewPlaceholder(const QString &message);
    void filterSpeakers(const QString &filter);
    void setSelectedSpeakers(bool checked);
    void filterQuotesList(const QString &filter);
    void updateQuoteCount();
    void selectVisibleQuotes(bool selected);
    void clearAllQuotes();
    QStringList selectedQuoteIds() const;
    void chooseColor(bool quoteColor);
    void setColorButton(QPushButton *button, const QColor &color);
    void updateScheduleControls();
    void setIntervalControls(int intervalMinutes);
    int configuredIntervalMinutes() const;
    void validateAndAccept();
    bool validateForSave(QString *error) const;

    QLineEdit *m_speakerFilter = nullptr;
    QListWidget *m_speakerList = nullptr;
    QLineEdit *m_backgroundEdit = nullptr;
    QComboBox *m_scheduleModeCombo = nullptr;
    QTimeEdit *m_changeTimeEdit = nullptr;
    QSpinBox *m_intervalValueSpin = nullptr;
    QComboBox *m_intervalUnitCombo = nullptr;
    QLabel *m_scheduleSummaryLabel = nullptr;
    QListWidget *m_monitorList = nullptr;
    QAbstractListModel *m_quoteModel = nullptr;
    QSortFilterProxyModel *m_quoteProxy = nullptr;
    QListView *m_quoteList = nullptr;
    QLineEdit *m_quoteSearch = nullptr;
    QLabel *m_quoteCountLabel = nullptr;
    QStringList m_unknownQuoteIds;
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
    QPushButton *m_nextQuoteButton = nullptr;
    QTimer *m_previewTimer = nullptr;

    QColor m_quoteColor;
    QColor m_speakerColor;
    QList<Quote> m_allQuotes;
    QDir m_configDir;
    QString m_cachedBackgroundPath;
    QImage m_cachedBackground;
    QString m_cachedBackgroundWarning;
    QImage m_previewImage;
    QString m_previewQuoteId;
    bool m_previewIsImage = false;
};

} // namespace disco
