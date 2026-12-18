#include "core/SpectrumRing.h"

#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <algorithm>
#include <cmath>

#include "core/AudioSpectrum.h"

namespace {
// Отрезок с мягкими краями: 4 «рельса» вдоль отрезка (прозрачный–цветной–цветной–прозрачный).
struct Builder
{
    QList<QSGGeometry::ColoredPoint2D> v;
    QList<quint16> idx;

    void segment(QPointF a, QPointF b, qreal halfWidth, const QColor &c)
    {
        const QPointF d = b - a;
        const qreal len = std::hypot(d.x(), d.y());
        if (len < 1e-3 || c.alpha() == 0)
            return;
        const QPointF n(-d.y() / len, d.x() / len);
        const qreal core = std::max<qreal>(0.0, halfWidth - 0.5);
        const qreal edge = halfWidth + 0.7;
        // Цвет в premultiplied-виде; тонкие линии (тоньше пикселя) — прозрачнее.
        const qreal cover = std::min<qreal>(1.0, halfWidth * 2.0);
        const qreal af = c.alphaF() * cover;
        const auto r = uchar(c.redF() * af * 255), g = uchar(c.greenF() * af * 255),
                   bl = uchar(c.blueF() * af * 255), al = uchar(af * 255);
        const quint16 base = quint16(v.size());
        const qreal offs[4] = {-edge, -core, core, edge};
        for (const QPointF &p : {a, b}) {
            for (int i = 0; i < 4; ++i) {
                QSGGeometry::ColoredPoint2D pt;
                const bool solid = i == 1 || i == 2;
                pt.set(float(p.x() + n.x() * offs[i]), float(p.y() + n.y() * offs[i]),
                       solid ? r : 0, solid ? g : 0, solid ? bl : 0, solid ? al : 0);
                v.append(pt);
            }
        }
        for (int i = 0; i < 3; ++i) {
            const quint16 a0 = base + i, a1 = base + i + 1, b0 = base + 4 + i, b1 = base + 5 + i;
            idx << a0 << a1 << b0 << a1 << b1 << b0;
        }
    }

    // Дуга по окружности: от угла from на sweep радиан (0 — вверх, по часовой).
    void arc(QPointF c, qreal radius, qreal from, qreal sweep, qreal halfWidth, const QColor &col)
    {
        const int steps = std::max(2, int(std::abs(sweep) / (2 * M_PI) * 240));
        QPointF prev = c + QPointF(std::sin(from), -std::cos(from)) * radius;
        for (int i = 1; i <= steps; ++i) {
            const qreal t = from + sweep * i / steps;
            const QPointF p = c + QPointF(std::sin(t), -std::cos(t)) * radius;
            segment(prev, p, halfWidth, col);
            prev = p;
        }
    }
};
} // namespace

SpectrumRing::SpectrumRing(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    connect(this, &SpectrumRing::changed, this, &QQuickItem::update);
    if (AudioSpectrum *s = AudioSpectrum::instance())
        connect(s, &AudioSpectrum::updated, this, &QQuickItem::update);
}

QSGNode *SpectrumRing::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!node) {
        node = new QSGGeometryNode;
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
        auto *geom = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0, 0,
                                     QSGGeometry::UnsignedShortType);
        geom->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geom);
        node->setFlag(QSGNode::OwnsGeometry);
    }

    Builder b;
    const QPointF c(width() / 2, height() / 2);

    // Окружность и дуга прогресса.
    b.arc(c, m_radius, 0, 2 * M_PI, 0.6, m_trackColor);
    const qreal p = std::clamp(m_progress, 0.0, 1.0);
    if (p > 0)
        b.arc(c, m_radius, 0, 2 * M_PI * p, 1.6, m_arcColor);

    // Штрихи: 60 с каждой стороны, зеркально; каждый — пара соседних полос.
    static const QList<float> silent(AudioSpectrum::kBands, 0.f);
    const QList<float> &bands = AudioSpectrum::instance() ? AudioSpectrum::instance()->bands() : silent;
    const int half = AudioSpectrum::kBands / 2;
    const qreal r0 = m_radius + m_tickGap;
    for (int i = 0; i < half; ++i) {
        const float v = std::max(bands.value(2 * i), bands.value(2 * i + 1));
        const qreal len = 2.0 + m_tickLength * v;
        QColor col = m_tickColor;
        col.setAlphaF(col.alphaF() * (0.35 + 0.65 * v));
        const qreal angle = M_PI * (i + 0.5) / half; // от верха вниз по правой стороне
        for (const qreal a : {angle, -angle}) {
            const QPointF dir(std::sin(a), -std::cos(a));
            b.segment(c + dir * r0, c + dir * (r0 + len), 0.75, col);
        }
    }

    QSGGeometry *geom = node->geometry();
    geom->allocate(int(b.v.size()), int(b.idx.size()));
    std::copy(b.v.cbegin(), b.v.cend(), geom->vertexDataAsColoredPoint2D());
    std::copy(b.idx.cbegin(), b.idx.cend(), geom->indexDataAsUShort());
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}
