#include "appconfig.h"
#include "background.h"
#include "displayinfo.h"
#include "guiconfigurator.h"
#include "ipc.h"
#include "quotes.h"
#include "renderer.h"
#include "schedule.h"
#include "state.h"

#include <QCoreApplication>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImage>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPixmap>
#include <QPushButton>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTime>
#include <QTimeEdit>
#include <QTimeZone>
#include <QUuid>
#include <QtTest>

#include <algorithm>
#include <atomic>
#include <thread>

namespace {

const QString kSourceDir = QString::fromUtf8(DISCO_PARROT_SOURCE_DIR);

void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(data), data.size());
    file.close();
}

void createQuoteDatabase(const QString &path)
{
    const QString connectionName =
        QStringLiteral("tst-wallpaper-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QSqlDatabase database =
            QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        database.setDatabaseName(path);
        QVERIFY2(database.open(), qPrintable(database.lastError().text()));
        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE actors (id INT PRIMARY KEY, name TEXT)")));
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE dentries ("
            "conversationid INT, id INT, actor INT, dialoguetext TEXT, "
            "PRIMARY KEY (conversationid, id))")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO actors VALUES (1, 'Volition')")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO actors VALUES (2, 'Klaasje (Miss Oranje Disco Dancer)')")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO dentries VALUES ("
            "1, 1, 1, '\"The road to healing is going to be a long one. Stay the course.\"')")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO dentries VALUES ("
            "2, 1, 2, '\"Mhm,\" she hums. \"There is nothing on Mundi.\"')")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO dentries VALUES ("
            "1, 2, 1, '\"The road to healing is going to be a long one. Stay the course.\"')")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO dentries VALUES (3, 1, 1, '0')")));
        database.close();
    }
    QSqlDatabase::removeDatabase(connectionName);
}

QList<disco::Quote> sampleQuotes()
{
    return {
        {QStringLiteral("Volition"), QStringLiteral("Stay the course."), QStringLiteral("1:1")},
        {QStringLiteral("Inland Empire"),
         QStringLiteral("The city speaks."),
         QStringLiteral("2:1")},
        {QStringLiteral("Klaasje"), QStringLiteral("Nothing on Mundi."), QStringLiteral("3:1")},
    };
}

QDateTime utcTime(int year,
                  int month,
                  int day,
                  int hour,
                  int minute,
                  int second = 0,
                  int millisecond = 0)
{
    return QDateTime(QDate(year, month, day),
                     QTime(hour, minute, second, millisecond),
                     QTimeZone::UTC);
}

QRect nonWhiteBounds(const QImage &image)
{
    int left = image.width();
    int top = image.height();
    int right = -1;
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y) != QColor(Qt::white)) {
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
            }
        }
    }
    return right < left ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

bool runWhileProcessingEvents(const std::function<void()> &work, int timeoutMs = 4000)
{
    std::atomic<bool> finished{false};
    std::thread worker([&] {
        work();
        finished.store(true);
    });

    QElapsedTimer timer;
    timer.start();
    while (!finished.load() && timer.elapsed() < timeoutMs) {
        QTest::qWait(10);
    }
    const bool completed = finished.load();
    worker.join();
    return completed;
}

} // namespace

class WallpaperTest : public QObject {
    Q_OBJECT

private slots:
    void configDefaults_whenOnlySpeakersArePresent();
    void configParsesAllWallpaperSettings();
    void configRejectsInvalidValues_data();
    void configRejectsInvalidValues();
    void configReportsMissingFile();
    void configSerializationRoundTripsThroughFile();
    void configDefaultPathUsesUserConfigDirectory();
    void monitorDisplayLabelUsesPhysicalModeAndRefresh();
    void waylandMonitorModeQueryReturnsValidModesWhenAvailable();

    void changeTimeParsesAndFormats();
    void logicalDateHonorsCutoverTime();
    void nextChangeAndDelayHonorCutoverTime();
    void scheduleFormattingAndSummary();
    void intervalScheduleUsesEpochBoundaries();

    void quoteTextExtractionMatchesPythonBehavior_data();
    void quoteTextExtractionMatchesPythonBehavior();
    void quotesLoadFromDatabaseWithSpeakerAliases();
    void quotesReportMissingDatabase();
    void speakerFilteringIsCaseInsensitive();
    void quoteIdFilteringAndUnknownIds();
    void dailyPickIsDeterministicAndNeverRepeatsBackToBack();
    void nextQuoteIndexAdvancesAndWraps();
    void projectQuotesMatchThePythonPicker();

    void backgroundResolvesFileDirectoryAndErrors();
    void backgroundDirectorySelectionIsDeterministicAndAvoidsBackToBack();

    void rendererAppliesOverlayOpacity();
    void rendererRendersTextAndSupportsAlignments();
    void rendererPositionsMultipleLinesOnSeparateBaselines();
    void rendererCoversPortraitTargetWithoutBars();
    void rendererHandlesLongQuotesAndLargeFontSizes();

    void quoteOverrideRoundTripsAndClears();
    void quoteOverrideRejectsInvalidState();
    void selectQuoteWithOverrideHandlesLifecycle();
    void controlServerAcceptsNextRequest();
    void controlServerReportsHandlerErrors();
    void controlServerRejectsSecondInstance();
    void nextRequestFailsWithoutRunningService();
    void configDialogNextQuoteButtonCyclesPreview();
    void configDialogEditsIntervalSchedule();
    void configDialogLoadsSettingsAndRendersPreview();
};

void WallpaperTest::configDefaults_whenOnlySpeakersArePresent()
{
    disco::AppConfig config;
    QString error;
    QVERIFY2(disco::parseConfigJson(R"({"speakers": ["Volition"]})", &config, &error),
             qPrintable(error));
    QCOMPARE(config.speakers, QStringList{QStringLiteral("Volition")});
    QVERIFY(config.quoteIds.isEmpty());
    QCOMPARE(config.wallpaper.changeTimeSeconds, 0);
    QCOMPARE(config.wallpaper.intervalMinutes, 0);
    QVERIFY(config.wallpaper.background.isEmpty());
    QVERIFY(config.wallpaper.monitors.isEmpty());
    QCOMPARE(config.wallpaper.overlayOpacity, 0.62);
    QCOMPARE(config.wallpaper.quoteFontFamily, QStringLiteral("Noto Serif"));
    QCOMPARE(config.wallpaper.quoteFontSize, 64);
    QCOMPARE(config.wallpaper.speakerFontFamily, QStringLiteral("Noto Sans"));
    QCOMPARE(config.wallpaper.speakerFontSize, 22);
    QCOMPARE(config.wallpaper.quoteColor, QColor(QStringLiteral("#f3eee2")));
    QCOMPARE(config.wallpaper.speakerColor, QColor(QStringLiteral("#d8b46a")));
    QCOMPARE(config.wallpaper.alignment, disco::TextAlignment::Center);
}

