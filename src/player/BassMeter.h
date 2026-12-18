#pragma once

#include <QObject>
#include <QQueue>

struct mpv_handle;
class QSocketNotifier;

class BassMeter final : public QObject
{
    Q_OBJECT
public:
    explicit BassMeter(mpv_handle *mpv, QObject *parent);
    ~BassMeter() override;
    void reset();
    void advance(double position);
signals:
    void sample(double bass, bool beat);
private:
    void drain();
    struct Frame { double pts, amplitude; };
    QQueue<Frame> frames;
    QSocketNotifier *notifier = nullptr;
    int input = -1, output = -1;
    QByteArray buffer;
    double pts = -1, previous = 0, average = 0, lastBeat = -1;
};
