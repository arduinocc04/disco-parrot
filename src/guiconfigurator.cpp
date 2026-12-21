#include "guiconfigurator.h"

#include "background.h"
#include "displayinfo.h"
#include "renderer.h"
#include "schedule.h"

#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSlider>
#include <QSpinBox>
#include <QSortFilterProxyModel>
#include <QTabWidget>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace disco {
namespace {

QString expandBrowseStart(const QString &configured)
{
    const QString trimmed = configured.trimmed();
    if (trimmed.isEmpty()) {
        return QDir::homePath();
    }
    QString path = trimmed;
    if (path == QStringLiteral("~")) {
        path = QDir::homePath();
    } else if (path.startsWith(QStringLiteral("~/"))) {
        path = QDir(QDir::homePath()).filePath(path.mid(2));
    }
    const QFileInfo info(path);
    if (info.isFile()) {
        return info.absolutePath();
    }
    if (info.isDir()) {
        return info.absoluteFilePath();
    }
    return QDir::homePath();
}

QString monitorKey(const QString &name)
{
    return name.simplified().toCaseFolded();
}

class QuoteListModel final : public QAbstractListModel {
public:
    QuoteListModel(QList<Quote> *quotes,
                   const QStringList &selectedIds,
                   QObject *parent = nullptr)
        : QAbstractListModel(parent)
        , m_quotes(quotes)
    {
        for (const QString &id : selectedIds) {
            const QString key = quoteIdKey(id);
            if (!key.isEmpty()) {
                m_selected.insert(key);
            }
        }
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() || !m_quotes ? 0 : static_cast<int>(m_quotes->size());
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || !m_quotes || index.row() < 0
            || index.row() >= m_quotes->size()) {
            return {};
        }
        const Quote &quote = m_quotes->at(index.row());
        switch (role) {
        case Qt::DisplayRole:
            return QStringLiteral("#%1 — %2 — %3")
                .arg(quote.sourceId, quote.speaker, quote.text.simplified());
        case Qt::CheckStateRole:
            return m_selected.contains(quote.sourceId) ? Qt::Checked : Qt::Unchecked;
        case Qt::ToolTipRole:
            return QStringLiteral("Dialogue ID: %1\nSpeaker: %2\n\n%3")
                .arg(quote.sourceId, quote.speaker, quote.text);
        default:
            return {};
        }
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        if (!index.isValid()) {
            return Qt::NoItemFlags;
        }
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
    }

    bool setData(const QModelIndex &index, const QVariant &value, int role) override
    {
        if (role != Qt::CheckStateRole || !index.isValid()) {
            return false;
        }
        return setRowSelected(index.row(),
                              static_cast<Qt::CheckState>(value.toInt()) == Qt::Checked);
    }

    bool setRowSelected(int row, bool selected)
    {
        if (!m_quotes || row < 0 || row >= m_quotes->size()) {
            return false;
        }
        const QString &id = m_quotes->at(row).sourceId;
        if (id.isEmpty()) {
            return false;
        }
        const bool wasSelected = m_selected.contains(id);
        if (selected) {
            m_selected.insert(id);
        } else {
            m_selected.remove(id);
        }
        if (wasSelected != selected) {
            const QModelIndex changed = index(row);
            emit dataChanged(changed, changed, {Qt::CheckStateRole});
        }
        return true;
    }

    void setRowsSelected(const QList<int> &rows, bool selected)
    {
        if (!m_quotes || rows.isEmpty()) {
            return;
        }
        QList<int> changed;
        changed.reserve(rows.size());
        for (int row : rows) {
            if (row < 0 || row >= m_quotes->size()) {
                continue;
            }
            const QString &id = m_quotes->at(row).sourceId;
            if (id.isEmpty()) {
                continue;
            }
            const bool wasSelected = m_selected.contains(id);
            if (selected) {
                m_selected.insert(id);
            } else {
                m_selected.remove(id);
            }
            if (wasSelected != selected) {
                changed.append(row);
            }
        }
        if (!changed.isEmpty()) {
            std::sort(changed.begin(), changed.end());
            emit dataChanged(index(changed.first()),
                             index(changed.last()),
                             {Qt::CheckStateRole});
        }
    }

    void clearAll()
    {
        if (!m_quotes || m_selected.isEmpty()) {
            return;
        }
        m_selected.clear();
        if (!m_quotes->isEmpty()) {
            emit dataChanged(index(0), index(static_cast<int>(m_quotes->size()) - 1),
                             {Qt::CheckStateRole});
        }
    }

    QStringList selectedIds() const
    {
        QStringList result;
        if (!m_quotes) {
            return result;
        }
        for (const Quote &quote : *m_quotes) {
            if (!quote.sourceId.isEmpty() && m_selected.contains(quote.sourceId)) {
                result.append(quote.sourceId);
            }
        }
        return result;
    }

    int selectedCount() const
    {
        return static_cast<int>(m_selected.size());
    }

private:
    QList<Quote> *m_quotes = nullptr;
    QSet<QString> m_selected;
};

} // namespace