void WallpaperTest::configParsesAllWallpaperSettings()
{
    const QByteArray json = R"({
        "speakers": ["Shivers", "Volition"],
        "quote_ids": ["2:1", "5:7"],
        "wallpaper": {
            "change_time": "09:30",
            "interval_minutes": 90,
            "background": "~/walls",
            "monitors": ["eDP-1", "DP-2"],
            "overlay_opacity": 0.72,
            "font": "Noto Sans",
            "font_size": 72,
            "speaker_font": "JetBrains Mono",
            "speaker_font_size": 18,
            "colors": {"quote": "#ffffff", "speaker": "#ffcc00"},
            "alignment": "Left"
        }
    })";
    disco::AppConfig config;
    QString error;
    QVERIFY2(disco::parseConfigJson(json, &config, &error), qPrintable(error));
    QCOMPARE(config.speakers.size(), 2);
    QCOMPARE(config.quoteIds, (QStringList{QStringLiteral("2:1"), QStringLiteral("5:7")}));
    QCOMPARE(config.wallpaper.changeTimeSeconds, 9 * 3600 + 30 * 60);
    QCOMPARE(config.wallpaper.intervalMinutes, 90);
    QCOMPARE(config.wallpaper.background, QStringLiteral("~/walls"));
    QCOMPARE(config.wallpaper.monitors.size(), 2);
    QCOMPARE(config.wallpaper.overlayOpacity, 0.72);
    QCOMPARE(config.wallpaper.quoteFontFamily, QStringLiteral("Noto Sans"));
    QCOMPARE(config.wallpaper.quoteFontSize, 72);
    QCOMPARE(config.wallpaper.speakerFontFamily, QStringLiteral("JetBrains Mono"));
    QCOMPARE(config.wallpaper.speakerFontSize, 18);
    QCOMPARE(config.wallpaper.quoteColor, QColor(QStringLiteral("#ffffff")));
    QCOMPARE(config.wallpaper.speakerColor, QColor(QStringLiteral("#ffcc00")));
    QCOMPARE(config.wallpaper.alignment, disco::TextAlignment::Left);
}

void WallpaperTest::configRejectsInvalidValues_data()
{
    QTest::addColumn<QByteArray>("json");
    QTest::newRow("invalid-json") << QByteArray("{");
    QTest::newRow("not-object") << QByteArray("[]");
    QTest::newRow("speakers-type") << QByteArray(R"({"speakers": "Volition"})");
    QTest::newRow("quote-ids-type") << QByteArray(R"({"quote_ids": "1:1"})");
    QTest::newRow("wallpaper-type") << QByteArray(R"({"wallpaper": []})");
    QTest::newRow("change-time") << QByteArray(R"({"wallpaper": {"change_time": "24:00"}})");
    QTest::newRow("change-time-padding")
        << QByteArray(R"({"wallpaper": {"change_time": "9:00"}})");
    QTest::newRow("interval-negative")
        << QByteArray(R"({"wallpaper": {"interval_minutes": -1}})");
    QTest::newRow("interval-float")
        << QByteArray(R"({"wallpaper": {"interval_minutes": 1.5}})");
    QTest::newRow("interval-too-large")
        << QByteArray(R"({"wallpaper": {"interval_minutes": 525601}})");
    QTest::newRow("background-type")
        << QByteArray(R"({"wallpaper": {"background": 4}})");
    QTest::newRow("monitors-type")
        << QByteArray(R"({"wallpaper": {"monitors": "eDP-1"}})");
    QTest::newRow("opacity-negative")
        << QByteArray(R"({"wallpaper": {"overlay_opacity": -0.1}})");
    QTest::newRow("opacity-high")
        << QByteArray(R"({"wallpaper": {"overlay_opacity": 1.1}})");
    QTest::newRow("font-size-float")
        << QByteArray(R"({"wallpaper": {"font_size": 12.5}})");
    QTest::newRow("speaker-font-size")
        << QByteArray(R"({"wallpaper": {"speaker_font_size": 0}})");
    QTest::newRow("quote-color")
        << QByteArray(R"({"wallpaper": {"colors": {"quote": "nope", "speaker": "#fff"}}})");
    QTest::newRow("alignment")
        << QByteArray(R"({"wallpaper": {"alignment": "justify"}})");
}

void WallpaperTest::configRejectsInvalidValues()
{
    QFETCH(QByteArray, json);
    disco::AppConfig config;
    QString error;
    QVERIFY(!disco::parseConfigJson(json, &config, &error));
    QVERIFY(!error.isEmpty());
}

void WallpaperTest::configReportsMissingFile()
{
    disco::AppConfig config;
    QString error;
    QVERIFY(!disco::loadConfigFile(QStringLiteral("/nonexistent/disco-parrot.json"),
                                   &config,
                                   &error));
    QVERIFY(error.contains(QStringLiteral("cannot read config")));
}

void WallpaperTest::configSerializationRoundTripsThroughFile()
{
    disco::AppConfig config;
    config.speakers = {QStringLiteral("Shivers"), QStringLiteral("Volition")};
    config.quoteIds = {QStringLiteral("2:1"), QStringLiteral("5:7")};
    config.wallpaper.changeTimeSeconds = 9 * 3600 + 30 * 60;
    config.wallpaper.intervalMinutes = 15;
    config.wallpaper.background = QStringLiteral("~/walls");
    config.wallpaper.monitors = {QStringLiteral("eDP-1")};
    config.wallpaper.overlayOpacity = 0.63;
    config.wallpaper.quoteFontFamily = QStringLiteral("Noto Serif");
    config.wallpaper.quoteFontSize = 72;
    config.wallpaper.speakerFontFamily = QStringLiteral("Noto Sans");
    config.wallpaper.speakerFontSize = 18;
    config.wallpaper.quoteColor = QColor(QStringLiteral("#abcdef"));
    config.wallpaper.speakerColor = QColor(QStringLiteral("#123456"));
    config.wallpaper.alignment = disco::TextAlignment::Right;

    QJsonParseError parseError;
    const QByteArray json =
        QJsonDocument(disco::configToJson(config)).toJson(QJsonDocument::Indented);
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    QCOMPARE(parseError.error, QJsonParseError::NoError);
    QVERIFY(document.isObject());

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("nested/config.json"));
    QString error;
    QVERIFY2(disco::saveConfigFile(path, config, &error), qPrintable(error));

    disco::AppConfig loaded;
    QVERIFY2(disco::loadConfigFile(path, &loaded, &error), qPrintable(error));
    QCOMPARE(loaded.speakers, config.speakers);
    QCOMPARE(loaded.quoteIds, config.quoteIds);
    QCOMPARE(loaded.wallpaper.changeTimeSeconds, config.wallpaper.changeTimeSeconds);
    QCOMPARE(loaded.wallpaper.intervalMinutes, config.wallpaper.intervalMinutes);
    QCOMPARE(loaded.wallpaper.background, config.wallpaper.background);
    QCOMPARE(loaded.wallpaper.monitors, config.wallpaper.monitors);
    QVERIFY(qAbs(loaded.wallpaper.overlayOpacity - config.wallpaper.overlayOpacity) < 1e-9);
    QCOMPARE(loaded.wallpaper.quoteFontFamily, config.wallpaper.quoteFontFamily);
    QCOMPARE(loaded.wallpaper.quoteFontSize, config.wallpaper.quoteFontSize);
    QCOMPARE(loaded.wallpaper.speakerFontFamily, config.wallpaper.speakerFontFamily);
    QCOMPARE(loaded.wallpaper.speakerFontSize, config.wallpaper.speakerFontSize);
    QCOMPARE(loaded.wallpaper.quoteColor, config.wallpaper.quoteColor);
    QCOMPARE(loaded.wallpaper.speakerColor, config.wallpaper.speakerColor);
    QCOMPARE(loaded.wallpaper.alignment, config.wallpaper.alignment);
}

