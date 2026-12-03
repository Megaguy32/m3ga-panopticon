#include "navigation.h"

#include <QQmlEngine>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QAction>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>

#include <KActionCollection>

#include "bridge.h"

namespace {

bool flag(const QQuickItem *item, const char *name) {
    return item->property(name).toBool();
}

bool isTextInput(const QQuickItem *item) {
    return item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit");
}

bool isElement(const QQuickItem *item) {
    return item->inherits("QQuickAbstractButton") || item->inherits("QQuickSlider")
        || (isTextInput(item) && !flag(item, "readOnly")) || flag(item, "navTarget");
}

// Whether the item is, or sits inside, what the cursor is on.
bool underCursor(const QQuickItem *item) {
    for (; item; item = item->parentItem()) {
        if (flag(item, "navCursor")) {
            return true;
        }
    }
    return false;
}

QRectF sceneRect(const QQuickItem *item) {
    return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

// Reading order: whatever lies wholly above comes first, otherwise left to right.
bool readsBefore(const QQuickItem *a, const QQuickItem *b) {
    const QRectF ra = sceneRect(a);
    const QRectF rb = sceneRect(b);
    if (ra.bottom() <= rb.center().y()) {
        return true;
    }
    if (rb.bottom() <= ra.center().y()) {
        return false;
    }
    return ra.left() < rb.left();
}

} // namespace

KeyboardNavigator *KeyboardNavigator::create(QQmlEngine *, QJSEngine *) {
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

KeyboardNavigator::KeyboardNavigator(BridgeController *controller, QObject *parent)
    : QObject(parent), m_controller(controller) {
    s_instance = this;
    // A short delay keeps the tooltips from flashing during Alt+Arrow and friends.
    m_altDelay.setSingleShot(true);
    m_altDelay.setInterval(180);
    connect(&m_altDelay, &QTimer::timeout, this, &KeyboardNavigator::showAccelerators);
    QCoreApplication::instance()->installEventFilter(this);

    // Remember jumps between the folder tree, the main view and the text fields.
    connect(controller, &BridgeController::treeStateChanged, this, [this] {
        const bool tree = m_controller->treeFocused();
        if (tree != m_treeWasFocused) {
            if (!m_jumping) {
                remember({m_focus, m_treeWasFocused});
            }
            m_treeWasFocused = tree;
        }
    });
    auto textJump = [this] { remember(spot()); };
    connect(controller, &BridgeController::focusPathBarRequested, this, textJump);
    connect(controller, &BridgeController::focusSearchBarRequested, this, textJump);
    connect(this, &KeyboardNavigator::focusItemChanged, this, &KeyboardNavigator::mainFocusedChanged);
    connect(controller, &BridgeController::treeStateChanged, this, &KeyboardNavigator::mainFocusedChanged);
    connect(controller, &BridgeController::aggregatesStateChanged, this, &KeyboardNavigator::mainFocusedChanged);
    connect(controller, &BridgeController::pendingPathChanged, this, &KeyboardNavigator::mainFocusedChanged);

    // The prime cursor overrides Tab focus: once it moves elsewhere, the focus
    // ring goes and Tab starts again from the cursor.
    connect(controller, &BridgeController::selectionChanged, this, [this] {
        const std::pair<int, QString> now{m_controller->cursorPhotoIndex(), m_controller->cursorFolderPath()};
        const bool moved = now != m_cursor;
        m_cursor = now;
        if (moved) {
            QTimer::singleShot(0, this, [this] {
                // A field being typed in keeps the keyboard however the cursor moves under the filter
                const bool typing = m_focus && isTextInput(m_focus) && m_focus->hasActiveFocus();
                if (m_focus && !typing && !underCursor(m_focus) && m_controller->pendingPath().isEmpty()) {
                    clearFocus();
                }
            });
        }
    });
    // Alt+L and the arrows in breadcrumb mode move Tab focus along the crumbs.
    connect(controller, &BridgeController::pendingPathChanged, this, [this] {
        QTimer::singleShot(0, this, [this] {
            if (m_controller->pendingPath().isEmpty()) {
                return;
            }
            QList<QQuickItem *> buttons;
            collect(m_window->contentItem(), QRectF(QPointF(), QSizeF(m_window->size())), true, false, &buttons);
            for (QQuickItem *button : std::as_const(buttons)) {
                if (flag(button, "isCrumb") && flag(button, "navCursor")) {
                    setFocusItem(button);
                    return;
                }
            }
        });
    });
}

// A mnemonic must never swallow a configured Alt shortcut.
bool KeyboardNavigator::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::ShortcutOverride) {
        auto *key = static_cast<QKeyEvent *>(event);
        if ((key->modifiers() & Qt::AltModifier)
            && isBound(QKeyCombination(key->modifiers() & ~Qt::KeypadModifier, Qt::Key(key->key())))) {
            event->accept();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

bool KeyboardNavigator::isBound(const QKeyCombination &keys) const {
    const QList<QAction *> actions = m_controller->actionCollection()->actions();
    for (const QAction *action : actions) {
        const QList<QKeySequence> shortcuts = action->shortcuts();
        for (const QKeySequence &shortcut : shortcuts) {
            if (!shortcut.isEmpty() && shortcut[0] == keys) {
                return true;
            }
        }
    }
    return false;
}

void KeyboardNavigator::collect(
    QQuickItem *item, const QRectF &clip, bool everyButton, bool inContainer,
    QList<QQuickItem *> *out
) const {
    if (!item->isVisible() || !item->isEnabled()
        || (item->opacity() <= 0.0 && !flag(item, "navTarget"))) {
        return;
    }
    const bool sized = item->width() > 0 && item->height() > 0;
    const bool onScreen = sized && clip.contains(sceneRect(item).center());

    const bool list = flag(item, "navList");
    if (isElement(item) || (list && !everyButton)) {
        if (onScreen) {
            out->append(item);
        }
        return;
    }

    const bool view = flag(item, "navView");
    const bool container = !everyButton && onScreen
        && (flag(item, "navContainer") || view);
    const qsizetype start = out->size();

    QList<QQuickItem *> children;
    const QList<QQuickItem *> all = item->childItems();
    for (QQuickItem *child : all) {
        qsizetype at = children.size();
        while (at > 0 && readsBefore(child, children.at(at - 1))) {
            --at;
        }
        children.insert(at, child);
    }
    const QRectF childClip = item->clip() ? clip.intersected(sceneRect(item)) : clip;
    for (QQuickItem *child : std::as_const(children)) {
        collect(child, childClip, everyButton, inContainer || container, out);
    }

    if (container && (view || out->size() > start)) {
        out->insert(start, item);
    }
}

// ── Tab Traversal ────────────────────────────────────────────────────────────

void KeyboardNavigator::moveFocus(int step) {
    QList<QQuickItem *> stops;
    collect(m_window->contentItem(), QRectF(QPointF(), QSizeF(m_window->size())), false, false, &stops);
    if (stops.isEmpty()) {
        return;
    }
    auto named = [&stops](const QString &name) -> qsizetype {
        for (qsizetype i = 0; i < stops.size(); ++i) {
            if (stops.at(i)->objectName() == name) {
                return i;
            }
        }
        return -1;
    };
    const QString mainView = m_controller->viewMode() == QStringLiteral("viewer")
        ? QStringLiteral("photoViewerPage")
        : QStringLiteral("overviewPage");

    qsizetype at = stops.indexOf(m_focus.data());
    const bool inTree = m_focus ? (m_focus->objectName() == QStringLiteral("treeListView")
                                   || m_focus->objectName() == QStringLiteral("aggregateListView"))
                                : (m_controller->treeFocused() || m_controller->aggregatesFocused());
    // Tab leaves the folder tree and the aggregates pane for the main view.
    if (step > 0 && inTree && named(mainView) >= 0) {
        setFocusItem(stops.at(named(mainView)));
        return;
    }
    if (at < 0) {
        // Start from the widget that currently has the keyboard.
        at = named(m_controller->treeFocused()      ? QStringLiteral("treeListView")
                   : m_controller->aggregatesFocused() ? QStringLiteral("aggregateListView")
                                                       : mainView);
    }
    // Going forward from the view starts at whatever the cursor is on.
    const bool fromView = !m_focus || m_focus->objectName() == mainView;
    if (step > 0 && fromView && !m_controller->treeFocused() && !m_controller->aggregatesFocused()) {
        for (QQuickItem *stop : std::as_const(stops)) {
            if (stop != m_focus && underCursor(stop)) {
                setFocusItem(stop);
                return;
            }
        }
    }
    const qsizetype n = stops.size();
    const qsizetype next = at < 0 ? (step > 0 ? 0 : n - 1) : (at + step + n) % n;
    setFocusItem(stops.at(next));
}

void KeyboardNavigator::setFocusItem(QQuickItem *item) {
    const bool wasJumping = m_jumping;
    if (item && !wasJumping && item != m_focus) {
        remember(spot());
    }
    m_jumping = true;
    if (m_focus) {
        disconnect(m_focus, &QObject::destroyed, this, nullptr);
    }
    m_focus = item;
    if (item) {
        connect(item, &QObject::destroyed, this, &KeyboardNavigator::focusItemChanged);
        const QString name = item->objectName();
        m_controller->setTreeFocused(
            name == QStringLiteral("treeListView") || name == QStringLiteral("fileTreeSidebar")
        );
        m_controller->setAggregatesFocused(name == QStringLiteral("aggregateListView"));
        item->forceActiveFocus(Qt::TabFocusReason);
    }
    m_treeWasFocused = m_controller->treeFocused();
    m_jumping = wasJumping;
    emit focusItemChanged();
}

// The window exists only once the QML has loaded, after the navigator
void KeyboardNavigator::setWindow(QQuickWindow *window) {
    m_window = window;
    connect(window, &QWindow::widthChanged, this, &KeyboardNavigator::hideAccelerators);
    connect(window, &QWindow::heightChanged, this, &KeyboardNavigator::hideAccelerators);
    connect(window, &QWindow::activeChanged, this, &KeyboardNavigator::hideAccelerators);
    connect(window, &QQuickWindow::activeFocusItemChanged, this, &KeyboardNavigator::mainFocusedChanged);
    connect(window, &QQuickWindow::activeFocusItemChanged, this, &KeyboardNavigator::followActiveFocus);
    emit mainFocusedChanged();
}

// A text field that takes the keyboard by itself (Ctrl+L, /) becomes the place Tab goes on from;
// when the keyboard goes back to the view, Tab starts from the view again.
void KeyboardNavigator::followActiveFocus() {
    if (m_jumping || !m_window) {
        return;
    }
    QQuickItem *active = m_window->activeFocusItem();
    if (!active || active == m_focus.data()) {
        return;
    }
    if (isTextInput(active) && !flag(active, "readOnly") && isElement(active)) {
        if (m_focus) {
            disconnect(m_focus, &QObject::destroyed, this, nullptr);
        }
        m_focus = active;
        connect(active, &QObject::destroyed, this, &KeyboardNavigator::focusItemChanged);
        m_controller->setTreeFocused(false);
        m_treeWasFocused = false;
        emit focusItemChanged();
    } else if (m_focus && isTextInput(m_focus) && !m_focus->hasActiveFocus() && !isElement(active)) {
        clearFocus();
    }
}

bool KeyboardNavigator::mainFocused() const {
    if (!m_window) {
        return true;
    }
    if (m_controller->treeFocused() || m_controller->aggregatesFocused()
        || !m_controller->pendingPath().isEmpty()) {
        return false;
    }
    const QQuickItem *active = m_window->activeFocusItem();
    if (active && isTextInput(active) && !flag(active, "readOnly")) {
        return false;
    }
    if (!m_focus) {
        return true;
    }
    // Only the view element itself: on a widget inside it the cursor stays a shadow
    return flag(m_focus, "navView");
}

void KeyboardNavigator::focusMain() {
    if (m_focus) {
        remember(spot());
    }
    clearFocus();
    m_controller->setAggregatesFocused(false);
    m_window->setProperty("editingPath", false);
    if (auto *stage = m_window->findChild<QQuickItem *>(QStringLiteral("canvasStage"))) {
        stage->forceActiveFocus();
    }
    emit mainFocusedChanged();
}

void KeyboardNavigator::clearFocus() {
    if (!m_focus) {
        return;
    }
    const bool hadKeyboard = m_focus->hasActiveFocus();
    setFocusItem(nullptr);
    if (hadKeyboard) {
        if (auto *stage = m_window->findChild<QQuickItem *>(QStringLiteral("canvasStage"))) {
            stage->forceActiveFocus();
        }
    }
}

// ── Focus History ────────────────────────────────────────────────────────────

KeyboardNavigator::Spot KeyboardNavigator::spot() const {
    return {m_focus, m_controller->treeFocused()};
}

void KeyboardNavigator::remember(const Spot &where) {
    if (m_back.isEmpty() || !(m_back.last() == where)) {
        m_back.append(where);
    }
    if (m_back.size() > 50) {
        m_back.removeFirst();
    }
}

void KeyboardNavigator::focusBack() {
    const QQuickItem *active = m_window->activeFocusItem();
    const bool typing = active && isTextInput(active) && !flag(active, "readOnly");
    while (!m_back.isEmpty()) {
        const Spot target = m_back.takeLast();
        if (!typing && target == spot()) {
            continue;
        }
        m_jumping = true;
        m_window->setProperty("editingPath", false);
        if (target.item && target.item->isVisible()) {
            setFocusItem(target.item);
        } else {
            setFocusItem(nullptr);
            m_controller->setTreeFocused(target.tree);
            if (auto *stage = m_window->findChild<QQuickItem *>(QStringLiteral("canvasStage"))) {
                stage->forceActiveFocus();
            }
        }
        m_treeWasFocused = m_controller->treeFocused();
        m_jumping = false;
        return;
    }
}

// ── Activation ───────────────────────────────────────────────────────────────

void KeyboardNavigator::activate(QQuickItem *item) {
    if (isTextInput(item)) {
        setFocusItem(item);
        return;
    }
    // Click it for real, so that every kind of button behaves exactly as with the mouse.
    // Deferred because the click may destroy items while a key press is being handled.
    QTimer::singleShot(0, this, [this, target = QPointer<QQuickItem>(item)] {
        if (!target || !target->isVisible()) {
            return;
        }
        static QElapsedTimer clock;
        static quint64 stamp = 0;
        if (!clock.isValid()) {
            clock.start();
        }
        // Spaced out so repeated activations are never read as a double click.
        stamp = qMax(stamp + 10000, static_cast<quint64>(clock.elapsed()));

        const QPointF scene = sceneRect(target).center();
        const QPointF global = m_window->mapToGlobal(scene);
        QMouseEvent press(QEvent::MouseButtonPress, scene, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        press.setTimestamp(stamp);
        QCoreApplication::sendEvent(m_window, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, scene, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        release.setTimestamp(stamp + 1);
        QCoreApplication::sendEvent(m_window, &release);
    });
}

// ── Button Accelerators ──────────────────────────────────────────────────────

namespace {

// The accelerator Kirigami assigned to an item, if any.
QKeySequence mnemonicOf(const QQuickItem *item) {
    const QList<QObject *> children = item->findChildren<QObject *>(Qt::FindDirectChildrenOnly);
    for (const QObject *child : children) {
        if (QByteArrayView(child->metaObject()->className()).contains("MnemonicAttached")) {
            return child->property("sequence").value<QKeySequence>();
        }
    }
    return {};
}

} // namespace

void KeyboardNavigator::altPressed() {
    if (m_accelerators.isEmpty()) {
        m_altDelay.start();
    }
}

void KeyboardNavigator::altReleased() {
    hideAccelerators();
}

void KeyboardNavigator::showAccelerators() {
    QList<QQuickItem *> buttons;
    collect(m_window->contentItem(), QRectF(QPointF(), QSizeF(m_window->size())), true, false, &buttons);

    m_accelerators.clear();
    for (QQuickItem *button : std::as_const(buttons)) {
        // Buttons showing text already underline their accelerator.
        constexpr int iconOnly = 0; // AbstractButton.IconOnly
        if (!button->inherits("QQuickAbstractButton") || button->property("display").toInt() != iconOnly) {
            continue;
        }
        // A button bound to an Alt shortcut names its own letter.
        QString letter = button->property("accelerator").toString();
        if (letter.isEmpty()) {
            const QKeySequence keys = mnemonicOf(button);
            if (keys.isEmpty()) {
                continue;
            }
            letter = QString(QChar(static_cast<char16_t>(keys[0].key())).toLower());
        }
        const QRectF area = sceneRect(button);
        m_accelerators.append(QVariantMap{
            {QStringLiteral("letter"), letter},
            {QStringLiteral("x"), area.center().x()},
            {QStringLiteral("y"), area.bottom()},
        });
    }
    emit acceleratorsChanged();
}

void KeyboardNavigator::hideAccelerators() {
    m_altDelay.stop();
    if (!m_accelerators.isEmpty()) {
        m_accelerators.clear();
        emit acceleratorsChanged();
    }
}

bool KeyboardNavigator::focusAccelerated(int key) {
    QList<QQuickItem *> buttons;
    collect(m_window->contentItem(), QRectF(QPointF(), QSizeF(m_window->size())), true, false, &buttons);
    const QKeySequence wanted(QKeyCombination(Qt::AltModifier, Qt::Key(key)));
    for (QQuickItem *button : std::as_const(buttons)) {
        if (mnemonicOf(button) == wanted) {
            hideAccelerators();
            setFocusItem(button);
            return true;
        }
    }
    return false;
}

// ── Key Handling ─────────────────────────────────────────────────────────────

bool KeyboardNavigator::handleKey(const QKeyEvent *event) {
    const int key = event->key();
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    hideAccelerators(); // Alt was pressed as part of a combination

    // Dialogs, menus and the drawer keep Qt's own focus handling.
    if (m_window->property("modalOpen").toBool()) {
        return false;
    }
    if ((key == Qt::Key_Tab && mods == Qt::NoModifier)
        || (key == Qt::Key_Backtab && !(mods & ~Qt::ShiftModifier))) {
        moveFocus(key == Qt::Key_Tab ? 1 : -1);
        return true;
    }
    if (!m_focus || mods != Qt::NoModifier) {
        return false;
    }
    if (key == Qt::Key_Escape && !isTextInput(m_focus)) {
        clearFocus();
        return true;
    }
    const bool button = isElement(m_focus) && !isTextInput(m_focus)
        && !m_focus->inherits("QQuickSlider");
    if (button && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space)) {
        activate(m_focus);
        return true;
    }
    return false;
}
