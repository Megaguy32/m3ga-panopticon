#include "cardlayer.h"
#include "profile.h"
#include "thumbservice.h"

#include <QFontMetricsF>
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGOpacityNode>
#include <QSGSimpleTextureNode>
#include <QSGTextNode>
#include <QSGTexture>
#include <QSGVertexColorMaterial>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kWarmTexturesPerFrame = 14; // cards outside the view; those in view are never held back
constexpr int kWarmTextsPerFrame = 60;
constexpr int kKeepDetails = 1600;
constexpr int kSharpPerFrame = 4;            // uncompressed uploads: a few per frame
constexpr qsizetype kSharpBytes = 96 << 20;  // of sharp pictures on the GPU

using Vertex = QSGGeometry::ColoredPoint2D;

// A colour as the vertex material wants it: premultiplied by its alpha
struct Rgba {
    uchar r, g, b, a;
};

Rgba premultiplied(const QColor &c, qreal alpha) {
    const qreal a = std::clamp(c.alphaF() * alpha, 0.0, 1.0);
    return {uchar(std::lround(c.redF() * a * 255)), uchar(std::lround(c.greenF() * a * 255)),
            uchar(std::lround(c.blueF() * a * 255)), uchar(std::lround(a * 255))};
}

QColor mix(const QColor &base, const QColor &over, qreal amount) {
    return QColor::fromRgbF(base.redF() * (1 - amount) + over.redF() * amount,
                            base.greenF() * (1 - amount) + over.greenF() * amount,
                            base.blueF() * (1 - amount) + over.blueF() * amount, base.alphaF());
}

// A filled rounded rectangle as a fan of triangles around its centre
void addRounded(QVector<Vertex> &out, const QRectF &r, qreal radius, Rgba c) {
    if (r.width() <= 0 || r.height() <= 0 || c.a == 0) {
        return;
    }
    radius = std::min({radius, r.width() / 2, r.height() / 2});
    constexpr int segments = 5;
    QVector<QPointF> ring;
    ring.reserve(4 * (segments + 1));
    // Round the outline clockwise: top right, bottom right, bottom left, top left
    const QPointF corners[4] = {{r.right() - radius, r.top() + radius},
                                {r.right() - radius, r.bottom() - radius},
                                {r.left() + radius, r.bottom() - radius},
                                {r.left() + radius, r.top() + radius}};
    for (int k = 0; k < 4; ++k) {
        for (int i = 0; i <= segments; ++i) {
            const qreal a = (k * 90 - 90 + 90.0 * i / segments) * M_PI / 180.0;
            ring.append(corners[k] + QPointF(std::cos(a), std::sin(a)) * radius);
        }
    }
    const QPointF centre = r.center();
    auto push = [&](QPointF p) {
        Vertex v;
        v.set(float(p.x()), float(p.y()), c.r, c.g, c.b, c.a);
        out.append(v);
    };
    for (int i = 0; i < ring.size(); ++i) {
        push(centre);
        push(ring[i]);
        push(ring[(i + 1) % ring.size()]);
    }
}

void fillGeometry(QSGGeometryNode *node, const QVector<Vertex> &vertices) {
    QSGGeometry *g = node->geometry();
    g->allocate(int(vertices.size()));
    if (!vertices.isEmpty()) {
        std::memcpy(g->vertexData(), vertices.constData(), size_t(vertices.size()) * sizeof(Vertex));
    }
    node->markDirty(QSGNode::DirtyGeometry);
}

QSGGeometryNode *makeGeometryNode() {
    auto *node = new QSGGeometryNode;
    auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
    geometry->setDrawingMode(QSGGeometry::DrawTriangles);
    node->setGeometry(geometry);
    node->setFlag(QSGNode::OwnsGeometry);
    auto *material = new QSGVertexColorMaterial;
    node->setMaterial(material);
    node->setFlag(QSGNode::OwnsMaterial);
    return node;
}

} // namespace

// What is kept for a card that has been drawn: its picture's texture and its name's text
struct CardLayer::Detail {
    QSGOpacityNode *opacity = nullptr;
    QSGSimpleTextureNode *image = nullptr;
    QSGTexture *texture = nullptr;
    QSize textureSize;
    int textureDim = 0;
    QSGTexture *sharp = nullptr;
    QSize sharpSize;
    int sharpDim = 0;
    qsizetype *sharpBytes = nullptr; // the layer's total
    QSGTextNode *text = nullptr;
    QString textKey;
    QSGTextNode *badgeText = nullptr;
    bool badgeSelected = false;
    quint64 lastUsed = 0;

