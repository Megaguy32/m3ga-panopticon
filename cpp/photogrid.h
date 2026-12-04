#pragma once

// The overview grid: folder headers and photo cards, laid out, scrolled, zoomed and
// kept up to date entirely in C++. QML only says what a card and a header look like
// (the delegates); this item decides where they go, creates as few as are visible
// and reuses them. Layout runs once per frame, in updatePolish().

#include <functional>

#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QQmlComponent>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include "momentum.h"

class BridgeController;

class PhotoGrid : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QObject *controller READ controller WRITE setController NOTIFY controllerChanged FINAL)
    Q_PROPERTY(QQmlComponent *headerDelegate MEMBER m_headerDelegate NOTIFY delegatesChanged FINAL)
    Q_PROPERTY(QQmlComponent *cursorDelegate MEMBER m_cursorDelegate NOTIFY delegatesChanged FINAL)
    Q_PROPERTY(QQmlComponent *dropDelegate MEMBER m_dropDelegate NOTIFY delegatesChanged FINAL)
    Q_PROPERTY(QQmlComponent *bandDelegate MEMBER m_bandDelegate NOTIFY delegatesChanged FINAL)

    // The theme's colours, for the cards drawn by the grid itself
    Q_PROPERTY(QColor backgroundColor MEMBER m_background NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor alternateBackgroundColor MEMBER m_alternate NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor highlightColor MEMBER m_highlight NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor textColor MEMBER m_textColor NOTIFY colorsChanged FINAL)
    Q_PROPERTY(qreal cornerRadius MEMBER m_cornerRadius NOTIFY colorsChanged FINAL)

    // Kirigami units, handed over once by QML
    Q_PROPERTY(qreal gridUnit MEMBER m_gridUnit NOTIFY unitsChanged FINAL)
    Q_PROPERTY(qreal smallSpacing MEMBER m_smallSpacing NOTIFY unitsChanged FINAL)
    Q_PROPERTY(qreal mediumSpacing MEMBER m_mediumSpacing NOTIFY unitsChanged FINAL)
    Q_PROPERTY(qreal largeSpacing MEMBER m_largeSpacing NOTIFY unitsChanged FINAL)
    Q_PROPERTY(int animationDuration MEMBER m_animationDuration NOTIFY unitsChanged FINAL)
    Q_PROPERTY(bool animate MEMBER m_animate NOTIFY unitsChanged FINAL)

    // Live sizes: they follow gestures, sliders and eased steps every frame
    Q_PROPERTY(qreal zoom READ zoom WRITE setZoom NOTIFY zoomChanged FINAL)
    Q_PROPERTY(qreal imageFactor READ imageFactor WRITE setImageFactor NOTIFY zoomChanged FINAL)
    Q_PROPERTY(bool resizing READ resizing NOTIFY resizingChanged FINAL)
    // Sizes at rest: what the delegates lay themselves out with. While a zoom
    // moves, the GPU scales them to the live size; they are laid out anew once.
    Q_PROPERTY(qreal restZoom READ restZoom NOTIFY restChanged FINAL)
    Q_PROPERTY(qreal restCell READ restCell NOTIFY restChanged FINAL)
    Q_PROPERTY(qreal restTextZoom READ restTextZoom NOTIFY restChanged FINAL)
    Q_PROPERTY(int restCardSize READ restCardSize NOTIFY restChanged FINAL)
    Q_PROPERTY(int restCaptionHeight READ restCaptionHeight NOTIFY restChanged FINAL)
    Q_PROPERTY(qreal restCaptionRoom READ restCaptionRoom NOTIFY restChanged FINAL)
    Q_PROPERTY(int restCardPadding READ restCardPadding NOTIFY restChanged FINAL)
    Q_PROPERTY(int restHeaderCardHeight READ restHeaderCardHeight NOTIFY restChanged FINAL)
    Q_PROPERTY(int restChipRowHeight READ restChipRowHeight NOTIFY restChanged FINAL)
    Q_PROPERTY(int thumbSize READ thumbSize NOTIFY restChanged FINAL)

    Q_PROPERTY(qreal position READ position NOTIFY positionChanged FINAL)
    Q_PROPERTY(qreal contentHeight READ contentHeight NOTIFY layoutChanged FINAL)
    Q_PROPERTY(int columns READ columns NOTIFY layoutChanged FINAL)
    Q_PROPERTY(QString dropPath READ dropPath WRITE setDropPath NOTIFY dropPathChanged FINAL)

