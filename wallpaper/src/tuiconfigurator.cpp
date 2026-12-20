#include "tuiconfigurator.h"

#include "background.h"
#include "schedule.h"

#include <QByteArray>
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QTime>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <utility>

namespace disco {
namespace {

volatile sig_atomic_t gTerminate = 0;
volatile sig_atomic_t gResize = 0;

extern "C" void handleTerminateSignal(int)
{
    gTerminate = 1;
}

extern "C" void handleResizeSignal(int)
{
    gResize = 1;
}

struct SignalScope {
    struct sigaction oldInt {};
    struct sigaction oldTerm {};
    struct sigaction oldWinch {};
    bool intInstalled = false;
    bool termInstalled = false;
    bool winchInstalled = false;

    SignalScope()
    {
        struct sigaction action {};
        sigemptyset(&action.sa_mask);
        action.sa_handler = handleTerminateSignal;
        intInstalled = sigaction(SIGINT, &action, &oldInt) == 0;
        termInstalled = sigaction(SIGTERM, &action, &oldTerm) == 0;

        action.sa_handler = handleResizeSignal;
        winchInstalled = sigaction(SIGWINCH, &action, &oldWinch) == 0;
    }

    ~SignalScope()
    {
        if (intInstalled) {
            sigaction(SIGINT, &oldInt, nullptr);
        }
        if (termInstalled) {
            sigaction(SIGTERM, &oldTerm, nullptr);
        }
        if (winchInstalled) {
            sigaction(SIGWINCH, &oldWinch, nullptr);
        }
    }
};

bool writeAllRaw(const QByteArray &data)
{
    qsizetype written = 0;
    while (written < data.size()) {
        const ssize_t result =
            ::write(STDOUT_FILENO, data.constData() + written, data.size() - written);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        written += result;
    }
    return true;
}

class TerminalSession final {
public:
    TerminalSession() = default;
    ~TerminalSession()
    {
        leave();
    }

    bool enter(QString *error)
    {
        if (tcgetattr(STDIN_FILENO, &m_original) != 0) {
            *error = QStringLiteral("tui cannot read terminal settings: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno)));
            return false;
        }

        termios raw = m_original;
        raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO | ISIG | IEXTEN));
        raw.c_iflag &= static_cast<tcflag_t>(~(IXON | ICRNL | INLCR));
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
            *error = QStringLiteral("tui cannot configure terminal input: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno)));
            return false;
        }
        m_active = true;
        writeAllRaw(QByteArrayLiteral("\x1b[?1049h\x1b[?25l\x1b[2J\x1b[H"));
        return true;
    }

    void leave()
    {
        if (!m_active) {
            return;
        }
        writeAllRaw(QByteArrayLiteral("\x1b[0m\x1b[?25h\x1b[?1049l"));
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &m_original);
        m_active = false;
    }

private:
    termios m_original {};
    bool m_active = false;
};

enum class Key {
    None,
    Up,
    Down,
    Left,
    Right,
    PageUp,
    PageDown,
    Home,
    End,
    Tab,
    BackTab,
    Enter,
    Escape,
    Backspace,
    Space,
    Char,
    CtrlC,
    CtrlS,
    CtrlU,
};

struct KeyEvent {
    Key key = Key::None;
    unsigned char byte = 0;
};

bool waitReadable(int timeoutMs)
{
    while (!gTerminate) {
        pollfd descriptor {STDIN_FILENO, POLLIN, 0};
        const int result = ::poll(&descriptor, 1, timeoutMs);
        if (result > 0) {
            return true;
        }
        if (result == 0 || errno == EINTR) {
            return false;
        }
        return false;
    }
    return false;
}

bool readByte(unsigned char *byte, int timeoutMs)
{
    if (!waitReadable(timeoutMs)) {
        return false;
    }
    while (!gTerminate) {
        const ssize_t result = ::read(STDIN_FILENO, byte, 1);
        if (result == 1) {
            return true;
        }
        if (result == 0) {
            gTerminate = 1;
            return false;
        }
        if (errno != EINTR) {
            return false;
        }
    }
    return false;
}

KeyEvent readKey()
{
    unsigned char byte = 0;
    if (!readByte(&byte, -1)) {
        return {};
    }

    if (byte == 27) {
        unsigned char next = 0;
        if (!readByte(&next, 25)) {
            return {Key::Escape, 0};
        }
        if (next != '[' && next != 'O') {
            return {Key::Escape, 0};
        }

        QByteArray sequence;
        for (int i = 0; i < 8; ++i) {
            unsigned char part = 0;
            if (!readByte(&part, 25)) {
                break;
            }
            sequence.append(static_cast<char>(part));
            if ((part >= 'A' && part <= 'Z') || (part >= 'a' && part <= 'z')
                || part == '~') {
                break;
            }
        }
        if (sequence == "A" || sequence.endsWith('A')) {
            return {Key::Up, 0};
        }
        if (sequence == "B" || sequence.endsWith('B')) {
            return {Key::Down, 0};
        }
        if (sequence == "C" || sequence.endsWith('C')) {
            return {Key::Right, 0};
        }
        if (sequence == "D" || sequence.endsWith('D')) {
            return {Key::Left, 0};
        }
        if (sequence == "Z") {
            return {Key::BackTab, 0};
        }
        if (sequence == "5~") {
            return {Key::PageUp, 0};
        }
        if (sequence == "6~") {
            return {Key::PageDown, 0};
        }
        if (sequence == "H" || sequence == "1~" || sequence == "7~") {
            return {Key::Home, 0};
        }
        if (sequence == "F" || sequence == "4~" || sequence == "8~") {
            return {Key::End, 0};
        }
        return {Key::None, 0};
    }

    switch (byte) {
    case 3:
        return {Key::CtrlC, 0};
    case 8:
    case 127:
        return {Key::Backspace, 0};
    case 9:
        return {Key::Tab, 0};
    case 10:
    case 13:
        return {Key::Enter, 0};
    case 19:
        return {Key::CtrlS, 0};
    case 21:
        return {Key::CtrlU, 0};
    case 32:
        return {Key::Space, 0};
    default:
        break;
    }

    if (byte >= 32) {
        return {Key::Char, byte};
    }
    return {Key::None, 0};
}

QString sanitizeLine(QString text)
{
    for (QChar &character : text) {
        const ushort value = character.unicode();
        if (character == QLatin1Char('\t')) {
            character = QLatin1Char(' ');
        } else if (value < 0x20 || value == 0x7f) {
            character = QLatin1Char(' ');
        }
    }
    return text;
}

QString fitLine(QString text, int width)
{
    text = sanitizeLine(std::move(text));
    if (width <= 0) {
        return {};
    }
    if (text.size() > width) {
        text = width == 1 ? QStringLiteral("…") : text.left(width - 1) + QStringLiteral("…");
    }
    return text + QString(width - text.size(), QLatin1Char(' '));
}

