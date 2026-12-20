#include "service.h"

#include "background.h"
#include "log.h"
#include "renderer.h"
#include "schedule.h"
#include "wallpaperwindow.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QSet>

namespace disco {
namespace {

constexpr int kMaximumRefreshDelayMs = 30000;

QString monitorKey(const QString &name)
{
    return name.simplified().toCaseFolded();
}

} // namespace

WallpaperService::WallpaperService(Paths paths, QObject *parent)
    : QObject(parent)
    , m_paths(std::move(paths))
{
    m_configDebounceTimer.setSingleShot(true);
    m_configDebounceTimer.setInterval(200);
    m_refreshTimer.setSingleShot(true);

    connect(&m_configDebounceTimer, &QTimer::timeout, this, [this] {
        handleConfigFileChanged();
    });
    connect(&m_refreshTimer, &QTimer::timeout, this, [this] {
        renderForCurrentTime(false);
    });
}

WallpaperService::~WallpaperService()
{
    clearWindows();
}

bool WallpaperService::loadState(AppConfig *config,
                                 QList<Quote> *eligibleQuotes,
                                 QString *error) const
{
    AppConfig loadedConfig;
    if (!loadConfigFile(m_paths.configPath, &loadedConfig, error)) {
        return false;
    }

    QList<Quote> allQuotes;
    if (!loadQuotes(m_paths.databasePath, &allQuotes, error)) {
        return false;
    }

    QStringList unmatchedSpeakers;
    QStringList unmatchedQuoteIds;
    const QList<Quote> selected = filterQuotes(allQuotes,
                                               loadedConfig.speakers,
                                               loadedConfig.quoteIds,
                                               &unmatchedSpeakers,
                                               &unmatchedQuoteIds);
    for (const QString &name : unmatchedSpeakers) {
        logWarning(
            QStringLiteral("speaker %1 in %2 matches no quotes").arg(name, m_paths.configPath));
    }
    for (const QString &id : unmatchedQuoteIds) {
        logWarning(QStringLiteral("quote id %1 in %2 was not found in the dialogue database")
                       .arg(id, m_paths.configPath));
    }
    if (selected.isEmpty()) {
        *error = QStringLiteral(
                     "no quotes match the configured speaker and quote_id filters in %1; "
                     "leave both empty to allow every dialogue")
                     .arg(m_paths.configPath);
        return false;
    }

    *config = loadedConfig;
    *eligibleQuotes = selected;
    return true;
}

bool WallpaperService::start(QString *error)
{
    if (!loadState(&m_config, &m_eligibleQuotes, error)) {
        return false;
    }

    QString stateError;
    if (!loadQuoteOverride(m_paths.statePath, &m_quoteOverride, &stateError)) {
        logWarning(QStringLiteral("could not load saved quote state: %1").arg(stateError));
        m_quoteOverride = QuoteOverride{};
    }

    watchConfig();
    m_controlServer.setNextHandler([this](Quote *nextQuote, QString *handlerError) {
        return cycleNextQuote(nextQuote, handlerError);
    });
    if (!m_controlServer.start(m_paths.socketPath, error)) {
        return false;
    }

    renderForCurrentTime(true);
    rebuildWindows();

    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *) {
        scheduleWindowRebuild();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen *) {
        scheduleWindowRebuild();
    });
    return true;
}

void WallpaperService::watchConfig()
{
    disconnect(&m_watcher, nullptr, this, nullptr);
    if (!m_watcher.files().contains(m_paths.configPath) && QFile::exists(m_paths.configPath)) {
        if (!m_watcher.addPath(m_paths.configPath)) {
            logWarning(QStringLiteral("cannot watch %1 for changes").arg(m_paths.configPath));
        }
    }
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &) {
        m_configDebounceTimer.start();
    });
}

void WallpaperService::handleConfigFileChanged()
{
    // Editors commonly replace the file atomically; re-add the path after processing.
    m_watcher.removePath(m_paths.configPath);

    AppConfig newConfig;
    QList<Quote> newEligibleQuotes;
    QString error;
    if (!loadState(&newConfig, &newEligibleQuotes, &error)) {
        logWarning(QStringLiteral("config reload failed: %1").arg(error));
        watchConfig();
        return;
    }

    m_config = newConfig;
    m_eligibleQuotes = newEligibleQuotes;
    clearWindows();
    renderForCurrentTime(true);
    rebuildWindows();
    watchConfig();
}

void WallpaperService::clearWindows()
{
    for (auto &entry : m_windows) {
        WallpaperWindow *window = entry.second.get();
        window->hide();
        window->close();
    }
    m_windows.clear();
}