public:
    explicit PhotoGrid(QQuickItem *parent = nullptr);
    ~PhotoGrid() override;

    QObject *controller() const;
    void setController(QObject *controller);

    qreal zoom() const { return m_zoom; }
    void setZoom(qreal zoom);
    qreal imageFactor() const { return m_factor; }
    void setImageFactor(qreal factor);
    bool resizing() const { return m_gesture || m_zoomAnim.running || m_factorAnim.running; }

    qreal restZoom() const { return m_restZoom; }
    qreal restCell() const { return m_rest.cell; }
    qreal restTextZoom() const { return qRound(m_restZoom * 20) / 20.0; }
    int restCardSize() const { return m_rest.cardSize; }
    int restCaptionHeight() const { return m_rest.captionHeight; }
    qreal restCaptionRoom() const { return m_rest.captionRoom; }
    int restCardPadding() const { return m_rest.cardPadding; }
    int restHeaderCardHeight() const { return m_rest.headerCardHeight; }
    int restChipRowHeight() const { return m_rest.chipRowHeight; }
    int thumbSize() const { return m_thumbSize; }

    qreal position() const { return m_position; }
    qreal contentHeight() const { return m_totalHeight; }
    int columns() const { return m_m.columns; }
    QString dropPath() const { return m_dropPath; }
    void setDropPath(const QString &path);

    // ── For QML ────────────────────────────────────────────────────────────
    // Where the focused item's top is in the view (-1 if it is not in view)
    Q_INVOKABLE qreal cursorViewTop() const;
    Q_INVOKABLE void startGesture(qreal anchorY);
    Q_INVOKABLE void finishZoom();
    Q_INVOKABLE void finishImageZoom();
    Q_INVOKABLE qreal nearestZoom(qreal zoom) const;
    Q_INVOKABLE void photoClicked(int index, int button, int modifiers);
    Q_INVOKABLE void photoActivated(int index);
    Q_INVOKABLE void folderClicked(const QString &path, int button, int modifiers);
    Q_INVOKABLE void folderActivated(const QString &path);
    Q_INVOKABLE void toggleCollapsed(const QString &path);
    Q_INVOKABLE void openFolder(const QString &path);
    // The first subfolder chip on show, or an empty string
    Q_INVOKABLE QString firstChipPath() const;
    Q_INVOKABLE void togglePhotoSelected(int index);
    Q_INVOKABLE void toggleFolderSelected(const QString &path);
    // The menu of whatever the cursor is on (the Menu key)
    Q_INVOKABLE void openContextMenu();
    // The folder a file drop at a point of the grid would go into
    Q_INVOKABLE QString dropTargetAt(qreal x, qreal y) const;
    // Whether a photo or a folder header is under a point of the window
    Q_INVOKABLE bool itemUnder(qreal x, qreal y) const;
    Q_INVOKABLE void jumpTo(qreal y);
    Q_INVOKABLE void smoothTo(qreal y);

    // ── For the minimap ────────────────────────────────────────────────────
    struct MapRow {
        qreal y;
        qreal height;
        bool header;
        bool collapsed;
        int first;   // first photo index (photo rows)
        int count;   // photos in the row
        QString folderPath;
        QString label;
    };
    QVector<MapRow> mapRows() const;
    qreal viewportHeight() const { return height(); }
    qreal maximum() const { return qMax<qreal>(0, m_totalHeight - height()); }
    BridgeController *bridge() const;
    void wheelFrom(QWheelEvent *event) { wheelEvent(event); }