    ~Detail() {
        delete badgeText;
        delete text;
        delete image;
        delete opacity;
        delete texture;
        forgetSharp();
    }

    void forgetSharp() {
        if (sharp) {
            *sharpBytes -= qsizetype(sharpSize.width()) * sharpSize.height() * 4;
            delete sharp;
            sharp = nullptr;
        }
    }
};

CardLayer::CardLayer(QQuickWindow *window, ThumbService *thumbs) : m_window(window), m_thumbs(thumbs) {
    m_back = makeGeometryNode();
    m_details = new QSGNode;
    m_badges = makeGeometryNode();
    m_badgeTexts = new QSGNode;
    appendChildNode(m_back);
    appendChildNode(m_details);
    appendChildNode(m_badges);
    appendChildNode(m_badgeTexts);
}

CardLayer::~CardLayer() {
    clearGroup(m_details);
    clearGroup(m_badgeTexts);
    qDeleteAll(m_detail);
}

void CardLayer::clearGroup(QSGNode *group) {
    while (QSGNode *child = group->firstChild()) {
        group->removeChildNode(child);
    }
}

CardLayer::Detail *CardLayer::detailFor(const QString &key) {
    Detail *&d = m_detail[key];
    if (!d) {
        d = new Detail;
        d->opacity = new QSGOpacityNode;
        d->opacity->setFlag(QSGNode::OwnedByParent, false);
        d->image = new QSGSimpleTextureNode;
        d->image->setFlag(QSGNode::OwnedByParent, false);
        d->opacity->appendChildNode(d->image);
    }
    return d;
}

CardLayer::Detail *CardLayer::ready(const CardDraw &card, const CardStyle &style, bool limited, int &textures,
                                    int &texts, bool &more) {
    Detail *d = detailFor(card.thumbKey.isEmpty() ? card.name : card.thumbKey);
    d->lastUsed = m_frame;
    // The picture
    // (also after a zoom, which asks for another size: the old one stays until that is there)
    if (!card.thumbKey.isEmpty() && (!d->texture || d->textureDim != style.thumbDim)) {
        if (!limited || textures < kWarmTexturesPerFrame) {
            QSize size;
            if (QSGTexture *t = m_thumbs->makeTexture(card.thumbPath, style.thumbDim, m_window, &size)) {
                d->image->setTexture(t);
                d->image->setOwnsTexture(false);
                delete d->texture;
                d->texture = t;
                d->textureSize = size;
                d->textureDim = style.thumbDim;
                ++textures;
            } else {
                m_missing.append({card.priority, card.thumbPath});
            }
        } else {
            more = true;
        }
    }
    // The name
    if (style.captionRoom > 0 && !card.name.isEmpty()) {
        const bool bold = card.selected || card.current;
        const qreal textWidth = style.restCard - 2 * style.margin;
        const QString key = card.name + QLatin1Char('|') + (bold ? 'b' : 'n') + QString::number(int(textWidth));
        if (d->text && d->textKey != key) {
            delete d->text;
            d->text = nullptr;
        }
        if (!d->text && (!limited || texts < kWarmTextsPerFrame)) {
            QFont font = style.font;
            font.setBold(bold);
            const QFontMetricsF fm(font);
            const QString shown = fm.elidedText(card.name, Qt::ElideMiddle, textWidth);
            QTextLayout layout(shown, font);
            layout.beginLayout();
            QTextLine line = layout.createLine();
            line.setLineWidth(textWidth);
            const qreal x = style.margin + (textWidth - line.naturalTextWidth()) / 2;
            const qreal y = style.restCard + (style.restCaption - fm.height()) / 2;
            line.setPosition(QPointF(x, y));
            layout.endLayout();
            d->text = m_window->createTextNode();
            d->text->setFlag(QSGNode::OwnedByParent, false);
            d->text->setColor(style.text);
            d->text->setRenderType(QSGTextNode::QtRendering);
            d->text->addTextLayout(QPointF(0, 0), &layout);
            d->textKey = key;
            ++texts;
        } else if (!d->text) {
            more = true;
        }
    }
    return d;
}