void WallpaperService::rebuildWindows()
{
    clearWindows();

    const QList<QScreen *> screens = QGuiApplication::screens();
    QSet<QString> availableMonitorNames;
    for (QScreen *screen : screens) {
        availableMonitorNames.insert(monitorKey(screen->name()));
    }

    QSet<QString> configuredMonitorNames;
    for (const QString &monitor : m_config.wallpaper.monitors) {
        const QString key = monitorKey(monitor);
        if (key.isEmpty()) {
            continue;
        }
        configuredMonitorNames.insert(key);
        if (!availableMonitorNames.contains(key)) {
            logWarning(QStringLiteral("monitor %1 in %2 is not connected")
                           .arg(monitor, m_paths.configPath));
        }
    }

    for (QScreen *screen : screens) {
        if (!configuredMonitorNames.isEmpty()
            && !configuredMonitorNames.contains(monitorKey(screen->name()))) {
            continue;
        }

        auto window = std::make_unique<WallpaperWindow>(screen);
        if (!window->layerShellReady()) {
            continue;
        }
        window->setContent(m_config.wallpaper, m_quote, m_background);
        window->show();
        m_windows.emplace(screen, std::move(window));
    }

    if (m_windows.empty()) {
        QStringList available;
        for (QScreen *screen : screens) {
            available.append(screen->name());
        }
        logWarning(QStringLiteral("no wallpaper windows were created (available monitors: %1)")
                       .arg(available.isEmpty() ? QStringLiteral("none")
                                                : available.join(QStringLiteral(", "))));
    }
}

void WallpaperService::scheduleWindowRebuild()
{
    if (m_windowRebuildPending) {
        return;
    }
    m_windowRebuildPending = true;
    QTimer::singleShot(0, this, [this] {
        m_windowRebuildPending = false;
        rebuildWindows();
    });
}

void WallpaperService::renderForCurrentTime(bool force)
{
    const QDateTime now = QDateTime::currentDateTime();
    const PeriodInfo period = periodFor(now,
                                        m_config.wallpaper.changeTimeSeconds,
                                        m_config.wallpaper.intervalMinutes);
    if (!force && m_haveRendered && period.key == m_periodKey) {
        scheduleNextRefresh(now);
        return;
    }

    Quote quote;
    QString overrideWarning;
    selectQuoteWithOverride(m_paths.statePath,
                            m_eligibleQuotes,
                            period.key,
                            period.ordinal,
                            &m_quoteOverride,
                            &quote,
                            &overrideWarning);
    if (!overrideWarning.isEmpty()) {
        logWarning(overrideWarning);
    }

    const QDir configDir = QFileInfo(m_paths.configPath).absoluteDir();
    const BackgroundResolution backgroundResolution =
        resolveBackground(m_config.wallpaper.background,
                          configDir,
                          period.key,
                          period.backgroundOrdinal);

    QImage background;
    QString backgroundDescription = QStringLiteral("built-in backdrop");
    if (!backgroundResolution.warning.isEmpty()) {
        logWarning(backgroundResolution.warning);
    } else if (!backgroundResolution.path.isEmpty()) {
        QString imageError;
        QImage loaded;
        if (loadBackgroundImage(backgroundResolution.path, &loaded, &imageError)) {
            background = loaded;
            backgroundDescription = QDir::toNativeSeparators(backgroundResolution.path);
        } else {
            logWarning(QStringLiteral("%1; using the built-in backdrop").arg(imageError));
        }
    }

    m_quote = quote;
    m_background = background;
    m_periodKey = period.key;
    m_haveRendered = true;

    logInfo(QStringLiteral("%1 — %2 (background: %3)")
                .arg(period.key, quote.speaker, backgroundDescription));

    for (auto &entry : m_windows) {
        entry.second->setContent(m_config.wallpaper, m_quote, m_background);
    }
    scheduleNextRefresh(now);
}

void WallpaperService::scheduleNextRefresh(const QDateTime &now)
{
    const qint64 delay = nextRefreshDelayMs(now,
                                            m_config.wallpaper.changeTimeSeconds,
                                            kMaximumRefreshDelayMs,
                                            m_config.wallpaper.intervalMinutes);
    m_refreshTimer.start(static_cast<int>(delay));
}

bool WallpaperService::cycleNextQuote(Quote *nextQuote, QString *error)
{
    if (!m_haveRendered || m_eligibleQuotes.isEmpty() || m_periodKey.isEmpty()) {
        *error = QStringLiteral("the wallpaper service is still starting");
        return false;
    }

    const int nextIndex = nextQuoteIndex(m_eligibleQuotes, m_quote);
    if (nextIndex < 0) {
        *error = QStringLiteral("the current quote is not in the eligible quote list");
        return false;
    }

    const Quote &quote = m_eligibleQuotes.at(nextIndex);
    const QuoteOverride candidate{
        m_periodKey,
        nextIndex,
        quote.speaker,
        quote.text,
    };
    if (!saveQuoteOverride(m_paths.statePath, candidate, error)) {
        return false;
    }

    m_quoteOverride = candidate;
    m_quote = quote;
    for (auto &entry : m_windows) {
        entry.second->setContent(m_config.wallpaper, m_quote, m_background);
    }
    logInfo(QStringLiteral("%1 — next quote: %2 (background: unchanged)")
                .arg(m_periodKey, m_quote.speaker));

    if (nextQuote) {
        *nextQuote = m_quote;
    }
    return true;
}

} // namespace disco