ConfigDialog::ConfigDialog(const AppConfig &initialConfig,
                           const QList<Quote> &allQuotes,
                           const QString &configPath,
                           QWidget *parent)
    : QDialog(parent)
    , m_allQuotes(allQuotes)
    , m_configDir(QFileInfo(configPath).absoluteDir())
{
    setWindowTitle(
        QStringLiteral("Disco Parrot Wallpaper Configuration — %1")
            .arg(QFileInfo(configPath).absoluteFilePath()));
    setMinimumSize(980, 660);
    resize(1180, 760);

    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(120);

    m_quoteColor = initialConfig.wallpaper.quoteColor;
    m_speakerColor = initialConfig.wallpaper.speakerColor;

    QSet<QString> knownQuoteIds;
    for (const Quote &quote : m_allQuotes) {
        if (!quote.sourceId.isEmpty()) {
            knownQuoteIds.insert(quoteIdKey(quote.sourceId));
        }
    }
    QSet<QString> unknownQuoteIds;
    for (const QString &id : initialConfig.quoteIds) {
        const QString key = quoteIdKey(id);
        if (!key.isEmpty() && !knownQuoteIds.contains(key) && !unknownQuoteIds.contains(key)) {
            m_unknownQuoteIds.append(id);
            unknownQuoteIds.insert(key);
        }
    }
    m_quoteModel = new QuoteListModel(&m_allQuotes, initialConfig.quoteIds, this);
    m_quoteProxy = new QSortFilterProxyModel(this);
    m_quoteProxy->setSourceModel(m_quoteModel);
    m_quoteProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_quoteProxy->setFilterKeyColumn(0);

    auto *contentLayout = new QHBoxLayout;
    auto *tabs = new QTabWidget(this);
    tabs->addTab(createGeneralTab(), QStringLiteral("General"));
    tabs->addTab(createAppearanceTab(), QStringLiteral("Appearance"));
    tabs->addTab(createSpeakersTab(), QStringLiteral("Speakers"));
    tabs->addTab(createQuotesTab(), QStringLiteral("Quotes"));
    tabs->setMinimumWidth(440);
    contentLayout->addWidget(tabs, 1);

    auto *previewLayout = new QVBoxLayout;
    auto *previewHeaderRow = new QHBoxLayout;
    auto *previewHeading = new QLabel(QStringLiteral("Live preview"), this);
    QFont headingFont = previewHeading->font();
    headingFont.setBold(true);
    previewHeading->setFont(headingFont);
    previewHeaderRow->addWidget(previewHeading);
    previewHeaderRow->addStretch(1);
    m_nextQuoteButton = new QPushButton(QStringLiteral("Next quote"), this);
    m_nextQuoteButton->setObjectName(QStringLiteral("nextQuoteButton"));
    m_nextQuoteButton->setEnabled(false);
    m_nextQuoteButton->setToolTip(
        QStringLiteral("Preview the next eligible dialogue without changing the saved selection."));
    previewHeaderRow->addWidget(m_nextQuoteButton);
    previewLayout->addLayout(previewHeaderRow);

    m_previewLabel = new QLabel(QStringLiteral("Rendering preview…"), this);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setWordWrap(true);
    m_previewLabel->setMinimumSize(480, 270);
    m_previewLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_previewLabel->setStyleSheet(
        QStringLiteral("QLabel { background-color: #0b131a; color: #d8d6cf; "
                       "border: 1px solid #2a343d; border-radius: 4px; padding: 8px; }"));
    m_previewLabel->installEventFilter(this);
    previewLayout->addWidget(m_previewLabel, 1);

    m_previewMessage = new QLabel(
        QStringLiteral("The preview uses the current date and the settings in this window."), this);
    m_previewMessage->setObjectName(QStringLiteral("previewMessage"));
    m_previewMessage->setWordWrap(true);
    m_previewMessage->setStyleSheet(QStringLiteral("color: #8f989f;"));
    previewLayout->addWidget(m_previewMessage);
    contentLayout->addLayout(previewLayout, 2);

    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(contentLayout, 1);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        validateAndAccept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttons);

    m_backgroundEdit->setText(initialConfig.wallpaper.background);
    m_changeTimeEdit->setTime(
        QTime::fromMSecsSinceStartOfDay(initialConfig.wallpaper.changeTimeSeconds * 1000));
    setIntervalControls(initialConfig.wallpaper.intervalMinutes);
    m_scheduleModeCombo->setCurrentIndex(
        std::max(0,
                 m_scheduleModeCombo->findData(initialConfig.wallpaper.intervalMinutes > 0
                                                   ? QStringLiteral("interval")
                                                   : QStringLiteral("daily"))));
    updateScheduleControls();
    m_overlaySlider->setValue(
        std::clamp(static_cast<int>(std::lround(initialConfig.wallpaper.overlayOpacity * 100.0)),
                   0,
                   100));
    m_overlayValue->setText(QStringLiteral("%1%").arg(m_overlaySlider->value()));
    m_quoteFontCombo->setCurrentFont(QFont(initialConfig.wallpaper.quoteFontFamily));
    m_quoteSizeSpin->setValue(initialConfig.wallpaper.quoteFontSize);
    m_speakerFontCombo->setCurrentFont(QFont(initialConfig.wallpaper.speakerFontFamily));
    m_speakerSizeSpin->setValue(initialConfig.wallpaper.speakerFontSize);
    setColorButton(m_quoteColorButton, m_quoteColor);
    setColorButton(m_speakerColorButton, m_speakerColor);
    m_alignmentCombo->setCurrentIndex(
        std::max(0, m_alignmentCombo->findData(static_cast<int>(initialConfig.wallpaper.alignment))));

    const QSet<QString> selectedSpeakerKeys = [&initialConfig] {
        QSet<QString> keys;
        for (const QString &speaker : initialConfig.speakers) {
            const QString key = speakerKey(speaker);
            if (!key.isEmpty()) {
                keys.insert(key);
            }
        }
        return keys;
    }();
    QSet<QString> usedSpeakerKeys;
    QStringList speakerNames;
    QHash<QString, int> speakerCounts;
    for (const Quote &quote : m_allQuotes) {
        if (!speakerCounts.contains(quote.speaker)) {
            speakerNames.append(quote.speaker);
        }
        ++speakerCounts[quote.speaker];
    }
    std::sort(speakerNames.begin(), speakerNames.end(), [](const QString &left, const QString &right) {
        return speakerKey(left) < speakerKey(right);
    });
    for (const QString &speaker : speakerNames) {
        auto *item = new QListWidgetItem(
            QStringLiteral("%1 (%2)").arg(speaker).arg(speakerCounts.value(speaker)),
            m_speakerList);
        item->setData(Qt::UserRole, speaker);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const QString key = speakerKey(speaker);
        item->setCheckState(selectedSpeakerKeys.contains(key) ? Qt::Checked : Qt::Unchecked);
        if (selectedSpeakerKeys.contains(key)) {
            usedSpeakerKeys.insert(key);
        }
    }
    for (const QString &speaker : initialConfig.speakers) {
        const QString key = speakerKey(speaker);
        if (key.isEmpty() || usedSpeakerKeys.contains(key)) {
            continue;
        }
        auto *item = new QListWidgetItem(
            QStringLiteral("%1 (not available)").arg(speaker),
            m_speakerList);
        item->setData(Qt::UserRole, speaker);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        usedSpeakerKeys.insert(key);
    }

    QSet<QString> selectedMonitorKeys;
    for (const QString &monitor : initialConfig.wallpaper.monitors) {
        const QString key = monitorKey(monitor);
        if (!key.isEmpty()) {
            selectedMonitorKeys.insert(key);
        }
    }
    QSet<QString> availableMonitorKeys;
    const QHash<QString, MonitorModeInfo> waylandModes = queryWaylandMonitorModes();
    for (QScreen *screen : QGuiApplication::screens()) {
        const QString name = screen->name();
        const QString key = monitorKey(name);
        availableMonitorKeys.insert(key);

        const QSize logicalSize = screen->size();
        QSize physicalSize = logicalSize;
        qreal refreshRate = screen->refreshRate();
        const auto mode = waylandModes.constFind(name);
        if (mode != waylandModes.constEnd()) {
            physicalSize = mode->pixelSize;
            if (mode->refreshRate > 0.0) {
                refreshRate = mode->refreshRate;
            }
        } else if (QGuiApplication::platformName() != QStringLiteral("wayland")) {
            const qreal ratio = screen->devicePixelRatio();
            if (ratio > 0.0) {
                physicalSize = QSize(qRound(logicalSize.width() * ratio),
                                     qRound(logicalSize.height() * ratio));
            }
        }

        auto *item = new QListWidgetItem(
            monitorDisplayLabel(name, physicalSize, refreshRate),
            m_monitorList);
        item->setData(Qt::UserRole, name);
        const QString displayName =
            name.trimmed().isEmpty() ? QStringLiteral("Unnamed output") : name;
        QString tooltip =
            QStringLiteral("Output: %1\nPhysical mode: %2×%3")
                .arg(displayName)
                .arg(physicalSize.width())
                .arg(physicalSize.height());
        if (std::isfinite(refreshRate) && refreshRate > 0.0) {
            tooltip += QStringLiteral(" @ %1 Hz").arg(refreshRate, 0, 'f', 2);
        }
        if (logicalSize.width() > 0 && physicalSize.width() > 0) {
            tooltip += QStringLiteral("\nLogical size: %1×%2\nEffective scale: %3×")
                           .arg(logicalSize.width())
                           .arg(logicalSize.height())
                           .arg(static_cast<qreal>(physicalSize.width())
                                    / logicalSize.width(),
                                0,
                                'f',
                                2);
        }
        item->setToolTip(tooltip);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(selectedMonitorKeys.contains(key) ? Qt::Checked : Qt::Unchecked);
    }
    for (const QString &monitor : initialConfig.wallpaper.monitors) {
        const QString key = monitorKey(monitor);
        if (key.isEmpty() || availableMonitorKeys.contains(key)) {
            continue;
        }
        auto *item = new QListWidgetItem(
            QStringLiteral("%1 (not connected)").arg(monitor),
            m_monitorList);
        item->setData(Qt::UserRole, monitor);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        availableMonitorKeys.insert(key);
    }

    connectSignals();
    updateQuoteCount();
    schedulePreview();
}

