#include "renderer.h"

#include <QDir>
#include <QFont>
#include <QImageReader>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>

namespace disco {
namespace {

Qt::Alignment qtAlignment(TextAlignment alignment)
{
    switch (alignment) {
    case TextAlignment::Left:
        return Qt::AlignLeft;
    case TextAlignment::Right:
        return Qt::AlignRight;
    case TextAlignment::Center:
        break;
    }
    return Qt::AlignHCenter;
}

QFont makeFont(const QString &family, int pixelSize)
{
    QFont font(family);
    font.setPixelSize(pixelSize);
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

void configureLayout(QTextLayout &layout, qreal width, Qt::Alignment alignment)
{
    QTextOption option;
    option.setAlignment(alignment);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    qreal y = 0.0;
    while (true) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) {
            break;
        }
        line.setLineWidth(width);
        line.setPosition(QPointF(0.0, y));
        y += line.height();
    }
    layout.endLayout();
}

qreal layoutHeight(const QTextLayout &layout)
{
    qreal height = 0.0;
    for (int i = 0; i < layout.lineCount(); ++i) {
        const QTextLine line = layout.lineAt(i);
        height = std::max(height, line.y() + line.height());
    }
    return height;
}

qreal paragraphHeight(const QString &paragraph,
                      const QFont &font,
                      qreal width,
                      Qt::Alignment alignment)
{
    QTextLayout layout(paragraph, font);
    configureLayout(layout, width, alignment);
    return layoutHeight(layout);
}

qreal textHeight(const QString &text,
                 const QFont &font,
                 qreal width,
                 Qt::Alignment alignment)
{
    const QStringList paragraphs = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    qreal height = 0.0;
    for (const QString &paragraph : paragraphs) {
        height += paragraphHeight(paragraph, font, width, alignment);
    }
    return height;
}

qreal drawParagraphs(QPainter &painter,
                     const QString &text,
                     const QFont &font,
                     const QColor &color,
                     const QPointF &topLeft,
                     qreal width,
                     Qt::Alignment alignment,
                     qreal shadowOffset)
{
    const QStringList paragraphs = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    qreal y = 0.0;

    if (shadowOffset > 0.0) {
        painter.setPen(QColor(0, 0, 0, 145));
        for (const QString &paragraph : paragraphs) {
            QTextLayout layout(paragraph, font);
            configureLayout(layout, width, alignment);
            layout.draw(&painter, topLeft + QPointF(shadowOffset, y + shadowOffset));
            y += layoutHeight(layout);
        }
        y = 0.0;
    }

    painter.setPen(color);
    for (const QString &paragraph : paragraphs) {
        QTextLayout layout(paragraph, font);
        configureLayout(layout, width, alignment);
        layout.draw(&painter, topLeft + QPointF(0.0, y));
        y += layoutHeight(layout);
    }
    return y;
}

void drawFallbackBackdrop(QPainter &painter, const QRectF &rect)
{
    const qreal width = rect.width();
    const qreal height = rect.height();

    QLinearGradient base(rect.topLeft(), rect.bottomRight());
    base.setColorAt(0.0, QColor(10, 20, 28));
    base.setColorAt(0.42, QColor(20, 33, 42));
    base.setColorAt(0.72, QColor(42, 29, 28));
    base.setColorAt(1.0, QColor(11, 15, 20));
    painter.fillRect(rect, base);

    const qreal radius = std::max(width, height) * 0.72;
    QRadialGradient warm(rect.left() + width * 0.18, rect.top() + height * 0.94, radius);
    warm.setColorAt(0.0, QColor(143, 72, 38, 125));
    warm.setColorAt(0.46, QColor(111, 55, 34, 48));
    warm.setColorAt(1.0, QColor(0, 0, 0, 0));
    painter.fillRect(rect, warm);

    QRadialGradient cool(rect.left() + width * 0.84, rect.top() + height * 0.12, radius);
    cool.setColorAt(0.0, QColor(42, 78, 111, 135));
    cool.setColorAt(0.45, QColor(31, 60, 87, 48));
    cool.setColorAt(1.0, QColor(0, 0, 0, 0));
    painter.fillRect(rect, cool);

    painter.save();
    painter.setPen(QPen(QColor(235, 222, 194, 9), std::max<qreal>(1.0, width / 1920.0)));
    for (int i = 0; i < 22; ++i) {
        const qreal x = rect.left() + width * ((i * 0.173 + 0.07) - std::floor(i * 0.173 + 0.07));
        const qreal length = height * (0.12 + (i % 5) * 0.035);
        const qreal y = rect.top() + height * (0.04 + ((i * 37) % 71) / 100.0);
        painter.drawLine(QPointF(x, y), QPointF(x - height * 0.035, y + length));
    }
    painter.restore();
}

void drawCoverImage(QPainter &painter,
                    const QRectF &rect,
                    const QImage &background)
{
    if (background.isNull() || rect.width() <= 0.0 || rect.height() <= 0.0) {
        drawFallbackBackdrop(painter, rect);
        return;
    }

    const qreal targetAspect = rect.width() / rect.height();
    const qreal imageAspect =
        static_cast<qreal>(background.width()) / background.height();
    QRectF source(0.0, 0.0, background.width(), background.height());
    if (imageAspect > targetAspect) {
        const qreal cropWidth = background.height() * targetAspect;
        source.setX((background.width() - cropWidth) / 2.0);
        source.setWidth(cropWidth);
    } else {
        const qreal cropHeight = background.width() / targetAspect;
        source.setY((background.height() - cropHeight) / 2.0);
        source.setHeight(cropHeight);
    }
    painter.drawImage(rect, background, source);
}

} // namespace

