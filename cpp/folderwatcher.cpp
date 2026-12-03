#include "folderwatcher.h"
#include "priority.h"
#include "profile.h"

#include <KDirWatch>

#include <QFileInfo>

FolderWatcher::FolderWatcher(QObject *parent) : QObject(parent) {
    m_thread.setObjectName(QStringLiteral("pano-watch"));
    m_context = new QObject;
    m_context->moveToThread(&m_thread);
    m_thread.start(QThread::LowPriority);
    QMetaObject::invokeMethod(m_context, [this] {
        priority::giveWay(priority::Watching);
        m_watch = new KDirWatch(m_context);
        // Emitted on the watcher's thread; queued to receivers on others
        auto report = [this](const QString &path) {
            const QFileInfo info(path);
            emit changed(path, info.isFile() ? File : info.isDir() ? Folder : Gone);
        };
        connect(m_watch, &KDirWatch::dirty, this, report, Qt::DirectConnection);
        connect(m_watch, &KDirWatch::created, this, report, Qt::DirectConnection);
        connect(m_watch, &KDirWatch::deleted, this, report, Qt::DirectConnection);
    }, Qt::QueuedConnection);
}

FolderWatcher::~FolderWatcher() {
    // Folders still queued to be added are skipped: quitting must not wait for thousands of them
    m_stopping = true;
    QMetaObject::invokeMethod(m_context, [this] {
        delete m_watch;
        m_watch = nullptr;
    }, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
    delete m_context;
}

void FolderWatcher::add(const QStringList &dirs) {
    if (dirs.isEmpty()) {
        return;
    }
    QMetaObject::invokeMethod(m_context, [this, dirs] {
        PANO_PROFILE("watcher: add folders");
        for (const QString &dir : dirs) {
            if (m_stopping) {
                return;
            }
            m_watch->addDir(dir, KDirWatch::WatchFiles);
        }
    }, Qt::QueuedConnection);
}

void FolderWatcher::remove(const QString &dir) {
    QMetaObject::invokeMethod(m_context, [this, dir] { m_watch->removeDir(dir); }, Qt::QueuedConnection);
}
