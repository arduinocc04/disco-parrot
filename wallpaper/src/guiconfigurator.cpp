#include "guiconfigurator.h"

#include "background.h"
#include "displayinfo.h"
#include "renderer.h"
#include "schedule.h"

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
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSlider>
#include <QSpinBox>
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

    auto *contentLayout = new QHBoxLayout;
    auto *tabs = new QTabWidget(this);
    tabs->addTab(createGeneralTab(), QStringLiteral("General"));
    tabs->addTab(createAppearanceTab(), QStringLiteral("Appearance"));
    tabs->addTab(createSpeakersTab(), QStringLiteral("Speakers"));
    tabs->setMinimumWidth(440);
    contentLayout->addWidget(tabs, 1);

    auto *previewLayout = new QVBoxLayout;
    auto *previewHeading = new QLabel(QStringLiteral("Live preview"), this);
    QFont headingFont = previewHeading->font();
    headingFont.setBold(true);
    previewHeading->setFont(headingFont);
    previewLayout->addWidget(previewHeading);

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
    m_changeTimeEdit = new QTimeEdit(scheduleGroup);
    m_changeTimeEdit->setDisplayFormat(QStringLiteral("HH:mm"));
    m_changeTimeEdit->setToolTip(
        QStringLiteral("Local time when the daily quote and background change."));
    scheduleLayout->addRow(QStringLiteral("Change quote at:"), m_changeTimeEdit);
    auto *scheduleHint = new QLabel(
        QStringLiteral("Local time. Before this time the previous logical day is shown."),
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

void ConfigDialog::connectSignals()
{
    connect(m_previewTimer, &QTimer::timeout, this, [this] {
        updatePreview();
    });
    connect(m_backgroundEdit, &QLineEdit::textChanged, this, [this] {
        schedulePreview();
    });
    connect(m_changeTimeEdit, &QTimeEdit::timeChanged, this, [this] {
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

    WallpaperSettings &wallpaper = result.wallpaper;
    wallpaper.changeTimeSeconds = m_changeTimeEdit->time().msecsSinceStartOfDay() / 1000;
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
    const AppConfig previewConfig = config();
    QStringList unmatched;
    const QList<Quote> eligibleQuotes =
        filterQuotes(m_allQuotes, previewConfig.speakers, &unmatched);
    if (eligibleQuotes.isEmpty()) {
        setPreviewPlaceholder(
            QStringLiteral("No quotes match the selected speakers.\n"
                           "Choose an available speaker or leave all unchecked to allow every "
                           "speaker."));
        m_previewMessage->setText(
            QStringLiteral("The current speaker selection has no matching quotes."));
        return;
    }

    const QDate periodDate =
        logicalDateFor(QDateTime::currentDateTime(), previewConfig.wallpaper.changeTimeSeconds);
    const Quote quote = pickQuote(eligibleQuotes, periodDate);
    const BackgroundResolution backgroundSelection =
        resolveBackground(previewConfig.wallpaper.background, m_configDir, periodDate);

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
    m_previewMessage->setText(
        statusMessage.isEmpty()
            ? QStringLiteral("Previewing %1 — quote by %2.")
                  .arg(periodDate.toString(Qt::ISODate), quote.speaker)
            : statusMessage);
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
    const QList<Quote> eligibleQuotes = filterQuotes(m_allQuotes, current.speakers, nullptr);
    if (eligibleQuotes.isEmpty()) {
        *error = QStringLiteral(
            "No quotes match the selected speakers. Choose a speaker with available quotes, "
            "or leave all speakers unchecked to allow every speaker.");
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