void WallpaperTest::configDefaultPathUsesUserConfigDirectory()
{
    const QByteArray previousXdgConfigHome = qgetenv("XDG_CONFIG_HOME");

    qputenv("XDG_CONFIG_HOME", QByteArrayLiteral("/tmp/disco-parrot-config-home"));
    QCOMPARE(disco::defaultConfigFilePath(),
             QStringLiteral("/tmp/disco-parrot-config-home/disco-parrot/config.json"));

    qputenv("XDG_CONFIG_HOME", QByteArrayLiteral("relative/path"));
    QCOMPARE(disco::defaultConfigFilePath(),
             QDir(QDir::homePath())
                 .filePath(QStringLiteral(".config/disco-parrot/config.json")));

    if (previousXdgConfigHome.isEmpty()) {
        qunsetenv("XDG_CONFIG_HOME");
    } else {
        qputenv("XDG_CONFIG_HOME", previousXdgConfigHome);
    }
}

void WallpaperTest::monitorDisplayLabelUsesPhysicalModeAndRefresh()
{
    QCOMPARE(disco::monitorDisplayLabel(QStringLiteral("eDP-1"),
                                       QSize(1920, 1080),
                                       120.0),
             QStringLiteral("eDP-1 — 1920×1080 @ 120 Hz"));
    QCOMPARE(disco::monitorDisplayLabel(QStringLiteral("DP-1"),
                                       QSize(2560, 1440),
                                       59.94),
             QStringLiteral("DP-1 — 2560×1440 @ 59.94 Hz"));
    QCOMPARE(disco::monitorDisplayLabel(QStringLiteral("HDMI-A-1"),
                                       QSize(1920, 1080),
                                       0.0),
             QStringLiteral("HDMI-A-1 — 1920×1080"));
    QCOMPARE(disco::monitorDisplayLabel(QString(),
                                       QSize(1280, 800),
                                       60.0),
             QStringLiteral("Unnamed output — 1280×800 @ 60 Hz"));
}

void WallpaperTest::waylandMonitorModeQueryReturnsValidModesWhenAvailable()
{
    const QHash<QString, disco::MonitorModeInfo> modes = disco::queryWaylandMonitorModes();
    if (modes.isEmpty()) {
        QSKIP("no accessible Wayland display");
    }
    for (auto iterator = modes.cbegin(); iterator != modes.cend(); ++iterator) {
        QVERIFY(!iterator.key().isEmpty());
        QVERIFY(iterator->pixelSize.width() > 0);
        QVERIFY(iterator->pixelSize.height() > 0);
        QVERIFY(iterator->refreshRate >= 0.0);
    }
}

void WallpaperTest::changeTimeParsesAndFormats()
{
    QString error;
    QCOMPARE(disco::parseChangeTime(QStringLiteral("00:00"), &error), std::optional<int>(0));
    QCOMPARE(disco::parseChangeTime(QStringLiteral("09:30"), &error),
             std::optional<int>(9 * 3600 + 30 * 60));
    QCOMPARE(disco::parseChangeTime(QStringLiteral("23:59"), &error),
             std::optional<int>(23 * 3600 + 59 * 60));
    QVERIFY(!disco::parseChangeTime(QStringLiteral("24:00"), &error));
    QVERIFY(error.contains(QStringLiteral("HH:MM")));
    QVERIFY(!disco::parseChangeTime(QStringLiteral("9:00")));

    QCOMPARE(disco::formatChangeTime(9 * 3600 + 5 * 60), QStringLiteral("09:05"));
    QCOMPARE(disco::formatChangeTime(0), QStringLiteral("00:00"));
}

void WallpaperTest::logicalDateHonorsCutoverTime()
{
    const int cutover = 9 * 3600 + 30 * 60;
    QCOMPARE(disco::logicalDateFor(utcTime(2026, 12, 21, 9, 29, 59), cutover),
             QDate(2026, 12, 20));
    QCOMPARE(disco::logicalDateFor(utcTime(2026, 12, 21, 9, 30, 0), cutover),
             QDate(2026, 12, 21));
    QCOMPARE(disco::logicalDateFor(utcTime(2026, 12, 21, 0, 0, 0), 0),
             QDate(2026, 12, 21));
    QCOMPARE(disco::logicalDateFor(utcTime(2026, 1, 1, 8, 0, 0), cutover),
             QDate(2025, 12, 31));
}

void WallpaperTest::nextChangeAndDelayHonorCutoverTime()
{
    const int cutover = 9 * 3600 + 30 * 60;
    QCOMPARE(disco::nextChangeAfter(utcTime(2026, 12, 21, 8, 0), cutover),
             utcTime(2026, 12, 21, 9, 30));
    QCOMPARE(disco::nextChangeAfter(utcTime(2026, 12, 21, 9, 30), cutover),
             utcTime(2026, 12, 22, 9, 30));
    QCOMPARE(disco::nextRefreshDelayMs(utcTime(2026, 12, 21, 8, 0), cutover, 30000),
             qint64(30000));
    QCOMPARE(disco::nextRefreshDelayMs(utcTime(2026, 12, 21, 9, 29, 50), cutover, 30000),
             qint64(10250));
    QCOMPARE(disco::nextRefreshDelayMs(utcTime(2026, 12, 21, 9, 29, 59, 900), cutover, 30000),
             qint64(350));
}

void WallpaperTest::scheduleFormattingAndSummary()
{
    QCOMPARE(disco::formatIntervalMinutes(1), QStringLiteral("1 minute"));
    QCOMPARE(disco::formatIntervalMinutes(5), QStringLiteral("5 minutes"));
    QCOMPARE(disco::formatIntervalMinutes(60), QStringLiteral("1 hour"));
    QCOMPARE(disco::formatIntervalMinutes(90), QStringLiteral("1 hour 30 minutes"));
    QCOMPARE(disco::formatIntervalMinutes(1440), QStringLiteral("1 day"));
    QCOMPARE(disco::formatIntervalMinutes(1500), QStringLiteral("1 day 1 hour"));
    QCOMPARE(disco::scheduleSummary(9 * 3600 + 30 * 60, 0),
             QStringLiteral("daily at 09:30"));
    QCOMPARE(disco::scheduleSummary(0, 60), QStringLiteral("every 1 hour"));
}

