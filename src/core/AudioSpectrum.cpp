#include "core/AudioSpectrum.h"

#include <QJSEngine>
#include <QQmlEngine>
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

#include <pulse/error.h>
#include <pulse/simple.h>

AudioSpectrum *AudioSpectrum::s_instance = nullptr;

namespace {
constexpr int kRate = 48000;
constexpr int kFft = 2048;   // окно анализа (~43 мс)
constexpr int kHop = 1024;   // новый кадр каждые ~21 мс (≈47 раз в секунду)
constexpr float kMinHz = 40.f;
constexpr float kMaxHz = 16000.f;

void fft(std::vector<std::complex<float>> &a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = -2.f * float(M_PI) / float(len);
        const std::complex<float> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.f, 0.f);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k];
                const auto v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}
} // namespace

AudioSpectrum::AudioSpectrum(QObject *parent)
    : QObject(parent)
    , m_bands(kBands, 0.f)
{
}

AudioSpectrum::~AudioSpectrum()
{
    setActive(false);
    if (s_instance == this)
        s_instance = nullptr;
}

void AudioSpectrum::setInstance(AudioSpectrum *instance)
{
    s_instance = instance;
}

AudioSpectrum *AudioSpectrum::create(QQmlEngine *, QJSEngine *)
{
    Q_ASSERT(s_instance);
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

void AudioSpectrum::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    if (active) {
        m_stop = false;
        m_thread = QThread::create([this] { run(); });
        m_thread->start(QThread::LowPriority);
    } else if (m_thread) {
        m_stop = true;
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
        // Спектр гаснет сразу, а не замирает на последнем кадре.
        publish(QList<float>(kBands, 0.f), 0.f, 0.f);
    }
    emit activeChanged();
}

void AudioSpectrum::publish(const QList<float> &bands, float bass, float level)
{
    m_bands = bands;
    m_bass = bass;
    m_level = level;
    emit updated();
}

void AudioSpectrum::run()
{
    const pa_sample_spec spec{PA_SAMPLE_FLOAT32LE, kRate, 1};
    pa_buffer_attr attr{};
    attr.maxlength = uint32_t(-1);
    attr.fragsize = kHop * sizeof(float); // маленькие порции — меньше задержка

    // Окно Ханна и границы полос (логарифмическая шкала частот) — считаем один раз.
    std::vector<float> window(kFft);
    for (int i = 0; i < kFft; ++i)
        window[i] = 0.5f - 0.5f * std::cos(2.f * float(M_PI) * i / (kFft - 1));
    std::vector<float> edges(kBands + 1);
    for (int b = 0; b <= kBands; ++b)
        edges[b] = kMinHz * std::pow(kMaxHz / kMinHz, float(b) / kBands);
    const float binHz = float(kRate) / kFft;

    std::vector<float> ring(kFft, 0.f);
    std::vector<float> chunk(kHop);
    std::vector<std::complex<float>> buf(kFft);
    std::vector<float> mag(kFft / 2);
    QList<float> smooth(kBands, 0.f);
    float bassSmooth = 0, levelSmooth = 0;
    // Автоподстройка: шкала отсчитывается от недавнего пика, поэтому спектр
    // одинаково «живой» и на тихой, и на громкой музыке.
    float peakDb = -60.f;
    constexpr float kRangeDb = 36.f;
    std::vector<float> db(kBands);

    pa_simple *pa = nullptr;
    while (!m_stop) {
        if (!pa) {
            int err = 0;
            pa = pa_simple_new(nullptr, "Musictrol", PA_STREAM_RECORD, "@DEFAULT_MONITOR@",
                               "Спектр для караоке", &spec, nullptr, &attr, &err);
            if (!pa) {
                qWarning() << "spectrum: нет доступа к аудиовыходу:" << pa_strerror(err);
                for (int i = 0; i < 20 && !m_stop; ++i)
                    QThread::msleep(100);
                continue;
            }
        }
        int err = 0;
        if (pa_simple_read(pa, chunk.data(), chunk.size() * sizeof(float), &err) < 0) {
            pa_simple_free(pa);
            pa = nullptr;
            continue;
        }

        // Сдвигаем окно на kHop и дописываем новые сэмплы.
        std::move(ring.begin() + kHop, ring.end(), ring.begin());
        std::copy(chunk.begin(), chunk.end(), ring.end() - kHop);

        float rms = 0;
        for (int i = 0; i < kFft; ++i) {
            buf[i] = {ring[i] * window[i], 0.f};
            rms += ring[i] * ring[i];
        }
        rms = std::sqrt(rms / kFft);
        fft(buf);
        for (int k = 0; k < kFft / 2; ++k)
            mag[k] = std::abs(buf[k]) * 4.f / kFft; // 2 — одна сторона спектра, 2 — окно Ханна

        float frameMax = -200.f;
        for (int b = 0; b < kBands; ++b) {
            const float lo = edges[b], hi = edges[b + 1];
            const int k0 = std::max(1, int(std::floor(lo / binHz)));
            const int k1 = std::min(kFft / 2 - 1, int(std::ceil(hi / binHz)));
            float m = 0;
            for (int k = k0; k <= k1; ++k)
                m = std::max(m, mag[k]);
            // В музыке высокие частоты намного тише — подтягиваем их (+3 дБ на октаву),
            // иначе правая половина кольца будет почти пустой.
            const float centre = std::sqrt(lo * hi);
            const float tilt = 3.f * std::log2(centre / 200.f);
            db[b] = 20.f * std::log10(m + 1e-9f) + tilt;
            frameMax = std::max(frameMax, db[b]);
        }
        // Пик догоняет сразу, отпускает медленно (~2 дБ в секунду).
        peakDb = std::max({frameMax, peakDb - 0.045f, -60.f});

        QList<float> out(kBands);
        float bass = 0;
        int bassCount = 0;
        for (int b = 0; b < kBands; ++b) {
            const float centre = std::sqrt(edges[b] * edges[b + 1]);
            float v = std::clamp((db[b] - (peakDb - kRangeDb)) / kRangeDb, 0.f, 1.f);
            v = v * std::sqrt(v); // контраст: тихие полосы короче, пики заметнее
            // Быстро вверх, плавно вниз — спектр «живой», но не дёрганый.
            smooth[b] = v > smooth[b] ? smooth[b] + (v - smooth[b]) * 0.65f : smooth[b] * 0.86f + v * 0.14f;
            out[b] = smooth[b];
            if (centre < 160.f) {
                bass += smooth[b];
                ++bassCount;
            }
        }
        bass = bassCount ? bass / bassCount : 0;
        bassSmooth += (bass - bassSmooth) * (bass > bassSmooth ? 0.5f : 0.12f);
        const float level = std::clamp(rms * 4.f, 0.f, 1.f);
        levelSmooth += (level - levelSmooth) * 0.2f;

        // Кадр, пришедший уже после выключения, не должен «оживить» погасший спектр.
        QMetaObject::invokeMethod(this, [this, out, b = bassSmooth, l = levelSmooth] { if (m_active) publish(out, b, l); },
                                  Qt::QueuedConnection);
    }
    if (pa)
        pa_simple_free(pa);
}