void CardLayer::sharpen(const CardDraw &card, const CardStyle &style, Detail *d, int &uploads, bool &more) {
    if (!card.sharp || style.sharpDim <= 0 || !d->texture || (d->sharp && d->sharpDim == style.sharpDim)) {
        return;
    }
    // A picture smaller than its place is shown as it is
    if (std::max(d->textureSize.width(), d->textureSize.height()) < style.sharpDim - 3) {
        return;
    }
    if (uploads >= kSharpPerFrame) {
        more = true;
        return;
    }
    QSize size;
    if (QSGTexture *t = m_thumbs->makeTexture(card.thumbPath, -style.sharpDim, m_window, &size)) {
        d->image->setTexture(d->texture); // not the one about to go
        d->forgetSharp();
        d->sharp = t;
        d->sharpSize = size;
        d->sharpDim = style.sharpDim;
        d->sharpBytes = &m_sharpBytes;
        m_sharpBytes += qsizetype(size.width()) * size.height() * 4;
        ++uploads;
    } else {
        m_blurred.append({card.priority, card.thumbPath});
    }
}

void CardLayer::dropSharp() {
    if (m_sharpBytes <= kSharpBytes) {
        return;
    }
    QVector<Detail *> idle;
    for (Detail *d : std::as_const(m_detail)) {
        if (d->sharp && d->lastUsed != m_frame) {
            idle.append(d);
        }
    }
    std::sort(idle.begin(), idle.end(), [](const Detail *a, const Detail *b) { return a->lastUsed < b->lastUsed; });
    for (Detail *d : std::as_const(idle)) {
        if (m_sharpBytes <= kSharpBytes) {
            break;
        }
        d->image->setTexture(d->texture);
        d->forgetSharp();
    }
}

