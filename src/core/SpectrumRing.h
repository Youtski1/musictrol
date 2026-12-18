#pragma once

#include <QColor>
#include <QQuickItem>

// Кольцо «Орбиты»: тонкая окружность, дуга прогресса и штрихи спектра вокруг.
// Рисуется одним узлом scene graph (одна отрисовка на кадр), края сглажены.
// Штрихи симметричны: низкие частоты сверху, высокие снизу.
class SpectrumRing : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(qreal radius MEMBER m_radius NOTIFY changed)        // радиус окружности
    Q_PROPERTY(qreal tickGap MEMBER m_tickGap NOTIFY changed)                       // отступ штрихов от окружности
    Q_PROPERTY(qreal tickLength MEMBER m_tickLength NOTIFY changed)                 // макс. длина штриха
    Q_PROPERTY(qreal progress MEMBER m_progress NOTIFY changed)  // 0…1
    Q_PROPERTY(QColor trackColor MEMBER m_trackColor NOTIFY changed)
    Q_PROPERTY(QColor arcColor MEMBER m_arcColor NOTIFY changed)
    Q_PROPERTY(QColor tickColor MEMBER m_tickColor NOTIFY changed)

public:
    explicit SpectrumRing(QQuickItem *parent = nullptr);


signals:
    void changed();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;

private:
    qreal m_radius = 100;
    qreal m_tickGap = 8;
    qreal m_tickLength = 26;
    qreal m_progress = 0;
    QColor m_trackColor = QColor(255, 255, 255, 40);
    QColor m_arcColor = QColor(0xff, 0x2a, 0x36);
    QColor m_tickColor = QColor(255, 255, 255, 200);
};
