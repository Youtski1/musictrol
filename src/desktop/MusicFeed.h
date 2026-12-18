#pragma once

#include <QLocalServer>
#include <QPointer>
#include <QTimer>
#include <QWindow>

class MusicController;

// One-way, user-local, newline-delimited JSON. No commands or playback control.
class MusicFeed final : public QObject
{
public:
    MusicFeed(MusicController &music, QObject *root);
private:
    void schedule();
    void publish();
    MusicController &music;
    QLocalServer server;
    QList<QLocalSocket *> clients;
    QList<QPointer<QWindow>> windows;
    QTimer batch;
    int sequence = 0;
    int lastSecond = -1;
};