QWidget *ConfigDialog::createGeneralTab()
{
    auto *tab = new QWidget(this);
    auto *layout = new QVBoxLayout(tab);

    auto *backgroundGroup = new QGroupBox(QStringLiteral("Background"), tab);
    auto *backgroundLayout = new QVBoxLayout(backgroundGroup);
    auto *backgroundHint = new QLabel(
        QStringLiteral("Use an image file, a directory of images, or leave empty for the "
                       "built-in backdrop. ~ and paths relative to config.json are supported."),
        backgroundGroup);
    backgroundHint->setWordWrap(true);
    backgroundLayout->addWidget(backgroundHint);

    auto *backgroundRow = new QHBoxLayout;
    m_backgroundEdit = new QLineEdit(backgroundGroup);
    m_backgroundEdit->setClearButtonEnabled(true);
    m_backgroundEdit->setPlaceholderText(QStringLiteral("Built-in backdrop"));
    backgroundRow->addWidget(m_backgroundEdit, 1);

    auto *fileButton = new QPushButton(QStringLiteral("File…"), backgroundGroup);
    auto *directoryButton = new QPushButton(QStringLiteral("Directory…"), backgroundGroup);
    auto *clearButton = new QPushButton(QStringLiteral("Clear"), backgroundGroup);
    backgroundRow->addWidget(fileButton);
    backgroundRow->addWidget(directoryButton);
    backgroundRow->addWidget(clearButton);
    backgroundLayout->addLayout(backgroundRow);
    layout->addWidget(backgroundGroup);

    connect(fileButton, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Choose background image"),
            expandBrowseStart(m_backgroundEdit->text()),
            QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp *.gif *.tif *.tiff *.svg)"));
        if (!path.isEmpty()) {
            m_backgroundEdit->setText(path);
        }
    });
    connect(directoryButton, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(
            this,
            QStringLiteral("Choose background directory"),
            expandBrowseStart(m_backgroundEdit->text()));
        if (!path.isEmpty()) {
            m_backgroundEdit->setText(path);
        }
    });
    connect(clearButton, &QPushButton::clicked, this, [this] {
        m_backgroundEdit->clear();
    });

    auto *scheduleGroup = new QGroupBox(QStringLiteral("Schedule"), tab);
    auto *scheduleLayout = new QFormLayout(scheduleGroup);
    m_scheduleModeCombo = new QComboBox(scheduleGroup);
    m_scheduleModeCombo->setObjectName(QStringLiteral("scheduleModeCombo"));
    m_scheduleModeCombo->addItem(QStringLiteral("Daily at a specific time"),
                                 QStringLiteral("daily"));
    m_scheduleModeCombo->addItem(QStringLiteral("Fixed interval"),
                                 QStringLiteral("interval"));
    scheduleLayout->addRow(QStringLiteral("Schedule mode:"), m_scheduleModeCombo);

    m_changeTimeEdit = new QTimeEdit(scheduleGroup);
    m_changeTimeEdit->setDisplayFormat(QStringLiteral("HH:mm"));
    m_changeTimeEdit->setToolTip(
        QStringLiteral("Local time when the daily quote and background change."));
    scheduleLayout->addRow(QStringLiteral("Change quote at:"), m_changeTimeEdit);

    auto *intervalRow = new QWidget(scheduleGroup);
    auto *intervalLayout = new QHBoxLayout(intervalRow);
    intervalLayout->setContentsMargins(0, 0, 0, 0);
    m_intervalValueSpin = new QSpinBox(intervalRow);
    m_intervalValueSpin->setObjectName(QStringLiteral("intervalValueSpin"));
    m_intervalValueSpin->setMinimum(1);
    m_intervalValueSpin->setMaximum(kMaximumIntervalMinutes);
    intervalLayout->addWidget(m_intervalValueSpin, 1);
    m_intervalUnitCombo = new QComboBox(intervalRow);
    m_intervalUnitCombo->setObjectName(QStringLiteral("intervalUnitCombo"));
    m_intervalUnitCombo->addItem(QStringLiteral("minutes"), 1);
    m_intervalUnitCombo->addItem(QStringLiteral("hours"), 60);
    m_intervalUnitCombo->addItem(QStringLiteral("days"), 1440);
    intervalLayout->addWidget(m_intervalUnitCombo);
    scheduleLayout->addRow(QStringLiteral("Repeat every:"), intervalRow);

    m_scheduleSummaryLabel = new QLabel(scheduleGroup);
    m_scheduleSummaryLabel->setWordWrap(true);
    scheduleLayout->addRow(QStringLiteral("Summary:"), m_scheduleSummaryLabel);
    auto *scheduleHint = new QLabel(
        QStringLiteral("Daily mode uses a local cutover time. Fixed intervals are aligned to "
                       "Unix epoch boundaries, so 1 hour changes at the top of each hour and "
                       "5 minutes changes on each 5-minute boundary."),
        scheduleGroup);
    scheduleHint->setWordWrap(true);
    scheduleLayout->addRow(scheduleHint);
    layout->addWidget(scheduleGroup);

    auto *monitorGroup = new QGroupBox(QStringLiteral("Monitors"), tab);
    auto *monitorLayout = new QVBoxLayout(monitorGroup);
    auto *monitorHint = new QLabel(
        QStringLiteral("Check monitors to use. Leave all unchecked to show the wallpaper on "
                       "every connected monitor."),
        monitorGroup);
    monitorHint->setWordWrap(true);
    monitorLayout->addWidget(monitorHint);
    m_monitorList = new QListWidget(monitorGroup);
    m_monitorList->setMaximumHeight(120);
    monitorLayout->addWidget(m_monitorList);
    layout->addWidget(monitorGroup);
    layout->addStretch(1);
    return tab;
}