signals:
    void controllerChanged();
    void delegatesChanged();
    void colorsChanged();
    void unitsChanged();
    void zoomChanged();
    void resizingChanged();
    void restChanged();
    void positionChanged();
    void layoutChanged();
    void selectionStateChanged();
    void dropPathChanged();
    // Context menus are QML; these say which one, and where (atPointer: at the mouse)
    void photoMenuRequested(int index, const QString &path, qreal x, qreal y, bool atPointer);
    void folderMenuRequested(const QString &path, bool isRoot, bool collapsed, bool flattened,
                             qreal x, qreal y, bool atPointer);
    void emptyMenuRequested(qreal x, qreal y, bool atPointer);

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void updatePolish() override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;
    bool childMouseEventFilter(QQuickItem *item, QEvent *event) override;

private:
    struct Metrics {
        qreal zoom = 1;
        qreal cell = 180;
        int cardSize = 180;
        qreal captionRoom = 1;
        int captionHeight = 0;
        int cardPadding = 0;
        qreal gap = 10;
        int rowHeight = 0;        // a row of cards, the space below included
        int cardHeight = 0;       // card and caption
        int headerCardHeight = 0;
        int chipRowHeight = 0;
        int columns = 1;
    };
    struct Photo {
        int index;
        QString name;
        QString path;
        QString thumb;
    };
    struct Section {
        quint64 stamp = 0; // its content, from the core
        QString heading;
        QString folderPath;
        int directCount = 0;
        bool isRoot = false;
        // Subfolder chips as typed lists: thousands of them never become JavaScript objects
        QStringList chipNames;
        QStringList chipPaths;
        QList<bool> chipLoading;
        int sectionIndex = 0;
        bool collapsed = false;
        bool loading = false;
        bool flattened = false;
        // Its photos are numbered first .. first + count - 1. Their data is
        // streamed in after the section appears (see stream()); until then its
        // space is reserved and empty.
        int first = 0;
        int count = 0;
        bool loaded = false;
        int requested = 0; // how many of its thumbnails have been asked for
        // When it appeared and when its photos arrived (m_clock): what is new fades in
        qint64 bornAt = -1;
        qint64 loadedAt = -1;
        QVector<Photo> photos;
        // Layout, in content coordinates
        qreal headerY = 0;
        qreal headerHeight = 0;
        qreal photosY = 0;
        qreal end = 0;
        bool chips() const { return !collapsed && !chipNames.isEmpty(); }
    };
    struct Live {
        QQuickItem *item = nullptr;
        quint64 stamp = 0; // what it was filled with; 0 = nothing yet
    };
    struct Ease {
        bool running = false;
        qreal from = 0;
        qreal to = 0;
        qint64 start = 0;
    };
    // A point of the content that stays where it is on screen through a re-layout
    struct Anchor {
        bool valid = false;
        bool cursor = false;   // the cursor's item, wherever it is now
        // Anchored by folder and row, never by a photo's number: when folders arrive above
        // the view every later number shifts, but a folder stays where it is in the order
        int offset = -1;       // an item of the anchored row, as its place within the folder; -1 for the header
        QString folder;        // the folder the row (or header) belongs to
        qreal fraction = 0;    // how far down the row
        qreal viewY = 0;       // where on screen
    };

    Metrics metricsFor(qreal zoom, qreal factor, qreal width) const;
    qreal headerSpace(int sectionIndex, qreal zoom) const;
    void reload();
    // Where photo `index` is: (section, position), or (-1, -1)
    std::pair<int, int> locate(int index) const;
    // Fetches a section's photo data now; false if the core has moved on
    bool loadSection(int s);
    // Fetches photo data for a few milliseconds, nearest the view first
    void stream();
    QString photoPath(int index);
    void reloadLater();
    void layout();
    void place();
    // Returns the positions in `wanted` that got an item of their own just now
    QVector<int> assign(QHash<QString, Live> &live, QQmlComponent *component,
                        const QVector<std::pair<QString, QPointF>> &wanted, bool header,
                        const std::function<quint64(int)> &stampOf,
                        const std::function<void(QQuickItem *, int)> &fill);
    void fillHeader(QQuickItem *item, const Section &section);
    void refreshStates();
    // Asks for the thumbnails around the view while it is still
    void prefetch();
    QRectF cardRectOf(int index) const;
    bool onBadge(QPointF point, int index) const;
    // Only while the machine is short of memory: unloads the thumbnails of hidden
    // cards, farthest from the view first. They load again when the cards return.
    void relieveMemory();
    void placeOverlays();
    QQuickItem *createItem(QQmlComponent *component);

    // Geometry queries, in content coordinates
    QRectF cursorRect() const;
    QRectF sectionRect(const QString &folderPath) const;
    int sectionAt(qreal y) const;
    Anchor currentAnchor() const;
    Anchor anchorAt(qreal viewY) const;
    qreal anchorTarget(const Anchor &anchor) const;
    QPointF photoTopLeft(int sectionIndex, int i) const;
    // What is under a point of the grid: a photo index, or a header's section
    int photoAt(QPointF point) const;
    int headerAt(QPointF point) const;

    // Scrolling
    void apply(qreal y);
    void stopMotion();
    void showCursor();
    void holdCamera();
    // Where the camera wants to be for the focused item: the item in the middle
    qreal cameraFor(const QRectF &cursor) const;
    // PageUp / PageDown: the focus moves a viewful, measured on the layout
    void page(int direction, int mode);
    void smoothBy(qreal delta);
    void zoomWheel(QWheelEvent *event);
    void startAnim(Ease &ease, qreal from, qreal to);
    void setRest();
    void updateResizing();
    void requestFrames();
    void onFrame();

    // Rubber band
    void beginPress(QPointF point, Qt::KeyboardModifiers modifiers);
    bool movePress(QPointF point);
    void updateBand();
    void endBand();
    bool pressedOnSelection(QPointF point) const;

    QPointer<BridgeController> m_ctrl;
    QPointer<QQmlComponent> m_headerDelegate;
    QPointer<QQmlComponent> m_cursorDelegate;
    QPointer<QQmlComponent> m_dropDelegate;
    QPointer<QQmlComponent> m_bandDelegate;

    qreal m_gridUnit = 18;
    qreal m_smallSpacing = 4;
    qreal m_mediumSpacing = 6;
    qreal m_largeSpacing = 8;
    int m_animationDuration = 200;
    bool m_animate = true;

    qreal m_zoom = 1;
    qreal m_factor = 1;
    qreal m_restZoom = 1;
    qreal m_restFactor = 1;
    Metrics m_m;
    Metrics m_rest;
    int m_thumbSize = 256;
    bool m_gesture = false;
    bool m_wasResizing = false;
    qreal m_gestureAnchorY = -1;
    Ease m_zoomAnim;
    Ease m_factorAnim;
    QTimer m_wheelSettle;
    qreal m_wheelPending = 0;

    QVector<Section> m_sections;
    QHash<QString, int> m_sectionOf;             // folder -> section
    // Creating QML items is the costly part of placing: a few milliseconds' worth
    // per frame, the rest on the next
    QElapsedTimer m_createBudget;
    // Whenever the view last moved or its content changed: items are made ahead only
    // while it has been still for a moment
    QElapsedTimer m_motion;
    QColor m_background, m_alternate, m_highlight, m_textColor;
    qreal m_cornerRadius = 4;
    int m_hoverIndex = -1;    // the photo under the pointer
    int m_pressIndex = -1;    // the photo the press began on, and whether on its button
    bool m_pressBadge = false;
    bool m_releaseFar = false;
    int m_prefetchDim = 0;
    bool m_createDeferred = false;
    bool m_stale = false;
    bool m_reloadQueued = false;
    qreal m_totalHeight = 0;
    qreal m_laidWidth = -1;
    qreal m_laidZoom = -1;
    qreal m_laidFactor = -1;
    bool m_needLayout = true;
    bool m_placing = false;
    Anchor m_pendingAnchor;

    QQuickItem *m_content = nullptr;
    QHash<QString, Live> m_headers;
    // Items are made once, as their photo or folder streams into view, and stay:
    // out of view they are only hidden, with their thumbnail still loaded
    QHash<QString, Live> m_retired;
    QTimer m_memoryWatch;
    QTimer m_still; // fires when the view has stood still long enough to sharpen it
    QQuickItem *m_cursorItem = nullptr;
    QQuickItem *m_dropItem = nullptr;
    QQuickItem *m_bandItem = nullptr;
    QString m_dropPath;

    // Scrolling state
    qreal m_position = 0;
    qreal m_target = 0;
    bool m_following = false;
    // The camera belongs to the prime focus, through any change of the geometry,
    // until the user steers it (wheel, touchpad, minimap, a press in the view)
    bool m_follow = false;
    bool m_cameraHeld = false;
    // Where the focused item last sat in the view, and, after a prime-folder change, where
    // the new focus is to be put once it appears (-1: nowhere)
    qreal m_cursorViewY = -1;
    qreal m_carryViewY = -1;
    Momentum m_momentum;
    QElapsedTimer m_clock;
    qint64 m_lastFrame = -1;
    bool m_framesConnected = false;

    // Mouse press, rubber band
    bool m_pressed = false;
    bool m_banding = false;
    bool m_dragDecided = false;
    bool m_onSelection = false;
    Qt::KeyboardModifiers m_pressMods;
    QPointF m_pressPoint;     // grid coordinates
    QPointF m_pointer;        // grid coordinates
    QPointF m_bandStart;      // content coordinates
    QPointF m_bandEnd;
    int m_bandMode = 0;
    int m_bandLast = -1;
};

