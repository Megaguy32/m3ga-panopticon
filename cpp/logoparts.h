#pragma once

// The icon taken apart, for the About window's animation of it assembling. A picture is the icon's whole canvas
// with only some of its parts (the elements directly under <svg>, <defs> aside) drawn, so that the pictures
// laid over each other make the icon. The id is "<parts the icon must have>/<part>,<part>,..."; an icon with
// another number of parts gives no picture, and the window shows the icon as it is.

#include <QFile>
#include <QPainter>
#include <QQuickImageProvider>
#include <QSet>
#include <QSvgRenderer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

class LogoPartsProvider : public QQuickImageProvider {
public:
    LogoPartsProvider() : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override {
        const QStringList halves = id.split(QLatin1Char('/'));
        if (halves.size() != 2) {
            return {};
        }
        QSet<int> wanted;
        for (const QString &n : halves.at(1).split(QLatin1Char(','))) {
            wanted.insert(n.toInt());
        }
        QFile file(QStringLiteral(":/icons/io.github.megaguy32.panopticon.svg"));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        QXmlStreamReader in(&file);
        QByteArray svg;
        QXmlStreamWriter out(&svg);
        int depth = 0;
        int parts = 0;
        while (!in.atEnd()) {
            in.readNext();
            if (in.isStartElement()) {
                if (depth == 1 && in.name() != QLatin1String("defs") && !wanted.contains(parts++)) {
                    in.skipCurrentElement();
                    continue;
                }
                ++depth;
            } else if (in.isEndElement()) {
                --depth;
            }
            out.writeCurrentToken(in);
        }
        if (in.hasError() || parts != halves.at(0).toInt()) {
            return {};
        }
        QSvgRenderer renderer(svg);
        QImage image(requestedSize.isValid() && !requestedSize.isEmpty() ? requestedSize : QSize(480, 480),
                     QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        renderer.render(&painter);
        painter.end();
        if (size) {
            *size = image.size();
        }
        return image;
    }
};