QWidget *ConfigDialog::createAppearanceTab()
{
    auto *tab = new QWidget(this);
    auto *layout = new QFormLayout(tab);

    auto *overlayRow = new QWidget(tab);
    auto *overlayLayout = new QHBoxLayout(overlayRow);
    overlayLayout->setContentsMargins(0, 0, 0, 0);
    m_overlaySlider = new QSlider(Qt::Horizontal, overlayRow);
    m_overlaySlider->setRange(0, 100);
    overlayLayout->addWidget(m_overlaySlider, 1);
    m_overlayValue = new QLabel(overlayRow);
    m_overlayValue->setMinimumWidth(38);
    m_overlayValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    overlayLayout->addWidget(m_overlayValue);
    layout->addRow(QStringLiteral("Background overlay:"), overlayRow);

    m_quoteFontCombo = new QFontComboBox(tab);
    layout->addRow(QStringLiteral("Quote font:"), m_quoteFontCombo);
    m_quoteSizeSpin = new QSpinBox(tab);
    m_quoteSizeSpin->setRange(8, 400);
    m_quoteSizeSpin->setSuffix(QStringLiteral(" px"));
    layout->addRow(QStringLiteral("Quote font size:"), m_quoteSizeSpin);

    m_speakerFontCombo = new QFontComboBox(tab);
    layout->addRow(QStringLiteral("Speaker font:"), m_speakerFontCombo);
    m_speakerSizeSpin = new QSpinBox(tab);
    m_speakerSizeSpin->setRange(6, 200);
    m_speakerSizeSpin->setSuffix(QStringLiteral(" px"));
    layout->addRow(QStringLiteral("Speaker font size:"), m_speakerSizeSpin);

    m_quoteColorButton = new QPushButton(tab);
    m_quoteColorButton->setToolTip(QStringLiteral("Choose the quote text color."));
    layout->addRow(QStringLiteral("Quote color:"), m_quoteColorButton);
    m_speakerColorButton = new QPushButton(tab);
    m_speakerColorButton->setToolTip(QStringLiteral("Choose the speaker text color."));
    layout->addRow(QStringLiteral("Speaker color:"), m_speakerColorButton);

    m_alignmentCombo = new QComboBox(tab);
    m_alignmentCombo->addItem(QStringLiteral("Left"), static_cast<int>(TextAlignment::Left));
    m_alignmentCombo->addItem(QStringLiteral("Center"), static_cast<int>(TextAlignment::Center));
    m_alignmentCombo->addItem(QStringLiteral("Right"), static_cast<int>(TextAlignment::Right));
    layout->addRow(QStringLiteral("Text alignment:"), m_alignmentCombo);

    auto *hint = new QLabel(
        QStringLiteral("Font sizes are maximums at 1920×1080. The renderer scales them per monitor "
                       "and shrinks text automatically to fit."),
        tab);
    hint->setWordWrap(true);
    layout->addRow(hint);
    return tab;
}

