#pragma once

#include "appconfig.h"
#include "ipc.h"
#include "quotes.h"
#include "state.h"

#include <QFileSystemWatcher>
#include <QImage>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <map>
#include <memory>

class QScreen;

namespace disco {

class WallpaperWindow;

class WallpaperService final : public QObject {
public:
    struct Paths {
        QString configPath;
        QString quoteIdsPath;
        QString databasePath;
        QString statePath;
        QString socketPath;
    };

    explicit WallpaperService(Paths paths, QObject *parent = nullptr);
    ~WallpaperService() override;

    bool start(QString *error);

private:
    bool loadState(AppConfig *config, QList<Quote> *eligibleQuotes, QString *error) const;
    void watchConfig();
    void handleConfigFileChanged();
    void rebuildWindows();
    void clearWindows();
    void renderForCurrentTime(bool force);
    void scheduleNextRefresh(const QDateTime &now);
    void scheduleWindowRebuild();
    bool cycleNextQuote(Quote *nextQuote, QString *error);

    Paths m_paths;
    AppConfig m_config;
    QList<Quote> m_eligibleQuotes;
    QuoteOverride m_quoteOverride;
    Quote m_quote;
    QImage m_background;
    QDate m_periodDate;
    bool m_haveRendered = false;
    bool m_windowRebuildPending = false;

    QFileSystemWatcher m_watcher;
    QTimer m_configDebounceTimer;
    QTimer m_refreshTimer;
    ControlServer m_controlServer;
    std::map<QScreen *, std::unique_ptr<WallpaperWindow>> m_windows;
};

} // namespace disco
