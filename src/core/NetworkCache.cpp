#include "core/NetworkCache.h"

#include <QAtomicInt>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkRequest>
#include <QStandardPaths>

namespace {
// Хосты с картинками, которые по одному адресу не меняются.
bool isImmutableImage(const QUrl &url)
{
    const QString host = url.host();
    return host.endsWith(QLatin1String("ytimg.com")) || host.endsWith(QLatin1String("ggpht.com"))
           || host.endsWith(QLatin1String("googleusercontent.com"));
}

class CachingNetworkAccessManager : public QNetworkAccessManager
{
public:
    using QNetworkAccessManager::QNetworkAccessManager;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *data) override
    {
        if (op == GetOperation && isImmutableImage(request.url())) {
            QNetworkRequest r(request);
            r.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
            return QNetworkAccessManager::createRequest(op, r, data);
        }
        return QNetworkAccessManager::createRequest(op, request, data);
    }
};
} // namespace

QNetworkAccessManager *CachingNetworkFactory::create(QObject *parent)
{
    // QML просит отдельный менеджер на каждый поток (главный, загрузчик картинок).
    // Один каталог кэша нельзя делить между экземплярами — у каждого свой.
    static QAtomicInt counter;
    const int n = counter.fetchAndAddRelaxed(1);

    auto *nam = new CachingNetworkAccessManager(parent);
    auto *cache = new QNetworkDiskCache(nam);
    cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                             + QStringLiteral("/http/") + QString::number(n));
    cache->setMaximumCacheSize(80 * 1024 * 1024); // старые обложки вытесняются сами
    nam->setCache(cache);
    return nam;
}