QWidget *ConfigDialog::createSpeakersTab()
{
    auto *tab = new QWidget(this);
    auto *layout = new QVBoxLayout(tab);

    auto *hint = new QLabel(
        QStringLiteral("Check the speakers to include. Leave all unchecked to allow every "
                       "speaker."),
        tab);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_speakerFilter = new QLineEdit(tab);
    m_speakerFilter->setPlaceholderText(QStringLiteral("Filter speakers…"));
    m_speakerFilter->setClearButtonEnabled(true);
    layout->addWidget(m_speakerFilter);

    auto *selectionRow = new QHBoxLayout;
    auto *selectAllButton = new QPushButton(QStringLiteral("Select all"), tab);
    auto *allowAllButton = new QPushButton(QStringLiteral("Allow all (clear)"), tab);
    selectionRow->addWidget(selectAllButton);
    selectionRow->addWidget(allowAllButton);
    selectionRow->addStretch(1);
    layout->addLayout(selectionRow);

    m_speakerList = new QListWidget(tab);
    m_speakerList->setAlternatingRowColors(true);
    layout->addWidget(m_speakerList, 1);

    connect(selectAllButton, &QPushButton::clicked, this, [this] {
        setSelectedSpeakers(true);
    });
    connect(allowAllButton, &QPushButton::clicked, this, [this] {
        setSelectedSpeakers(false);
    });
    return tab;
}

QWidget *ConfigDialog::createQuotesTab()
{
    auto *tab = new QWidget(this);
    auto *layout = new QVBoxLayout(tab);

    auto *hint = new QLabel(
        QStringLiteral("Check specific dialogues to use as the quote pool. Leave all unchecked "
                       "to use every eligible dialogue from the SQLite database. Search by "
                       "text, speaker, or conversation:dialogue ID."),
        tab);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_quoteSearch = new QLineEdit(tab);
    m_quoteSearch->setObjectName(QStringLiteral("quoteSearch"));
    m_quoteSearch->setPlaceholderText(QStringLiteral("Search all dialogues…"));
    m_quoteSearch->setClearButtonEnabled(true);
    layout->addWidget(m_quoteSearch);

    auto *selectionRow = new QHBoxLayout;
    auto *selectVisibleButton = new QPushButton(QStringLiteral("Select visible"), tab);
    selectVisibleButton->setObjectName(QStringLiteral("selectVisibleQuotes"));
    auto *clearVisibleButton = new QPushButton(QStringLiteral("Clear visible"), tab);
    clearVisibleButton->setObjectName(QStringLiteral("clearVisibleQuotes"));
    auto *clearAllButton = new QPushButton(QStringLiteral("Clear all"), tab);
    clearAllButton->setObjectName(QStringLiteral("clearAllQuotes"));
    selectionRow->addWidget(selectVisibleButton);
    selectionRow->addWidget(clearVisibleButton);
    selectionRow->addWidget(clearAllButton);
    selectionRow->addStretch(1);
    layout->addLayout(selectionRow);

    m_quoteCountLabel = new QLabel(tab);
    m_quoteCountLabel->setObjectName(QStringLiteral("quoteCountLabel"));
    m_quoteCountLabel->setWordWrap(true);
    layout->addWidget(m_quoteCountLabel);

    m_quoteList = new QListView(tab);
    m_quoteList->setObjectName(QStringLiteral("quoteList"));
    m_quoteList->setModel(m_quoteProxy);
    m_quoteList->setAlternatingRowColors(true);
    m_quoteList->setUniformItemSizes(true);
    m_quoteList->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_quoteList, 1);

    connect(m_quoteSearch, &QLineEdit::textChanged, this, [this](const QString &filter) {
        filterQuotesList(filter);
    });
    connect(selectVisibleButton, &QPushButton::clicked, this, [this] {
        selectVisibleQuotes(true);
    });
    connect(clearVisibleButton, &QPushButton::clicked, this, [this] {
        selectVisibleQuotes(false);
    });
    connect(clearAllButton, &QPushButton::clicked, this, [this] {
        clearAllQuotes();
    });
    return tab;
}