QStringList wrapLine(const QString &text, int width)
{
    const int safeWidth = std::max(10, width);
    QStringList result;
    const QStringList paragraphs = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    for (const QString &paragraph : paragraphs) {
        const QStringList words =
            paragraph.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.isEmpty()) {
            result.append(QString());
            continue;
        }
        QString current;
        for (QString word : words) {
            while (word.size() > safeWidth) {
                if (!current.isEmpty()) {
                    result.append(current);
                    current.clear();
                }
                result.append(word.left(safeWidth));
                word = word.mid(safeWidth);
            }
            if (current.isEmpty()) {
                current = word;
            } else if (current.size() + 1 + word.size() <= safeWidth) {
                current += QLatin1Char(' ') + word;
            } else {
                result.append(current);
                current = word;
            }
        }
        if (!current.isEmpty()) {
            result.append(current);
        }
    }
    return result;
}

QString alignmentName(TextAlignment alignment)
{
    switch (alignment) {
    case TextAlignment::Left:
        return QStringLiteral("Left");
    case TextAlignment::Right:
        return QStringLiteral("Right");
    case TextAlignment::Center:
        break;
    }
    return QStringLiteral("Center");
}

QString toggleLabel(bool selected)
{
    return selected ? QStringLiteral("[x]") : QStringLiteral("[ ]");
}

void chopUtf8(QByteArray &bytes)
{
    if (bytes.isEmpty()) {
        return;
    }
    qsizetype index = bytes.size() - 1;
    while (index > 0
           && (static_cast<unsigned char>(bytes.at(index)) & 0xc0) == 0x80) {
        --index;
    }
    bytes.truncate(index);
}

class TuiApp final {
public:
    enum class Tab {
        General = 0,
        Appearance = 1,
        Speakers = 2,
        Quotes = 3,
        Preview = 4,
    };

    enum class EditKind {
        None,
        Background,
        ChangeTime,
        IntervalMinutes,
        Overlay,
        QuoteFont,
        QuoteSize,
        SpeakerFont,
        SpeakerSize,
        QuoteColor,
        SpeakerColor,
        Monitors,
        SpeakerFilter,
        QuoteFilter,
    };

    enum class StatusKind {
        Normal,
        Error,
        Success,
    };

    struct SpeakerEntry {
        QString name;
        QString key;
        int count = 0;
        bool available = true;
        bool selected = false;
    };

    struct EditState {
        bool active = false;
        EditKind kind = EditKind::None;
        QString label;
        QByteArray bytes;
        QString error;
    };

    TuiApp(const AppConfig &initialConfig,
           const QList<Quote> &allQuotes,
           const QString &configPath)
        : m_config(initialConfig)
        , m_allQuotes(allQuotes)
        , m_configPath(QFileInfo(configPath).absoluteFilePath())
        , m_configDir(QFileInfo(configPath).absoluteDir())
    {
        QSet<QString> selectedKeys;
        for (const QString &speaker : m_config.speakers) {
            const QString key = speakerKey(speaker);
            if (!key.isEmpty()) {
                selectedKeys.insert(key);
            }
        }

        QStringList names;
        QHash<QString, int> counts;
        for (const Quote &quote : m_allQuotes) {
            if (!counts.contains(quote.speaker)) {
                names.append(quote.speaker);
            }
            ++counts[quote.speaker];
        }
        std::sort(names.begin(), names.end(), [](const QString &left, const QString &right) {
            return speakerKey(left) < speakerKey(right);
        });

        QSet<QString> usedKeys;
        for (const QString &name : names) {
            const QString key = speakerKey(name);
            m_speakers.append({name, key, counts.value(name), true, selectedKeys.contains(key)});
            if (selectedKeys.contains(key)) {
                usedKeys.insert(key);
            }
        }
        for (const QString &name : m_config.speakers) {
            const QString key = speakerKey(name);
            if (key.isEmpty() || usedKeys.contains(key)) {
                continue;
            }
            m_speakers.append({name, key, 0, false, true});
            usedKeys.insert(key);
        }

        QSet<QString> knownQuoteIds;
        for (const Quote &quote : m_allQuotes) {
            if (!quote.sourceId.isEmpty()) {
                knownQuoteIds.insert(quoteIdKey(quote.sourceId));
            }
        }
        QSet<QString> unknownQuoteIds;
        for (const QString &id : m_config.quoteIds) {
            const QString key = quoteIdKey(id);
            if (key.isEmpty()) {
                continue;
            }
            m_selectedQuoteIds.insert(key);
            if (!knownQuoteIds.contains(key) && !unknownQuoteIds.contains(key)) {
                m_unknownQuoteIds.append(id);
                unknownQuoteIds.insert(key);
            }
        }
        rebuildFilteredQuotes();
    }

    int run()
    {
        while (!gTerminate) {
            updateTerminalSize();
            render();

            const KeyEvent event = readKey();
            if (gTerminate) {
                break;
            }
            if (event.key == Key::None) {
                continue;
            }
            if (event.key == Key::CtrlC) {
                break;
            }
            if (terminalTooSmall() && !(event.key == Key::Char
                                        && (event.byte == 'q' || event.byte == 'Q'))) {
                continue;
            }

            if (m_edit.active) {
                if (!handleEditKey(event)) {
                    break;
                }
            } else if (!handleNormalKey(event)) {
                break;
            }
        }
        return 0;
    }

private:
    bool terminalTooSmall() const
    {
        return m_cols < 72 || m_rows < 20;
    }