// The scrollbar minimap beside the grid. It is scene-graph geometry: the tiles are
// rebuilt when the layout changes, the small selection layer when the selection
// does; scrolling only moves the lens.
class PhotoMinimap : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(PhotoGrid *grid READ grid WRITE setGrid NOTIFY gridChanged FINAL)
    Q_PROPERTY(QColor highlightColor MEMBER m_highlight NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor textColor MEMBER m_text NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor neutralColor MEMBER m_neutral NOTIFY colorsChanged FINAL)
    Q_PROPERTY(qreal lensY READ lensY NOTIFY lensChanged FINAL)
    Q_PROPERTY(qreal lensHeight READ lensHeight NOTIFY lensChanged FINAL)
    Q_PROPERTY(bool lensVisible READ lensVisible NOTIFY lensChanged FINAL)
    Q_PROPERTY(bool pressed READ pressed NOTIFY pressedChanged FINAL)
    Q_PROPERTY(QString hoverHeading READ hoverHeading NOTIFY hoverChanged FINAL)
    Q_PROPERTY(qreal hoverY READ hoverY NOTIFY hoverChanged FINAL)

public:
    explicit PhotoMinimap(QQuickItem *parent = nullptr);

    PhotoGrid *grid() const { return m_grid; }
    void setGrid(PhotoGrid *grid);
    qreal lensY() const;
    qreal lensHeight() const;
    bool lensVisible() const { return m_grid && m_grid->maximum() > 0; }
    bool pressed() const { return m_pressed; }
    QString hoverHeading() const { return m_hoverHeading; }
    qreal hoverY() const { return m_hoverY; }


signals:
    void gridChanged();
    void colorsChanged();
    void lensChanged();
    void pressedChanged();
    void hoverChanged();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;

private:
    qreal mapScale() const;
    qreal lensTravel() const;
    qreal positionForLens(qreal lensY) const;
    void updateHover(qreal y);
    void repaintLater();
    void selectionLater();
    bool m_baseDirty = true;
    bool m_selectionDirty = true;

    QPointer<PhotoGrid> m_grid;
    QColor m_highlight;
    QColor m_text;
    QColor m_neutral;
    bool m_pressed = false;
    bool m_dragging = false;
    qreal m_grab = 0;
    qreal m_pressY = 0;
    QString m_hoverHeading;
    qreal m_hoverY = 0;
};