void ConfigDialog::connectSignals()
{
    connect(m_previewTimer, &QTimer::timeout, this, [this] {
        updatePreview();
    });
    connect(m_nextQuoteButton, &QPushButton::clicked, this, [this] {
        showNextPreviewQuote();
    });
    connect(m_backgroundEdit, &QLineEdit::textChanged, this, [this] {
        schedulePreview();
    });
    connect(m_changeTimeEdit, &QTimeEdit::timeChanged, this, [this] {
        schedulePreview();
    });
    connect(m_scheduleModeCombo, &QComboBox::currentIndexChanged, this, [this] {
        updateScheduleControls();
        schedulePreview();
    });
    connect(m_intervalValueSpin, &QSpinBox::valueChanged, this, [this] {
        updateScheduleControls();
        schedulePreview();
    });
    connect(m_intervalUnitCombo, &QComboBox::currentIndexChanged, this, [this] {
        updateScheduleControls();
        schedulePreview();
    });
    connect(m_monitorList, &QListWidget::itemChanged, this, [this] {
        schedulePreview();
    });
    connect(m_overlaySlider, &QSlider::valueChanged, this, [this](int value) {
        m_overlayValue->setText(QStringLiteral("%1%").arg(value));
        schedulePreview();
    });
    connect(m_quoteFontCombo, &QFontComboBox::currentFontChanged, this, [this] {
        schedulePreview();
    });
    connect(m_quoteSizeSpin, &QSpinBox::valueChanged, this, [this] {
        schedulePreview();
    });
    connect(m_speakerFontCombo, &QFontComboBox::currentFontChanged, this, [this] {
        schedulePreview();
    });
    connect(m_speakerSizeSpin, &QSpinBox::valueChanged, this, [this] {
        schedulePreview();
    });
    connect(m_alignmentCombo, &QComboBox::currentIndexChanged, this, [this] {
        schedulePreview();
    });
    connect(m_speakerList, &QListWidget::itemChanged, this, [this] {
        schedulePreview();
    });
    connect(m_speakerFilter, &QLineEdit::textChanged, this, [this](const QString &filter) {
        filterSpeakers(filter);
    });
    connect(m_quoteModel, &QAbstractItemModel::dataChanged, this, [this] {
        updateQuoteCount();
        schedulePreview();
    });
    connect(m_quoteColorButton, &QPushButton::clicked, this, [this] {
        chooseColor(true);
    });
    connect(m_speakerColorButton, &QPushButton::clicked, this, [this] {
        chooseColor(false);
    });
}

void ConfigDialog::schedulePreview()
{
    m_previewTimer->start();
}

AppConfig ConfigDialog::config() const
{
    AppConfig result;
    for (int i = 0; i < m_speakerList->count(); ++i) {
        const QListWidgetItem *item = m_speakerList->item(i);
        if (item->checkState() == Qt::Checked) {
            result.speakers.append(item->data(Qt::UserRole).toString());
        }
    }
    result.quoteIds = selectedQuoteIds();

    WallpaperSettings &wallpaper = result.wallpaper;
    wallpaper.changeTimeSeconds = m_changeTimeEdit->time().msecsSinceStartOfDay() / 1000;
    wallpaper.intervalMinutes = configuredIntervalMinutes();
    wallpaper.background = m_backgroundEdit->text().trimmed();
    for (int i = 0; i < m_monitorList->count(); ++i) {
        const QListWidgetItem *item = m_monitorList->item(i);
        if (item->checkState() == Qt::Checked) {
            wallpaper.monitors.append(item->data(Qt::UserRole).toString());
        }
    }
    wallpaper.overlayOpacity = m_overlaySlider->value() / 100.0;
    wallpaper.quoteFontFamily = m_quoteFontCombo->currentFont().family();
    wallpaper.quoteFontSize = m_quoteSizeSpin->value();
    wallpaper.speakerFontFamily = m_speakerFontCombo->currentFont().family();
    wallpaper.speakerFontSize = m_speakerSizeSpin->value();
    wallpaper.quoteColor = m_quoteColor;
    wallpaper.speakerColor = m_speakerColor;
    wallpaper.alignment =
        static_cast<TextAlignment>(m_alignmentCombo->currentData().toInt());
    return result;
}

void ConfigDialog::updatePreview()
{
    renderPreview(false);
}

void ConfigDialog::showNextPreviewQuote()
{
    renderPreview(true);
}

