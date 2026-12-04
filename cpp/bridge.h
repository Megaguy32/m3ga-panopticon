#pragma once

#include <QtQml/qqmlregistration.h>
#include <QElapsedTimer>
#include <QTimer>

class QQmlEngine;
class QJSEngine;

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include <QAbstractListModel>
#include <QHash>
#include <QImage>
#include <QKeySequence>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVector>
#include <QWindow>

class KActionCollection;
class FolderWatcher;
class ThumbService;
class KUrlCompletion;
class QAction;
class QDropEvent;
class QTimer;
class KeyboardNavigator;
class FolderTreeModel;
namespace rcore {
struct TreeActivation;
}
class ScanNotifier;

struct AppCore;

struct LastFullImageCache {
    QMutex mutex;
    QString path;
    QImage image;
};

class BridgeController : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(AppController)
    QML_SINGLETON

    Q_PROPERTY(QObject *treeModel READ treeModel CONSTANT FINAL)

    Q_PROPERTY(QString rootPath READ rootPath NOTIFY rootPathChanged FINAL)
    Q_PROPERTY(QString rootName READ rootName NOTIFY rootPathChanged FINAL)
    Q_PROPERTY(QString searchQuery READ searchQuery NOTIFY statsChanged FINAL)
    Q_PROPERTY(int searchMode READ searchMode NOTIFY statsChanged FINAL)
    Q_PROPERTY(QString searchError READ searchError NOTIFY statsChanged FINAL)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY rootPathChanged FINAL)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY rootPathChanged FINAL)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY rootPathChanged FINAL)
    Q_PROPERTY(QVariantList breadcrumbs READ breadcrumbs NOTIFY rootPathChanged FINAL)

    Q_PROPERTY(QString viewMode READ viewMode NOTIFY viewModeChanged FINAL)
    Q_PROPERTY(bool recursive READ recursive NOTIFY statsChanged FINAL)
    Q_PROPERTY(bool showEmptyFolders READ showEmptyFolders NOTIFY statsChanged FINAL)
    Q_PROPERTY(int totalPhotos READ totalPhotos NOTIFY statsChanged FINAL)
    Q_PROPERTY(int totalSections READ totalSections NOTIFY statsChanged FINAL)

    Q_PROPERTY(int cellSize READ cellSize NOTIFY gridConfigChanged FINAL)
    // Thumbnail size before the view zoom; cellSize is the product of the two
    Q_PROPERTY(int imageSize READ imageSize NOTIFY gridConfigChanged FINAL)
    Q_PROPERTY(double overviewZoom READ overviewZoom NOTIFY viewZoomChanged FINAL)
    Q_PROPERTY(double treeZoom READ treeZoom NOTIFY viewZoomChanged FINAL)
    Q_PROPERTY(bool dragIncludesFolders READ dragIncludesFolders NOTIFY settingsChanged FINAL)
    Q_PROPERTY(int columns READ columns NOTIFY gridConfigChanged FINAL)

    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(int cursorPhotoIndex READ cursorPhotoIndex NOTIFY selectionChanged FINAL)
    Q_PROPERTY(QString cursorFolderPath READ cursorFolderPath NOTIFY selectionChanged FINAL)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged FINAL)
    Q_PROPERTY(int selectionRevision READ selectionRevision NOTIFY selectionChanged FINAL)
    Q_PROPERTY(int minimapRevision READ minimapRevision NOTIFY minimapChanged FINAL)

    Q_PROPERTY(bool clearedBannerVisible READ clearedBannerVisible NOTIFY selectionChanged FINAL)
    Q_PROPERTY(int clearedSelectionCount READ clearedSelectionCount NOTIFY selectionChanged FINAL)
    Q_PROPERTY(bool showClearSelectionBanner READ showClearSelectionBanner WRITE setShowClearSelectionBanner NOTIFY settingsChanged FINAL)

    Q_PROPERTY(bool treeVisible READ treeVisible WRITE setTreeVisible NOTIFY treeStateChanged FINAL)
    Q_PROPERTY(bool treeFocused READ treeFocused WRITE setTreeFocused NOTIFY treeStateChanged FINAL)
    Q_PROPERTY(int treeCurrentIndex READ treeCurrentIndex NOTIFY treeStateChanged FINAL)

    // The aggregates pane: like the folders panel, hidden, shown, or shown with the keyboard
    Q_PROPERTY(QVariantList aggregates READ aggregates NOTIFY aggregatesChanged FINAL)
    Q_PROPERTY(bool aggregatesVisible READ aggregatesVisible WRITE setAggregatesVisible NOTIFY aggregatesStateChanged FINAL)
    Q_PROPERTY(bool aggregatesFocused READ aggregatesFocused WRITE setAggregatesFocused NOTIFY aggregatesStateChanged FINAL)
    Q_PROPERTY(int aggregateCurrent READ aggregateCurrent NOTIFY aggregatesStateChanged FINAL)
    // The id of the aggregate on show, or -1
    Q_PROPERTY(qint64 activeAggregate READ activeAggregate NOTIFY rootPathChanged FINAL)

    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    Q_PROPERTY(bool showHidden READ showHidden NOTIFY statsChanged FINAL)
    Q_PROPERTY(QStringList recentLocations READ recentLocations NOTIFY rootPathChanged FINAL)
    // Characters taken by Alt shortcuts, which button accelerators must avoid
    Q_PROPERTY(QStringList reservedAccelerators READ reservedAccelerators NOTIFY shortcutsChanged FINAL)
    Q_PROPERTY(bool inAggregate READ inAggregate NOTIFY rootPathChanged FINAL)
    Q_PROPERTY(QString pendingPath READ pendingPath NOTIFY pendingPathChanged FINAL)
    Q_PROPERTY(bool treeTopIsFsRoot READ treeTopIsFsRoot NOTIFY treeStateChanged FINAL)

    Q_PROPERTY(int shortcutRevision READ shortcutRevision NOTIFY shortcutsChanged FINAL)

    Q_PROPERTY(bool hasClipboardFiles READ hasClipboardFiles NOTIFY clipboardChanged FINAL)

    Q_PROPERTY(QString currentFileName READ currentFileName NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(QString currentFilePath READ currentFilePath NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(QString currentRelFolder READ currentRelFolder NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(QString currentFolderPath READ currentFolderPath NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(QString currentFullUrl READ currentFullUrl NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(QString currentFileSizeText READ currentFileSizeText NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(int currentImageWidth READ currentImageWidth NOTIFY currentIndexChanged FINAL)
    Q_PROPERTY(int currentImageHeight READ currentImageHeight NOTIFY currentIndexChanged FINAL)

    Q_PROPERTY(QString zoomMode READ zoomMode NOTIFY zoomChanged FINAL)
    Q_PROPERTY(double zoomFactor READ zoomFactor NOTIFY zoomChanged FINAL)
    Q_PROPERTY(int zoomPercent READ zoomPercent NOTIFY zoomChanged FINAL)
    Q_PROPERTY(double panNormX READ panNormX NOTIFY panChanged FINAL)
    Q_PROPERTY(double panNormY READ panNormY NOTIFY panChanged FINAL)
    Q_PROPERTY(bool showPixelGrid READ showPixelGrid NOTIFY pixelGridChanged FINAL)

public:
    // The one instance, for QML
    static BridgeController *create(QQmlEngine *, QJSEngine *);
    static inline BridgeController *s_instance = nullptr;

    BridgeController(
        AppCore *core,
        std::shared_ptr<LastFullImageCache> fullCache,
        std::function<void()> clearThumbsFn,
        std::function<void()> trimThumbsFn,
        std::function<QImage(const QString &)> thumbnailFn,
        QObject *parent = nullptr
    );

    // The core, for the parts of the C++ side that read it through generated bridges
    AppCore *core() const { return m_core; }
    QObject *treeModel() const;

    QString rootPath() const;
    QString rootName() const;
    QString searchQuery() const;
    int searchMode() const;
    QString searchError() const;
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
    QVariantList aggregates() const;
    bool aggregatesVisible() const { return m_aggVisible; }
    bool aggregatesFocused() const { return m_aggFocused; }
    int aggregateCurrent() const { return m_aggCurrent; }
    qint64 activeAggregate() const;
    bool treeFocused() const { return m_treeFocused; }
    int treeCurrentIndex() const;

    bool hasClipboardFiles() const;

    // Configurable keyboard shortcuts (KDE's standard shortcuts dialog)
    // Shortcuts are scoped to the view that has the keyboard
    enum ShortcutContext {
        OverviewContext = 1,
        ViewerContext = 2,
        TreeContext = 4,
        AggregateContext = 8,
        MainContext = OverviewContext | ViewerContext,
        AnyContext = MainContext | TreeContext | AggregateContext,
    };
    int shortcutRevision() const { return m_shortcutRevision; }
    KActionCollection *actionCollection() const { return m_actions; }
    void setDialogParentWindow(QWindow *win) { m_window = win; }
    Q_INVOKABLE QString shortcutLabel(const QString &name) const;
    Q_INVOKABLE void configureShortcuts();
    // What the About window shows: name, version, description, links, licence, library versions
    Q_INVOKABLE QVariantMap aboutInfo() const;
    // Shortcut editor: any number of custom shortcuts plus switchable defaults.
    // Key sequences are identified by their portable text.
    Q_INVOKABLE QVariantList shortcutActions() const;
    Q_INVOKABLE QString portableKeys(const QKeySequence &keys) const;
    Q_INVOKABLE QString shortcutConflict(const QString &name, const QKeySequence &keys) const;
    Q_INVOKABLE void addShortcut(const QString &name, const QKeySequence &keys);
    Q_INVOKABLE void removeShortcut(const QString &name, const QString &keys);
    Q_INVOKABLE void setDefaultShortcutEnabled(const QString &name, const QString &keys, bool enabled);
    Q_INVOKABLE void resetShortcut(const QString &name);
    Q_INVOKABLE void resetAllShortcuts();

    // The folder above the prime folder that Alt+Up is currently pointing at
    QString pendingPath() const { return m_pendingPath; }
    bool treeTopIsFsRoot() const;
    Q_INVOKABLE void toggleTreeTop();
    Q_INVOKABLE void treeClickRow(int row);
    Q_INVOKABLE void noteScrollPosition(double y);
    Q_INVOKABLE void escape();
    bool loading() const { return m_loading; }
    QStringList reservedAccelerators() const;
    bool inAggregate() const;
    Q_INVOKABLE void toggleFlattened(const QString &folderPath = QString());
    Q_INVOKABLE void aggregateSelection(bool recursive);
    Q_INVOKABLE void focusBreadcrumb();
    // Keys while the breadcrumb pointer is active; false means "not mine"
    bool handleBreadcrumbKey(int key);
    void enterPending();
    void moveCursorToParent();
    void raiseTreeTop();
    void lowerTreeTop();
    Q_INVOKABLE QString treeCurrentFolder() const;
    void setNavigator(KeyboardNavigator *navigator);
    // The thumbnails the photo grid draws (owned by the application's start-up)
    void setThumbService(ThumbService *service) { m_thumbService = service; }
    ThumbService *thumbService() const { return m_thumbService; }
    // Lets go of thumbnails nobody is looking at (the grid calls this only when memory is short)
    void trimThumbnailCache() { if (m_trimThumbsFn) m_trimThumbsFn(); }

    // Select All and click-drag rubber-band selection
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void beginBandSelection();
    Q_INVOKABLE void updateBandSelection(const QVariantList &indices, const QStringList &folders, int mode);
    Q_INVOKABLE void toggleDragIncludesFolders();
    bool dragIncludesFolders() const { return m_dragIncludesFolders; }
    // Hands the selection to the desktop as a native drag-and-drop
    Q_INVOKABLE void startFileDrag();

    // View zoom (text and folder size of one view) versus image size
    int imageSize() const { return m_imageSize; }
    double overviewZoom() const { return m_overviewZoom; }
    double treeZoom() const { return m_treeZoom; }
    Q_INVOKABLE void zoomView(bool tree, int steps);
    // Any zoom factor, while a gesture or slider is in motion
    Q_INVOKABLE void setViewZoom(bool tree, double zoom);
    // The grid wraps to however many columns the view can currently fit
    Q_INVOKABLE void setColumns(int columns);

    // KDE file actions, on the selection or the focused tree folder
    Q_INVOKABLE void moveToTrash();
    Q_INVOKABLE void deletePermanently();
    Q_INVOKABLE void renameItems();
    Q_INVOKABLE void createFolder();
    Q_INVOKABLE void showProperties();
    Q_INVOKABLE void openWithDialog();
    Q_INVOKABLE void showInFileManager();
    Q_INVOKABLE void undoFileOperation();
    Q_INVOKABLE void toggleShowHidden();
    bool showHidden() const;
    Q_INVOKABLE void deselectAll();
    Q_INVOKABLE void invertSelection();
    Q_INVOKABLE void requestContextMenu();
    // Back to normal mode with the keyboard on the main view, cursor where it was
    Q_INVOKABLE void focusMainView();
    // Small persistent view preferences (pane sizes)
    Q_INVOKABLE double viewSetting(const QString &name, double fallback) const;
    Q_INVOKABLE void saveViewSetting(const QString &name, double value);
    // Menu entries are built from the configurable actions
    Q_INVOKABLE QString actionText(const QString &name) const;
    Q_INVOKABLE QString actionIcon(const QString &name) const;
    Q_INVOKABLE void triggerAction(const QString &name);
    // A drag-and-drop onto a folder, offered Dolphin's Move / Copy / Link menu
    void dropOnto(QDropEvent *event, const QString &folder);

    // Location bar: KDE's own URL completion and recently visited folders
    Q_INVOKABLE void requestCompletions(const QString &text);
    Q_INVOKABLE QString expandPath(const QString &text) const;
    QStringList recentLocations() const { return m_recent; }
    Q_INVOKABLE void resetViewZoom(bool tree);
    Q_INVOKABLE void endBandSelection(int mode, int lastIndex);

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
    Q_INVOKABLE bool isFolderFlattened(const QString &folderPath) const;

    Q_INVOKABLE void selectPhoto(int index);
    Q_INVOKABLE void clickPhoto(int index, int mode);
    Q_INVOKABLE void clickFolder(const QString &folderPath, int mode);
    Q_INVOKABLE void togglePhotoSelection(int index);
    Q_INVOKABLE void toggleFolderSelection(const QString &folderPath);
    Q_INVOKABLE void toggleCursorSelection();

    Q_INVOKABLE void toggleFolderCollapsed(const QString &folderPath);
    Q_INVOKABLE void toggleCollapseSelectedOrCurrent();
    Q_INVOKABLE void expandSelected();

    Q_INVOKABLE void undoSelection();
    Q_INVOKABLE void redoSelection();
    Q_INVOKABLE void dismissClearedBanner();
    Q_INVOKABLE void setShowClearSelectionBanner(bool show);

    // Minimap summary rows

    // Expandable Left File Tree APIs
    Q_INVOKABLE void setTreeVisible(bool visible);
    Q_INVOKABLE void setTreeFocused(bool focused);
    Q_INVOKABLE void toggleFileTreeFocus();
    Q_INVOKABLE void setAggregatesVisible(bool visible);
    Q_INVOKABLE void setAggregatesFocused(bool focused);
    Q_INVOKABLE void toggleAggregatesFocus();
    Q_INVOKABLE void aggregatesMoveBy(int delta);
    Q_INVOKABLE void aggregateSelectRow(int row);
    Q_INVOKABLE void aggregateOpenRow(int row);
    Q_INVOKABLE void aggregateRenameRow(int row, const QString &name);
    Q_INVOKABLE void aggregateDeleteRow(int row);
    // F2 in the pane: asks the list to edit the name of the current row
    Q_INVOKABLE void aggregateRequestRename();
    Q_INVOKABLE void treeMoveUp();
    Q_INVOKABLE void treeMoveDown();
    Q_INVOKABLE void treeExpandOrEnter();
    Q_INVOKABLE void treeCollapseOrParent();
    Q_INVOKABLE void treeSelectRow(int row);
    Q_INVOKABLE void treeToggleExpand(int row);
    Q_INVOKABLE void treeActivateRow(int row);
    Q_INVOKABLE void treeMoveBy(int delta);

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
    // Moves the focus by so many rows of the view (the grid works out how many make a page)
    void jumpRows(int delta, int mode);
    // A click on an item in the view: the keyboard comes back from wherever it was
    void takeKeyboard();
    // Brings the prime focus to an item and leaves the selection alone
    void focusPhoto(int index);
    void focusFolder(const QString &folderPath);
    Q_INVOKABLE void moveHome(int mode = 0);
    Q_INVOKABLE void moveEnd(int mode = 0);
    // Home and End: the start or end of the cursor's row
    Q_INVOKABLE void moveRowEdge(int mode, bool end);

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
    // 0 regular expression, 1 glob, 2 fixed text
    Q_INVOKABLE void setSearchMode(int mode);

    Q_INVOKABLE void setViewportWidth(int width);
    Q_INVOKABLE void setCellSize(int size, int viewportWidth);
    // Same, without scrolling to the cursor: the view keeps its own anchor.
    Q_INVOKABLE void pinchCellSize(int size, int viewportWidth);

    // Zoom & Pixel Inspection
    Q_INVOKABLE void resetZoomToFit();
    // Unsnapped zoom, for gestures and the animation that settles them
    Q_INVOKABLE void setZoomRaw(double factor);
    Q_INVOKABLE void setExplicitZoom(double factor);
    Q_INVOKABLE void stepZoom(double currentEffectiveScale, double multiplier);
    Q_INVOKABLE void setPanNorm(double normX, double normY);
    Q_INVOKABLE void togglePixelGrid();
    Q_INVOKABLE QString samplePixelColor(int x, int y) const;

    // Window-level key filter helpers
    void requestViewerZoomMultiplier(double multiplier);
    void requestViewerPan(int dxScreen, int dyScreen);
    // The key being handled (0 for none), so that held pan keys can be followed to their release
    void setKeyContext(int key, bool autoRepeat) { m_ctxKey = key; m_ctxRepeat = autoRepeat; }
    void panKeyReleased(int key) { emit viewerPanKeyReleased(key); }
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
    // What the grid shows has changed (photos, folders, collapsing, loading)
    void sectionsChanged();
    void settingsChanged();
    void treeStateChanged();
    void aggregatesChanged();
    void aggregatesStateChanged();
    void aggregateRenameRequested(int row);
    void clipboardChanged();
    // A paste has finished copying or moving
    void pasteFinished();
    void shortcutsChanged();
    void openShortcutsRequested();
    void openAboutRequested();
    void pendingPathChanged();
    void loadingChanged();
    void completionsReady(const QStringList &matches);
    void contextMenuRequested();
    void openMenuRequested();
    void focusMainRequested();
    void resizeModeRequested(bool active);
    void viewZoomChanged();
    void restoreScrollRequested(double y);
    void treeRevealRequested(int row);
    void zoomChanged();
    void panChanged();
    void gridConfigChanged();
    void statsChanged();
    void pixelGridChanged();
    void ensureVisibleRequested(int photoListRow, int headerListRow);
    void pageRequested(int direction, int mode);
    void scrollToRowAtTopRequested(int listRow);
    void statusToastRequested(const QString &message);
    void pasteDestinationPromptRequested(const QStringList &candidates, bool isCut, int fileCount);

    void viewerZoomStepRequested(double multiplier);
    void viewerPanRequested(int dxScreen, int dyScreen);
    void viewerPanKey(int dxScreen, int dyScreen, int key);
    void viewerPanKeyReleased(int key); // 0: every key
    void openFolderDialogRequested();
    void focusPathBarRequested();
    void focusSearchBarRequested();
    void adjustCellSizeRequested(int delta);
    void openSettingsRequested();

private:
    void followRename(const QList<QUrl> &from, const QList<QUrl> &to);
    QList<QUrl> m_renamedFrom; // the last rename, for undoing it
    QList<QUrl> m_renamedTo;
    // After a cursor key: even one that had nowhere to go brings the camera back
    void cursorKeyDone(bool moved);
    QStringList operationPaths() const;
    void setupActions();
    void notifyTree();
    bool resizeCells(int viewportWidth);
    void applyViewZoom(bool tree, double zoom);
    // While folders are being listed, results are collected periodically
    void watchLoading();
    void resultsReady();
    void collectListings();
    void showDiskChanges();
    void applyWatchedChanges();
    void rememberLocation();
    QList<QUrl> actionUrls(bool destructive) const;
    void deleteWith(bool permanently);
    void setPendingPath(const QString &path);
    void commitShortcuts(QAction *action, const QList<QKeySequence> &keys);
    void goInHistory(bool forward);
    void treeNavigate(const std::function<rcore::TreeActivation()> &call);
    void syncCurrentPhotoCache(bool emitScroll);
    void readPhotoDetails(const QString &path, const QString &url);
    void syncSections();
    void bumpSelectionAndMinimap();
    void putPathsOnClipboard(const QStringList &paths, bool isCut);
    bool readClipboardFiles(QStringList *outPaths, bool *outIsCut) const;
    void executePasteToTargets(const QStringList &srcPaths, const QStringList &destDirs, bool isCut);

    AppCore *m_core;
    uint64_t m_sectionsSignature = 0;
    FolderTreeModel *m_treeModel; // generated by CXX-Qt from src/tree_model.rs
    std::shared_ptr<LastFullImageCache> m_fullCache;
    std::function<void()> m_clearThumbsFn;
    std::function<void()> m_trimThumbsFn;
    ThumbService *m_thumbService = nullptr;

    int m_selectionRevision = 0;
    int m_minimapRevision = 0;
    bool m_treeVisible = false;
    bool m_aggVisible = false;
    int m_ctxKey = 0;
    bool m_ctxRepeat = false;
    bool m_aggFocused = false;
    int m_aggCurrent = 0;
    bool m_treeFocused = false;
    QString m_treeCurrentPath;

    KActionCollection *m_actions = nullptr;
    QString m_pendingPath;
    ScanNotifier *m_scanNotifier = nullptr;
    QTimer m_collectLater;
    QElapsedTimer m_lastCollect; // generated by CXX-Qt from src/scan_notifier.rs
    bool m_loading = false;
    FolderWatcher *m_watcher = nullptr;
    QTimer *m_changeDelay = nullptr;
    QHash<QString, int> m_changed; // path -> FolderWatcher::Kind, as last seen
    KUrlCompletion *m_completion = nullptr;
    QStringList m_recent;
    std::function<QImage(const QString &)> m_thumbnailFn;
    int m_imageSize = 180;
    double m_overviewZoom = 1.0;
    double m_treeZoom = 1.0;
    int m_viewportWidth = 0;
    bool m_dragIncludesFolders = true;
    QPointer<QWindow> m_window;
    int m_shortcutRevision = 0;
    QPointer<KeyboardNavigator> m_navigator;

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
