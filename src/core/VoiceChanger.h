#pragma once

#include <QObject>
#include <QThread>
#include <QtQmlIntegration>
#include <atomic>

class QQmlEngine;
class QJSEngine;

// «Slowed»-голос для голосового чата (Дота и т.п.): микрофон → ниже тон → эхо →
// виртуальный микрофон «Musictrol Voice». По-настоящему замедлить живую речь нельзя
// (она бы всё сильнее отставала), поэтому как в slowed + reverb: ниже тон и эхо.
//
// Включение: создаём в PulseAudio/PipeWire виртуальный выход и микрофон из него,
// делаем его микрофоном по умолчанию и переводим на него программы, которые уже
// слушают настоящий микрофон. Выключение — всё обратно, модули выгружаются.
// Если программа упала с включённым голосом — при следующем запуске всё чистится.
class VoiceChanger : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Voice)
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // Насколько ниже тон, в полутонах (0 … −12).
    Q_PROPERTY(qreal semitones READ semitones WRITE setSemitones NOTIFY settingsChanged)
    // Сколько эха, 0 … 1.
    Q_PROPERTY(qreal reverb READ reverb WRITE setReverb NOTIFY settingsChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)

public:
    // Без значения по умолчанию: иначе QML создаёт свою копию вместо нашей (create()).
    explicit VoiceChanger(QObject *parent);
    ~VoiceChanger() override;

    static void setInstance(VoiceChanger *instance);
    static VoiceChanger *create(QQmlEngine *, QJSEngine *);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    qreal semitones() const { return m_semitones; }
    void setSemitones(qreal s);
    qreal reverb() const { return m_reverb; }
    void setReverb(qreal r);
    QString errorText() const { return m_errorText; }

    Q_INVOKABLE void toggle() { setEnabled(!m_enabled); }

signals:
    void enabledChanged();
    void settingsChanged();
    void errorTextChanged();

private:
    bool start();
    void stop();
    void cleanupLeftovers();
    void moveCaptureStreams(const QString &from, const QString &to);
    void setError(const QString &text);
    void run(); // поток обработки

    bool m_enabled = false;
    std::atomic<double> m_semitones{-4.0};
    std::atomic<double> m_reverb{0.35};
    QString m_errorText;

    QString m_realMic;            // настоящий микрофон (вернём его при выключении)
    QList<int> m_modules;         // загруженные модули PulseAudio
    QThread *m_thread = nullptr;
    std::atomic_bool m_stop{false};

    static VoiceChanger *s_instance;
};
