#include "state.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>

#include <unistd.h>

namespace disco {
namespace {

constexpr int kStateVersion = 1;

void setWarning(QString *warning, const QString &message)
{
    if (warning) {
        *warning = message;
    }
}

} // namespace

bool QuoteOverride::isValid() const
{
    return logicalDate.isValid() && quoteIndex >= 0 && !speaker.isEmpty() && !text.isEmpty();
}

QString defaultStateFilePath()
{
    const QByteArray xdgStateHome = qgetenv("XDG_STATE_HOME");
    if (!xdgStateHome.isEmpty()) {
        const QString directory = QString::fromLocal8Bit(xdgStateHome);
        if (QDir::isAbsolutePath(directory)) {
            return QDir(directory).filePath(QStringLiteral("disco-parrot-wallpaper/state.json"));
        }
    }
    return QDir(QDir::homePath())
        .filePath(QStringLiteral(".local/state/disco-parrot-wallpaper/state.json"));
}

QString defaultSocketPath()
{
    const QByteArray runtimeDirectory = qgetenv("XDG_RUNTIME_DIR");
    if (!runtimeDirectory.isEmpty()) {
        const QString directory = QString::fromLocal8Bit(runtimeDirectory);
        if (QDir::isAbsolutePath(directory)) {
            return QDir(directory).filePath(QStringLiteral("disco-parrot-wallpaper.sock"));
        }
    }
    return QDir(QDir::tempPath())
        .filePath(QStringLiteral("disco-parrot-wallpaper-%1.sock")
                      .arg(static_cast<qulonglong>(getuid())));
}

bool loadQuoteOverride(const QString &path, QuoteOverride *quoteOverride, QString *error)
{
    *quoteOverride = QuoteOverride{};
    QFile file(path);
    if (!file.exists()) {
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1: cannot read quote state: %2").arg(path, file.errorString());
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = QStringLiteral("%1: invalid quote state JSON at offset %2: %3")
                     .arg(path)
                     .arg(parseError.offset)
                     .arg(parseError.errorString());
        return false;
    }
    if (!document.isObject()) {
        *error = QStringLiteral("%1: quote state must be a JSON object").arg(path);
        return false;
    }

    const QJsonObject object = document.object();
    if (object.value(QStringLiteral("version")).toInt(-1) != kStateVersion) {
        *error = QStringLiteral("%1: unsupported quote state version").arg(path);
        return false;
    }

    const QDate date =
        QDate::fromString(object.value(QStringLiteral("logical_date")).toString(),
                          Qt::ISODate);
    const QJsonValue indexValue = object.value(QStringLiteral("quote_index"));
    const int quoteIndex = indexValue.toInt(-1);
    const QJsonValue speakerValue = object.value(QStringLiteral("speaker"));
    const QJsonValue textValue = object.value(QStringLiteral("text"));
    if (!date.isValid() || !indexValue.isDouble() || quoteIndex < 0
        || !speakerValue.isString() || speakerValue.toString().isEmpty()
        || !textValue.isString() || textValue.toString().isEmpty()) {
        *error = QStringLiteral("%1: quote state is missing required fields").arg(path);
        return false;
    }

    *quoteOverride = QuoteOverride{
        date,
        quoteIndex,
        speakerValue.toString(),
        textValue.toString(),
    };
    return true;
}

bool saveQuoteOverride(const QString &path,
                       const QuoteOverride &quoteOverride,
                       QString *error)
{
    if (!quoteOverride.isValid()) {
        *error = QStringLiteral("refusing to save an invalid quote override");
        return false;
    }

    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        *error = QStringLiteral("%1: cannot create quote state directory").arg(info.absolutePath());
        return false;
    }

    QJsonObject object;
    object.insert(QStringLiteral("version"), kStateVersion);
    object.insert(QStringLiteral("logical_date"),
                  quoteOverride.logicalDate.toString(Qt::ISODate));
    object.insert(QStringLiteral("quote_index"), quoteOverride.quoteIndex);
    object.insert(QStringLiteral("speaker"), quoteOverride.speaker);
    object.insert(QStringLiteral("text"), quoteOverride.text);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("%1: cannot write quote state: %2").arg(path, file.errorString());
        return false;
    }
    const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Indented);
    if (file.write(data) != data.size() || !file.commit()) {
        *error = QStringLiteral("%1: failed to save quote state: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

bool clearQuoteOverride(const QString &path, QString *error)
{
    if (!QFileInfo::exists(path)) {
        return true;
    }
    if (!QFile::remove(path)) {
        if (error) {
            *error = QStringLiteral("%1: could not remove quote state").arg(path);
        }
        return false;
    }
    return true;
}

void selectQuoteWithOverride(const QString &statePath,
                             const QList<Quote> &eligibleQuotes,
                             const QDate &periodDate,
                             QuoteOverride *quoteOverride,
                             Quote *selectedQuote,
                             QString *warning)
{
    Q_ASSERT(!eligibleQuotes.isEmpty());
    Q_ASSERT(quoteOverride);
    Q_ASSERT(selectedQuote);

    if (quoteOverride->isValid() && quoteOverride->logicalDate == periodDate) {
        const Quote persistedQuote{quoteOverride->speaker, quoteOverride->text};
        const int index = eligibleQuotes.indexOf(persistedQuote);
        if (index >= 0) {
            quoteOverride->quoteIndex = index;
            *selectedQuote = persistedQuote;
            return;
        }

        QString clearError;
        clearQuoteOverride(statePath, &clearError);
        *quoteOverride = QuoteOverride{};
        setWarning(warning,
                   clearError.isEmpty()
                       ? QStringLiteral(
                             "saved next-quote selection is no longer eligible; "
                             "resuming scheduled selection")
                       : QStringLiteral("%1; %2").arg(
                             QStringLiteral("saved next-quote selection is no longer eligible; "
                                            "resuming scheduled selection"),
                             clearError));
    } else if (quoteOverride->isValid()) {
        QString clearError;
        clearQuoteOverride(statePath, &clearError);
        *quoteOverride = QuoteOverride{};
        if (!clearError.isEmpty()) {
            setWarning(warning, clearError);
        }
    }

    *selectedQuote = pickQuote(eligibleQuotes, periodDate);
}

} // namespace disco