void WallpaperTest::intervalScheduleUsesEpochBoundaries()
{
    const QDateTime before = utcTime(2026, 12, 21, 10, 7, 30);
    const QDateTime boundary = utcTime(2026, 12, 21, 10, 10, 0);
    const disco::PeriodInfo first = disco::periodFor(before, 9 * 3600, 5);
    const disco::PeriodInfo same = disco::periodFor(utcTime(2026, 12, 21, 10, 9, 59), 0, 5);
    const disco::PeriodInfo next = disco::periodFor(boundary, 0, 5);

    QVERIFY(first.isInterval);
    QCOMPARE(first.key, same.key);
    QCOMPARE(first.ordinal, same.ordinal);
    QCOMPARE(first.start, utcTime(2026, 12, 21, 10, 5));
    QCOMPARE(first.nextChange, utcTime(2026, 12, 21, 10, 10));
    QVERIFY(next.key != first.key);
    QCOMPARE(next.ordinal, first.ordinal + 1);
    QCOMPARE(next.start, boundary);
    QCOMPARE(next.nextChange, utcTime(2026, 12, 21, 10, 15));
    QCOMPARE(next.key, QStringLiteral("interval:5:%1").arg(next.ordinal));

    const disco::PeriodInfo hourly = disco::periodFor(before, 0, 60);
    QCOMPARE(hourly.start, utcTime(2026, 12, 21, 10, 0));
    QCOMPARE(hourly.nextChange, utcTime(2026, 12, 21, 11, 0));

    QCOMPARE(disco::nextRefreshDelayMs(utcTime(2026, 12, 21, 10, 14, 59, 900),
                                       0,
                                       30000,
                                       5),
             qint64(350));
    QCOMPARE(disco::nextRefreshDelayMs(before, 0, 30000, 5), qint64(30000));

    const disco::PeriodInfo daily = disco::periodFor(utcTime(2026, 12, 21, 8, 0),
                                                     9 * 3600 + 30 * 60,
                                                     0);
    QVERIFY(!daily.isInterval);
    QCOMPARE(daily.key, QStringLiteral("2026-12-20"));
    QCOMPARE(daily.nextChange, utcTime(2026, 12, 21, 9, 30));
}

void WallpaperTest::quoteTextExtractionMatchesPythonBehavior_data()
{
    QTest::addColumn<QString>("raw");
    QTest::addColumn<QString>("expected");
    QTest::newRow("stage-directions") << QStringLiteral("\"Mhm,\" she hums. \"Yes -- *sir*.\"")
                                      << QStringLiteral("Mhm. Yes — sir.");
    QTest::newRow("non-dialogue") << QStringLiteral("TRUE LOVE\nONLY -- NOW")
                                  << QStringLiteral("TRUE LOVE\nONLY — NOW");
    QTest::newRow("curly-quotes")
        << QStringLiteral("“Stay -- *course*.”") << QStringLiteral("Stay — course.");
    QTest::newRow("two-segments") << QStringLiteral("He said, \"Hello,\" and \"Goodbye?\"")
                                  << QStringLiteral("Hello. Goodbye?");
    QTest::newRow("punctuation-space") << QStringLiteral("Wait ! What ?.")
                                       << QStringLiteral("Wait! What?");
}

void WallpaperTest::quoteTextExtractionMatchesPythonBehavior()
{
    QFETCH(QString, raw);
    QFETCH(QString, expected);
    QCOMPARE(disco::extractQuoteText(raw), expected);
}

void WallpaperTest::quotesLoadFromDatabaseWithSpeakerAliases()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dbPath = temp.filePath(QStringLiteral("DiscoElysium.db"));
    createQuoteDatabase(dbPath);

    QList<disco::Quote> quotes;
    QString error;
    QVERIFY2(disco::loadQuotes(dbPath, &quotes, &error), qPrintable(error));
    QCOMPARE(quotes.size(), 2);
    QCOMPARE(quotes.at(0).speaker, QStringLiteral("Volition"));
    QCOMPARE(quotes.at(0).text,
             QStringLiteral("The road to healing is going to be a long one. Stay the course."));
    QCOMPARE(quotes.at(0).sourceId, QStringLiteral("1:1"));
    QCOMPARE(quotes.at(1).speaker, QStringLiteral("Klaasje"));
    QCOMPARE(quotes.at(1).text, QStringLiteral("Mhm. There is nothing on Mundi."));
    QCOMPARE(quotes.at(1).sourceId, QStringLiteral("2:1"));
}

void WallpaperTest::quotesReportMissingDatabase()
{
    QList<disco::Quote> quotes;
    QString error;
    QVERIFY(!disco::loadQuotes(QStringLiteral("/nonexistent/DiscoElysium.db"),
                               &quotes,
                               &error));
    QVERIFY(error.contains(QStringLiteral("git submodule")));
}

void WallpaperTest::speakerFilteringIsCaseInsensitive()
{
    const QList<disco::Quote> quotes = sampleQuotes();
    QStringList unmatchedSpeakers;
    QStringList unmatchedIds;
    const QList<disco::Quote> selected =
        disco::filterQuotes(quotes,
                            {QStringLiteral("volition"), QStringLiteral("  inland empire ")},
                            {},
                            &unmatchedSpeakers,
                            &unmatchedIds);
    QVERIFY(unmatchedSpeakers.isEmpty());
    QVERIFY(unmatchedIds.isEmpty());
    QCOMPARE(selected.size(), 2);
    QCOMPARE(selected.at(0).speaker, QStringLiteral("Volition"));
    QCOMPARE(selected.at(1).speaker, QStringLiteral("Inland Empire"));

    QCOMPARE(disco::filterQuotes(quotes, {}, {}, &unmatchedSpeakers), quotes);
    disco::filterQuotes(quotes,
                        {QStringLiteral("Volition"), QStringLiteral("Nobody")},
                        {},
                        &unmatchedSpeakers);
    QCOMPARE(unmatchedSpeakers, QStringList{QStringLiteral("Nobody")});
}

void WallpaperTest::quoteIdFilteringAndUnknownIds()
{
    const QList<disco::Quote> quotes = sampleQuotes();
    QStringList unmatchedIds;
    const QList<disco::Quote> selected = disco::filterQuotes(
        quotes,
        {},
        {QStringLiteral("elysia:2:1"), QStringLiteral("99:99")},
        nullptr,
        &unmatchedIds);
    QCOMPARE(selected, QList<disco::Quote>{quotes.at(1)});
    QCOMPARE(unmatchedIds, QStringList{QStringLiteral("99:99")});

    const QList<disco::Quote> intersection = disco::filterQuotes(
        quotes, {QStringLiteral("Volition")}, {QStringLiteral("2:1")});
    QVERIFY(intersection.isEmpty());

    QCOMPARE(disco::filterQuotes(quotes, {}, {}), quotes);
}

void WallpaperTest::dailyPickIsDeterministicAndNeverRepeatsBackToBack()
{
    const QList<disco::Quote> quotes = sampleQuotes();
    const QDate date(2026, 12, 19);
    QCOMPARE(disco::pickQuote(quotes, date), disco::pickQuote(quotes, date));

    const QDate start(2026, 1, 1);
    std::optional<disco::Quote> previous;
    for (int day = 0; day < 366; ++day) {
        const disco::Quote current = disco::pickQuote(quotes, start.addDays(day));
        if (previous) {
            QVERIFY(current.speaker != previous->speaker || current.text != previous->text);
        }
        previous = current;
    }
}