bool CardLayer::update(const QVector<CardDraw> &cards, const CardStyle &style, qreal scroll) {
    PANO_PROFILE("cards: build scene graph");
    ++m_frame;
    QMatrix4x4 m;
    m.translate(0, float(-std::round(scroll)));
    setMatrix(m);
    markDirty(QSGNode::DirtyMatrix);

    // Nothing from the last frame stays attached: the nodes are reused, not the tree
    clearGroup(m_details);
    clearGroup(m_badgeTexts);
    for (Detail *d : std::as_const(m_detail)) {
        if (d->text && d->text->parent()) {
            d->opacity->removeChildNode(d->text);
        }
    }

    m_missing.clear();
    m_blurred.clear();
    int sharpUploads = 0;
    QVector<Vertex> back;
    QVector<Vertex> badges;
    back.reserve(cards.size() * 180);
    bool more = false;
    int warmTextures = 0;
    int warmTexts = 0;
    const qreal radius = style.cornerRadius;
    const QColor wellColor(0x16, 0x18, 0x1d);

    for (const CardDraw &card : cards) {
        const QRectF r = card.rect;
        if (card.warm) {
            if (card.detail > 0 && !card.thumbKey.isEmpty()) {
                Detail *d = ready(card, style, true, warmTextures, warmTexts, more);
                sharpen(card, style, d, sharpUploads, more);
            }
            continue;
        }
        // Frame: border, fill, and the well the picture sits in
        const QColor fill = card.selected ? mix(style.background, style.highlight, 0.24)
                                          : (card.hovered ? style.alternate : style.background);
        QColor border = card.selected ? style.highlight
                                      : (card.hovered ? QColor(style.highlight.red(), style.highlight.green(),
                                                               style.highlight.blue(), 115)
                                                      : QColor(style.text.red(), style.text.green(),
                                                               style.text.blue(), 41));
        const qreal bw = card.selected ? 2 : 1;
        addRounded(back, r, radius, premultiplied(border, card.frame));
        addRounded(back, r.adjusted(bw, bw, -bw, -bw), std::max<qreal>(0, radius - bw), premultiplied(fill, card.frame));
        const qreal pad = style.padding * style.scale;
        const QRectF well(r.left() + pad, r.top() + pad, r.width() - 2 * pad, r.width() - 2 * pad);
        addRounded(back, well, std::max<qreal>(2, radius - 2), premultiplied(wellColor, card.frame));

        if (card.detail <= 0 || (card.thumbKey.isEmpty() && card.name.isEmpty())) {
            continue;
        }
        Detail *d = ready(card, style, false, warmTextures, warmTexts, more);
        d->opacity->setOpacity(card.detail);

        // The picture
        sharpen(card, style, d, sharpUploads, more);
        if (d->texture) {
            const QRectF area = well.adjusted(2, 2, -2, -2);
            const bool sharp = d->sharp && d->sharpDim == style.sharpDim;
            QSGTexture *shown = sharp ? d->sharp : d->texture;
            if (d->image->texture() != shown) {
                d->image->setTexture(shown);
            }
            const QSizeF fit = sharp ? QSizeF(d->sharpSize) / style.pixelRatio
                                     : QSizeF(d->textureSize).scaled(area.size(), Qt::KeepAspectRatio);
            QRectF at(QPointF(0, 0), fit);
            at.moveCenter(area.center());
            if (sharp) {
                // One texel to one screen pixel, so also starting on one
                const QPointF shift = style.origin - QPointF(0, std::round(scroll));
                const QPointF on = (at.topLeft() + shift) * style.pixelRatio;
                at.moveTopLeft(QPointF(std::round(on.x()), std::round(on.y())) / style.pixelRatio - shift);
            } else {
                at = QRectF(std::round(at.x()), std::round(at.y()), std::round(at.width()), std::round(at.height()));
            }
            d->image->setRect(at);
            // Pictures smaller than their place are enlarged pixel-exactly
            d->image->setFiltering(!sharp && d->textureSize.width() < at.width() - 1 ? QSGTexture::Nearest
                                                                                    : QSGTexture::Linear);
            if (!d->image->parent()) {
                d->opacity->appendChildNode(d->image);
            }
            d->image->markDirty(QSGNode::DirtyGeometry);
        } else if (d->image->parent()) {
            d->opacity->removeChildNode(d->image);
        }

        // The name
        if (style.captionRoom > 0 && !card.name.isEmpty()) {
            if (d->text) {
                QMatrix4x4 tm;
                tm.translate(float(r.left()), float(r.top()));
                tm.scale(float(style.scale));
                d->text->setMatrix(tm);
                d->text->markDirty(QSGNode::DirtyMatrix);
                d->opacity->appendChildNode(d->text);
            }
        }
        if (!d->opacity->parent()) {
            m_details->appendChildNode(d->opacity);
        }

        // The + / − button in the card's corner
        if (card.badge && style.badgesFit) {
            const qreal size = 24 * style.scale;
            const QRectF circle(r.left() + 8 * style.scale, r.top() + 8 * style.scale, size, size);
            addRounded(badges, circle, size / 2, premultiplied(QColor(255, 255, 255, 184), card.detail));
            addRounded(badges, circle.adjusted(1.5, 1.5, -1.5, -1.5), size / 2,
                       premultiplied(card.selected ? style.highlight : QColor(26, 31, 38, 217), card.detail));
            if (!d->badgeText || d->badgeSelected != card.selected) {
                delete d->badgeText;
                QFont f = style.font;
                f.setBold(true);
                f.setPixelSize(int(std::lround(15 * style.scale)));
                const QString sign = card.selected ? QStringLiteral("−") : QStringLiteral("+");
                QTextLayout layout(sign, f);
                layout.beginLayout();
                QTextLine line = layout.createLine();
                line.setLineWidth(size);
                const QFontMetricsF fm(f);
                line.setPosition(QPointF((size - fm.horizontalAdvance(sign)) / 2, (size - fm.height()) / 2));
                layout.endLayout();
                d->badgeText = m_window->createTextNode();
                d->badgeText->setFlag(QSGNode::OwnedByParent, false);
                d->badgeText->setColor(Qt::white);
                d->badgeText->setRenderType(QSGTextNode::QtRendering);
                d->badgeText->addTextLayout(QPointF(0, 0), &layout);
                d->badgeSelected = card.selected;
            }
            QMatrix4x4 bm;
            bm.translate(float(circle.left()), float(circle.top()));
            d->badgeText->setMatrix(bm);
            d->badgeText->markDirty(QSGNode::DirtyMatrix);
            m_badgeTexts->appendChildNode(d->badgeText);
        }
        if (card.frame < 1 || card.detail < 1) {
            more = true;
        }
    }
    fillGeometry(m_back, back);
    fillGeometry(m_badges, badges);
    // The thumbnails these cards still lack, most urgent first: the view's own queue
    std::sort(m_missing.begin(), m_missing.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    QVector<ThumbService::Want> wanted;
    wanted.reserve(m_missing.size());
    for (const auto &m : std::as_const(m_missing)) {
        wanted.append({m.second, style.thumbDim});
    }
    // Sharp pictures only after every card has one
    std::sort(m_blurred.begin(), m_blurred.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &m : std::as_const(m_blurred)) {
        wanted.append({m.second, -style.sharpDim});
    }
    dropSharp();
    m_thumbs->wantNow(wanted);
    trim(style.releaseFar);
    return more;
}

// Cards far from anything being looked at give back their textures and text
void CardLayer::trim(bool everythingUnused) {
    if (!everythingUnused && m_detail.size() <= kKeepDetails) {
        return;
    }
    for (auto it = m_detail.begin(); it != m_detail.end();) {
        if ((everythingUnused || (*it)->lastUsed + 30 < m_frame) && !(*it)->opacity->parent()) {
            delete *it;
            it = m_detail.erase(it);
        } else {
            ++it;
        }
    }
}
