#include "MusicFeed.h"
#include "core/MusicController.h"
#include <QJsonDocument>
#include <QLocalSocket>
#include <QStandardPaths>

MusicFeed::MusicFeed(MusicController &controller, QObject *root) : music(controller)
{
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty() || !root)
        return;
    const auto path = dir + "/musictrol-events-v1";
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(path); // main() already holds the instance socket
    if (!server.listen(path)) {
        qWarning() << "Music feed:" << server.errorString();
        return;
    }
    batch.setSingleShot(true);
    batch.setInterval(32);
    connect(&batch, &QTimer::timeout, this, &MusicFeed::publish);
    connect(&server, &QLocalServer::newConnection, this, [this] {
        while (auto *s = server.nextPendingConnection()) {
            s->setReadBufferSize(1);
            clients.append(s);
            connect(s, &QLocalSocket::disconnected, this, [this, s] {
                clients.removeAll(s);
                s->deleteLater();
            });
        }
        schedule();
    });
    for (auto key : {"panel", "mainWidget", "mini"}) {
        auto *w = root->property(key).value<QWindow *>();
        if (!w) continue;
        windows.append(w);
        connect(w, &QWindow::visibilityChanged, this, &MusicFeed::schedule);
        connect(w, &QWindow::xChanged, this, &MusicFeed::schedule);
        connect(w, &QWindow::yChanged, this, &MusicFeed::schedule);
        connect(w, &QWindow::widthChanged, this, &MusicFeed::schedule);
        connect(w, &QWindow::heightChanged, this, &MusicFeed::schedule);
    }
    connect(&music, &MusicController::currentChanged, this, &MusicFeed::schedule);
    connect(&music, &MusicController::accentColorChanged, this, &MusicFeed::schedule);
    connect(&music, &MusicController::trackStarted, this, [this] { ++sequence; schedule(); });
    auto *p = music.player();
    for (auto signal : {&MpvPlayer::pausedChanged, &MpvPlayer::loadingChanged,
                        &MpvPlayer::volumeChanged, &MpvPlayer::durationChanged,
                        &MpvPlayer::mutedChanged, &MpvPlayer::activeChanged})
        connect(p, signal, this, &MusicFeed::schedule);
    connect(p, &MpvPlayer::audioSample, this, [this,p](double bass, bool beat) {
        if (clients.isEmpty() || p->loading() || p->paused()) return;
        const QJsonObject event{{"v",1},{"sequence",sequence},
            {"audio",QJsonObject{{"bass",bass},{"beat",beat}}}};
        const auto line = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
        for (auto *s : QList(clients))
            if (s->bytesToWrite() < 4096) s->write(line);
    });
    connect(p, &MpvPlayer::positionChanged, this, [this,p] {
        if (!clients.isEmpty() && int(p->position()) != lastSecond) schedule();
    });
}

void MusicFeed::schedule()
{
    if (!clients.isEmpty() && !batch.isActive()) batch.start();
}

void MusicFeed::publish()
{
    if (clients.isEmpty()) return;
    QJsonObject rect;
    for (const auto &w : windows) {
        if (!w || !w->isVisible() || w->visibility()==QWindow::Minimized) continue;
        rect = {{"x",w->x()}, {"y",w->y()}, {"width",w->width()}, {"height",w->height()}};
        break;
    }
    auto *p = music.player();
    lastSecond = int(p->position());
    const QString state = p->loading() ? "loading" : !p->active() ? "stopped"
                         : p->paused() ? "paused" : "playing";
    const QJsonObject snapshot{
        {"v",1}, {"sequence",sequence}, {"id",music.currentVideoId()},
        {"title",music.currentTitle()}, {"artist",music.currentArtist()},
        {"accent",music.accentColor().name()}, {"state",state}, {"paused",p->paused()},
        {"volume",p->volume()}, {"muted",p->muted()}, {"position",p->position()},
        {"duration",p->duration()}, {"window",rect}};
    const auto line = QJsonDocument(snapshot).toJson(QJsonDocument::Compact) + '\n';
    for (auto *s : QList(clients)) {
        if (s->bytesToWrite() > 65536) s->abort();
        else s->write(line);
    }
}