    void updateTerminalSize()
    {
        winsize size {};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0) {
            m_cols = std::max<int>(40, size.ws_col);
            m_rows = std::max<int>(12, size.ws_row);
        } else {
            m_cols = 80;
            m_rows = 24;
        }
    }

    void setStatus(const QString &message, StatusKind kind = StatusKind::Normal)
    {
        m_status = message;
        m_statusKind = kind;
    }

    void clearStatus()
    {
        m_status.clear();
        m_statusKind = StatusKind::Normal;
    }

    void switchTab(Tab tab)
    {
        m_tab = tab;
        m_selection = 0;
        m_previewScroll = 0;
        m_quitArmed = false;
        clearStatus();
    }

    void beginEdit(EditKind kind, const QString &label, const QString &value)
    {
        m_edit.active = true;
        m_edit.kind = kind;
        m_edit.label = label;
        m_edit.bytes = value.toUtf8();
        m_edit.error.clear();
        m_quitArmed = false;
        clearStatus();
    }

    void save()
    {
        if (filterQuotes(m_allQuotes, m_config.speakers, m_config.quoteIds).isEmpty()) {
            setStatus(QStringLiteral(
                          "Cannot save: no dialogues match the selected speakers and quote "
                          "selection. Allow more speakers or clear the quote selection."),
                      StatusKind::Error);
            return;
        }

        QString error;
        if (!saveConfigFile(m_configPath, m_config, &error)) {
            setStatus(error, StatusKind::Error);
            return;
        }
        m_modified = false;
        m_quitArmed = false;
        setStatus(QStringLiteral("Saved to %1").arg(m_configPath), StatusKind::Success);
    }

    QList<int> filteredSpeakerIndices() const
    {
        QList<int> result;
        for (int i = 0; i < m_speakers.size(); ++i) {
            const SpeakerEntry &entry = m_speakers.at(i);
            if (m_filter.isEmpty()
                || entry.name.contains(m_filter, Qt::CaseInsensitive)) {
                result.append(i);
            }
        }
        return result;
    }

    void rebuildSpeakerSelection()
    {
        QStringList selected;
        for (const SpeakerEntry &entry : m_speakers) {
            if (entry.selected) {
                selected.append(entry.name);
            }
        }
        m_config.speakers = selected;
    }

    void setAllSpeakers(bool selected)
    {
        for (SpeakerEntry &entry : m_speakers) {
            entry.selected = selected;
        }
        rebuildSpeakerSelection();
        m_modified = true;
        clearStatus();
    }

    void rebuildFilteredQuotes()
    {
        m_filteredQuoteIndices.clear();
        const QString needle = m_quoteFilter.trimmed();
        for (int i = 0; i < m_allQuotes.size(); ++i) {
            const Quote &quote = m_allQuotes.at(i);
            if (needle.isEmpty() || quote.speaker.contains(needle, Qt::CaseInsensitive)
                || quote.text.contains(needle, Qt::CaseInsensitive)
                || quote.sourceId.contains(needle, Qt::CaseInsensitive)) {
                m_filteredQuoteIndices.append(i);
            }
        }
        m_quoteCursor = 0;
        m_quoteScroll = 0;
    }

    void rebuildQuoteSelection()
    {
        QStringList ids;
        QSet<QString> emitted;
        for (const Quote &quote : m_allQuotes) {
            if (quote.sourceId.isEmpty()) {
                continue;
            }
            const QString key = quoteIdKey(quote.sourceId);
            if (m_selectedQuoteIds.contains(key) && !emitted.contains(key)) {
                ids.append(quote.sourceId);
                emitted.insert(key);
            }
        }
        for (const QString &id : m_unknownQuoteIds) {
            const QString key = quoteIdKey(id);
            if (m_selectedQuoteIds.contains(key) && !emitted.contains(key)) {
                ids.append(id);
                emitted.insert(key);
            }
        }
        m_config.quoteIds = ids;
    }

    void setAllFilteredQuotes(bool selected)
    {
        for (int index : std::as_const(m_filteredQuoteIndices)) {
            const QString key = quoteIdKey(m_allQuotes.at(index).sourceId);
            if (key.isEmpty()) {
                continue;
            }
            if (selected) {
                m_selectedQuoteIds.insert(key);
            } else {
                m_selectedQuoteIds.remove(key);
            }
        }
        rebuildQuoteSelection();
        m_modified = true;
        clearStatus();
    }

    void clearAllQuotes()
    {
        m_selectedQuoteIds.clear();
        m_unknownQuoteIds.clear();
        m_config.quoteIds.clear();
        m_modified = true;
        clearStatus();
    }

    void cycleAlignment(int delta)
    {
        int value = static_cast<int>(m_config.wallpaper.alignment);
        value = (value + delta + 3) % 3;
        m_config.wallpaper.alignment = static_cast<TextAlignment>(value);
        m_modified = true;
        clearStatus();
    }

    void adjustOverlay(int deltaPercent)
    {
        const int current =
            static_cast<int>(std::lround(m_config.wallpaper.overlayOpacity * 100.0));
        const int updated = std::clamp(current + deltaPercent, 0, 100);
        m_config.wallpaper.overlayOpacity = updated / 100.0;
        m_modified = true;
        clearStatus();
    }

    void adjustQuoteSize(int delta)
    {
        m_config.wallpaper.quoteFontSize =
            std::clamp(m_config.wallpaper.quoteFontSize + delta, 8, 400);
        m_modified = true;
        clearStatus();
    }

    void adjustSpeakerSize(int delta)
    {
        m_config.wallpaper.speakerFontSize =
            std::clamp(m_config.wallpaper.speakerFontSize + delta, 6, 200);
        m_modified = true;
        clearStatus();
    }

    void toggleScheduleMode()
    {
        m_config.wallpaper.intervalMinutes =
            m_config.wallpaper.intervalMinutes > 0 ? 0 : 60;
        m_modified = true;
        clearStatus();
    }

    void activateGeneralSelection()
    {
        switch (m_selection) {
        case 0:
            beginEdit(EditKind::Background,
                      QStringLiteral("Background"),
                      m_config.wallpaper.background);
            break;
        case 1:
            toggleScheduleMode();
            break;
        case 2:
            beginEdit(EditKind::ChangeTime,
                      QStringLiteral("Change time"),
                      formatChangeTime(m_config.wallpaper.changeTimeSeconds));
            break;
        case 3:
            beginEdit(EditKind::IntervalMinutes,
                      QStringLiteral("Interval minutes"),
                      QString::number(m_config.wallpaper.intervalMinutes > 0
                                          ? m_config.wallpaper.intervalMinutes
                                          : 60));
            break;
        case 4:
            beginEdit(EditKind::Monitors,
                      QStringLiteral("Monitors"),
                      m_config.wallpaper.monitors.join(QStringLiteral(", ")));
            break;
        default:
            break;
        }
    }

    void activateAppearanceSelection()
    {
        switch (m_selection) {
        case 0:
            beginEdit(EditKind::Overlay,
                      QStringLiteral("Overlay percent"),
                      QString::number(
                          static_cast<int>(std::lround(m_config.wallpaper.overlayOpacity * 100.0))));
            break;
        case 1:
            beginEdit(EditKind::QuoteFont,
                      QStringLiteral("Quote font"),
                      m_config.wallpaper.quoteFontFamily);
            break;
        case 2:
            beginEdit(EditKind::QuoteSize,
                      QStringLiteral("Quote font size"),
                      QString::number(m_config.wallpaper.quoteFontSize));
            break;
        case 3:
            beginEdit(EditKind::SpeakerFont,
                      QStringLiteral("Speaker font"),
                      m_config.wallpaper.speakerFontFamily);
            break;
        case 4:
            beginEdit(EditKind::SpeakerSize,
                      QStringLiteral("Speaker font size"),
                      QString::number(m_config.wallpaper.speakerFontSize));
            break;
        case 5:
            beginEdit(EditKind::QuoteColor,
                      QStringLiteral("Quote color"),
                      m_config.wallpaper.quoteColor.name(QColor::HexRgb));
            break;
        case 6:
            beginEdit(EditKind::SpeakerColor,
                      QStringLiteral("Speaker color"),
                      m_config.wallpaper.speakerColor.name(QColor::HexRgb));
            break;
        case 7:
            cycleAlignment(1);
            break;
        default:
            break;
        }
    }

    bool handleNormalKey(const KeyEvent &event)
    {
        const bool isChar = event.key == Key::Char;
        const char character =
            isChar ? static_cast<char>(std::tolower(event.byte)) : '\0';

        if (event.key == Key::CtrlS || (isChar && character == 's')) {
            save();
            return true;
        }
        if (isChar && character == 'q') {
            if (m_quitArmed || !m_modified) {
                return false;
            }
            m_quitArmed = true;
            setStatus(
                QStringLiteral(
                    "Unsaved changes. Press q again to discard, s to save, or Esc to cancel."),
                StatusKind::Error);
            return true;
        }
        if (event.key == Key::Escape) {
            m_quitArmed = false;
            clearStatus();
            return true;
        }

        if (m_quitArmed) {
            m_quitArmed = false;
            clearStatus();
        }

        if (event.key == Key::Tab) {
            switchTab(static_cast<Tab>((static_cast<int>(m_tab) + 1) % 5));
            return true;
        }
        if (event.key == Key::BackTab) {
            switchTab(static_cast<Tab>((static_cast<int>(m_tab) + 4) % 5));
            return true;
        }
        if (isChar && event.byte >= '1' && event.byte <= '5') {
            switchTab(static_cast<Tab>(event.byte - '1'));
            return true;
        }

        switch (m_tab) {
        case Tab::General: {
            constexpr int count = 5;
            if (event.key == Key::Up) {
                m_selection = (m_selection + count - 1) % count;
            } else if (event.key == Key::Down) {
                m_selection = (m_selection + 1) % count;
            } else if (event.key == Key::Home) {
                m_selection = 0;
            } else if (event.key == Key::End) {
                m_selection = count - 1;
            } else if (event.key == Key::Enter || event.key == Key::Space) {
                activateGeneralSelection();
            } else if ((event.key == Key::Left || event.key == Key::Right)
                       && m_selection == 1) {
                toggleScheduleMode();
            }
            return true;
        }
        case Tab::Appearance: {
            constexpr int count = 8;
            if (event.key == Key::Up) {
                m_selection = (m_selection + count - 1) % count;
            } else if (event.key == Key::Down) {
                m_selection = (m_selection + 1) % count;
            } else if (event.key == Key::Home) {
                m_selection = 0;
            } else if (event.key == Key::End) {
                m_selection = count - 1;
            } else if (event.key == Key::Enter || event.key == Key::Space) {
                activateAppearanceSelection();
            } else if (event.key == Key::Left || event.key == Key::Right) {
                const int delta = event.key == Key::Right ? 1 : -1;
                if (m_selection == 0) {
                    adjustOverlay(delta);
                } else if (m_selection == 2) {
                    adjustQuoteSize(delta);
                } else if (m_selection == 4) {
                    adjustSpeakerSize(delta);
                } else if (m_selection == 7) {
                    cycleAlignment(delta);
                }
            }
            return true;
        }
        case Tab::Speakers: {
            const QList<int> visible = filteredSpeakerIndices();
            const int pageSize = std::max(1, m_rows - 9);
            if (!visible.isEmpty()) {
                m_filteredCursor =
                    std::clamp(m_filteredCursor, 0, static_cast<int>(visible.size()) - 1);
                if (event.key == Key::Up) {
                    m_filteredCursor = std::max(0, m_filteredCursor - 1);
                } else if (event.key == Key::Down) {
                    m_filteredCursor =
                        std::min(static_cast<int>(visible.size()) - 1, m_filteredCursor + 1);
                } else if (event.key == Key::PageUp) {
                    m_filteredCursor = std::max(0, m_filteredCursor - pageSize);
                } else if (event.key == Key::PageDown) {
                    m_filteredCursor =
                        std::min(static_cast<int>(visible.size()) - 1,
                                 m_filteredCursor + pageSize);
                } else if (event.key == Key::Home) {
                    m_filteredCursor = 0;
                } else if (event.key == Key::End) {
                    m_filteredCursor = static_cast<int>(visible.size()) - 1;
                } else if (event.key == Key::Space || event.key == Key::Enter) {
                    SpeakerEntry &entry = m_speakers[visible.at(m_filteredCursor)];
                    entry.selected = !entry.selected;
                    rebuildSpeakerSelection();
                    m_modified = true;
                    clearStatus();
                }
            }
            if (isChar && character == '/') {
                beginEdit(EditKind::SpeakerFilter,
                          QStringLiteral("Speaker filter"),
                          m_filter);
            } else if (isChar && character == 'a') {
                setAllSpeakers(true);
            } else if (isChar && character == 'c') {
                setAllSpeakers(false);
            }
            return true;
        }
        case Tab::Quotes: {
            const int pageSize = std::max(1, m_rows - 9);
            if (!m_filteredQuoteIndices.isEmpty()) {
                m_quoteCursor = std::clamp(
                    m_quoteCursor, 0, static_cast<int>(m_filteredQuoteIndices.size()) - 1);
                if (event.key == Key::Up) {
                    m_quoteCursor = std::max(0, m_quoteCursor - 1);
                } else if (event.key == Key::Down) {
                    m_quoteCursor = std::min(
                        static_cast<int>(m_filteredQuoteIndices.size()) - 1, m_quoteCursor + 1);
                } else if (event.key == Key::PageUp) {
                    m_quoteCursor = std::max(0, m_quoteCursor - pageSize);
                } else if (event.key == Key::PageDown) {
                    m_quoteCursor = std::min(
                        static_cast<int>(m_filteredQuoteIndices.size()) - 1,
                        m_quoteCursor + pageSize);
                } else if (event.key == Key::Home) {
                    m_quoteCursor = 0;
                } else if (event.key == Key::End) {
                    m_quoteCursor = static_cast<int>(m_filteredQuoteIndices.size()) - 1;
                } else if (event.key == Key::Space || event.key == Key::Enter) {
                    const Quote &quote =
                        m_allQuotes.at(m_filteredQuoteIndices.at(m_quoteCursor));
                    const QString key = quoteIdKey(quote.sourceId);
                    if (!key.isEmpty()) {
                        if (m_selectedQuoteIds.contains(key)) {
                            m_selectedQuoteIds.remove(key);
                        } else {
                            m_selectedQuoteIds.insert(key);
                        }
                        rebuildQuoteSelection();
                        m_modified = true;
                        clearStatus();
                    }
                }
            }
            if (isChar && character == '/') {
                beginEdit(EditKind::QuoteFilter,
                          QStringLiteral("Quote search"),
                          m_quoteFilter);
            } else if (isChar && character == 'a') {
                setAllFilteredQuotes(true);
            } else if (isChar && character == 'c') {
                clearAllQuotes();
            }
            return true;
        }
        case Tab::Preview: {
            const int pageSize = std::max(1, m_rows - 9);
            if (event.key == Key::Up) {
                m_previewScroll = std::max(0, m_previewScroll - 1);
            } else if (event.key == Key::Down) {
                m_previewScroll += 1;
            } else if (event.key == Key::PageUp) {
                m_previewScroll = std::max(0, m_previewScroll - pageSize);
            } else if (event.key == Key::PageDown) {
                m_previewScroll += pageSize;
            } else if (event.key == Key::Home) {
                m_previewScroll = 0;
            }
            return true;
        }
        }
        return true;
    }

    bool handleEditKey(const KeyEvent &event)
    {
        if (event.key == Key::Escape) {
            m_edit = EditState{};
            setStatus(QStringLiteral("Edit canceled."));
            return true;
        }
        if (event.key == Key::CtrlU) {
            m_edit.bytes.clear();
            m_edit.error.clear();
            return true;
        }
        if (event.key == Key::Backspace) {
            chopUtf8(m_edit.bytes);
            m_edit.error.clear();
            return true;
        }
        if ((event.key == Key::Char || event.key == Key::Space)
            && m_edit.bytes.size() < 4096) {
            m_edit.bytes.append(event.key == Key::Space ? ' ' : static_cast<char>(event.byte));
            m_edit.error.clear();
            return true;
        }
        if (event.key != Key::Enter) {
            return true;
        }

        const QString text = QString::fromUtf8(m_edit.bytes);
        const QString trimmed = text.trimmed();
        QString error;
        bool configChanged = true;

        switch (m_edit.kind) {
        case EditKind::Background:
            m_config.wallpaper.background = trimmed;
            break;
        case EditKind::ChangeTime: {
            const std::optional<int> seconds = parseChangeTime(trimmed, &error);
            if (!seconds) {
                m_edit.error = error;
                return true;
            }
            m_config.wallpaper.changeTimeSeconds = *seconds;
            break;
        }
        case EditKind::IntervalMinutes: {
            bool ok = false;
            const int minutes = trimmed.toInt(&ok);
            if (!ok || minutes < 1 || minutes > kMaximumIntervalMinutes) {
                m_edit.error =
                    QStringLiteral("Enter a whole number from 1 to %1 minutes.")
                        .arg(kMaximumIntervalMinutes);
                return true;
            }
            m_config.wallpaper.intervalMinutes = minutes;
            break;
        }
        case EditKind::Overlay: {
            QString value = trimmed;
            if (value.endsWith(QLatin1Char('%'))) {
                value.chop(1);
            }
            bool ok = false;
            const int percent = value.toInt(&ok);
            if (!ok || percent < 0 || percent > 100) {
                m_edit.error = QStringLiteral("Enter a whole number from 0 to 100.");
                return true;
            }
            m_config.wallpaper.overlayOpacity = percent / 100.0;
            break;
        }
        case EditKind::QuoteFont:
            if (trimmed.isEmpty()) {
                m_edit.error = QStringLiteral("Font family cannot be empty.");
                return true;
            }
            m_config.wallpaper.quoteFontFamily = trimmed;
            break;
        case EditKind::QuoteSize: {
            bool ok = false;
            const int size = trimmed.toInt(&ok);
            if (!ok || size < 8 || size > 400) {
                m_edit.error = QStringLiteral("Enter a whole number from 8 to 400.");
                return true;
            }
            m_config.wallpaper.quoteFontSize = size;
            break;
        }
        case EditKind::SpeakerFont:
            if (trimmed.isEmpty()) {
                m_edit.error = QStringLiteral("Font family cannot be empty.");
                return true;
            }
            m_config.wallpaper.speakerFontFamily = trimmed;
            break;
        case EditKind::SpeakerSize: {
            bool ok = false;
            const int size = trimmed.toInt(&ok);
            if (!ok || size < 6 || size > 200) {
                m_edit.error = QStringLiteral("Enter a whole number from 6 to 200.");
                return true;
            }
            m_config.wallpaper.speakerFontSize = size;
            break;
        }
        case EditKind::QuoteColor:
        case EditKind::SpeakerColor: {
            const QColor color(trimmed);
            if (!color.isValid()) {
                m_edit.error =
                    QStringLiteral("Enter a color such as #f3eee2 or a Qt color name.");
                return true;
            }
            if (m_edit.kind == EditKind::QuoteColor) {
                m_config.wallpaper.quoteColor = color;
            } else {
                m_config.wallpaper.speakerColor = color;
            }
            break;
        }
        case EditKind::Monitors: {
            QStringList monitors;
            const QStringList parts = trimmed.split(QLatin1Char(','), Qt::KeepEmptyParts);
            for (const QString &part : parts) {
                const QString monitor = part.trimmed();
                if (!monitor.isEmpty()) {
                    monitors.append(monitor);
                }
            }
            m_config.wallpaper.monitors = monitors;
            break;
        }
        case EditKind::SpeakerFilter:
            m_filter = trimmed;
            m_filteredCursor = 0;
            m_filteredScroll = 0;
            configChanged = false;
            break;
        case EditKind::QuoteFilter:
            m_quoteFilter = trimmed;
            rebuildFilteredQuotes();
            configChanged = false;
            break;
        case EditKind::None:
            configChanged = false;
            break;
        }

        const QString label = m_edit.label;
        m_edit = EditState{};
        if (configChanged) {
            m_modified = true;
            setStatus(QStringLiteral("%1 updated.").arg(label), StatusKind::Success);
        } else {
            clearStatus();
        }
        return true;
    }

    void renderHeaderAndTabs(QByteArray &screen) const
    {
        const QString modifiedTag = m_modified ? QStringLiteral("  [modified]") : QString();
        const QString header =
            QStringLiteral(" Disco Parrot Wallpaper — TUI Configurator%1  |  %2")
                .arg(modifiedTag, m_configPath);
        screen += QByteArrayLiteral("\x1b[1;1H\x1b[1;97;44m");
        screen += fitLine(header, m_cols).toUtf8();
        screen += QByteArrayLiteral("\x1b[0m\x1b[K");

        static const QStringList tabNames = {
            QStringLiteral("1 General"),
            QStringLiteral("2 Appearance"),
            QStringLiteral("3 Speakers"),
            QStringLiteral("4 Quotes"),
            QStringLiteral("5 Preview"),
        };
        screen += QByteArrayLiteral("\x1b[2;1H");
        int used = 0;
        for (int i = 0; i < tabNames.size(); ++i) {
            const QString label = QStringLiteral(" %1 ").arg(tabNames.at(i));
            if (i == static_cast<int>(m_tab)) {
                screen += QByteArrayLiteral("\x1b[1;30;47m");
                screen += label.toUtf8();
                screen += QByteArrayLiteral("\x1b[0m");
            } else {
                screen += label.toUtf8();
            }
            used += label.size();
        }
        if (used < m_cols) {
            screen += QByteArray(m_cols - used, ' ');
        }
        screen += QByteArrayLiteral("\x1b[K");

        screen += QByteArrayLiteral("\x1b[3;1H\x1b[2;37m");
        screen += QString(m_cols, QChar(0x2500)).toUtf8();
        screen += QByteArrayLiteral("\x1b[0m\x1b[K");
    }

    void renderContent(QByteArray &screen)
    {
        const int contentTop = 4;
        const int contentHeight = std::max(1, m_rows - 6);

        if (m_tab == Tab::General) {
            QStringList lines;
            lines.append(QStringLiteral(" Background:  %1")
                             .arg(m_config.wallpaper.background.isEmpty()
                                      ? QStringLiteral("(built-in backdrop)")
                                      : m_config.wallpaper.background));
            lines.append(
                QStringLiteral(" Schedule:    %1")
                    .arg(scheduleSummary(m_config.wallpaper.changeTimeSeconds,
                                         m_config.wallpaper.intervalMinutes)));
            lines.append(
                QStringLiteral(" Daily time:  %1%2")
                    .arg(formatChangeTime(m_config.wallpaper.changeTimeSeconds))
                    .arg(m_config.wallpaper.intervalMinutes > 0
                             ? QStringLiteral(" (inactive)")
                             : QStringLiteral(" (local)")));
            lines.append(
                QStringLiteral(" Interval:    %1")
                    .arg(m_config.wallpaper.intervalMinutes > 0
                             ? QStringLiteral("every %1 (%2 min)")
                                   .arg(formatIntervalMinutes(
                                            m_config.wallpaper.intervalMinutes))
                                   .arg(m_config.wallpaper.intervalMinutes)
                             : QStringLiteral("(inactive — daily schedule)")));
            lines.append(QStringLiteral(" Monitors:    %1")
                             .arg(m_config.wallpaper.monitors.isEmpty()
                                      ? QStringLiteral("All connected monitors")
                                      : m_config.wallpaper.monitors.join(
                                            QStringLiteral(", "))));
            lines.append(QString());
            const QStringList help = wrapLine(
                QStringLiteral(
                    "Background accepts an image file, a directory, or an empty value for the "
                    "built-in backdrop. ~ and paths relative to config.json are supported."),
                m_cols - 3);
            for (const QString &part : help) {
                lines.append(QStringLiteral(" %1").arg(part));
            }
            lines.append(QString());
            const QStringList scheduleHelp = wrapLine(
                QStringLiteral(
                    "Toggle Schedule between daily and fixed interval. Interval accepts any "
                    "whole number of minutes from 1 to %1.")
                    .arg(kMaximumIntervalMinutes),
                m_cols - 3);
            for (const QString &part : scheduleHelp) {
                lines.append(QStringLiteral(" %1").arg(part));
            }
            lines.append(QString());
            const QStringList monitorHelp = wrapLine(
                QStringLiteral(
                    "Monitors are comma-separated output names (for example eDP-1, DP-2). "
                    "Empty means every connected monitor."),
                m_cols - 3);
            for (const QString &part : monitorHelp) {
                lines.append(QStringLiteral(" %1").arg(part));
            }
            for (int i = 0; i < std::min<int>(lines.size(), contentHeight); ++i) {
                screen += QStringLiteral("\x1b[%1;1H").arg(contentTop + i).toUtf8();
                if (i == m_selection) {
                    screen += QByteArrayLiteral("\x1b[7m");
                }
                screen += fitLine(lines.at(i), m_cols).toUtf8();
                screen += QByteArrayLiteral("\x1b[0m\x1b[K");
            }
            return;
        }

        if (m_tab == Tab::Appearance) {
            const int overlayPercent =
                static_cast<int>(std::lround(m_config.wallpaper.overlayOpacity * 100.0));
            const int barWidth = 20;
            const int filled =
                std::clamp(static_cast<int>(std::lround(overlayPercent * barWidth / 100.0)),
                           0,
                           barWidth);
            const QString bar =
                QString(filled, QLatin1Char('#')) + QString(barWidth - filled, QLatin1Char('.'));
            const QStringList lines = {
                QStringLiteral(" Background overlay: [%1] %2%").arg(bar).arg(overlayPercent),
                QStringLiteral(" Quote font:        %1").arg(m_config.wallpaper.quoteFontFamily),
                QStringLiteral(" Quote font size:   %1 px").arg(m_config.wallpaper.quoteFontSize),
                QStringLiteral(" Speaker font:      %1")
                    .arg(m_config.wallpaper.speakerFontFamily),
                QStringLiteral(" Speaker font size: %1 px")
                    .arg(m_config.wallpaper.speakerFontSize),
                QStringLiteral(" Quote color:       %1")
                    .arg(m_config.wallpaper.quoteColor.name(QColor::HexRgb).toUpper()),
                QStringLiteral(" Speaker color:     %1")
                    .arg(m_config.wallpaper.speakerColor.name(QColor::HexRgb).toUpper()),
                QStringLiteral(" Text alignment:    %1")
                    .arg(alignmentName(m_config.wallpaper.alignment)),
                QString(),
                QStringLiteral(" Font sizes are maximums at 1920×1080 and shrink automatically to "
                               "fit each monitor."),
            };
            for (int i = 0; i < std::min<int>(lines.size(), contentHeight); ++i) {
                screen += QStringLiteral("\x1b[%1;1H").arg(contentTop + i).toUtf8();
                if (i == m_selection) {
                    screen += QByteArrayLiteral("\x1b[7m");
                }
                screen += fitLine(lines.at(i), m_cols).toUtf8();
                screen += QByteArrayLiteral("\x1b[0m\x1b[K");
            }
            return;
        }

        if (m_tab == Tab::Speakers) {
            const QList<int> visible = filteredSpeakerIndices();
            const int listHeight = std::max(1, contentHeight - 2);
            if (!visible.isEmpty()) {
                m_filteredCursor =
                    std::clamp(m_filteredCursor, 0, static_cast<int>(visible.size()) - 1);
                if (m_filteredCursor < m_filteredScroll) {
                    m_filteredScroll = m_filteredCursor;
                } else if (m_filteredCursor >= m_filteredScroll + listHeight) {
                    m_filteredScroll = m_filteredCursor - listHeight + 1;
                }
            } else {
                m_filteredScroll = 0;
            }
            m_filteredScroll =
                std::clamp(m_filteredScroll, 0, std::max(0, static_cast<int>(visible.size()) - 1));

            QStringList lines;
            lines.append(QStringLiteral(" Filter: %1    Showing %2 of %3 speakers")
                             .arg(m_filter.isEmpty() ? QStringLiteral("(none)") : m_filter)
                             .arg(visible.size())
                             .arg(m_speakers.size()));
            lines.append(QStringLiteral(" Leave all unchecked to allow every speaker."));
            if (visible.isEmpty()) {
                lines.append(QString());
                lines.append(
                    QStringLiteral(" No speakers match the current filter. Press / to change it."));
            } else {
                const int end =
                    std::min(static_cast<int>(visible.size()), m_filteredScroll + listHeight);
                for (int i = m_filteredScroll; i < end; ++i) {
                    const SpeakerEntry &entry = m_speakers.at(visible.at(i));
                    const QString suffix =
                        entry.available
                            ? QStringLiteral("(%1)").arg(entry.count)
                            : QStringLiteral("(not available)");
                    lines.append(QStringLiteral(" %1 %2 %3")
                                     .arg(toggleLabel(entry.selected), entry.name, suffix));
                }
            }

            for (int i = 0; i < std::min<int>(lines.size(), contentHeight); ++i) {
                const bool selected =
                    i >= 2 && !visible.isEmpty() && i - 2 + m_filteredScroll == m_filteredCursor;
                screen += QStringLiteral("\x1b[%1;1H").arg(contentTop + i).toUtf8();
                if (selected) {
                    screen += QByteArrayLiteral("\x1b[7m");
                }
                screen += fitLine(lines.at(i), m_cols).toUtf8();
                screen += QByteArrayLiteral("\x1b[0m\x1b[K");
            }
            return;
        }

        if (m_tab == Tab::Quotes) {
            const int listHeight = std::max(1, contentHeight - 2);
            const QList<int> &visible = m_filteredQuoteIndices;
            if (!visible.isEmpty()) {
                m_quoteCursor =
                    std::clamp(m_quoteCursor, 0, static_cast<int>(visible.size()) - 1);
                if (m_quoteCursor < m_quoteScroll) {
                    m_quoteScroll = m_quoteCursor;
                } else if (m_quoteCursor >= m_quoteScroll + listHeight) {
                    m_quoteScroll = m_quoteCursor - listHeight + 1;
                }
            } else {
                m_quoteScroll = 0;
            }
            m_quoteScroll =
                std::clamp(m_quoteScroll, 0, std::max(0, static_cast<int>(visible.size()) - 1));

            QStringList lines;
            lines.append(
                QStringLiteral(" Search: %1    Showing %2 of %3 dialogues    Selected: %4")
                    .arg(m_quoteFilter.isEmpty() ? QStringLiteral("(none)") : m_quoteFilter)
                    .arg(visible.size())
                    .arg(m_allQuotes.size())
                    .arg(m_selectedQuoteIds.size()));
            lines.append(
                m_unknownQuoteIds.isEmpty()
                    ? QStringLiteral(" Leave all unchecked to use every dialogue; checked "
                                     "entries restrict the pool.")
                    : QStringLiteral(" Leave all unchecked to use every dialogue. %1 configured "
                                     "ID(s) were not found; press c to clear everything.")
                          .arg(m_unknownQuoteIds.size()));
            if (visible.isEmpty()) {
                lines.append(QString());
                lines.append(
                    QStringLiteral(" No dialogues match this search. Press / to change it."));
            } else {
                const int end = std::min(static_cast<int>(visible.size()),
                                         m_quoteScroll + listHeight);
                for (int i = m_quoteScroll; i < end; ++i) {
                    const Quote &quote = m_allQuotes.at(visible.at(i));
                    const bool checked =
                        m_selectedQuoteIds.contains(quoteIdKey(quote.sourceId));
                    lines.append(QStringLiteral(" %1 #%2 %3: %4")
                                     .arg(toggleLabel(checked),
                                          quote.sourceId,
                                          quote.speaker,
                                          quote.text.simplified()));
                }
            }

            for (int i = 0; i < std::min<int>(lines.size(), contentHeight); ++i) {
                const bool selected =
                    i >= 2 && !visible.isEmpty() && i - 2 + m_quoteScroll == m_quoteCursor;
                screen += QStringLiteral("\x1b[%1;1H").arg(contentTop + i).toUtf8();
                if (selected) {
                    screen += QByteArrayLiteral("\x1b[7m");
                }
                screen += fitLine(lines.at(i), m_cols).toUtf8();
                screen += QByteArrayLiteral("\x1b[0m\x1b[K");
            }
            return;
        }

        const QStringList previewLines = buildPreviewLines(m_cols - 4);
        m_previewScroll = std::clamp(
            m_previewScroll, 0, std::max(0, static_cast<int>(previewLines.size()) - 1));
        for (int i = 0; i < contentHeight; ++i) {
            const int source = m_previewScroll + i;
            screen += QStringLiteral("\x1b[%1;1H").arg(contentTop + i).toUtf8();
            if (source < previewLines.size()) {
                screen += fitLine(QStringLiteral(" %1").arg(previewLines.at(source)), m_cols).toUtf8();
            }
            screen += QByteArrayLiteral("\x1b[K");
        }
    }

    QStringList buildPreviewLines(int width) const
    {
        QStringList lines;
        const QDate today = QDate::currentDate();
        const PeriodInfo period = periodFor(QDateTime::currentDateTime(),
                                            m_config.wallpaper.changeTimeSeconds,
                                            m_config.wallpaper.intervalMinutes);

        const QList<Quote> eligible =
            filterQuotes(m_allQuotes, m_config.speakers, m_config.quoteIds);
        if (eligible.isEmpty()) {
            const QStringList warning = wrapLine(
                QStringLiteral(
                    "No dialogues match the selected speakers and quote selection. The "
                    "wallpaper will not save or start until at least one matching dialogue "
                    "is eligible."),
                width);
            lines.append(QStringLiteral("WARNING"));
            for (const QString &part : warning) {
                lines.append(part);
            }
            lines.append(QString());
        } else {
            const Quote quote = pickQuote(eligible, period.key, period.ordinal);
            lines.append(
                QStringLiteral("Period start: %1 (today: %2)")
                    .arg(period.start.toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                         today.toString(Qt::ISODate)));
            lines.append(QString());
            for (const QString &part : wrapLine(quote.text, width)) {
                lines.append(QStringLiteral("\"%1\"").arg(part));
            }
            lines.append(QStringLiteral("— %1").arg(quote.speaker));
            lines.append(QString());
        }

        const BackgroundResolution background = resolveBackground(
            m_config.wallpaper.background,
            m_configDir,
            period.key,
            period.backgroundOrdinal);
        lines.append(QStringLiteral("Background: %1")
                         .arg(background.path.isEmpty()
                                  ? QStringLiteral("Built-in backdrop")
                                  : QDir::toNativeSeparators(background.path)));
        if (!background.warning.isEmpty()) {
            for (const QString &part : wrapLine(background.warning, width)) {
                lines.append(QStringLiteral("Warning: %1").arg(part));
            }
        }
        lines.append(QStringLiteral("Speakers: %1")
                         .arg(m_config.speakers.isEmpty()
                                  ? QStringLiteral("All speakers")
                                  : m_config.speakers.join(QStringLiteral(", "))));
        lines.append(QStringLiteral("Quote selection: %1")
                         .arg(m_config.quoteIds.isEmpty()
                                  ? QStringLiteral("All dialogues")
                                  : QStringLiteral("%1 selected dialogue(s)")
                                        .arg(m_config.quoteIds.size())));
        lines.append(QStringLiteral("Eligible dialogues: %1").arg(eligible.size()));
        lines.append(
            QStringLiteral("Schedule: %1")
                .arg(scheduleSummary(m_config.wallpaper.changeTimeSeconds,
                                     m_config.wallpaper.intervalMinutes)));
        lines.append(QStringLiteral("Monitors: %1")
                         .arg(m_config.wallpaper.monitors.isEmpty()
                                  ? QStringLiteral("All connected monitors")
                                  : m_config.wallpaper.monitors.join(QStringLiteral(", "))));
        lines.append(
            QStringLiteral("Overlay: %1%")
                .arg(static_cast<int>(std::lround(m_config.wallpaper.overlayOpacity * 100.0))));
        lines.append(QStringLiteral("Quote font: %1, %2 px")
                         .arg(m_config.wallpaper.quoteFontFamily)
                         .arg(m_config.wallpaper.quoteFontSize));
        lines.append(QStringLiteral("Speaker font: %1, %2 px")
                         .arg(m_config.wallpaper.speakerFontFamily)
                         .arg(m_config.wallpaper.speakerFontSize));
        lines.append(QStringLiteral("Colors: quote %1 / speaker %2")
                         .arg(m_config.wallpaper.quoteColor.name(QColor::HexRgb),
                              m_config.wallpaper.speakerColor.name(QColor::HexRgb)));
        lines.append(
            QStringLiteral("Alignment: %1").arg(alignmentName(m_config.wallpaper.alignment)));
        lines.append(QString());
        for (const QString &part : wrapLine(
                 QStringLiteral(
                     "Saving writes config.json atomically. A running wallpaper daemon reloads "
                     "the file automatically."),
                 width)) {
            lines.append(part);
        }
        return lines;
    }

    QString footerHints() const
    {
        if (m_edit.active) {
            return QStringLiteral(
                " Type value  Enter accept  Esc cancel  Backspace delete  Ctrl-U clear");
        }
        switch (m_tab) {
        case Tab::General:
        case Tab::Appearance:
            if (m_tab == Tab::Appearance) {
                return QStringLiteral(
                    " ↑↓ select  Enter edit  ←→ adjust  Tab tabs  1-5 jump  s save  q quit");
            }
            return QStringLiteral(
                " ↑↓ select  Enter edit  Tab tabs  1-5 jump  s save  q quit");
        case Tab::Speakers:
            return QStringLiteral(
                " ↑↓ move  Space toggle  / filter  a all  c clear  PgUp/PgDn  s save  q quit");
        case Tab::Quotes:
            return QStringLiteral(
                " ↑↓ move  Space toggle  / search  a all  c clear  s save  q quit");
        case Tab::Preview:
            return QStringLiteral(
                " ↑↓ scroll  PgUp/PgDn  Tab tabs  1-5 jump  s save  q quit");
        }
        return {};
    }

    void renderEditPrompt(QByteArray &screen) const
    {
        const QString label = QStringLiteral(" %1: ").arg(m_edit.label);
        const QString value = QStringLiteral("%1█").arg(QString::fromUtf8(m_edit.bytes));
        const int available =
            std::max(1, m_cols - static_cast<int>(label.size()));
        const QString visibleValue =
            value.size() > available ? value.right(available) : value;
        screen += QStringLiteral("\x1b[%1;1H\x1b[1m").arg(m_rows - 1).toUtf8();
        screen += fitLine(label + visibleValue, m_cols).toUtf8();
        screen += QByteArrayLiteral("\x1b[0m\x1b[K");
    }

    void renderStatusAndFooter(QByteArray &screen) const
    {
        if (m_edit.active) {
            renderEditPrompt(screen);
            screen += QStringLiteral("\x1b[%1;1H").arg(m_rows).toUtf8();
            if (!m_edit.error.isEmpty()) {
                screen += QByteArrayLiteral("\x1b[1;31m");
                screen += fitLine(QStringLiteral(" Error: %1").arg(m_edit.error), m_cols).toUtf8();
                screen += QByteArrayLiteral("\x1b[0m\x1b[K");
            } else {
                screen += QByteArrayLiteral("\x1b[2;37m");
                screen += fitLine(footerHints(), m_cols).toUtf8();
                screen += QByteArrayLiteral("\x1b[0m\x1b[K");
            }
            return;
        }

        QString status = m_status;
        if (status.isEmpty()) {
            status = m_modified ? QStringLiteral("Modified — not saved")
                                : QStringLiteral("Ready");
        } else {
            status = QStringLiteral("%1%2")
                         .arg(m_modified && m_statusKind != StatusKind::Error
                                  ? QStringLiteral("[modified] ")
                                  : QString(),
                              status);
        }

        screen += QStringLiteral("\x1b[%1;1H").arg(m_rows - 1).toUtf8();
        if (m_statusKind == StatusKind::Error) {
            screen += QByteArrayLiteral("\x1b[1;31m");
        } else if (m_statusKind == StatusKind::Success) {
            screen += QByteArrayLiteral("\x1b[32m");
        }
        screen += fitLine(QStringLiteral(" %1").arg(status), m_cols).toUtf8();
        screen += QByteArrayLiteral("\x1b[0m\x1b[K");

        screen += QStringLiteral("\x1b[%1;1H\x1b[2;37m").arg(m_rows).toUtf8();
        screen += fitLine(footerHints(), m_cols).toUtf8();
        screen += QByteArrayLiteral("\x1b[0m\x1b[K");
    }

    void render()
    {
        QByteArray screen;
        screen.reserve(m_cols * m_rows * 3);
        screen += QByteArrayLiteral("\x1b[H");

        if (terminalTooSmall()) {
            screen += QByteArrayLiteral("\x1b[2J\x1b[H");
            for (int i = 0; i < std::min(m_rows, 5); ++i) {
                screen += QStringLiteral("\x1b[%1;1H").arg(i + 1).toUtf8();
                const QString message =
                    i == 1 ? QStringLiteral("Terminal is too small.") : QString();
                const QString detail =
                    i == 2 ? QStringLiteral("Resize to at least 72x20, or press q to quit.")
                           : message;
                screen += fitLine(detail, m_cols).toUtf8() + QByteArrayLiteral("\x1b[K");
            }
            screen += QByteArrayLiteral("\x1b[?25l");
            writeAllRaw(screen);
            return;
        }

        renderHeaderAndTabs(screen);
        renderContent(screen);
        renderStatusAndFooter(screen);
        screen += QByteArrayLiteral("\x1b[?25l");
        writeAllRaw(screen);
    }

    AppConfig m_config;
    QList<Quote> m_allQuotes;
    QString m_configPath;
    QDir m_configDir;
    QList<SpeakerEntry> m_speakers;

    Tab m_tab = Tab::General;
    int m_selection = 0;
    int m_previewScroll = 0;
    int m_filteredCursor = 0;
    int m_filteredScroll = 0;
    QString m_filter;
    QSet<QString> m_selectedQuoteIds;
    QStringList m_unknownQuoteIds;
    QList<int> m_filteredQuoteIndices;
    int m_quoteCursor = 0;
    int m_quoteScroll = 0;
    QString m_quoteFilter;
    EditState m_edit;
    bool m_modified = false;
    bool m_quitArmed = false;
    QString m_status;
    StatusKind m_statusKind = StatusKind::Normal;
    int m_cols = 80;
    int m_rows = 24;
};

} // namespace

int runTuiConfigurator(const AppConfig &initialConfig,
                       const QList<Quote> &allQuotes,
                       const QString &configPath,
                       QString *error)
{
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        *error = QStringLiteral("tui requires an interactive terminal");
        return 2;
    }

    gTerminate = 0;
    gResize = 0;
    SignalScope signalScope;
    TerminalSession terminal;
    if (!terminal.enter(error)) {
        return 1;
    }

    TuiApp app(initialConfig, allQuotes, configPath);
    return app.run();
}

} // namespace disco
