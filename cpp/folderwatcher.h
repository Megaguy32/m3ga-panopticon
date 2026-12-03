#pragma once

// KDE's folder watcher (KDirWatch: inotify, or polling where a filesystem needs
// it), run on a thread of its own. Adding a folder reads the disk, and a large
// tree means thousands of them: none of that may hold up the interface.
//
// KDirWatch keeps its state per thread, so it is created, used and destroyed
// on the watcher's thread; this object is used from the GUI thread, and its
// signal reaches receivers there through their event loop.

#include <QObject>
#include <QStringList>
#include <QThread>

#include <atomic>

class KDirWatch;

class FolderWatcher : public QObject {
    Q_OBJECT

public:
    explicit FolderWatcher(QObject *parent = nullptr);
    ~FolderWatcher() override;

    enum Kind { File, Folder, Gone };

    void add(const QStringList &dirs);
    void remove(const QString &dir);

signals:
    // Something in a watched folder appeared, changed or went (or the folder did)
    // `kind` was read from the disk on the watcher's thread: a file, a folder, or gone.
    void changed(const QString &path, int kind);

private:
    QThread m_thread;
    QObject *m_context = nullptr; // lives on m_thread
    KDirWatch *m_watch = nullptr; // used on m_thread only
    std::atomic<bool> m_stopping{false};
};
