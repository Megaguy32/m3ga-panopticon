#pragma once

// The photo cards, drawn straight into Qt Quick's scene graph: no QML item exists for any
// photo. Every frame the grid describes the cards in view; this layer turns them into
//   - one batch of coloured geometry for all the card frames, borders and wells,
//   - a texture node and a text node for each card that has details,
//   - one more batch for the selection badges,
// reusing the textures and the laid-out text of cards it has drawn before. Scrolling moves
// one transform; nothing is created or destroyed per card while a view is being looked at.

#include <QColor>
#include <QFont>
#include <QHash>
#include <QRectF>
#include <QSGTransformNode>
#include <QString>
#include <QVector>

class QQuickWindow;
class QSGGeometryNode;
class QSGOpacityNode;
class QSGSimpleTextureNode;
class QSGTextNode;
class QSGTexture;
class ThumbService;

struct CardDraw {
    QRectF rect;          // the whole card, in content coordinates, at the live size
    QString name;         // empty until the folder's photos are known
    QString thumbKey;     // identifies the picture, revisions included; empty = none yet
    QString thumbPath;    // the file the thumbnail is decoded from
    int priority = 0;     // how soon its thumbnail is wanted
    bool selected = false;
    bool current = false;
    bool hovered = false;
    bool badge = false;   // show the + / − selection button
    qreal frame = 1;      // 0..1: how far the empty card has faded in
    qreal detail = 0;     // 0..1: how far its name and picture have faded in
    // Outside the view: not drawn, only made ready (texture, text) in idle frames, so that
    // scrolling to it finds it complete
    bool warm = false;
    // In or near a view that is standing still: worth its sharp picture
    bool sharp = false;
};

struct CardStyle {
    QColor background;
    QColor alternate;
    QColor highlight;
    QColor text;
    qreal cornerRadius = 4;
    qreal padding = 4;       // around the picture well, at rest size
    qreal restCard = 180;    // the card's size at rest
    qreal restCaption = 24;  // the caption's height at rest
    qreal scale = 1;         // live size / rest size: text is laid out at rest and scaled
    qreal captionRoom = 1;   // 0 hides captions (cards too small to hold them)
    qreal margin = 6;        // beside the caption, at rest size
    QFont font;              // caption font at rest size
    int thumbDim = 256;      // the thumbnail size asked for
    int sharpDim = 0;        // the pixels a picture covers on screen; 0 while that is changing
    qreal pixelRatio = 1;    // screen pixels to a unit
    QPointF origin;          // the grid's corner in the window, to put sharp pictures on whole pixels
    bool badgesFit = true;
    bool releaseFar = false; // memory is short: let go of what is not in view
};

class CardLayer : public QSGTransformNode {
public:
    CardLayer(QQuickWindow *window, ThumbService *thumbs);
    ~CardLayer() override;

    // Rebuilds the nodes for `cards`; `scroll` is the content's offset. True while more
    // frames are needed (textures or text still being made, fades running).
    bool update(const QVector<CardDraw> &cards, const CardStyle &style, qreal scroll);

private:
    struct Detail;
    Detail *detailFor(const QString &key);
    // The card's texture and name text, made if they are not yet. Those of cards outside the
    // view (limited) are made a few per frame; those in view all at once.
    Detail *ready(const CardDraw &card, const CardStyle &style, bool limited, int &textures, int &texts, bool &more);
    // The picture at exactly its size on screen, for a card that is being looked at
    void sharpen(const CardDraw &card, const CardStyle &style, Detail *d, int &uploads, bool &more);
    void dropSharp(); // gives back the sharp textures that have not been drawn for longest
    void clearGroup(QSGNode *group);
    void trim(bool everythingUnused);

    QQuickWindow *m_window;
    ThumbService *m_thumbs;
    QSGGeometryNode *m_back = nullptr;
    QSGNode *m_details = nullptr;
    QSGGeometryNode *m_badges = nullptr;
    QSGNode *m_badgeTexts = nullptr;
    QHash<QString, Detail *> m_detail;
    quint64 m_frame = 0;
    QVector<std::pair<int, QString>> m_missing; // priority, file: cards without a texture yet
    QVector<std::pair<int, QString>> m_blurred; // the same for sharp pictures
    qsizetype m_sharpBytes = 0;
};