void WallpaperTest::nextQuoteIndexAdvancesAndWraps()
{
    const QList<disco::Quote> quotes = sampleQuotes();
    QCOMPARE(disco::nextQuoteIndex(quotes, quotes.at(0)), 1);
    QCOMPARE(disco::nextQuoteIndex(quotes, quotes.at(1)), 2);
    QCOMPARE(disco::nextQuoteIndex(quotes, quotes.at(2)), 0);
    QCOMPARE(disco::nextQuoteIndex(quotes, {QStringLiteral("Nobody"), QStringLiteral("Nope")}),
             -1);
    QCOMPARE(disco::nextQuoteIndex({}, quotes.at(0)), -1);
}

void WallpaperTest::projectQuotesMatchThePythonPicker()
{
    const QString dbPath = QDir(kSourceDir).filePath(
        QStringLiteral("sources/elysia/db/DiscoElysium.db"));
    if (!QFile::exists(dbPath)) {
        QSKIP("source submodule is not initialized");
    }

    QList<disco::Quote> quotes;
    QString error;
    QVERIFY2(disco::loadQuotes(dbPath, &quotes, &error), qPrintable(error));
    QCOMPARE(quotes.size(), 64504);
    QCOMPARE(quotes.first().sourceId, QStringLiteral("5:5"));
    QCOMPARE(quotes.last().sourceId, QStringLiteral("1498:54"));

    QCOMPARE(disco::pickQuote(quotes, QDate(2026, 12, 19)),
             (disco::Quote{
                 QStringLiteral("Kim Kitsuragi"),
                 QStringLiteral("Yes. I'm still Kim Kitsuragi — still a lieutenant from "
                                "Precinct 57."),
                 QStringLiteral("1105:742"),
             }));
    QCOMPARE(disco::pickQuote(quotes, QDate(2026, 12, 20)),
             (disco::Quote{
                 QStringLiteral("Volition"),
                 QStringLiteral("You don't have to. No one is forcing you to be a cop."),
                 QStringLiteral("11:236"),
             }));
    QCOMPARE(disco::pickQuote(quotes, QDate(2026, 12, 21)),
             (disco::Quote{
                 QStringLiteral("You"),
                 QStringLiteral("Actually, it doesn't have to be a beach. With a boombox like "
                                "that, I'll bring the party into the streets!"),
                 QStringLiteral("839:84"),
             }));

    const disco::PeriodInfo interval =
        disco::periodFor(utcTime(2026, 12, 21, 10, 7, 30), 0, 5);
    QCOMPARE(interval.key, QStringLiteral("interval:5:5992825"));
    QCOMPARE(disco::pickQuote(quotes, interval.key, interval.ordinal).sourceId,
             QStringLiteral("844:2"));
}

void WallpaperTest::backgroundResolvesFileDirectoryAndErrors()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QDir configDir(temp.path());
    const QString imagePath = temp.filePath(QStringLiteral("one.png"));
    writeFile(imagePath, "not decoded during path selection");

    disco::BackgroundResolution resolution =
        disco::resolveBackground(QStringLiteral("one.png"), configDir, QDate(2026, 12, 21));
    QCOMPARE(resolution.path, QFileInfo(imagePath).absoluteFilePath());
    QVERIFY(resolution.warning.isEmpty());

    resolution = disco::resolveBackground(QStringLiteral("missing.png"),
                                          configDir,
                                          QDate(2026, 12, 21));
    QVERIFY(resolution.path.isEmpty());
    QVERIFY(resolution.warning.contains(QStringLiteral("does not exist")));

    resolution = disco::resolveBackground(QString(), configDir, QDate(2026, 12, 21));
    QVERIFY(resolution.path.isEmpty());
    QVERIFY(resolution.warning.isEmpty());
}

void WallpaperTest::backgroundDirectorySelectionIsDeterministicAndAvoidsBackToBack()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString wallsPath = temp.filePath(QStringLiteral("walls"));
    QVERIFY(QDir().mkpath(wallsPath));
    writeFile(QDir(wallsPath).filePath(QStringLiteral("a.PNG")), "a");
    writeFile(QDir(wallsPath).filePath(QStringLiteral("b.jpg")), "b");
    writeFile(QDir(wallsPath).filePath(QStringLiteral("notes.txt")), "not an image");
    writeFile(QDir(wallsPath).filePath(QStringLiteral("c.webp")), "c");

    const QDir configDir(temp.path());
    const QDate date(2026, 12, 21);
    const disco::BackgroundResolution first =
        disco::resolveBackground(QStringLiteral("walls"), configDir, date);
    const disco::BackgroundResolution again =
        disco::resolveBackground(QStringLiteral("walls"), configDir, date);
    QVERIFY2(first.warning.isEmpty(), qPrintable(first.warning));
    QCOMPARE(first.path, again.path);
    QVERIFY(first.path.endsWith(QStringLiteral(".PNG"))
            || first.path.endsWith(QStringLiteral(".jpg"))
            || first.path.endsWith(QStringLiteral(".webp")));

    QString previous = first.path;
    for (int day = 1; day < 45; ++day) {
        const disco::BackgroundResolution current =
            disco::resolveBackground(QStringLiteral("walls"), configDir, date.addDays(day));
        QVERIFY(!current.path.isEmpty());
        QVERIFY(current.path != previous);
        previous = current.path;
    }

    const QString emptyDir = temp.filePath(QStringLiteral("empty"));
    QVERIFY(QDir().mkpath(emptyDir));
    const disco::BackgroundResolution empty =
        disco::resolveBackground(QStringLiteral("empty"), configDir, date);
    QVERIFY(empty.path.isEmpty());
    QVERIFY(empty.warning.contains(QStringLiteral("no readable supported images")));
}

void WallpaperTest::rendererAppliesOverlayOpacity()
{
    disco::WallpaperSettings settings;
    const QImage white(64, 64, QImage::Format_RGB32);
    QImage whiteCopy = white;
    whiteCopy.fill(Qt::white);
    const disco::Quote quote{QStringLiteral("Volition"), QStringLiteral("Stay the course.")};

    settings.overlayOpacity = 0.62;
    QImage rendered =
        disco::renderWallpaper(QSize(1920, 1080), settings, quote, whiteCopy);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), QSize(1920, 1080));
    const QColor midway = rendered.pixelColor(0, 0);
    QVERIFY(qAbs(midway.red() - 97) <= 1);
    QVERIFY(qAbs(midway.green() - 97) <= 1);
    QVERIFY(qAbs(midway.blue() - 97) <= 1);

    settings.overlayOpacity = 0.0;
    rendered = disco::renderWallpaper(QSize(640, 360), settings, quote, whiteCopy);
    QCOMPARE(rendered.pixelColor(0, 0), QColor(Qt::white));

    settings.overlayOpacity = 1.0;
    rendered = disco::renderWallpaper(QSize(640, 360), settings, quote, whiteCopy);
    QCOMPARE(rendered.pixelColor(0, 0), QColor(Qt::black));
}

