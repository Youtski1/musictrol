#include "core/VoiceChanger.h"

#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlEngine>
#include <QSettings>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <pulse/error.h>
#include <pulse/simple.h>
#include <rubberband/RubberBandLiveShifter.h>

VoiceChanger *VoiceChanger::s_instance = nullptr;

namespace {
constexpr int kRate = 48000;
const QString kSinkName = QStringLiteral("musictrol_voice_out");
const QString kSourceName = QStringLiteral("musictrol_voice");

// pactl с аргументами; пустая строка и ok=false — ошибка.
QString pactl(const QStringList &args, bool *ok = nullptr)
{
    QProcess p;
    p.start(QStringLiteral("pactl"), args);
    const bool done = p.waitForFinished(3000);
    if (ok)
        *ok = done && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

QJsonArray pactlJson(const QString &what)
{
    return QJsonDocument::fromJson(pactl({QStringLiteral("-f"), QStringLiteral("json"), QStringLiteral("list"), what}).toUtf8()).array();
}

// Эхо как у slowed + reverb: упрощённый Freeverb (8 гребёнчатых + 4 всепропускающих фильтра).
class Reverb
{
public:
    Reverb()
    {
        static constexpr std::array<int, 8> combs{1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
        static constexpr std::array<int, 4> allpasses{556, 441, 341, 225};
        const double k = double(kRate) / 44100.0; // настройки Freeverb даны для 44,1 кГц
        for (size_t i = 0; i < combs.size(); ++i)
            m_comb[i].buf.assign(size_t(combs[i] * k), 0.f);
        for (size_t i = 0; i < allpasses.size(); ++i)
            m_allpass[i].buf.assign(size_t(allpasses[i] * k), 0.f);
    }

    float process(float in, float amount)
    {
        if (amount <= 0.001f)
            return in;
        const float room = 0.80f + 0.12f * amount; // больше эха — длиннее «хвост»
        const float damp = 0.35f;
        const float x = in * 0.015f;
        float out = 0;
        for (auto &c : m_comb) {
            float &s = c.buf[c.pos];
            const float y = s;
            c.store = y * (1 - damp) + c.store * damp;
            s = x + c.store * room;
            if (++c.pos >= c.buf.size())
                c.pos = 0;
            out += y;
        }
        for (auto &a : m_allpass) {
            float &s = a.buf[a.pos];
            const float y = s - out;
            s = out + s * 0.5f;
            if (++a.pos >= a.buf.size())
                a.pos = 0;
            out = y;
        }
        const float wet = out * 3.0f * amount;
        return in * (1.0f - 0.35f * amount) + wet;
    }

private:
    struct Line
    {
        std::vector<float> buf;
        size_t pos = 0;
        float store = 0;
    };
    std::array<Line, 8> m_comb;
    std::array<Line, 4> m_allpass;
};
} // namespace

VoiceChanger::VoiceChanger(QObject *parent)
    : QObject(parent)
{
    QSettings s;
    m_semitones = s.value(QStringLiteral("Voice/semitones"), -4.0).toDouble();
    m_reverb = s.value(QStringLiteral("Voice/reverb"), 0.35).toDouble();
    cleanupLeftovers();
}

VoiceChanger::~VoiceChanger()
{
    setEnabled(false);
    if (s_instance == this)
        s_instance = nullptr;
}

void VoiceChanger::setInstance(VoiceChanger *instance)
{
    s_instance = instance;
}

VoiceChanger *VoiceChanger::create(QQmlEngine *, QJSEngine *)
{
    Q_ASSERT(s_instance);
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

void VoiceChanger::setSemitones(qreal st)
{
    st = std::clamp(st, -12.0, 0.0);
    if (qFuzzyCompare(st + 100, m_semitones + 100))
        return;
    m_semitones = st;
    QSettings().setValue(QStringLiteral("Voice/semitones"), st);
    emit settingsChanged();
}

void VoiceChanger::setReverb(qreal r)
{
    r = std::clamp(r, 0.0, 1.0);
    if (qFuzzyCompare(r + 100, m_reverb + 100))
        return;
    m_reverb = r;
    QSettings().setValue(QStringLiteral("Voice/reverb"), r);
    emit settingsChanged();
}

void VoiceChanger::setError(const QString &text)
{
    if (m_errorText == text)
        return;
    m_errorText = text;
    emit errorTextChanged();
}

void VoiceChanger::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    if (on) {
        if (!start()) {
            stop(); // убрать то, что успели создать
            return;
        }
        setError({});
    } else {
        stop();
    }
    m_enabled = on;
    emit enabledChanged();
}

// Остатки после аварийного выхода: наши модули и наш микрофон по умолчанию.
void VoiceChanger::cleanupLeftovers()
{
    const QString saved = QSettings().value(QStringLiteral("Voice/realMic")).toString();
    if (!saved.isEmpty() && pactl({QStringLiteral("get-default-source")}) == kSourceName)
        pactl({QStringLiteral("set-default-source"), saved});
    for (const QJsonValue &v : pactlJson(QStringLiteral("modules"))) {
        const QJsonObject m = v.toObject();
        if (m.value(QLatin1String("argument")).toString().contains(QLatin1String("musictrol_voice")))
            pactl({QStringLiteral("unload-module"), QString::number(m.value(QLatin1String("index")).toInt())});
    }
    QSettings().remove(QStringLiteral("Voice/realMic"));
}

// Перевести программы, которые слушают микрофон from, на микрофон to (кроме нас самих).
void VoiceChanger::moveCaptureStreams(const QString &from, const QString &to)
{
    int fromIndex = -1;
    for (const QJsonValue &v : pactlJson(QStringLiteral("sources"))) {
        const QJsonObject s = v.toObject();
        if (s.value(QLatin1String("name")).toString() == from)
            fromIndex = s.value(QLatin1String("index")).toInt();
    }
    if (fromIndex < 0)
        return;
    for (const QJsonValue &v : pactlJson(QStringLiteral("source-outputs"))) {
        const QJsonObject o = v.toObject();
        if (o.value(QLatin1String("source")).toInt() != fromIndex)
            continue;
        const QJsonObject props = o.value(QLatin1String("properties")).toObject();
        if (props.value(QLatin1String("application.name")).toString() == QLatin1String("Musictrol"))
            continue;
        pactl({QStringLiteral("move-source-output"), QString::number(o.value(QLatin1String("index")).toInt()), to});
    }
}

bool VoiceChanger::start()
{
    bool ok = false;
    m_realMic = pactl({QStringLiteral("get-default-source")}, &ok);
    if (!ok || m_realMic.isEmpty()) {
        setError(tr("Не удалось найти микрофон (pactl)"));
        return false;
    }
    QSettings().setValue(QStringLiteral("Voice/realMic"), m_realMic);

    // Виртуальный выход (сюда пишем обработанный голос) и микрофон из него.
    const QString sinkModule = pactl({QStringLiteral("load-module"), QStringLiteral("module-null-sink"),
                                      QStringLiteral("sink_name=") + kSinkName,
                                      QStringLiteral("sink_properties=device.description=Musictrol_Voice_служебный"),
                                      QStringLiteral("rate=%1").arg(kRate), QStringLiteral("channels=1")}, &ok);
    if (!ok) {
        setError(tr("Не удалось создать виртуальный микрофон"));
        return false;
    }
    m_modules << sinkModule.toInt();
    const QString sourceModule = pactl({QStringLiteral("load-module"), QStringLiteral("module-remap-source"),
                                        QStringLiteral("master=") + kSinkName + QStringLiteral(".monitor"),
                                        QStringLiteral("source_name=") + kSourceName,
                                        QStringLiteral("source_properties=device.description=Musictrol_Voice"),
                                        QStringLiteral("channels=1")}, &ok);
    if (!ok) {
        setError(tr("Не удалось создать виртуальный микрофон"));
        return false;
    }
    m_modules << sourceModule.toInt();

    m_stop = false;
    m_thread = QThread::create([this] { run(); });
    m_thread->start(QThread::TimeCriticalPriority); // голос не должен заикаться

    pactl({QStringLiteral("set-default-source"), kSourceName});
    moveCaptureStreams(m_realMic, kSourceName);
    qInfo().noquote() << "voice: включён, микрофон" << m_realMic;
    return true;
}

void VoiceChanger::stop()
{
    if (m_thread) {
        m_stop = true;
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
    if (!m_realMic.isEmpty()) {
        pactl({QStringLiteral("set-default-source"), m_realMic});
        moveCaptureStreams(kSourceName, m_realMic);
    }
    // Сначала микрофон, потом выход, на котором он держится.
    for (auto it = m_modules.crbegin(); it != m_modules.crend(); ++it)
        pactl({QStringLiteral("unload-module"), QString::number(*it)});
    m_modules.clear();
    m_realMic.clear();
    QSettings().remove(QStringLiteral("Voice/realMic"));
}

void VoiceChanger::run()
{
    using RubberBand::RubberBandLiveShifter;
    RubberBandLiveShifter shifter(kRate, 1, RubberBandLiveShifter::OptionFormantShifted);
    const size_t block = shifter.getBlockSize();
    double appliedSemitones = 1e9;

    const pa_sample_spec spec{PA_SAMPLE_FLOAT32LE, kRate, 1};
    pa_buffer_attr recAttr{};
    recAttr.maxlength = uint32_t(-1);
    recAttr.fragsize = uint32_t(block * sizeof(float));
    pa_buffer_attr playAttr{};
    playAttr.maxlength = uint32_t(-1);
    playAttr.tlength = uint32_t(block * sizeof(float) * 2);
    playAttr.prebuf = uint32_t(block * sizeof(float));
    playAttr.minreq = uint32_t(-1);

    int err = 0;
    const QByteArray mic = m_realMic.toUtf8();
    pa_simple *rec = pa_simple_new(nullptr, "Musictrol", PA_STREAM_RECORD, mic.constData(),
                                   "Голос (запись)", &spec, nullptr, &recAttr, &err);
    pa_simple *play = rec ? pa_simple_new(nullptr, "Musictrol", PA_STREAM_PLAYBACK, kSinkName.toUtf8().constData(),
                                          "Голос (slowed)", &spec, nullptr, &playAttr, &err)
                          : nullptr;
    if (!rec || !play) {
        const QString msg = tr("Нет доступа к микрофону: %1").arg(QString::fromUtf8(pa_strerror(err)));
        QMetaObject::invokeMethod(this, [this, msg] { setError(msg); }, Qt::QueuedConnection);
        if (rec)
            pa_simple_free(rec);
        return;
    }

    std::vector<float> in(block), out(block);
    Reverb reverb;
    while (!m_stop) {
        if (pa_simple_read(rec, in.data(), block * sizeof(float), &err) < 0)
            break;

        const double st = m_semitones;
        if (st != appliedSemitones) {
            shifter.setPitchScale(std::pow(2.0, st / 12.0));
            appliedSemitones = st;
        }
        const float *ip = in.data();
        float *op = out.data();
        shifter.shift(&ip, &op);

        const float amount = float(m_reverb.load());
        for (float &s : out)
            s = std::clamp(reverb.process(s, amount), -1.f, 1.f);

        // Если выход «отстал» (часы микрофона и выхода чуть расходятся) — пропускаем блок,
        // чтобы задержка голоса не копилась.
        const pa_usec_t latency = pa_simple_get_latency(play, &err);
        if (latency > 120000)
            continue;
        if (pa_simple_write(play, out.data(), block * sizeof(float), &err) < 0)
            break;
    }
    pa_simple_free(play);
    pa_simple_free(rec);
}
