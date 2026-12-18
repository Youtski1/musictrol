#include "BassMeter.h"

#include <QSocketNotifier>
#include <algorithm>
#include <cmath>
#include <fcntl.h>
#include <mpv/client.h>
#include <unistd.h>

BassMeter::BassMeter(mpv_handle *mpv, QObject *parent) : QObject(parent)
{
    // Only the analysis branch is resampled and filtered. The other asplit
    // output goes straight to mpv. Only RMS metadata crosses the pipe.
    int fd[2];
    if (pipe2(fd, O_CLOEXEC | O_NONBLOCK) != 0) return;
    input = fd[0];
    output = fd[1];
    const QByteArray graph = QByteArray(
        "@yuki:lavfi=[asplit[out][meter];[meter]aresample=24000,"
        "aformat=sample_fmts=fltp,asetnsamples=n=960:p=0,"
        "highpass=f=35,lowpass=f=155,"
        "astats=metadata=1:reset=1:measure_perchannel=none:measure_overall=RMS_level,"
        "ametadata=mode=print:key=lavfi.astats.Overall.RMS_level:file='pipe\\:")
        + QByteArray::number(output) + "':direct=1,anullsink]";
    if (mpv_set_option_string(mpv, "af", graph.constData()) < 0) {
        qWarning("Cannot configure the MusicTrol bass meter");
        return;
    }
    notifier = new QSocketNotifier(input, QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &BassMeter::drain);
}

BassMeter::~BassMeter()
{
    delete notifier;
    if (output >= 0) close(output);
    if (input >= 0) close(input);
}

void BassMeter::reset()
{
    drain();
    frames.clear();
    buffer.clear();
    pts = lastBeat = -1;
    previous = average = 0;
}

void BassMeter::drain()
{
    if (input < 0) return;
    char data[4096];
    ssize_t n;
    while ((n = read(input, data, sizeof data)) > 0) buffer.append(data,n);
    qsizetype end;
    while ((end = buffer.indexOf('\n')) >= 0) {
        auto line = buffer.left(end);
        buffer.remove(0,end+1);
        bool ok;
        auto at = line.indexOf("pts_time:");
        if (at >= 0) {
            pts = line.mid(at+9).toDouble(&ok);
            if (!ok || !std::isfinite(pts)) pts = -1;
        } else if (pts >= 0 && line.startsWith("lavfi.astats.Overall.RMS_level=")) {
            const double db = line.mid(line.indexOf('=')+1).toDouble(&ok);
            const double rms = ok && std::isfinite(db) ? std::pow(10.,db/20.) : 0.;
            if (frames.size() >= 128) frames.dequeue();
            frames.enqueue({pts,rms});
            pts = -1;
        }
    }
    if (buffer.size() > 1024) buffer.clear();
}

void BassMeter::advance(double position)
{
    // Decode can run ahead. Release measurements on mpv's playback clock.
    bool beat = false, fresh = false;
    double bass = 0;
    while (!frames.empty() && frames.head().pts <= position + .02) {
        const auto [t, rms] = frames.dequeue();
        if (t < position - .25) continue;
        if (rms > .025 && rms > average*1.35 && rms > previous*1.2 && t-lastBeat >= .28) {
            beat = true;
            lastBeat = t;
        }
        average += .095*(rms-average);
        previous = rms;
        bass = std::max(bass, std::min(1.,rms/.32));
        fresh = true;
    }
    if (fresh) emit sample(bass,beat);
}