void WallpaperTest::rendererRendersTextAndSupportsAlignments()
{
    disco::WallpaperSettings settings;
    const disco::Quote quote{QStringLiteral("Inland Empire"),
                             QStringLiteral("The city speaks through the rain.")};

    settings.alignment = disco::TextAlignment::Center;
    const QImage centered =
        disco::renderWallpaper(QSize(1280, 720), settings, quote, QImage());
    settings.alignment = disco::TextAlignment::Left;
    const QImage left =
        disco::renderWallpaper(QSize(1280, 720), settings, quote, QImage());
    settings.alignment = disco::TextAlignment::Right;
    const QImage right =
        disco::renderWallpaper(QSize(1280, 720), settings, quote, QImage());

    QVERIFY(!centered.isNull());
    QVERIFY(!left.isNull());
    QVERIFY(!right.isNull());
    QVERIFY(centered != left);
    QVERIFY(left != right);
    QVERIFY(centered != right);
    QVERIFY(centered.pixelColor(0, 0) != settings.quoteColor);
}

void WallpaperTest::rendererPositionsMultipleLinesOnSeparateBaselines()
{
    disco::WallpaperSettings settings;
    settings.overlayOpacity = 0.0;
    settings.quoteColor = QColor(Qt::black);
    settings.speakerColor = QColor(Qt::black);
    const QImage white = [] {
        QImage image(1920, 1080, QImage::Format_RGB32);
        image.fill(Qt::white);
        return image;
    }();

    const QImage single =
        disco::renderWallpaper(QSize(1920, 1080),
                               settings,
                               disco::Quote{QStringLiteral("Volition"),
                                            QStringLiteral("FIRST")},
                               white);
    const QImage triple =
        disco::renderWallpaper(QSize(1920, 1080),
                               settings,
                               disco::Quote{QStringLiteral("Volition"),
                                            QStringLiteral("FIRST\nSECOND\nTHIRD")},
                               white);
    const QRect singleBounds = nonWhiteBounds(single);
    const QRect tripleBounds = nonWhiteBounds(triple);
    QVERIFY(singleBounds.isValid());
    QVERIFY(tripleBounds.isValid());
    QVERIFY2(tripleBounds.height() > singleBounds.height() * 1.5,
             qPrintable(QStringLiteral("single height %1, triple height %2")
                            .arg(singleBounds.height())
                            .arg(tripleBounds.height())));
}

void WallpaperTest::rendererCoversPortraitTargetWithoutBars()
{
    disco::WallpaperSettings settings;
    settings.overlayOpacity = 0.0;
    QImage red(200, 100, QImage::Format_RGB32);
    red.fill(QColor(220, 20, 20));
    const disco::Quote quote{QStringLiteral("Volition"), QStringLiteral("Stay the course.")};

    const QImage rendered =
        disco::renderWallpaper(QSize(100, 200), settings, quote, red);
    for (const QPoint point : {QPoint(0, 0), QPoint(99, 0), QPoint(0, 199), QPoint(99, 199)}) {
        QCOMPARE(rendered.pixelColor(point), QColor(220, 20, 20));
    }
}

void WallpaperTest::rendererHandlesLongQuotesAndLargeFontSizes()
{
    disco::WallpaperSettings settings;
    settings.overlayOpacity = 0.0;
    settings.quoteFontSize = 400;
    settings.speakerFontSize = 200;
    const disco::Quote quote{
        QStringLiteral("Shivers"),
        QStringLiteral(
            "MY HEART IS THE WIND CORRIDOR. THE BOTTOM OF MY AIR IS RED. "
            "I HAVE A HUNDRED THOUSAND LUMINOUS ARMS. THE CITY BREATHES "
            "THROUGH EVERY CRACK IN THE PAVEMENT AND EVERY COLD WINDOW."),
    };
    const QImage white = [] {
        QImage image(1920, 1080, QImage::Format_RGB32);
        image.fill(Qt::white);
        return image;
    }();

    const QImage rendered =
        disco::renderWallpaper(QSize(1920, 1080), settings, quote, white);
    QVERIFY(!rendered.isNull());
    // Auto-fit keeps drawing inside the safe area.
    QCOMPARE(rendered.pixelColor(0, 0), white.pixelColor(0, 0));
    QCOMPARE(rendered.pixelColor(1919, 1079), white.pixelColor(1919, 1079));
}

void WallpaperTest::quoteOverrideRoundTripsAndClears()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString statePath = temp.filePath(QStringLiteral("nested/dir/state.json"));

    disco::QuoteOverride loaded;
    QString error;
    QVERIFY2(disco::loadQuoteOverride(statePath, &loaded, &error), qPrintable(error));
    QVERIFY(!loaded.isValid());

    const disco::QuoteOverride saved{
        QStringLiteral("interval:5:12345"),
        2,
        QStringLiteral("Klaasje"),
        QStringLiteral("Nothing on Mundi."),
    };
    QVERIFY2(disco::saveQuoteOverride(statePath, saved, &error), qPrintable(error));
    QVERIFY(QFileInfo::exists(statePath));

    QVERIFY2(disco::loadQuoteOverride(statePath, &loaded, &error), qPrintable(error));
    QVERIFY(loaded.isValid());
    QCOMPARE(loaded.periodKey, saved.periodKey);
    QCOMPARE(loaded.quoteIndex, saved.quoteIndex);
    QCOMPARE(loaded.speaker, saved.speaker);
    QCOMPARE(loaded.text, saved.text);

    QVERIFY2(disco::clearQuoteOverride(statePath, &error), qPrintable(error));
    QVERIFY(!QFileInfo::exists(statePath));
    QVERIFY2(disco::loadQuoteOverride(statePath, &loaded, &error), qPrintable(error));
    QVERIFY(!loaded.isValid());
    QVERIFY2(disco::clearQuoteOverride(statePath, &error), qPrintable(error));
}

void WallpaperTest::quoteOverrideRejectsInvalidState()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString statePath = temp.filePath(QStringLiteral("state.json"));
    disco::QuoteOverride loaded;
    QString error;

    writeFile(statePath, "{broken");
    QVERIFY(!disco::loadQuoteOverride(statePath, &loaded, &error));
    QVERIFY(error.contains(QStringLiteral("invalid quote state JSON")));

    writeFile(statePath,
              R"({"version": 99, "logical_date": "2026-12-21", "quote_index": 0,)"
              R"( "speaker": "Volition", "text": "Stay the course."})");
    QVERIFY(!disco::loadQuoteOverride(statePath, &loaded, &error));
    QVERIFY(error.contains(QStringLiteral("unsupported quote state version")));

    writeFile(statePath,
              R"({"version": 1, "logical_date": "2026-12-21", "quote_index": 0,)"
              R"( "speaker": "Volition"})");
    QVERIFY(!disco::loadQuoteOverride(statePath, &loaded, &error));
    QVERIFY(error.contains(QStringLiteral("missing required fields")));

    writeFile(statePath,
              R"({"version": 1, "logical_date": "2026-12-21", "quote_index": 0,)"
              R"( "speaker": "Volition", "text": "Stay the course."})");
    QVERIFY2(disco::loadQuoteOverride(statePath, &loaded, &error), qPrintable(error));
    QCOMPARE(loaded.periodKey, QStringLiteral("2026-12-21"));
}

