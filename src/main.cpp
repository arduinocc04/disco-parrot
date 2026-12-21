#include "appconfig.h"
#include "background.h"
#include "guiconfigurator.h"
#include "ipc.h"
#include "log.h"
#include "quotes.h"
#include "renderer.h"
#include "schedule.h"
#include "service.h"
#include "state.h"
#include "tuiconfigurator.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMessageBox>
#include <QRegularExpression>
#include <QTextStream>
#include <QTime>
#include <QTimeZone>

namespace {

QString sourceDirectory()
{
#ifdef DISCO_PARROT_SOURCE_DIR
    return QString::fromUtf8(DISCO_PARROT_SOURCE_DIR);
#else
    return QDir::currentPath();
#endif
}

void writeTopLevelUsage(FILE *stream)
{
    QTextStream out(stream);
    out << QStringLiteral("Usage: disco-parrot-wallpaper <command> [options]\n\n"
                          "Commands:\n"
                          "  daemon    Start the native Wayland wallpaper daemon\n"
                          "  next      Advance the running daemon to the next quote\n"
                          "  configure Open the Qt GUI configuration editor\n"
                          "  tui       Open the terminal configuration editor\n"
                          "  preview   Render one wallpaper image and exit\n\n"
                          "Run 'disco-parrot-wallpaper <command> --help' for command options.\n");
}

bool ensureDefaultConfig(const QString &configPath,
                         const QString &defaultConfig,
                         const QDir &sourceDir,
                         QString *error)
{
    const QString defaultPath = QDir::cleanPath(QFileInfo(defaultConfig).absoluteFilePath());
    if (QFileInfo::exists(configPath) || QDir::cleanPath(configPath) != defaultPath) {
        return true;
    }

    const QString templatePath = sourceDir.filePath(QStringLiteral("config.default.json"));
    if (!QFileInfo::exists(templatePath)) {
        return true;
    }
    if (QFile::copy(templatePath, configPath)) {
        return true;
    }
    *error = QStringLiteral("could not create %1 from %2")
                 .arg(QDir::toNativeSeparators(configPath),
                      QDir::toNativeSeparators(templatePath));
    return false;
}

void addPathOptions(QCommandLineParser &parser,
                    const QString &defaultConfig,
                    const QString &defaultDb)
{
    parser.addOption(QCommandLineOption(
        {QStringLiteral("c"), QStringLiteral("config")},
        QStringLiteral("Config JSON file (default: %1).").arg(defaultConfig),
        QStringLiteral("file"),
        defaultConfig));
    parser.addOption(QCommandLineOption(
        QStringLiteral("db"),
        QStringLiteral("Elysia SQLite dialogue database (default: %1).").arg(defaultDb),
        QStringLiteral("file"),
        defaultDb));
}

bool checkCommandPosition(const QCommandLineParser &parser,
                          const QString &expectedCommand)
{
    const QStringList positional = parser.positionalArguments();
    if (positional.size() == 1 && positional.first() == expectedCommand) {
        return true;
    }
    disco::logError(
        QStringLiteral("usage: disco-parrot-wallpaper %1 [options]").arg(expectedCommand));
    return false;
}

QString absoluteOptionPath(const QCommandLineParser &parser, const QString &name)
{
    return QFileInfo(parser.value(name)).absoluteFilePath();
}

bool parseOutputSize(const QString &value, QSize *size, QString *error)
{
    static const QRegularExpression pattern(QStringLiteral("^([0-9]{2,5})x([0-9]{2,5})$"));
    const QRegularExpressionMatch match = pattern.match(value.trimmed());
    if (!match.hasMatch()) {
        *error = QStringLiteral("invalid size %1; use WIDTHxHEIGHT such as 1920x1080").arg(value);
        return false;
    }
    const int width = match.captured(1).toInt();
    const int height = match.captured(2).toInt();
    if (width < 64 || height < 64 || width > 16384 || height > 16384) {
        *error = QStringLiteral("size dimensions must be between 64 and 16384 pixels");
        return false;
    }
    *size = QSize(width, height);
    return true;
}

bool parsePreviewTime(const QString &value, QDateTime *when, QString *error)
{
    QDateTime parsed = QDateTime::fromString(value, Qt::ISODate);
    if (!parsed.isValid()) {
        const QDate date = QDate::fromString(value, Qt::ISODate);
        if (date.isValid()) {
            parsed = QDateTime(date, QTime(0, 0), QTimeZone::systemTimeZone());
        }
    }
    if (!parsed.isValid()) {
        *error = QStringLiteral(
            "invalid date/time %1; use ISO format such as 2026-12-19 or 2026-12-19T09:30")
                     .arg(value);
        return false;
    }
    *when = parsed.toLocalTime();
    return true;
}

bool loadPreviewState(const QString &configPath,
                      const QString &dbPath,
                      disco::AppConfig *config,
                      QList<disco::Quote> *eligibleQuotes,
                      QString *error)
{
    if (!disco::loadConfigFile(configPath, config, error)) {
        return false;
    }

    QList<disco::Quote> quotes;
    if (!disco::loadQuotes(dbPath, &quotes, error)) {
        return false;
    }

    QStringList unmatchedSpeakers;
    QStringList unmatchedQuoteIds;
    *eligibleQuotes = disco::filterQuotes(quotes,
                                          config->speakers,
                                          config->quoteIds,
                                          &unmatchedSpeakers,
                                          &unmatchedQuoteIds);
    for (const QString &name : unmatchedSpeakers) {
        disco::logWarning(
            QStringLiteral("speaker %1 in %2 matches no quotes").arg(name, configPath));
    }
    for (const QString &id : unmatchedQuoteIds) {
        disco::logWarning(QStringLiteral("quote id %1 in %2 was not found in the dialogue database")
                              .arg(id, configPath));
    }
    if (eligibleQuotes->isEmpty()) {
        *error = QStringLiteral(
                     "no quotes match the configured speaker and quote_id filters in %1; "
                     "leave both empty to allow every dialogue")
                     .arg(configPath);
        return false;
    }
    return true;
}

int renderPreview(const QCommandLineParser &parser,
                  const disco::AppConfig &config,
                  const QList<disco::Quote> &eligibleQuotes,
                  const QString &configPath,
                  const QString &outputPath)
{
    QString error;
    QDateTime when = QDateTime::currentDateTime();
    if (parser.isSet(QStringLiteral("at"))) {
        if (!parsePreviewTime(parser.value(QStringLiteral("at")), &when, &error)) {
            disco::logError(error);
            return 2;
        }
    }

    QSize size(1920, 1080);
    if (parser.isSet(QStringLiteral("size"))
        && !parseOutputSize(parser.value(QStringLiteral("size")), &size, &error)) {
        disco::logError(error);
        return 2;
    }

    const disco::PeriodInfo period = disco::periodFor(
        when, config.wallpaper.changeTimeSeconds, config.wallpaper.intervalMinutes);
    const disco::Quote quote =
        disco::pickQuote(eligibleQuotes, period.key, period.ordinal);
    const QDir configDir = QFileInfo(configPath).absoluteDir();
    const disco::BackgroundResolution backgroundSelection =
        disco::resolveBackground(config.wallpaper.background,
                                 configDir,
                                 period.key,
                                 period.backgroundOrdinal);

    QImage background;
    if (!backgroundSelection.warning.isEmpty()) {
        disco::logWarning(backgroundSelection.warning);
    } else if (!backgroundSelection.path.isEmpty()) {
        QString imageError;
        if (!disco::loadBackgroundImage(backgroundSelection.path, &background, &imageError)) {
            disco::logWarning(
                QStringLiteral("%1; using the built-in backdrop").arg(imageError));
        }
    }

    const QImage image =
        disco::renderWallpaper(size, config.wallpaper, quote, background);
    if (image.isNull() || !image.save(outputPath)) {
        disco::logError(QStringLiteral("could not write image to %1").arg(outputPath));
        return 1;
    }

    QTextStream out(stdout);
    out << QStringLiteral("Rendered %1x%2 preview for %3 to %4\n")
               .arg(size.width())
               .arg(size.height())
               .arg(period.key, outputPath)
        << disco::formatQuote(quote) << '\n';
    return 0;
}

int runNextCommand(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("disco-parrot-wallpaper"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Advance the running Disco Elysium wallpaper to the next quote."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("next"),
        QStringLiteral("Advance the running wallpaper to the next quote."));
    parser.process(app);
    if (!checkCommandPosition(parser, QStringLiteral("next"))) {
        return 2;
    }

    disco::Quote nextQuote;
    QString error;
    if (!disco::requestNextQuote(disco::defaultSocketPath(), &nextQuote, &error)) {
        disco::logError(error);
        return 1;
    }

    QTextStream out(stdout);
    out << disco::formatQuote(nextQuote) << '\n';
    return 0;
}

int runPreviewCommand(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("disco-parrot-wallpaper"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    const QDir sourceDir(sourceDirectory());
    const QString defaultConfig = sourceDir.filePath(QStringLiteral("config.json"));
    const QString defaultDb =
        sourceDir.filePath(QStringLiteral("sources/elysia/db/DiscoElysium.db"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Render one Disco Elysium wallpaper image and exit."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("preview"),
        QStringLiteral("Render one wallpaper image and exit."));
    addPathOptions(parser, defaultConfig, defaultDb);
    parser.addOption(QCommandLineOption(
        QStringLiteral("at"),
        QStringLiteral("Preview date/time in ISO format."),
        QStringLiteral("datetime")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("output"),
        QStringLiteral("PNG file to write (required)."),
        QStringLiteral("file")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("size"),
        QStringLiteral("Preview image size WIDTHxHEIGHT (default: 1920x1080)."),
        QStringLiteral("size"),
        QStringLiteral("1920x1080")));
    parser.process(app);
    if (!checkCommandPosition(parser, QStringLiteral("preview"))) {
        return 2;
    }
    if (!parser.isSet(QStringLiteral("output"))) {
        disco::logError(QStringLiteral("preview requires --output <file>"));
        return 2;
    }

    const QString configPath = absoluteOptionPath(parser, QStringLiteral("config"));
    const QString dbPath = absoluteOptionPath(parser, QStringLiteral("db"));
    const QString outputPath = absoluteOptionPath(parser, QStringLiteral("output"));

    QString error;
    if (!ensureDefaultConfig(configPath, defaultConfig, sourceDir, &error)) {
        disco::logError(error);
        return 1;
    }
    disco::AppConfig config;
    QList<disco::Quote> eligibleQuotes;
    if (!loadPreviewState(configPath, dbPath, &config, &eligibleQuotes, &error)) {
        disco::logError(error);
        return 1;
    }
    return renderPreview(parser, config, eligibleQuotes, configPath, outputPath);
}

int runConfigureCommand(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("disco-parrot-wallpaper"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    const QDir sourceDir(sourceDirectory());
    const QString defaultConfig = sourceDir.filePath(QStringLiteral("config.json"));
    const QString defaultDb =
        sourceDir.filePath(QStringLiteral("sources/elysia/db/DiscoElysium.db"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Open the Qt GUI editor for Disco Parrot wallpaper configuration."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("configure"),
        QStringLiteral("Open the GUI configuration editor."));
    addPathOptions(parser, defaultConfig, defaultDb);
    parser.process(app);
    if (!checkCommandPosition(parser, QStringLiteral("configure"))) {
        return 2;
    }

    const QString configPath = absoluteOptionPath(parser, QStringLiteral("config"));
    const QString dbPath = absoluteOptionPath(parser, QStringLiteral("db"));

    disco::AppConfig config;
    QString error;
    if (!ensureDefaultConfig(configPath, defaultConfig, sourceDir, &error)) {
        QMessageBox::critical(nullptr,
                              QStringLiteral("Cannot create default configuration"),
                              error);
        disco::logError(error);
        return 1;
    }
    if (QFileInfo::exists(configPath)) {
        if (!disco::loadConfigFile(configPath, &config, &error)) {
            QMessageBox::critical(nullptr,
                                  QStringLiteral("Cannot open configuration"),
                                  error);
            disco::logError(error);
            return 1;
        }
    }

    QList<disco::Quote> allQuotes;
    if (!disco::loadQuotes(dbPath, &allQuotes, &error)) {
        QMessageBox::critical(nullptr,
                              QStringLiteral("Cannot load quote data"),
                              error);
        disco::logError(error);
        return 1;
    }

    disco::ConfigDialog dialog(config, allQuotes, configPath);
    if (dialog.exec() != QDialog::Accepted) {
        return 0;
    }

    if (!disco::saveConfigFile(configPath, dialog.config(), &error)) {
        QMessageBox::critical(nullptr,
                              QStringLiteral("Cannot save configuration"),
                              error);
        disco::logError(error);
        return 1;
    }

    QTextStream out(stdout);
    out << QStringLiteral("Saved configuration to %1\n").arg(configPath);
    return 0;
}

int runTuiCommand(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("disco-parrot-wallpaper"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    const QDir sourceDir(sourceDirectory());
    const QString defaultConfig = sourceDir.filePath(QStringLiteral("config.json"));
    const QString defaultDb =
        sourceDir.filePath(QStringLiteral("sources/elysia/db/DiscoElysium.db"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Open the terminal editor for Disco Parrot wallpaper configuration."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("tui"),
        QStringLiteral("Open the terminal configuration editor."));
    addPathOptions(parser, defaultConfig, defaultDb);
    parser.process(app);
    if (!checkCommandPosition(parser, QStringLiteral("tui"))) {
        return 2;
    }

    const QString configPath = absoluteOptionPath(parser, QStringLiteral("config"));
    const QString dbPath = absoluteOptionPath(parser, QStringLiteral("db"));

    disco::AppConfig config;
    QString error;
    if (!ensureDefaultConfig(configPath, defaultConfig, sourceDir, &error)) {
        disco::logError(error);
        return 1;
    }
    if (QFileInfo::exists(configPath) && !disco::loadConfigFile(configPath, &config, &error)) {
        disco::logError(error);
        return 1;
    }

    QList<disco::Quote> allQuotes;
    if (!disco::loadQuotes(dbPath, &allQuotes, &error)) {
        disco::logError(error);
        return 1;
    }

    const int result = disco::runTuiConfigurator(config, allQuotes, configPath, &error);
    if (result != 0 && !error.isEmpty()) {
        disco::logError(error);
    }
    return result;
}

int runDaemonCommand(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("disco-parrot-wallpaper"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    app.setQuitOnLastWindowClosed(false);

    const QDir sourceDir(sourceDirectory());
    const QString defaultConfig = sourceDir.filePath(QStringLiteral("config.json"));
    const QString defaultDb =
        sourceDir.filePath(QStringLiteral("sources/elysia/db/DiscoElysium.db"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Run the native Wayland layer-shell Disco Elysium wallpaper daemon."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("daemon"),
        QStringLiteral("Start the native Wayland wallpaper daemon."));
    addPathOptions(parser, defaultConfig, defaultDb);
    parser.process(app);
    if (!checkCommandPosition(parser, QStringLiteral("daemon"))) {
        return 2;
    }

    if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"),
                                                    Qt::CaseInsensitive)) {
        disco::logError(
            QStringLiteral("native layer-shell needs Wayland (current Qt platform: %1). "
                           "Run inside a Wayland session with QT_QPA_PLATFORM=wayland.")
                .arg(QGuiApplication::platformName()));
        return 2;
    }

    const QString configPath = absoluteOptionPath(parser, QStringLiteral("config"));
    const QString dbPath = absoluteOptionPath(parser, QStringLiteral("db"));

    QString error;
    if (!ensureDefaultConfig(configPath, defaultConfig, sourceDir, &error)) {
        disco::logError(error);
        return 1;
    }
    disco::WallpaperService service({
        configPath,
        dbPath,
        disco::defaultStateFilePath(),
        disco::defaultSocketPath(),
    });
    if (!service.start(&error)) {
        disco::logError(error);
        return 1;
    }
    return app.exec();
}

} // namespace

int main(int argc, char *argv[])
{
    if (argc <= 1) {
        writeTopLevelUsage(stderr);
        return 2;
    }

    const QString command = QString::fromLocal8Bit(argv[1]);
    if (command == QStringLiteral("--help") || command == QStringLiteral("-h")
        || command == QStringLiteral("help")) {
        writeTopLevelUsage(stdout);
        return 0;
    }
    if (command == QStringLiteral("--version") || command == QStringLiteral("-v")) {
        QTextStream out(stdout);
        out << QStringLiteral("disco-parrot-wallpaper 0.1.0\n");
        return 0;
    }
    if (command == QStringLiteral("daemon")) {
        return runDaemonCommand(argc, argv);
    }
    if (command == QStringLiteral("next")) {
        return runNextCommand(argc, argv);
    }
    if (command == QStringLiteral("configure")) {
        return runConfigureCommand(argc, argv);
    }
    if (command == QStringLiteral("tui")) {
        return runTuiCommand(argc, argv);
    }
    if (command == QStringLiteral("preview")) {
        return runPreviewCommand(argc, argv);
    }

    disco::logError(
        QStringLiteral("unknown command %1; use daemon, next, configure, tui, or preview")
            .arg(command));
    writeTopLevelUsage(stderr);
    return 2;
}
