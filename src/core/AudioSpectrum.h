#pragma once

#include <QList>
#include <QMutex>
#include <QObject>
#include <QThread>
#include <QtQmlIntegration>
#include <atomic>

class QQmlEngine;
class QJSEngine;

// Спектр того, что сейчас звучит (монитор аудиовыхода через PulseAudio/PipeWire).
// Работает только пока active = true (караоке открыто): закрыли — поток и захват
// остановлены, нагрузки ноль.
class AudioSpectrum : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Spectrum)
    QML_SINGLETON

    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    // Энергия низких частот 0…1 (сглаженная) — для «дыхания» обложки.
    Q_PROPERTY(qreal bass READ bass NOTIFY updated)
    // Общая громкость 0…1 (сглаженная).
    Q_PROPERTY(qreal level READ level NOTIFY updated)

public:
    static constexpr int kBands = 120;

    // Без значения по умолчанию: иначе QML создаёт свою копию вместо нашей (create()).
    explicit AudioSpectrum(QObject *parent);
    ~AudioSpectrum() override;

    static void setInstance(AudioSpectrum *instance);
    static AudioSpectrum *create(QQmlEngine *, QJSEngine *);
    static AudioSpectrum *instance() { return s_instance; }

    bool active() const { return m_active; }
    void setActive(bool active);
    qreal bass() const { return m_bass; }
    qreal level() const { return m_level; }
    // Последние значения полос 0…1 (низкие → высокие).
    const QList<float> &bands() const { return m_bands; }

signals:
    void activeChanged();
    void updated();

private:
    void run(); // в отдельном потоке
    void publish(const QList<float> &bands, float bass, float level);

    bool m_active = false;
    std::atomic_bool m_stop{false};
    QThread *m_thread = nullptr;

    QList<float> m_bands;
    qreal m_bass = 0;
    qreal m_level = 0;

    static AudioSpectrum *s_instance;
};