void WallpaperTest::selectQuoteWithOverrideHandlesLifecycle()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString statePath = temp.filePath(QStringLiteral("state.json"));
    const QList<disco::Quote> quotes = sampleQuotes();
    const QDate day(2026, 12, 21);
    const QDate nextDay = day.addDays(1);
    const QString dayKey = day.toString(Qt::ISODate);
    const QString nextDayKey = nextDay.toString(Qt::ISODate);
    const qint64 dayOrdinal = day.toJulianDay() - 1721425;
    const qint64 nextDayOrdinal = nextDay.toJulianDay() - 1721425;
    const disco::Quote scheduled = disco::pickQuote(quotes, day);
    const disco::Quote overrideQuote =
        scheduled == quotes.at(1) ? quotes.at(2) : quotes.at(1);

    disco::QuoteOverride overrideState;
    disco::Quote selected;
    QString warning;
    QString error;

    disco::selectQuoteWithOverride(statePath,
                                   quotes,
                                   dayKey,
                                   dayOrdinal,
                                   &overrideState,
                                   &selected,
                                   &warning);
    QVERIFY(warning.isEmpty());
    QVERIFY(!overrideState.isValid());
    QCOMPARE(selected, scheduled);

    const disco::QuoteOverride overrideToSave{
        dayKey,
        static_cast<int>(quotes.indexOf(overrideQuote)),
        overrideQuote.speaker,
        overrideQuote.text,
    };
    QVERIFY2(disco::saveQuoteOverride(statePath, overrideToSave, &error), qPrintable(error));
    QVERIFY2(disco::loadQuoteOverride(statePath, &overrideState, &error), qPrintable(error));
    disco::selectQuoteWithOverride(statePath,
                                   quotes,
                                   dayKey,
                                   dayOrdinal,
                                   &overrideState,
                                   &selected,
                                   &warning);
    QVERIFY(warning.isEmpty());
    QVERIFY(overrideState.isValid());
    QCOMPARE(overrideState.quoteIndex, static_cast<int>(quotes.indexOf(overrideQuote)));
    QCOMPARE(selected, overrideQuote);
    QVERIFY(overrideQuote != scheduled);

    // A new logical day expires the override and restores scheduled selection.
    disco::selectQuoteWithOverride(statePath,
                                   quotes,
                                   nextDayKey,
                                   nextDayOrdinal,
                                   &overrideState,
                                   &selected,
                                   &warning);
    QVERIFY(warning.isEmpty());
    QVERIFY(!overrideState.isValid());
    QCOMPARE(selected, disco::pickQuote(quotes, nextDay));
    QVERIFY(!QFileInfo::exists(statePath));

    // An override removed by a speaker/config change also falls back cleanly.
    const disco::QuoteOverride removedQuote{
        nextDayKey,
        0,
        QStringLiteral("Ghost"),
        QStringLiteral("This quote is no longer eligible."),
    };
    QVERIFY2(disco::saveQuoteOverride(statePath, removedQuote, &error), qPrintable(error));
    QVERIFY2(disco::loadQuoteOverride(statePath, &overrideState, &error), qPrintable(error));
    disco::selectQuoteWithOverride(statePath,
                                   quotes,
                                   nextDayKey,
                                   nextDayOrdinal,
                                   &overrideState,
                                   &selected,
                                   &warning);
    QVERIFY(warning.contains(QStringLiteral("no longer eligible")));
    QVERIFY(!overrideState.isValid());
    QCOMPARE(selected, disco::pickQuote(quotes, nextDay));
    QVERIFY(!QFileInfo::exists(statePath));
}

void WallpaperTest::controlServerAcceptsNextRequest()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString socketPath = temp.filePath(QStringLiteral("wallpaper.sock"));

    disco::ControlServer server;
    int calls = 0;
    server.setNextHandler([&](disco::Quote *nextQuote, QString *) {
        ++calls;
        *nextQuote = {QStringLiteral("Inland Empire"), QStringLiteral("The city speaks.")};
        return true;
    });

    QString error;
    QVERIFY2(server.start(socketPath, &error), qPrintable(error));
    QCOMPARE(server.socketPath(), socketPath);

    bool clientOk = false;
    disco::Quote received;
    QString clientError;
    QVERIFY(runWhileProcessingEvents([&] {
        clientOk = disco::requestNextQuote(socketPath, &received, &clientError);
    }));
    QVERIFY2(clientOk, qPrintable(clientError));
    QCOMPARE(calls, 1);
    QCOMPARE(received,
             (disco::Quote{QStringLiteral("Inland Empire"),
                           QStringLiteral("The city speaks.")}));

    server.stop();
    QVERIFY(!QFileInfo::exists(socketPath));
}

void WallpaperTest::controlServerReportsHandlerErrors()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString socketPath = temp.filePath(QStringLiteral("wallpaper.sock"));

    disco::ControlServer server;
    server.setNextHandler([](disco::Quote *, QString *handlerError) {
        *handlerError = QStringLiteral("test handler failed");
        return false;
    });

    QString error;
    QVERIFY2(server.start(socketPath, &error), qPrintable(error));

    bool clientOk = true;
    disco::Quote received;
    QString clientError;
    QVERIFY(runWhileProcessingEvents([&] {
        clientOk = disco::requestNextQuote(socketPath, &received, &clientError);
    }));
    QVERIFY(!clientOk);
    QCOMPARE(clientError, QStringLiteral("test handler failed"));
}

void WallpaperTest::controlServerRejectsSecondInstance()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString socketPath = temp.filePath(QStringLiteral("wallpaper.sock"));

    disco::ControlServer first;
    QString error;
    QVERIFY2(first.start(socketPath, &error), qPrintable(error));

    disco::ControlServer second;
    QVERIFY(!second.start(socketPath, &error));
    QVERIFY(error.contains(QStringLiteral("already running")));
}

void WallpaperTest::nextRequestFailsWithoutRunningService()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString socketPath = temp.filePath(QStringLiteral("missing.sock"));
    disco::Quote quote;
    QString error;
    QVERIFY(!disco::requestNextQuote(socketPath, &quote, &error));
    QVERIFY(error.contains(QStringLiteral("not running")));
}