bool loadBackgroundImage(const QString &path, QImage *image, QString *error)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    if (!reader.canRead()) {
        *error = QStringLiteral("%1: cannot read background image: %2")
                     .arg(QDir::toNativeSeparators(path), reader.errorString());
        return false;
    }
    const QImage loaded = reader.read();
    if (loaded.isNull()) {
        *error = QStringLiteral("%1: failed to decode background image: %2")
                     .arg(QDir::toNativeSeparators(path), reader.errorString());
        return false;
    }
    *image = loaded;
    return true;
}

void paintWallpaper(QPainter &painter,
                    const QRectF &target,
                    const WallpaperSettings &settings,
                    const Quote &quote,
                    const QImage &background)
{
    if (target.isEmpty() || quote.text.isEmpty()) {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setClipRect(target);
    painter.translate(target.topLeft());

    const QRectF canvas(QPointF(0.0, 0.0), target.size());
    const qreal width = canvas.width();
    const qreal height = canvas.height();

    drawCoverImage(painter, canvas, background);
    const int overlayAlpha =
        static_cast<int>(std::lround(std::clamp(settings.overlayOpacity, 0.0, 1.0) * 255.0));
    painter.fillRect(canvas, QColor(0, 0, 0, overlayAlpha));

    const qreal scale =
        std::max<qreal>(0.25, std::min(width / 1920.0, height / 1080.0));
    const Qt::Alignment alignment = qtAlignment(settings.alignment);
    const qreal horizontalPadding = width * 0.11;
    const qreal textWidth =
        settings.alignment == TextAlignment::Center ? width * 0.68 : width - 2.0 * horizontalPadding;
    const qreal textX = settings.alignment == TextAlignment::Center
                            ? (width - textWidth) / 2.0
                            : horizontalPadding;
    const qreal availableHeight = height * 0.74;

    const QString speakerText = QStringLiteral("— ") + quote.speaker.toUpper();
    const int maximumSpeakerSize =
        std::max(7, static_cast<int>(std::lround(settings.speakerFontSize * scale)));
    const int minimumSpeakerSize = std::max(7, static_cast<int>(std::lround(8.0 * scale)));
    const int speakerStep = std::max(1, static_cast<int>(std::lround(maximumSpeakerSize * 0.08)));
    QFont speakerFont;
    qreal speakerHeight = 0.0;
    for (int pixelSize = maximumSpeakerSize;;) {
        speakerFont = makeFont(settings.speakerFontFamily, pixelSize);
        speakerFont.setWeight(QFont::DemiBold);
        speakerFont.setLetterSpacing(QFont::AbsoluteSpacing, pixelSize * 0.11);
        speakerHeight = textHeight(speakerText, speakerFont, textWidth, alignment);
        if (speakerHeight <= availableHeight * 0.25 || pixelSize == minimumSpeakerSize) {
            break;
        }
        pixelSize = std::max(minimumSpeakerSize, pixelSize - speakerStep);
    }

    const int maximumQuoteSize =
        std::max(8, static_cast<int>(std::lround(settings.quoteFontSize * scale)));
    const int minimumQuoteSize = std::max(8, static_cast<int>(std::lround(8.0 * scale)));
    const int sizeStep = std::max(1, static_cast<int>(std::lround(maximumQuoteSize * 0.04)));

    int chosenQuoteSize = minimumQuoteSize;
    qreal quoteHeight = 0.0;
    qreal gap = 0.0;
    for (int pixelSize = maximumQuoteSize;;) {
        const QFont candidateFont = makeFont(settings.quoteFontFamily, pixelSize);
        const qreal candidateHeight =
            textHeight(quote.text, candidateFont, textWidth, alignment);
        const qreal candidateGap = std::max<qreal>(10.0 * scale, pixelSize * 0.50);
        chosenQuoteSize = pixelSize;
        quoteHeight = candidateHeight;
        gap = candidateGap;
        if (candidateHeight + candidateGap + speakerHeight <= availableHeight
            || pixelSize == minimumQuoteSize) {
            break;
        }
        pixelSize = std::max(minimumQuoteSize, pixelSize - sizeStep);
    }

    const QFont quoteFont = makeFont(settings.quoteFontFamily, chosenQuoteSize);
    const qreal totalHeight = quoteHeight + gap + speakerHeight;
    const qreal contentTop = height * 0.10;
    const qreal contentBottom = height * 0.90;
    qreal groupY = (height - totalHeight) / 2.0 - height * 0.015;
    if (totalHeight <= contentBottom - contentTop) {
        groupY = std::clamp(groupY, contentTop, contentBottom - totalHeight);
    } else {
        groupY = contentTop;
    }

    const qreal shadowOffset =
        std::max<qreal>(1.0, chosenQuoteSize * 0.035);
    drawParagraphs(painter,
                   quote.text,
                   quoteFont,
                   settings.quoteColor,
                   QPointF(textX, groupY),
                   textWidth,
                   alignment,
                   shadowOffset);
    drawParagraphs(painter,
                   speakerText,
                   speakerFont,
                   settings.speakerColor,
                   QPointF(textX, groupY + quoteHeight + gap),
                   textWidth,
                   alignment,
                   std::max<qreal>(1.0, shadowOffset * 0.7));

    painter.restore();
}

QImage renderWallpaper(const QSize &size,
                       const WallpaperSettings &settings,
                       const Quote &quote,
                       const QImage &background)
{
    if (size.width() <= 0 || size.height() <= 0) {
        return {};
    }
    QImage image(size, QImage::Format_RGB32);
    image.fill(QColor(10, 18, 24));
    QPainter painter(&image);
    paintWallpaper(painter,
                   QRectF(QPointF(0.0, 0.0), QSizeF(size)),
                   settings,
                   quote,
                   background);
    painter.end();
    return image;
}

} // namespace disco