void ConfigDialog::renderPreview(bool advance)
{
    const AppConfig previewConfig = config();
    const QList<Quote> eligibleQuotes =
        filterQuotes(m_allQuotes, previewConfig.speakers, previewConfig.quoteIds);
    if (eligibleQuotes.isEmpty()) {
        m_previewQuoteId.clear();
        m_nextQuoteButton->setEnabled(false);
        setPreviewPlaceholder(
            QStringLiteral("No dialogues match the selected speakers and quote selection.\n"
                           "Allow more speakers or clear the quote selection to include "
                           "eligible dialogues."));
        m_previewMessage->setText(
            QStringLiteral("The current speaker and quote filters leave no eligible dialogues."));
        return;
    }

    const PeriodInfo period = periodFor(QDateTime::currentDateTime(),
                                        previewConfig.wallpaper.changeTimeSeconds,
                                        previewConfig.wallpaper.intervalMinutes);
    const auto previewKey = [](const Quote &candidate) {
        return candidate.sourceId.isEmpty()
                   ? candidate.speaker + QChar(0x1f) + candidate.text
                   : candidate.sourceId;
    };
    const Quote scheduledQuote =
        pickQuote(eligibleQuotes, period.key, period.ordinal);
    qsizetype scheduledIndex = eligibleQuotes.indexOf(scheduledQuote);
    if (scheduledIndex < 0) {
        scheduledIndex = 0;
    }
    qsizetype currentIndex = -1;
    if (!m_previewQuoteId.isEmpty()) {
        for (qsizetype i = 0; i < eligibleQuotes.size(); ++i) {
            if (previewKey(eligibleQuotes.at(i)) == m_previewQuoteId) {
                currentIndex = i;
                break;
            }
        }
    }
    qsizetype selectedIndex = currentIndex >= 0 ? currentIndex : scheduledIndex;
    if (advance) {
        selectedIndex = (selectedIndex + 1) % eligibleQuotes.size();
    }
    const Quote quote = eligibleQuotes.at(selectedIndex);
    m_previewQuoteId = previewKey(quote);
    m_nextQuoteButton->setEnabled(eligibleQuotes.size() > 1);

    const BackgroundResolution backgroundSelection =
        resolveBackground(previewConfig.wallpaper.background,
                          m_configDir,
                          period.key,
                          period.backgroundOrdinal);

    QImage background;
    QString statusMessage;
    if (!backgroundSelection.warning.isEmpty()) {
        statusMessage = backgroundSelection.warning;
        m_cachedBackgroundPath.clear();
        m_cachedBackground = QImage();
        m_cachedBackgroundWarning.clear();
    } else if (!backgroundSelection.path.isEmpty()) {
        if (backgroundSelection.path != m_cachedBackgroundPath) {
            m_cachedBackgroundPath = backgroundSelection.path;
            m_cachedBackground = QImage();
            m_cachedBackgroundWarning.clear();
            QImage loaded;
            QString imageError;
            if (loadBackgroundImage(backgroundSelection.path, &loaded, &imageError)) {
                m_cachedBackground = loaded;
            } else {
                m_cachedBackgroundWarning =
                    imageError + QStringLiteral("; using the built-in backdrop.");
            }
        }
        background = m_cachedBackground;
        if (!m_cachedBackgroundWarning.isEmpty()) {
            statusMessage = m_cachedBackgroundWarning;
        }
    } else {
        m_cachedBackgroundPath.clear();
        m_cachedBackground = QImage();
        m_cachedBackgroundWarning.clear();
    }

    m_previewImage = renderWallpaper(QSize(960, 540), previewConfig.wallpaper, quote, background);
    m_previewIsImage = true;
    m_previewLabel->setText(QString());
    updatePreviewPixmap();
    QString previewDescription =
        QStringLiteral("Previewing %1 — quote by %2").arg(
            period.start.toString(QStringLiteral("yyyy-MM-dd HH:mm")), quote.speaker);
    if (!quote.sourceId.isEmpty()) {
        previewDescription += QStringLiteral(" (#%1)").arg(quote.sourceId);
    }
    previewDescription += QLatin1Char('.');
    m_previewMessage->setText(
        statusMessage.isEmpty() ? previewDescription : statusMessage);
}