void WallpaperTest::configDialogLoadsSettingsAndRendersPreview()
{
    const QStringList families = QFontDatabase::families();
    if (families.isEmpty()) {
        QSKIP("no fonts are available for the Qt widget configurator");
    }
    const QString family = families.first();

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    disco::AppConfig config;
    config.speakers = {QStringLiteral("Volition")};
    config.quoteIds = {QStringLiteral("1:1"), QStringLiteral("99:99")};
    config.wallpaper.changeTimeSeconds = 9 * 3600 + 30 * 60;
    config.wallpaper.overlayOpacity = 0.45;
    config.wallpaper.quoteFontFamily = family;
    config.wallpaper.quoteFontSize = 70;
    config.wallpaper.speakerFontFamily = family;
    config.wallpaper.speakerFontSize = 24;
    config.wallpaper.quoteColor = QColor(QStringLiteral("#fedcba"));
    config.wallpaper.speakerColor = QColor(QStringLiteral("#2468ac"));
    config.wallpaper.alignment = disco::TextAlignment::Right;

    disco::ConfigDialog dialog(config,
                               sampleQuotes(),
                               temp.filePath(QStringLiteral("config.json")));
    dialog.show();
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isVisible(), 1000);
    QTest::qWait(200);

    const disco::AppConfig loaded = dialog.config();
    QCOMPARE(loaded.speakers, config.speakers);
    QCOMPARE(loaded.quoteIds, config.quoteIds);
    QCOMPARE(loaded.wallpaper.changeTimeSeconds, config.wallpaper.changeTimeSeconds);
    QVERIFY(qAbs(loaded.wallpaper.overlayOpacity - config.wallpaper.overlayOpacity) < 1e-9);
    QCOMPARE(loaded.wallpaper.quoteFontSize, config.wallpaper.quoteFontSize);
    QCOMPARE(loaded.wallpaper.speakerFontSize, config.wallpaper.speakerFontSize);
    QCOMPARE(loaded.wallpaper.quoteColor, config.wallpaper.quoteColor);
    QCOMPARE(loaded.wallpaper.speakerColor, config.wallpaper.speakerColor);
    QCOMPARE(loaded.wallpaper.alignment, config.wallpaper.alignment);

    auto *quoteList = dialog.findChild<QListView *>(QStringLiteral("quoteList"));
    auto *quoteSearch = dialog.findChild<QLineEdit *>(QStringLiteral("quoteSearch"));
    auto *clearAllButton = dialog.findChild<QPushButton *>(QStringLiteral("clearAllQuotes"));
    auto *selectVisibleButton =
        dialog.findChild<QPushButton *>(QStringLiteral("selectVisibleQuotes"));
    QVERIFY(quoteList);
    QVERIFY(quoteSearch);
    QVERIFY(clearAllButton);
    QVERIFY(selectVisibleButton);
    QCOMPARE(quoteList->model()->rowCount(), 3);

    quoteSearch->setText(QStringLiteral("city"));
    QCOMPARE(quoteList->model()->rowCount(), 1);
    quoteSearch->clear();
    QCOMPARE(quoteList->model()->rowCount(), 3);

    QVERIFY(quoteList->model()->setData(quoteList->model()->index(0, 0),
                                        Qt::Unchecked,
                                        Qt::CheckStateRole));
    QCOMPARE(dialog.config().quoteIds, QStringList{QStringLiteral("99:99")});
    clearAllButton->click();
    QVERIFY(dialog.config().quoteIds.isEmpty());
    selectVisibleButton->click();
    QCOMPARE(dialog.config().quoteIds,
             (QStringList{QStringLiteral("1:1"), QStringLiteral("2:1"), QStringLiteral("3:1")}));

    const QPixmap screenshot = dialog.grab();
    QVERIFY(!screenshot.isNull());
    QCOMPARE(screenshot.size(), dialog.size());

    const QString screenshotPath = qEnvironmentVariable("DISCO_CONFIG_GUI_SCREENSHOT");
    if (!screenshotPath.isEmpty()) {
        QVERIFY2(screenshot.save(screenshotPath), qPrintable(screenshotPath));
    }
    dialog.close();
}

void WallpaperTest::configDialogEditsIntervalSchedule()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    disco::AppConfig config;
    config.wallpaper.changeTimeSeconds = 9 * 3600 + 30 * 60;
    config.wallpaper.intervalMinutes = 90;
    disco::ConfigDialog dialog(config,
                               sampleQuotes(),
                               temp.filePath(QStringLiteral("config.json")));
    dialog.show();
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isVisible(), 1000);
    QTest::qWait(150);

    auto *mode = dialog.findChild<QComboBox *>(QStringLiteral("scheduleModeCombo"));
    auto *value = dialog.findChild<QSpinBox *>(QStringLiteral("intervalValueSpin"));
    auto *unit = dialog.findChild<QComboBox *>(QStringLiteral("intervalUnitCombo"));
    auto *changeTime = dialog.findChild<QTimeEdit *>();
    QVERIFY(mode);
    QVERIFY(value);
    QVERIFY(unit);
    QVERIFY(changeTime);

    QCOMPARE(mode->currentData().toString(), QStringLiteral("interval"));
    QCOMPARE(value->value(), 90);
    QCOMPARE(unit->currentData().toInt(), 1);
    QVERIFY(!changeTime->isEnabled());
    QVERIFY(value->isEnabled());
    QVERIFY(unit->isEnabled());
    QCOMPARE(dialog.config().wallpaper.intervalMinutes, 90);
    QCOMPARE(dialog.config().wallpaper.changeTimeSeconds, 9 * 3600 + 30 * 60);

    unit->setCurrentIndex(unit->findData(60));
    QCOMPARE(dialog.config().wallpaper.intervalMinutes, 90 * 60);
    value->setValue(2);
    QCOMPARE(dialog.config().wallpaper.intervalMinutes, 120);

    mode->setCurrentIndex(mode->findData(QStringLiteral("daily")));
    QCOMPARE(dialog.config().wallpaper.intervalMinutes, 0);
    QVERIFY(changeTime->isEnabled());
    QVERIFY(!value->isEnabled());

    mode->setCurrentIndex(mode->findData(QStringLiteral("interval")));
    QCOMPARE(dialog.config().wallpaper.intervalMinutes, 120);
    dialog.close();
}

void WallpaperTest::configDialogNextQuoteButtonCyclesPreview()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const disco::AppConfig config;
    disco::ConfigDialog dialog(config,
                               sampleQuotes(),
                               temp.filePath(QStringLiteral("config.json")));
    dialog.show();
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isVisible(), 1000);
    QTest::qWait(200);

    auto *nextButton = dialog.findChild<QPushButton *>(QStringLiteral("nextQuoteButton"));
    auto *previewMessage = dialog.findChild<QLabel *>(QStringLiteral("previewMessage"));
    QVERIFY(nextButton);
    QVERIFY(previewMessage);
    QVERIFY(nextButton->isEnabled());

    const QString initial = previewMessage->text();
    QVERIFY(initial.startsWith(QStringLiteral("Previewing ")));

    nextButton->click();
    const QString second = previewMessage->text();
    QVERIFY(second.startsWith(QStringLiteral("Previewing ")));
    QVERIFY(second != initial);

    nextButton->click();
    const QString third = previewMessage->text();
    QVERIFY(third.startsWith(QStringLiteral("Previewing ")));
    QVERIFY(third != second);
    QVERIFY(third != initial);

    nextButton->click();
    QCOMPARE(previewMessage->text(), initial);
    dialog.close();
}

QTEST_MAIN(WallpaperTest)

#include "tst_wallpaper.moc"
