#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include <QAbstractListModel>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>
#include <QVariant>
#include <QVariantList>

struct AppCore;

struct LastFullImageCache {
    QMutex mutex;
    QString path;
    QImage image;
};

class OverviewRowModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        RowTypeRole = Qt::UserRole + 1,
        HeadingRole,
        FolderPathRole,
        FolderNameRole,
        DirectCountRole,
        IsRootRole,
        ChildDirsRole,
        PhotosRole,
        SectionIndexRole,
    };

    explicit OverviewRowModel(AppCore *core, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void beginFullReset();
    void endFullReset();

private:
    AppCore *m_core;
};

class BridgeController : public QObject {
    Q_OBJECT

    Q_PROPERTY(QObject *rowModel READ rowModel CONSTANT)

    Q_PROPERTY(QString rootPath READ rootPath NOTIFY rootPathChanged)
    Q_PROPERTY(QString rootName READ rootName NOTIFY rootPathChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery NOTIFY statsChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY rootPathChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY rootPathChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY rootPathChanged)
    Q_PROPERTY(QVariantList breadcrumbs READ breadcrumbs NOTIFY rootPathChanged)

    Q_PROPERTY(QString viewMode READ viewMode NOTIFY viewModeChanged)
    Q_PROPERTY(bool recursive READ recursive NOTIFY statsChanged)
    Q_PROPERTY(bool showEmptyFolders READ showEmptyFolders NOTIFY statsChanged)
    Q_PROPERTY(int totalPhotos READ totalPhotos NOTIFY statsChanged)
    Q_PROPERTY(int totalSections READ totalSections NOTIFY statsChanged)

    Q_PROPERTY(int cellSize READ cellSize NOTIFY gridConfigChanged)
    Q_PROPERTY(int columns READ columns NOTIFY gridConfigChanged)

    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(QString currentFileName READ currentFileName NOTIFY currentIndexChanged)
    Q_PROPERTY(QString currentFilePath READ currentFilePath NOTIFY currentIndexChanged)
    Q_PROPERTY(QString currentRelFolder READ currentRelFolder NOTIFY currentIndexChanged)
    Q_PROPERTY(QString currentFolderPath READ currentFolderPath NOTIFY currentIndexChanged)
    Q_PROPERTY(QString currentFullUrl READ currentFullUrl NOTIFY currentIndexChanged)
    Q_PROPERTY(QString currentFileSizeText READ currentFileSizeText NOTIFY currentIndexChanged)
    Q_PROPERTY(int currentImageWidth READ currentImageWidth NOTIFY currentIndexChanged)
    Q_PROPERTY(int currentImageHeight READ currentImageHeight NOTIFY currentIndexChanged)

    Q_PROPERTY(QString zoomMode READ zoomMode NOTIFY zoomChanged)
    Q_PROPERTY(double zoomFactor READ zoomFactor NOTIFY zoomChanged)
    Q_PROPERTY(int zoomPercent READ zoomPercent NOTIFY zoomChanged)
    Q_PROPERTY(double panNormX READ panNormX NOTIFY panChanged)
    Q_PROPERTY(double panNormY READ panNormY NOTIFY panChanged)
    Q_PROPERTY(bool showPixelGrid READ showPixelGrid NOTIFY pixelGridChanged)

public:
    BridgeController(
        AppCore *core,
        std::shared_ptr<LastFullImageCache> fullCache,
        std::function<void()> clearThumbsFn,
        QObject *parent = nullptr
    );

    QObject *rowModel() const { return m_rowModel; }

    QString rootPath() const;
    QString rootName() const;
    QString searchQuery() const;
    bool canGoUp() const;
    bool canGoBack() const;
    bool canGoForward() const;
    QVariantList breadcrumbs() const;

    QString viewMode() const;
    bool recursive() const;
    bool showEmptyFolders() const;
    int totalPhotos() const;
    int totalSections() const;

    int cellSize() const;
    int columns() const;

    int currentIndex() const { return m_cachedIndex; }
    QString currentFileName() const { return m_curName; }
    QString currentFilePath() const { return m_curPath; }
    QString currentRelFolder() const { return m_curRel; }
    QString currentFolderPath() const { return m_curFolder; }
    QString currentFullUrl() const { return m_curFullUrl; }
    QString currentFileSizeText() const { return m_curSizeText; }
    int currentImageWidth() const { return m_curImgWidth; }
    int currentImageHeight() const { return m_curImgHeight; }

    QString zoomMode() const;
    double zoomFactor() const;
    int zoomPercent() const;
    double panNormX() const;
    double panNormY() const;
    bool showPixelGrid() const;

    Q_INVOKABLE void selectPhoto(int index);
    Q_INVOKABLE void openPhotoAt(int index);
    Q_INVOKABLE void openSelectedPhoto();
    Q_INVOKABLE void closeViewer();
    Q_INVOKABLE void toggleViewMode();

    Q_INVOKABLE void moveLeft();
    Q_INVOKABLE void moveRight();
    Q_INVOKABLE void moveUp();
    Q_INVOKABLE void moveDown();
    Q_INVOKABLE void movePageUp();
    Q_INVOKABLE void movePageDown();
    Q_INVOKABLE void moveHome();
    Q_INVOKABLE void moveEnd();

    Q_INVOKABLE void goUpDirectory();
    Q_INVOKABLE void enterCurrentPhotoSubfolder();
    Q_INVOKABLE void openDirectory(const QString &pathOrUrl);
    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void toggleRecursive();
    Q_INVOKABLE void toggleShowEmptyFolders();
    Q_INVOKABLE void setSearchQuery(const QString &query);

    Q_INVOKABLE void setViewportWidth(int width);
    Q_INVOKABLE void setCellSize(int size, int viewportWidth);

    Q_INVOKABLE void resetZoomToFit();
    Q_INVOKABLE void setExplicitZoom(double factor);
    Q_INVOKABLE void stepZoom(double currentEffectiveScale, double multiplier);
    Q_INVOKABLE void setPanNorm(double normX, double normY);
    Q_INVOKABLE void togglePixelGrid();
    Q_INVOKABLE QString samplePixelColor(int x, int y) const;

    // Emitted by window-level C++ key filter for viewer pan/zoom & UI actions
    void requestViewerZoomMultiplier(double multiplier);
    void requestViewerPan(int dxScreen, int dyScreen);
    void requestOpenFolderDialog();
    void requestFocusPathBar();
    void requestFocusSearchBar();
    void requestAdjustCellSize(int delta);

signals:
    void rootPathChanged();
    void viewModeChanged();
    void currentIndexChanged();
    void zoomChanged();
    void panChanged();
    void gridConfigChanged();
    void statsChanged();
    void pixelGridChanged();
    void ensureVisibleRequested(int photoListRow, int headerListRow);

    void viewerZoomStepRequested(double multiplier);
    void viewerPanRequested(int dxScreen, int dyScreen);
    void openFolderDialogRequested();
    void focusPathBarRequested();
    void focusSearchBarRequested();
    void adjustCellSizeRequested(int delta);

private:
    void syncCurrentPhotoCache(bool emitScroll);

    AppCore *m_core;
    OverviewRowModel *m_rowModel;
    std::shared_ptr<LastFullImageCache> m_fullCache;
    std::function<void()> m_clearThumbsFn;

    int m_cachedIndex = -1;
    QString m_curName;
    QString m_curPath;
    QString m_curRel;
    QString m_curFolder;
    QString m_curFullUrl;
    QString m_curSizeText;
    int m_curImgWidth = 0;
    int m_curImgHeight = 0;
};