void ConfigDialog::updatePreviewPixmap()
{
    if (!m_previewIsImage || m_previewImage.isNull() || !m_previewLabel) {
        return;
    }
    QSize target = m_previewLabel->size();
    if (target.width() <= 0 || target.height() <= 0) {
        target = QSize(960, 540);
    }
    m_previewLabel->setPixmap(QPixmap::fromImage(
        m_previewImage.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
}

void ConfigDialog::setPreviewPlaceholder(const QString &message)
{
    m_previewIsImage = false;
    m_previewImage = QImage();
    m_previewLabel->setPixmap(QPixmap());
    m_previewLabel->setText(message);
}

void ConfigDialog::filterSpeakers(const QString &filter)
{
    const QString needle = filter.trimmed();
    for (int i = 0; i < m_speakerList->count(); ++i) {
        QListWidgetItem *item = m_speakerList->item(i);
        const QString name = item->data(Qt::UserRole).toString();
        item->setHidden(!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive));
    }
}

void ConfigDialog::setSelectedSpeakers(bool checked)
{
    for (int i = 0; i < m_speakerList->count(); ++i) {
        QListWidgetItem *item = m_speakerList->item(i);
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }
    schedulePreview();
}

void ConfigDialog::filterQuotesList(const QString &filter)
{
    m_quoteProxy->setFilterFixedString(filter.trimmed());
    updateQuoteCount();
}

void ConfigDialog::updateQuoteCount()
{
    if (!m_quoteModel || !m_quoteProxy || !m_quoteCountLabel) {
        return;
    }
    auto *model = static_cast<QuoteListModel *>(m_quoteModel);
    const int total = model->rowCount();
    const int visible = m_quoteProxy->rowCount();
    const int selected = model->selectedCount();
    QString text = QStringLiteral("Showing %1 of %2 dialogues — %3 selected.")
                       .arg(visible)
                       .arg(total)
                       .arg(selected);
    if (!m_unknownQuoteIds.isEmpty()) {
        text += QStringLiteral(" %1 configured ID(s) were not found in the database and are "
                               "preserved; use Clear all to remove them.")
                    .arg(m_unknownQuoteIds.size());
    } else if (selected == 0) {
        text += QStringLiteral(" No explicit selection: all eligible dialogues are used.");
    }
    m_quoteCountLabel->setText(text);
}

void ConfigDialog::selectVisibleQuotes(bool selected)
{
    auto *model = static_cast<QuoteListModel *>(m_quoteModel);
    QList<int> sourceRows;
    sourceRows.reserve(m_quoteProxy->rowCount());
    for (int row = 0; row < m_quoteProxy->rowCount(); ++row) {
        sourceRows.append(m_quoteProxy->mapToSource(m_quoteProxy->index(row, 0)).row());
    }
    model->setRowsSelected(sourceRows, selected);
}

void ConfigDialog::clearAllQuotes()
{
    static_cast<QuoteListModel *>(m_quoteModel)->clearAll();
    m_unknownQuoteIds.clear();
    updateQuoteCount();
    schedulePreview();
}

QStringList ConfigDialog::selectedQuoteIds() const
{
    QStringList ids =
        static_cast<const QuoteListModel *>(m_quoteModel)->selectedIds();
    ids.append(m_unknownQuoteIds);
    return ids;
}

void ConfigDialog::chooseColor(bool quoteColor)
{
    QPushButton *button = quoteColor ? m_quoteColorButton : m_speakerColorButton;
    QColor &target = quoteColor ? m_quoteColor : m_speakerColor;
    const QColor selected = QColorDialog::getColor(
        target, this, quoteColor ? QStringLiteral("Choose quote color")
                                 : QStringLiteral("Choose speaker color"));
    if (!selected.isValid()) {
        return;
    }
    target = selected;
    setColorButton(button, target);
    schedulePreview();
}

void ConfigDialog::setColorButton(QPushButton *button, const QColor &color)
{
    const QColor normalized = color.isValid() ? color : QColor(Qt::black);
    const QString textColor =
        normalized.lightness() < 128 ? QStringLiteral("#ffffff") : QStringLiteral("#111111");
    button->setText(normalized.name(QColor::HexRgb).toUpper());
    button->setStyleSheet(
        QStringLiteral("QPushButton { background-color: %1; color: %2; font-weight: 600; "
                       "padding: 6px 12px; }")
            .arg(normalized.name(QColor::HexRgb), textColor));
}

void ConfigDialog::setIntervalControls(int intervalMinutes)
{
    const int minutes = intervalMinutes > 0 ? intervalMinutes : 60;
    int unit = 1;
    if (minutes % 1440 == 0) {
        unit = 1440;
    } else if (minutes % 60 == 0) {
        unit = 60;
    }
    m_intervalUnitCombo->setCurrentIndex(
        std::max(0, m_intervalUnitCombo->findData(unit)));
    m_intervalValueSpin->setMaximum(std::max(1, kMaximumIntervalMinutes / unit));
    m_intervalValueSpin->setValue(minutes / unit);
}

void ConfigDialog::updateScheduleControls()
{
    const bool intervalMode =
        m_scheduleModeCombo->currentData().toString() == QStringLiteral("interval");
    m_changeTimeEdit->setEnabled(!intervalMode);
    m_intervalValueSpin->setEnabled(intervalMode);
    m_intervalUnitCombo->setEnabled(intervalMode);

    const int unit = std::max(1, m_intervalUnitCombo->currentData().toInt());
    m_intervalValueSpin->setMaximum(std::max(1, kMaximumIntervalMinutes / unit));
    const int activeInterval = configuredIntervalMinutes();
    m_scheduleSummaryLabel->setText(
        QStringLiteral("Active: %1")
            .arg(scheduleSummary(m_changeTimeEdit->time().msecsSinceStartOfDay() / 1000,
                                 activeInterval)));
}

int ConfigDialog::configuredIntervalMinutes() const
{
    if (m_scheduleModeCombo->currentData().toString() != QStringLiteral("interval")) {
        return 0;
    }
    const qint64 unit = std::max(1, m_intervalUnitCombo->currentData().toInt());
    const qint64 minutes = static_cast<qint64>(m_intervalValueSpin->value()) * unit;
    return static_cast<int>(
        std::clamp<qint64>(minutes, 1, kMaximumIntervalMinutes));
}

void ConfigDialog::validateAndAccept()
{
    QString error;
    if (!validateForSave(&error)) {
        QMessageBox::warning(this, QStringLiteral("Cannot save configuration"), error);
        return;
    }
    accept();
}

bool ConfigDialog::validateForSave(QString *error) const
{
    const AppConfig current = config();
    const QList<Quote> eligibleQuotes =
        filterQuotes(m_allQuotes, current.speakers, current.quoteIds);
    if (eligibleQuotes.isEmpty()) {
        *error = QStringLiteral(
            "No dialogues match the selected speakers and quote selection. Allow a speaker "
            "with available dialogues or clear the quote selection.");
        return false;
    }
    return true;
}

bool ConfigDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_previewLabel && event->type() == QEvent::Resize) {
        updatePreviewPixmap();
    }
    return QDialog::eventFilter(watched, event);
}

} // namespace disco
