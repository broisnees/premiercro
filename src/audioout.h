#pragma once

#include <QIODevice>
#include <QString>
#include <QVariantList>

#include <memory>

// Audio Hardware > Device Class on Linux. Qt Multimedia reaches the sound
// server through PulseAudio (PipeWire serves that too); ALSA and JACK are
// driven directly, their libraries (libasound, libjack) loaded when chosen,
// so a system without them still runs. Both pull 32-bit float frames from
// a feed (the Player's AudioFeed), ALSA on a thread of its own, JACK from
// its process callback.
class AudioOut {
public:
    virtual ~AudioOut() = default;
    // Starts pulling from `feed`; false (with error()) if the device won't run.
    virtual bool start(QIODevice *feed) = 0;
    virtual void stop() = 0;
    virtual bool active() const = 0;
    // What the device has played since start, and what waits in its buffer.
    virtual qint64 processedUSecs() const = 0;
    virtual double queuedSeconds() const = 0;
    virtual double latencySeconds() const = 0;
    int sampleRate() const { return m_rate; }
    int channels() const { return m_channels; }
    QString error() const { return m_error; }

    // "alsa" or "jack" with a device id from devices() ("" the default),
    // asking for `rate` and `channels`; the device may settle on others
    // (sampleRate(), channels()). nullptr with *error when it can't open.
    static std::unique_ptr<AudioOut> open(const QString &deviceClass, const QString &device, int rate, int channels,
                                          int bufferMs, QString *error);
    // The classes this system offers: [{id, name, available}], "pulse" first.
    static QVariantList classes();
    // A class's output devices: [{id, name}].
    static QVariantList devices(const QString &deviceClass);

protected:
    int m_rate = 48000;
    int m_channels = 2;
    QString m_error;
};
