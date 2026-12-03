#pragma once

#include <QList>
#include <QObject>
#include <QtQml/qqmlregistration.h>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include <utility>

class BridgeController;
class QKeyEvent;
class QQmlEngine;
class QJSEngine;

// Keyboard access to the widgets themselves:
//  * Tab / Shift+Tab walk the widget hierarchy depth-first: into a widget's
//    elements, then on to the parent's next sibling; Shift+Tab on a first child
//    returns to the parent.
//  * Buttons whose Kirigami accelerator is invisible (icon-only ones) show it in
//    a tooltip while Alt is held; Alt+Shift+<accelerator> focuses any of them.
//
// QML marks the hierarchy with these item properties:
//   navContainer  a widget with focusable elements inside it
//   navView       a container that is a stop of its own even when empty
//   navTarget     a focusable element that is not a standard control
//   navList       a list that is one Tab stop
class KeyboardNavigator : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(KeyNav)
    QML_SINGLETON

    Q_PROPERTY(QQuickItem *focusItem READ focusItem NOTIFY focusItemChanged FINAL)
    Q_PROPERTY(QVariantList accelerators READ accelerators NOTIFY acceleratorsChanged FINAL)
    // Whether the main view has the keyboard; its cursor is only a shadow otherwise
    Q_PROPERTY(bool mainFocused READ mainFocused NOTIFY mainFocusedChanged FINAL)

public:
    explicit KeyboardNavigator(BridgeController *controller, QObject *parent = nullptr);
    void setWindow(QQuickWindow *window);
    // The one instance, for QML
    static KeyboardNavigator *create(QQmlEngine *, QJSEngine *);
    static inline KeyboardNavigator *s_instance = nullptr;

    QQuickItem *focusItem() const { return m_focus; }
    QVariantList accelerators() const { return m_accelerators; }
    // Whether a configured shortcut starts with this key combination
    bool isBound(const QKeyCombination &keys) const;
    bool focusAccelerated(int key);

    bool mainFocused() const;
    void focusMain();

    // Returns true if the key press was consumed.
    bool handleKey(const QKeyEvent *event);
    void altPressed();
    void altReleased();
    // Returns to where the keyboard was before the last focus jump.
    void focusBack();
    void hideAccelerators();
    void clearFocus();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void focusItemChanged();
    void acceleratorsChanged();
    void mainFocusedChanged();

private:
    void showAccelerators();
    void collect(QQuickItem *item, const QRectF &clip, bool everyButton, bool inContainer,
                 QList<QQuickItem *> *out) const;
    // A place the keyboard can be: a focused element, or one of the views.
    struct Spot {
        QPointer<QQuickItem> item;
        bool tree = false;
        bool operator==(const Spot &other) const { return item == other.item && tree == other.tree; }
    };
    Spot spot() const;
    void remember(const Spot &spot);
    void moveFocus(int step);
    void setFocusItem(QQuickItem *item);
    void followActiveFocus();
    void activate(QQuickItem *item);

    QQuickWindow *m_window = nullptr;
    BridgeController *m_controller;
    QPointer<QQuickItem> m_focus;
    QVariantList m_accelerators;
    QTimer m_altDelay;
    QList<Spot> m_back;
    bool m_treeWasFocused = false;
    bool m_jumping = false;
    std::pair<int, QString> m_cursor;
};
