#include "core/Lyrics.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

Lyrics *Lyrics::s_instance = nullptr;

// Метка в .lrc замедленных/ускоренных треков: тайминги растянуты текущим алгоритмом
// (длина оригинала — по большинству загрузок на lrclib). Без неё файл считается устаревшим.
static const QString kSpeedMark = QStringLiteral("[re:musictrol speed v2]");

namespace {
QString cleanup(QString s)
{
    // Убираем (Official Video), [Lyrics], «Премьера клипа» и т.п.
    s.remove(QRegularExpression(QStringLiteral(R"(\([^)]*\)|\[[^\]]*\]|【[^】]*】)")));
    static const QRegularExpression junk(
        QStringLiteral(R"(\b(official|music|video|audio|lyrics?|lyric video|clip|hd|4k|премьера|клип(а)?|текст)\b)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    s.remove(junk);
    s.replace(QRegularExpression(QStringLiteral(R"(\s*(ft\.?|feat\.?)\s.*$)"), QRegularExpression::CaseInsensitiveOption), QString());
    s.remove(QRegularExpression(QStringLiteral(R"([|«»"“”])")));
    return s.simplified().remove(QRegularExpression(QStringLiteral(R"(^[\s\-–—:]+|[\s\-–—:]+$)")));
}
} // namespace

// Умножить все метки [мм:сс.сс] и <мм:сс.сс> на factor (для замедленных/ускоренных версий).
static QString scaleLrc(const QString &lrc, double factor)
{
    // И строчные [мм:сс], и пословные <мм:сс> метки.
    static const QRegularExpression tag(QStringLiteral(R"(([\[<])(\d+):(\d+(?:\.\d+)?)([\]>]))"));
    QString out;
    qsizetype last = 0;
    auto it = tag.globalMatch(lrc);
    while (it.hasNext()) {
        const auto m = it.next();
        out += lrc.mid(last, m.capturedStart() - last);
        const double t = (m.captured(2).toDouble() * 60 + m.captured(3).toDouble()) * factor;
        const int mm = int(t / 60);
        out += m.captured(1)
               + QStringLiteral("%1:%2").arg(mm, 2, 10, QLatin1Char('0')).arg(t - mm * 60, 5, 'f', 2, QLatin1Char('0'))
               + m.captured(4);
        last = m.capturedEnd();
    }
    out += lrc.mid(last);
    return out;
}

Lyrics::Lyrics(QObject *parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
{
}

void Lyrics::setInstance(Lyrics *instance)
{
    s_instance = instance;
}

Lyrics *Lyrics::create(QQmlEngine *, QJSEngine *)
{
    Q_ASSERT(s_instance);
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

void Lyrics::guessArtistTitle(const QString &rawTitle, const QString &channel, QString &artist, QString &title)
{
    static const QRegularExpression sep(QStringLiteral(R"(\s+[-–—]\s+)"));
    const QStringList parts = rawTitle.split(sep);
    if (parts.size() >= 2) {
        artist = cleanup(parts.first());
        title = cleanup(parts.mid(1).join(QLatin1Char(' ')));
    } else {
        title = cleanup(rawTitle);
        artist = channel;
        artist.remove(QRegularExpression(QStringLiteral(R"(\s*-\s*Topic$|VEVO$|\s*Official$)"), QRegularExpression::CaseInsensitiveOption));
        artist = artist.simplified();
    }
}

QString Lyrics::cachePath(const QString &videoId) const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/lyrics/") + videoId + QStringLiteral(".lrc");
}

void Lyrics::loadFor(const QString &videoId, const QString &rawTitle, const QString &channel,
                     double duration, const QString &localFile)
{
    if (videoId == m_videoId && m_status != QLatin1String("idle"))
        return;
    if (m_reply) {
        m_reply->abort();
        m_reply = nullptr;
    }
    m_videoId = videoId;
    m_localFile = localFile;
    m_lines.clear();
    m_times.clear();
    m_synced = false;

    if (videoId.isEmpty()) {
        setStatus(QStringLiteral("idle"));
        return;
    }

    // Замедленные/ускоренные версии: текст оригинала, тайминги растягиваем под длину.
    static const QRegularExpression speedRe(
        QStringLiteral(R"(slowed|sped\s*up|speed\s*up|nightcore|daycore|замедл|ускор)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const bool altered = rawTitle.contains(speedRe);
    // 1) .lrc рядом со скачанным файлом, 2) кэш, 3) сеть.
    const QStringList candidates = {
        localFile.isEmpty() ? QString() : QFileInfo(localFile).path() + QLatin1Char('/') + QFileInfo(localFile).completeBaseName() + QStringLiteral(".lrc"),
        cachePath(videoId),
    };
    for (const QString &path : candidates) {
        QFile f(path);
        if (!path.isEmpty() && f.open(QIODevice::ReadOnly)) {
            const QString text = QString::fromUtf8(f.readAll());
            // Текст изменённой скорости, сохранённый старым алгоритмом растяжения, —
            // не верим ему (и «не найдено» тоже) и ищем заново.
            if (altered && !text.contains(kSpeedMark))
                continue;
            if (text.startsWith(QLatin1String("#notfound"))) {
                setStatus(QStringLiteral("notfound"));
                return;
            }
            setResult(text, text.contains(QRegularExpression(QStringLiteral(R"(^\[\d+:\d+)"), QRegularExpression::MultilineOption)));
            return;
        }
    }

    setStatus(QStringLiteral("loading"));
    QString artist, title;
    guessArtistTitle(rawTitle, channel, artist, title);
    // Замедленная — тайминги только растягиваем (>1), ускоренная — только сжимаем (<1).
    static const QRegularExpression slowRe(
        QStringLiteral(R"(slowed|daycore|замедл)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const bool slowed = rawTitle.contains(slowRe);
    qInfo().noquote() << "lyrics: ищу" << artist << "—" << title << (altered ? "(изменённая скорость)" : "");

    QUrl url(QStringLiteral("https://lrclib.net/api/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), (artist + QLatin1Char(' ') + title).trimmed());
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Musictrol (desktop music widget)"));
    QNetworkReply *reply = m_net->get(req);
    m_reply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply, videoId, duration, altered, slowed] {
        reply->deleteLater();
        if (reply != m_reply || videoId != m_videoId)
            return;
        m_reply = nullptr;

        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
        qInfo().noquote() << "lyrics: ответ" << reply->error() << "вариантов:" << arr.size();

        // Изменённая скорость: на lrclib много загрузок оригинала с одинаковыми таймингами,
        // но случайной заявленной длиной. Настоящая длина оригинала — та, что встречается
        // чаще всего (среди подходящих по направлению: замедленная длиннее оригинала).
        // Загрузки самих slowed/ремиксов/«версий» не берём — их тайминги обычно не подогнаны.
        static const QRegularExpression variantRe(
            QStringLiteral(R"(slowed|sped|speed|nightcore|daycore|reverb|remix|версия|version|bass|hz|замедл|ускор|paused)"),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        const auto factorOk = [slowed](double f) {
            return slowed ? (f >= 1.03 && f <= 1.6) : (f >= 0.6 && f <= 0.97);
        };
        double originalDur = 0;
        if (altered && duration > 0) {
            QHash<int, int> votes;
            for (const QJsonValue &v : arr) {
                const QJsonObject o = v.toObject();
                const double d = o.value(QLatin1String("duration")).toDouble();
                if (d <= 0 || o.value(QLatin1String("syncedLyrics")).toString().isEmpty()
                    || o.value(QLatin1String("trackName")).toString().contains(variantRe)
                    || !factorOk(duration / d))
                    continue;
                ++votes[int(std::lround(d))];
            }
            const double typical = slowed ? 1.25 : 0.8; // обычная скорость таких версий
            int bestVotes = 0;
            for (auto it = votes.cbegin(); it != votes.cend(); ++it) {
                const bool closer = originalDur == 0
                    || std::abs(duration / it.key() - typical) < std::abs(duration / originalDur - typical);
                if (it.value() > bestVotes || (it.value() == bestVotes && closer)) {
                    bestVotes = it.value();
                    originalDur = it.key();
                }
            }
            qInfo().noquote() << "lyrics: длина оригинала" << originalDur << "голосов:" << bestVotes;
        }

        // Лучший вариант: с таймингами и близкий по длительности.
        QJsonObject best;
        double bestScore = -1e9;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const bool hasSynced = !o.value(QLatin1String("syncedLyrics")).toString().isEmpty();
            const bool hasPlain = !o.value(QLatin1String("plainLyrics")).toString().isEmpty();
            if (!hasSynced && !hasPlain)
                continue;
            const double d = o.value(QLatin1String("duration")).toDouble();
            double score;
            if (altered && originalDur > 0) {
                // Оригинал с таймингами, длина которого ближе всего к найденной.
                if (d <= 0 || o.value(QLatin1String("trackName")).toString().contains(variantRe))
                    continue;
                const double diff = std::abs(d - originalDur);
                if (diff > 3)
                    continue;
                score = (hasSynced ? 100 : 0) - diff;
            } else if (altered) {
                // Длину оригинала не нашли — растянуть не можем: только текст без таймингов.
                if (!hasPlain)
                    continue;
                score = 0;
            } else {
                const double diff = duration > 0 && d > 0 ? std::abs(d - duration) : 5;
                if (diff > 25)
                    continue; // явно другая песня
                score = (hasSynced ? 100 : 0) - diff;
            }
            if (score > bestScore) {
                bestScore = score;
                best = o;
            }
        }

        if (best.isEmpty()) {
            QDir().mkpath(QFileInfo(cachePath(videoId)).path());
            QFile f(cachePath(videoId));
            if (reply->error() == QNetworkReply::NoError && f.open(QIODevice::WriteOnly))
                f.write(altered ? (QStringLiteral("#notfound\n") + kSpeedMark + QLatin1Char('\n')).toUtf8()
                                : QByteArray("#notfound\n")); // не искать снова при каждом запуске
            setStatus(QStringLiteral("notfound"));
            return;
        }

        QString synced = best.value(QLatin1String("syncedLyrics")).toString();
        if (altered)
            synced = originalDur > 0 ? scaleLrc(synced, duration / originalDur) : QString();
        QString text = synced.isEmpty() ? best.value(QLatin1String("plainLyrics")).toString() : synced;
        if (altered)
            text.prepend(kSpeedMark + QLatin1Char('\n'));
        QDir().mkpath(QFileInfo(cachePath(videoId)).path());
        for (const QString &path : {cachePath(videoId),
                                    m_localFile.isEmpty() ? QString()
                                    : QFileInfo(m_localFile).path() + QLatin1Char('/') + QFileInfo(m_localFile).completeBaseName() + QStringLiteral(".lrc")}) {
            QFile f(path);
            if (!path.isEmpty() && f.open(QIODevice::WriteOnly))
                f.write(text.toUtf8());
        }
        setResult(text, !synced.isEmpty());
    });
}

void Lyrics::setResult(const QString &text, bool synced)
{
    m_synced = synced;
    m_lines.clear();
    m_times.clear();
    if (synced) {
        parseLrc(text);
    } else {
        static const QRegularExpression meta(QStringLiteral(R"(^\[[a-z]+:.*\]$)"));
        for (const QString &l : text.split(QLatin1Char('\n'))) {
            if (meta.match(l.trimmed()).hasMatch())
                continue; // служебные строки вроде [re:…]
            m_lines.append(QVariantMap{{QStringLiteral("time"), -1}, {QStringLiteral("text"), l.trimmed()}});
        }
    }
    m_status = m_lines.isEmpty() ? QStringLiteral("notfound") : QStringLiteral("found");
    qInfo().noquote() << "lyrics:" << m_status << "строк:" << m_lines.size() << (synced ? "с таймингами" : "без таймингов");
    emit changed();
}

namespace {
struct Word
{
    QString text;
    double start = 0;
    double end = -1; // −1 — конец неизвестен
};

// Слогов в слове = гласных (для русского точно, для английского — достаточно близко).
int syllables(const QString &word)
{
    static const QString vowels = QStringLiteral("аеёиоуыэюяaeiouy");
    int n = 0;
    for (const QChar ch : word)
        n += vowels.contains(ch.toLower());
    return std::max(1, n);
}

// Способ А: у строки известны только начало и следующая строка — время делим
// между словами пропорционально слогам. Конец строки — не позже следующей,
// а если после неё долгая пауза (проигрыш), то по обычному темпу пения.
QList<Word> wordsBySyllables(const QString &text, double start, double nextStart)
{
    static const QRegularExpression space(QStringLiteral(R"(\s+)"));
    QList<Word> words;
    const QStringList parts = text.split(space, Qt::SkipEmptyParts);
    int total = 0;
    for (const QString &p : parts)
        total += syllables(p);
    if (parts.isEmpty())
        return words;
    const double avail = std::max(0.3, nextStart - start);
    const double end = start + std::min(avail * 0.92, std::max(1.0, total * 0.42));
    double t = start;
    for (const QString &p : parts) {
        const double d = (end - start) * syllables(p) / total;
        words.append({p, t, t + d});
        t += d;
    }
    return words;
}
} // namespace

void Lyrics::parseLrc(const QString &lrc)
{
    static const QRegularExpression tag(QStringLiteral(R"(\[(\d+):(\d+(?:\.\d+)?)\])"));
    // Способ Б: пословные метки (enhanced LRC): «<00:12.30>слово <00:12.80>слово».
    static const QRegularExpression wordTag(QStringLiteral(R"(<(\d+):(\d+(?:\.\d+)?)>)"));
    struct Item
    {
        double time;
        QString text;
        QList<Word> words; // из пословных меток, если они были
    };
    QList<Item> items;
    for (const QString &raw : lrc.split(QLatin1Char('\n'))) {
        QString line = raw;
        QList<double> times;
        auto it = tag.globalMatch(line);
        while (it.hasNext()) {
            const auto m = it.next();
            times.append(m.captured(1).toDouble() * 60 + m.captured(2).toDouble());
        }
        if (times.isEmpty())
            continue;
        line.remove(tag);

        Item item{0, {}, {}};
        // Пословные метки — абсолютное время, годятся только для строки с одним временем.
        if (times.size() == 1 && line.contains(wordTag)) {
            auto wit = wordTag.globalMatch(line);
            double prevTime = -1;
            qsizetype prevEnd = 0;
            while (wit.hasNext()) {
                const auto m = wit.next();
                const double t = m.captured(1).toDouble() * 60 + m.captured(2).toDouble();
                const QString chunk = line.mid(prevEnd, m.capturedStart() - prevEnd).trimmed();
                if (prevTime >= 0 && !chunk.isEmpty())
                    item.words.append({chunk, prevTime, t});
                prevTime = t;
                prevEnd = m.capturedEnd();
            }
            const QString tail = line.mid(prevEnd).trimmed();
            // Хвост без закрывающей метки — конец слова неизвестен.
            if (!tail.isEmpty() && prevTime >= 0)
                item.words.append({tail, prevTime, -1});
            line.remove(wordTag);
        }
        line = line.simplified();
        item.text = line.isEmpty() ? QStringLiteral("♪") : line;
        for (double t : times) {
            item.time = t;
            items.append(item);
            item.words.clear(); // повторы припева — уже без пословных меток
        }
    }
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.time < b.time; });

    int enhanced = 0;
    for (int i = 0; i < items.size(); ++i) {
        const Item &item = items[i];
        const double next = i + 1 < items.size() ? items[i + 1].time : item.time + 5;
        QList<Word> words = item.words;
        if (!words.isEmpty()) {
            ++enhanced;
            if (words.last().end < 0)
                words.last().end = std::min(next, words.last().start + 1.0);
        } else if (item.text != QLatin1String("♪")) {
            words = wordsBySyllables(item.text, item.time, next);
        }
        QVariantList wl;
        for (const Word &w : words)
            wl.append(QVariantMap{{QStringLiteral("t"), w.text}, {QStringLiteral("s"), w.start}, {QStringLiteral("e"), w.end}});
        m_times.append(item.time);
        m_lines.append(QVariantMap{{QStringLiteral("time"), item.time},
                                   {QStringLiteral("text"), item.text},
                                   {QStringLiteral("words"), wl}});
    }
    if (enhanced)
        qInfo().noquote() << "lyrics: пословные тайминги в" << enhanced << "строках";
}

int Lyrics::lineAt(double position) const
{
    if (!m_synced || m_times.isEmpty())
        return -1;
    // Чуть раньше — строка появляется вместе с голосом, а не после.
    const auto it = std::upper_bound(m_times.begin(), m_times.end(), position + 0.25);
    return int(it - m_times.begin()) - 1;
}

void Lyrics::setStatus(const QString &s)
{
    m_status = s;
    emit changed();
}
