#include "desktop/MusicFeed.h"
#include <memory>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <clocale>

#include "core/AppSettings.h"
#include "core/AudioSpectrum.h"
#include "core/Downloads.h"
#include "core/Library.h"
#include "core/Lyrics.h"
#include "core/MusicController.h"
#include "core/NetworkCache.h"
#include "core/VoiceChanger.h"
#include "desktop/GlobalHotkeys.h"

namespace {
QString instanceName()
{
    return QStringLiteral("musictrol-%1").arg(qEnvironmentVariable("USER"));
}

// Если программа уже запущена — просим её открыть панель и выходим.
bool notifyRunningInstance()
{
    QLocalSocket socket;
    socket.connectToServer(instanceName());
    if (!socket.waitForConnected(300))
        return false;
    socket.write("open\n");
    socket.waitForBytesWritten(300);
    return true;
}
} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("musictrol"));
    QGuiApplication::setOrganizationName(QStringLiteral("musictrol"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Musictrol"));
    // Виджеты живут без «главного окна»: закрытие любого окна не выходит из программы.
    QGuiApplication::setQuitOnLastWindowClosed(false);
    // Прозрачные окна-виджеты.
    QQuickWindow::setDefaultAlphaBuffer(true);

    const bool snapshotMode = app.arguments().contains(QStringLiteral("--snapshot"))
                              || app.arguments().contains(QStringLiteral("--karaoke-snapshot"))
                              || app.arguments().contains(QStringLiteral("--voice-test"));
    if (!snapshotMode && notifyRunningInstance())
        return 0;

    // libmpv требует «C»-локаль для чисел (Qt выставляет системную).
    std::setlocale(LC_NUMERIC, "C");

    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // Объекты объявлены раньше движка QML, значит живут дольше него.
    AppSettings settings(nullptr);
    AppSettings::setInstance(&settings);
    Library library(nullptr);
    Library::setInstance(&library);
    Downloads downloads(nullptr);
    Downloads::setInstance(&downloads);
    MusicController controller(nullptr);
    MusicController::setInstance(&controller);
    QObject::connect(&controller, &MusicController::trackStarted, &library, &Library::addToHistory);
    if (library.history()->count() > 0)
        controller.restoreTrack(library.history()->at(0));
    Lyrics lyrics(nullptr);
    Lyrics::setInstance(&lyrics);
    QObject::connect(&controller, &MusicController::trackStarted, &lyrics, [&lyrics, &downloads](const Track &t) {
        lyrics.loadFor(t.videoId, t.title, t.artist, t.duration, downloads.localPath(t.videoId));
    });
    AudioSpectrum spectrum(nullptr);
    AudioSpectrum::setInstance(&spectrum);
    VoiceChanger voice(nullptr); // при выходе выключается сам и возвращает микрофон
    VoiceChanger::setInstance(&voice);
    GlobalHotkeys hotkeys(nullptr);
    GlobalHotkeys::setInstance(&hotkeys);

    QLocalServer server;
    if (!snapshotMode) {
        QLocalServer::removeServer(instanceName()); // остаток после аварийного выхода
        server.listen(instanceName());
        QObject::connect(&server, &QLocalServer::newConnection, &settings, [&server, &settings] {
            while (QLocalSocket *s = server.nextPendingConnection()) {
                QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
                emit settings.activateRequested();
            }
        });
    }

    CachingNetworkFactory networkFactory; // обложки — с дисковым кэшем; живёт дольше движка
    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&networkFactory);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(-1); }, Qt::QueuedConnection);

    engine.loadFromModule("Musictrol", "App");
    std::unique_ptr<MusicFeed> feed;
    if (!snapshotMode && server.isListening() && !engine.rootObjects().isEmpty())
        feed = std::make_unique<MusicFeed>(controller, engine.rootObjects().first());

    return app.exec();
}
