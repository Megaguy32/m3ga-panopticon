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
#include <QStringList>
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
        IsCollapsedRole,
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

class FolderTreeModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        PathRole,
        RelPathRole,
        DepthRole,
        HasChildrenRole,
        IsExpandedRole,
        PhotoCountRole,
        InMainPaneRole,
    };

    explicit FolderTreeModel(AppCore *core, QObject *parent = nullptr);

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
    Q_PROPERTY(QObject *treeModel READ treeModel CONSTANT)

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
    Q_PROPERTY(int cursorPhotoIndex READ cursorPhotoIndex NOTIFY selectionChanged)
    Q_PROPERTY(QString cursorFolderPath READ cursorFolderPath NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(int selectionRevision READ selectionRevision NOTIFY selectionChanged)
    Q_PROPERTY(int minimapRevision READ minimapRevision NOTIFY minimapChanged)

    Q_PROPERTY(bool clearedBannerVisible READ clearedBannerVisible NOTIFY selectionChanged)
    Q_PROPERTY(int clearedSelectionCount READ clearedSelectionCount NOTIFY selectionChanged)
    Q_PROPERTY(bool showClearSelectionBanner READ showClearSelectionBanner WRITE setShowClearSelectionBanner NOTIFY settingsChanged)

    Q_PROPERTY(bool treeVisible READ treeVisible WRITE setTreeVisible NOTIFY treeStateChanged)
    Q_PROPERTY(bool treeFocused READ treeFocused WRITE setTreeFocused NOTIFY treeStateChanged)
    Q_PROPERTY(int treeCurrentIndex READ treeCurrentIndex NOTIFY treeStateChanged)

    Q_PROPERTY(bool hasClipboardFiles READ hasClipboardFiles NOTIFY clipboardChanged)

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
    QObject *treeModel() const { return m_treeModel; }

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
    int cursorPhotoIndex() const;
    QString cursorFolderPath() const;
    int selectedCount() const;
    int selectionRevision() const { return m_selectionRevision; }
    int minimapRevision() const { return m_minimapRevision; }

    bool clearedBannerVisible() const;
    int clearedSelectionCount() const;
    bool showClearSelectionBanner() const;

    bool treeVisible() const { return m_treeVisible; }
    bool treeFocused() const { return m_treeFocused; }
    int treeCurrentIndex() const;

    bool hasClipboardFiles() const;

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

    // Selection & Collapsible Folder APIs
    Q_INVOKABLE bool isPhotoSelected(int idx) const;
    Q_INVOKABLE bool isFolderSelected(const QString &folderPath) const;
    Q_INVOKABLE bool isFolderCollapsed(const QString &folderPath) const;

    Q_INVOKABLE void selectPhoto(int index);
    Q_INVOKABLE void clickPhoto(int index, int mode);
    Q_INVOKABLE void clickFolder(const QString &folderPath, int mode);
    Q_INVOKABLE void togglePhotoSelection(int index);
    Q_INVOKABLE void toggleFolderSelection(const QString &folderPath);
    Q_INVOKABLE void toggleCursorSelection();

    Q_INVOKABLE void toggleFolderCollapsed(const QString &folderPath);
    Q_INVOKABLE void toggleCollapseSelectedOrCurrent();

    Q_INVOKABLE void restoreClearedSelection();
    Q_INVOKABLE void dismissClearedBanner();
    Q_INVOKABLE void setShowClearSelectionBanner(bool show);

    // Minimap summary rows
    Q_INVOKABLE QVariantList minimapRows() const;

    // Expandable Left File Tree APIs
    Q_INVOKABLE void setTreeVisible(bool visible);
    Q_INVOKABLE void setTreeFocused(bool focused);
    Q_INVOKABLE void toggleFileTreeFocus();
    Q_INVOKABLE void treeMoveUp();
    Q_INVOKABLE void treeMoveDown();
    Q_INVOKABLE void treeExpandOrEnter();
    Q_INVOKABLE void treeCollapseOrParent();
    Q_INVOKABLE void treeSelectRow(int row);
    Q_INVOKABLE void treeToggleExpand(int row);
    Q_INVOKABLE void treeActivateRow(int row);

    // Clipboard & File Operations
    Q_INVOKABLE void copyImage();
    Q_INVOKABLE void copyImageAt(const QString &filePath);
    Q_INVOKABLE void copyFileLocation();
    Q_INVOKABLE void copyFileLocationFor(const QString &filePath);
    Q_INVOKABLE void copySelectedFiles();
    Q_INVOKABLE void copySinglePath(const QString &filePath);
    Q_INVOKABLE void cutSelectedFiles();
    Q_INVOKABLE void cutSinglePath(const QString &filePath);
    Q_INVOKABLE void pasteFiles();
    Q_INVOKABLE void pasteFilesInto(const QString &destDir);
    Q_INVOKABLE void pasteFilesIntoAll(const QStringList &destDirs);

    // Photo & Grid Navigation
    Q_INVOKABLE void openPhotoAt(int index);
    Q_INVOKABLE void openSelectedPhoto();
    Q_INVOKABLE void closeViewer();
    Q_INVOKABLE void toggleViewMode();

    Q_INVOKABLE void moveLeft(int mode = 0);
    Q_INVOKABLE void moveRight(int mode = 0);
    Q_INVOKABLE void moveUp(int mode = 0);
    Q_INVOKABLE void moveDown(int mode = 0);
    Q_INVOKABLE void movePageUp(int mode = 0);
    Q_INVOKABLE void movePageDown(int mode = 0);
    Q_INVOKABLE void moveHome(int mode = 0);
    Q_INVOKABLE void moveEnd(int mode = 0);

    // Directory Navigation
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

    // Zoom & Pixel Inspection
    Q_INVOKABLE void resetZoomToFit();
    Q_INVOKABLE void setExplicitZoom(double factor);
    Q_INVOKABLE void stepZoom(double currentEffectiveScale, double multiplier);
    Q_INVOKABLE void setPanNorm(double normX, double normY);
    Q_INVOKABLE void togglePixelGrid();
    Q_INVOKABLE QString samplePixelColor(int x, int y) const;

    // Window-level key filter helpers
    void requestViewerZoomMultiplier(double multiplier);
    void requestViewerPan(int dxScreen, int dyScreen);
    void requestOpenFolderDialog();
    void requestFocusPathBar();
    void requestFocusSearchBar();
    void requestAdjustCellSize(int delta);
    void requestOpenSettings();

signals:
    void rootPathChanged();
    void viewModeChanged();
    void currentIndexChanged();
    void selectionChanged();
    void minimapChanged();
    void settingsChanged();
    void treeStateChanged();
    void clipboardChanged();
    void zoomChanged();
    void panChanged();
    void gridConfigChanged();
    void statsChanged();
    void pixelGridChanged();
    void ensureVisibleRequested(int photoListRow, int headerListRow);
    void scrollToRowAtTopRequested(int listRow);
    void statusToastRequested(const QString &message);
    void pasteDestinationPromptRequested(const QStringList &candidates, bool isCut, int fileCount);

    void viewerZoomStepRequested(double multiplier);
    void viewerPanRequested(int dxScreen, int dyScreen);
    void openFolderDialogRequested();
    void focusPathBarRequested();
    void focusSearchBarRequested();
    void adjustCellSizeRequested(int delta);
    void openSettingsRequested();

private:
    void syncCurrentPhotoCache(bool emitScroll);
    void bumpSelectionAndMinimap();
    void putPathsOnClipboard(const QStringList &paths, bool isCut);
    bool readClipboardFiles(QStringList *outPaths, bool *outIsCut) const;
    void executePasteToTargets(const QStringList &srcPaths, const QStringList &destDirs, bool isCut);

    AppCore *m_core;
    OverviewRowModel *m_rowModel;
    FolderTreeModel *m_treeModel;
    std::shared_ptr<LastFullImageCache> m_fullCache;
    std::function<void()> m_clearThumbsFn;

    int m_selectionRevision = 0;
    int m_minimapRevision = 0;
    bool m_treeVisible = false;
    bool m_treeFocused = false;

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
