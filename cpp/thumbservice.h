#pragma once

// What the photo grid needs from the thumbnail machinery: ask for a thumbnail (decoded on
// background threads and kept for the session), and, on the render thread, get a GPU
// texture from one that is ready. The cache and the decoders live in bridge.cpp.

#include <QObject>
#include <QSize>
#include <QString>
#include <QVector>

class QQuickWindow;
class QSGTexture;

class ThumbService : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // A thumbnail wanted by the view: what is in view and just around it, most urgent first.
    // Each call replaces the last: whatever it no longer lists is dropped from the queue,
    // so the view's thumbnails are always decoded before anything else, and never behind
    // thumbnails for a place the view has already left.
    // A negative maxDim asks for the sharp version: the picture scaled to exactly -maxDim
    // pixels and left uncompressed. Those are kept only for what is being looked at.
    struct Want {
        QString path;
        int maxDim = 256;
    };
    virtual void wantNow(const QVector<Want> &mostUrgentFirst) = 0;

    // Background prefetch, decoded only while nothing the view wants is waiting. True if the
    // thumbnail is ready now; otherwise ready() follows.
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
