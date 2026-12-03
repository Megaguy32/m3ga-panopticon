#pragma once

// What the photo grid needs from the thumbnail machinery: ask for a thumbnail (decoded on
// background threads and kept for the session), and, on the render thread, get a GPU
// texture from one that is ready. The cache and the decoders live in bridge.cpp.

#include <QObject>
#include <QSize>
#include <QString>

class QQuickWindow;
class QSGTexture;

class ThumbService : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // GUI thread. True if the thumbnail is ready now; otherwise it is decoded in the
    // background and ready() follows. A higher priority is decoded sooner.
    virtual bool request(const QString &path, int maxDim, int priority) = 0;

    // Render thread. A new texture for a ready thumbnail (the caller owns it), or null.
    virtual QSGTexture *makeTexture(const QString &path, int maxDim, QQuickWindow *window, QSize *size) = 0;

    // How many requests wait or run
    virtual int pending() const = 0;

signals:
    void ready(const QString &path);

protected:
    void notifyReady(const QString &path) { emit ready(path); }
};
