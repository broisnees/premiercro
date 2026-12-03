#include "audioout.h"

#include <QCoreApplication>
#include <QLibrary>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

// The two libraries' C APIs, declared here (their headers needn't be
// installed to build) and resolved at run time.
namespace {

// ---- ALSA (libasound.so.2) ----------------------------------------------------------
struct snd_pcm_t;
using snd_pcm_sframes_t = long;
using snd_pcm_uframes_t = unsigned long;
constexpr int kPcmStreamPlayback = 0;
constexpr int kPcmFormatFloatLE = 14;
constexpr int kPcmAccessRwInterleaved = 3;

struct Alsa {
    int (*pcmOpen)(snd_pcm_t **, const char *, int, int) = nullptr;
    int (*setParams)(snd_pcm_t *, int, int, unsigned, unsigned, int, unsigned) = nullptr;
    snd_pcm_sframes_t (*writei)(snd_pcm_t *, const void *, snd_pcm_uframes_t) = nullptr;
    int (*recover)(snd_pcm_t *, int, int) = nullptr;
    int (*drop)(snd_pcm_t *) = nullptr;
    int (*close)(snd_pcm_t *) = nullptr;
    int (*delay)(snd_pcm_t *, snd_pcm_sframes_t *) = nullptr;
    int (*nameHint)(int, const char *, void ***) = nullptr;
    char *(*hintGet)(const void *, const char *) = nullptr;
    int (*hintFree)(void **) = nullptr;
    bool ok = false;

    static const Alsa &get()
    {
        static const Alsa alsa = [] {
            Alsa a;
            static QLibrary lib(QStringLiteral("asound"), 2);
            if (!lib.load())
                return a;
            auto sym = [&](auto &fn, const char *name) { fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(lib.resolve(name)); };
            sym(a.pcmOpen, "snd_pcm_open");
            sym(a.setParams, "snd_pcm_set_params");
            sym(a.writei, "snd_pcm_writei");
            sym(a.recover, "snd_pcm_recover");
            sym(a.drop, "snd_pcm_drop");
            sym(a.close, "snd_pcm_close");
            sym(a.delay, "snd_pcm_delay");
            sym(a.nameHint, "snd_device_name_hint");
            sym(a.hintGet, "snd_device_name_get_hint");
            sym(a.hintFree, "snd_device_name_free_hint");
            a.ok = a.pcmOpen && a.setParams && a.writei && a.recover && a.drop && a.close && a.delay;
            return a;
        }();
        return alsa;
    }
};

class AlsaOut : public AudioOut {
public:
    AlsaOut(snd_pcm_t *pcm, int rate, int channels, int bufferMs) : m_pcm(pcm), m_bufferMs(bufferMs)
    {
        m_rate = rate;
        m_channels = channels;
    }
    ~AlsaOut() override
    {
        stop();
        Alsa::get().close(m_pcm);
    }
    bool start(QIODevice *feed) override
    {
        stop();
        m_feed = feed;
        m_frames = 0;
        m_run = true;
        m_thread = std::thread([this] { loop(); });
        return true;
    }
    void stop() override
    {
        if (!m_thread.joinable())
            return;
        m_run = false;
        m_thread.join();
        Alsa::get().drop(m_pcm);
    }
    bool active() const override { return m_run; }
    qint64 processedUSecs() const override { return m_frames.load() * 1'000'000 / qMax(1, m_rate); }
    double queuedSeconds() const override
    {
        snd_pcm_sframes_t frames = 0;
        if (Alsa::get().delay(m_pcm, &frames) < 0)
            return latencySeconds();
        return double(qMax<snd_pcm_sframes_t>(0, frames)) / m_rate;
    }
    double latencySeconds() const override { return m_bufferMs / 1000.0; }

private:
    void loop()
    {
        const Alsa &alsa = Alsa::get();
        const int period = qMax(64, m_rate / 100); // 10 ms writes
        std::vector<float> buffer(size_t(period) * m_channels);
        const qint64 bytes = qint64(buffer.size() * sizeof(float));
        while (m_run) {
            qint64 got = m_feed->read(reinterpret_cast<char *>(buffer.data()), bytes);
            if (got < bytes)
                std::memset(reinterpret_cast<char *>(buffer.data()) + qMax<qint64>(0, got), 0, size_t(bytes - qMax<qint64>(0, got)));
            const float *at = buffer.data();
            snd_pcm_uframes_t left = snd_pcm_uframes_t(period);
            while (left > 0 && m_run) {
                snd_pcm_sframes_t written = alsa.writei(m_pcm, at, left);
                if (written < 0) {
                    if (alsa.recover(m_pcm, int(written), 1) < 0)
                        break;
                    continue;
                }
                left -= snd_pcm_uframes_t(written);
                at += written * m_channels;
                m_frames += written;
            }
        }
    }

    snd_pcm_t *m_pcm;
    int m_bufferMs;
    QIODevice *m_feed = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_run{false};
    std::atomic<qint64> m_frames{0};
};

// ---- JACK (libjack.so.0) ------------------------------------------------------------
struct jack_client_t;
struct jack_port_t;
using jack_nframes_t = uint32_t;
constexpr int kJackNoStartServer = 0x01;
constexpr unsigned long kJackPortIsInput = 0x1, kJackPortIsOutput = 0x2, kJackPortIsPhysical = 0x4;
constexpr const char *kJackAudioType = "32 bit float mono audio";

struct Jack {
    jack_client_t *(*clientOpen)(const char *, int, int *, ...) = nullptr;
    int (*clientClose)(jack_client_t *) = nullptr;
    jack_port_t *(*portRegister)(jack_client_t *, const char *, const char *, unsigned long, unsigned long) = nullptr;
    void *(*portBuffer)(jack_port_t *, jack_nframes_t) = nullptr;
    const char *(*portName)(const jack_port_t *) = nullptr;
    int (*setProcess)(jack_client_t *, int (*)(jack_nframes_t, void *), void *) = nullptr;
    int (*activate)(jack_client_t *) = nullptr;
    int (*deactivate)(jack_client_t *) = nullptr;
    jack_nframes_t (*sampleRate)(jack_client_t *) = nullptr;
    jack_nframes_t (*bufferSize)(jack_client_t *) = nullptr;
    const char **(*getPorts)(jack_client_t *, const char *, const char *, unsigned long) = nullptr;
    int (*connect)(jack_client_t *, const char *, const char *) = nullptr;
    void (*free)(void *) = nullptr;
    bool ok = false;

    static const Jack &get()
    {
        static const Jack jack = [] {
            Jack j;
            static QLibrary lib(QStringLiteral("jack"), 0);
            if (!lib.load())
                return j;
            auto sym = [&](auto &fn, const char *name) { fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(lib.resolve(name)); };
            sym(j.clientOpen, "jack_client_open");
            sym(j.clientClose, "jack_client_close");
            sym(j.portRegister, "jack_port_register");
            sym(j.portBuffer, "jack_port_get_buffer");
            sym(j.portName, "jack_port_name");
            sym(j.setProcess, "jack_set_process_callback");
            sym(j.activate, "jack_activate");
            sym(j.deactivate, "jack_deactivate");
            sym(j.sampleRate, "jack_get_sample_rate");
            sym(j.bufferSize, "jack_get_buffer_size");
            sym(j.getPorts, "jack_get_ports");
            sym(j.connect, "jack_connect");
            sym(j.free, "jack_free");
            j.ok = j.clientOpen && j.clientClose && j.portRegister && j.portBuffer && j.portName && j.setProcess && j.activate
                   && j.deactivate && j.sampleRate && j.bufferSize && j.getPorts && j.connect && j.free;
            return j;
        }();
        return jack;
    }
    // The physical playback ports, optionally those of one client ("system").
    QStringList playbackPorts(jack_client_t *client, const QString &prefix) const
    {
        QStringList list;
        const char **ports = getPorts(client, nullptr, kJackAudioType, kJackPortIsPhysical | kJackPortIsInput);
        if (!ports)
            return list;
        for (int i = 0; ports[i]; ++i) {
            const QString name = QString::fromUtf8(ports[i]);
            if (prefix.isEmpty() || name.startsWith(prefix + ':'))
                list.append(name);
        }
        free(ports);
        return list;
    }
};

class JackOut : public AudioOut {
public:
    JackOut(jack_client_t *client, std::vector<jack_port_t *> ports, QStringList targets)
        : m_client(client), m_ports(std::move(ports)), m_targets(std::move(targets))
    {
        const Jack &jack = Jack::get();
        m_rate = int(jack.sampleRate(client));
        m_channels = int(m_ports.size());
        m_period = int(jack.bufferSize(client));
        jack.setProcess(client, &JackOut::process, this);
    }
    ~JackOut() override
    {
        stop();
        Jack::get().clientClose(m_client);
    }
    bool start(QIODevice *feed) override
    {
        stop();
        {
            std::lock_guard lock(m_mutex);
            m_feed = feed;
        }
        m_frames = 0;
        const Jack &jack = Jack::get();
        if (jack.activate(m_client) != 0) {
            m_error = QCoreApplication::translate("AudioOut", "JACK wouldn't start the client.");
            return false;
        }
        m_active = true;
        // Out to the speakers: our ports in order onto the chosen ones.
        for (size_t i = 0; i < m_ports.size() && int(i) < m_targets.size(); ++i)
            jack.connect(m_client, jack.portName(m_ports[i]), m_targets[int(i)].toUtf8().constData());
        return true;
    }
    void stop() override
    {
        if (!m_active)
            return;
        Jack::get().deactivate(m_client);
        m_active = false;
        std::lock_guard lock(m_mutex);
        m_feed = nullptr;
    }
    bool active() const override { return m_active; }
    qint64 processedUSecs() const override { return m_frames.load() * 1'000'000 / qMax(1, m_rate); }
    double queuedSeconds() const override { return double(m_period) / qMax(1, m_rate); }
    double latencySeconds() const override { return 2.0 * m_period / qMax(1, m_rate); }

private:
    static int process(jack_nframes_t frames, void *self)
    {
        auto *out = static_cast<JackOut *>(self);
        const Jack &jack = Jack::get();
        const int channels = out->m_channels;
        out->m_interleaved.resize(size_t(frames) * channels);
        qint64 got = 0;
        {
            // The feed has its own lock and never waits long; a busy
            // moment plays silence rather than block JACK.
            std::unique_lock lock(out->m_mutex, std::try_to_lock);
            if (lock.owns_lock() && out->m_feed)
                got = out->m_feed->read(reinterpret_cast<char *>(out->m_interleaved.data()), qint64(out->m_interleaved.size() * sizeof(float)));
        }
        const qint64 have = qMax<qint64>(0, got) / qint64(sizeof(float) * channels);
        for (int c = 0; c < channels; ++c) {
            auto *buffer = static_cast<float *>(jack.portBuffer(out->m_ports[size_t(c)], frames));
            for (jack_nframes_t i = 0; i < frames; ++i)
                buffer[i] = qint64(i) < have ? out->m_interleaved[size_t(i) * channels + c] : 0.0f;
        }
        out->m_frames += frames;
        return 0;
    }

    jack_client_t *m_client;
    std::vector<jack_port_t *> m_ports;
    QStringList m_targets;
    int m_period = 1024;
    std::vector<float> m_interleaved;
    std::mutex m_mutex;
    QIODevice *m_feed = nullptr;
    std::atomic<bool> m_active{false};
    std::atomic<qint64> m_frames{0};
};

} // namespace

std::unique_ptr<AudioOut> AudioOut::open(const QString &deviceClass, const QString &device, int rate, int channels, int bufferMs,
                                         QString *error)
{
    channels = qBound(1, channels, 32);
    if (deviceClass == QLatin1String("alsa")) {
        const Alsa &alsa = Alsa::get();
        if (!alsa.ok) {
            *error = QCoreApplication::translate("AudioOut", "ALSA (libasound) isn't installed.");
            return nullptr;
        }
        snd_pcm_t *pcm = nullptr;
        const QByteArray name = device.isEmpty() ? QByteArray("default") : device.toUtf8();
        if (const int e = alsa.pcmOpen(&pcm, name.constData(), kPcmStreamPlayback, 0); e < 0 || !pcm) {
            *error = QCoreApplication::translate("AudioOut", "ALSA couldn't open %1 (error %2).").arg(QString::fromUtf8(name)).arg(e);
            return nullptr;
        }
        // Soft resampling lets ALSA's plug layer take a rate the card lacks.
        if (const int e = alsa.setParams(pcm, kPcmFormatFloatLE, kPcmAccessRwInterleaved, unsigned(channels), unsigned(rate), 1,
                                         unsigned(qBound(10, bufferMs, 500)) * 1000);
            e < 0) {
            alsa.close(pcm);
            *error = QCoreApplication::translate("AudioOut", "ALSA won't play %1 channels at %2 Hz on %3 (error %4).")
                         .arg(channels).arg(rate).arg(QString::fromUtf8(name)).arg(e);
            return nullptr;
        }
        return std::make_unique<AlsaOut>(pcm, rate, channels, bufferMs);
    }
    if (deviceClass == QLatin1String("jack")) {
        const Jack &jack = Jack::get();
        if (!jack.ok) {
            *error = QCoreApplication::translate("AudioOut", "JACK (libjack) isn't installed.");
            return nullptr;
        }
        int status = 0;
        jack_client_t *client = jack.clientOpen("Premiercro", kJackNoStartServer, &status);
        if (!client) {
            *error = QCoreApplication::translate("AudioOut", "No JACK server is running.");
            return nullptr;
        }
        const QStringList targets = jack.playbackPorts(client, device);
        std::vector<jack_port_t *> ports;
        for (int c = 0; c < channels; ++c) {
            const QByteArray portName = QStringLiteral("out_%1").arg(c + 1).toUtf8();
            if (jack_port_t *port = jack.portRegister(client, portName.constData(), kJackAudioType, kJackPortIsOutput, 0))
                ports.push_back(port);
        }
        if (ports.empty()) {
            jack.clientClose(client);
            *error = QCoreApplication::translate("AudioOut", "JACK wouldn't give Premiercro output ports.");
            return nullptr;
        }
        return std::make_unique<JackOut>(client, std::move(ports), targets);
    }
    *error = QCoreApplication::translate("AudioOut", "Unknown device class %1.").arg(deviceClass);
    return nullptr;
}

QVariantList AudioOut::classes()
{
    return {QVariantMap{{"id", "pulse"}, {"name", QCoreApplication::translate("AudioOut", "PulseAudio / PipeWire")}, {"available", true}},
            QVariantMap{{"id", "alsa"}, {"name", QCoreApplication::translate("AudioOut", "ALSA")}, {"available", Alsa::get().ok}},
            QVariantMap{{"id", "jack"}, {"name", QCoreApplication::translate("AudioOut", "JACK")}, {"available", Jack::get().ok}}};
}

QVariantList AudioOut::devices(const QString &deviceClass)
{
    QVariantList list;
    if (deviceClass == QLatin1String("alsa")) {
        const Alsa &alsa = Alsa::get();
        list.append(QVariantMap{{"id", ""}, {"name", QCoreApplication::translate("AudioOut", "Default")}});
        void **hints = nullptr;
        if (!alsa.ok || !alsa.nameHint || !alsa.hintGet || !alsa.hintFree || alsa.nameHint(-1, "pcm", &hints) < 0 || !hints)
            return list;
        for (void **h = hints; *h; ++h) {
            char *name = alsa.hintGet(*h, "NAME"), *desc = alsa.hintGet(*h, "DESC"), *io = alsa.hintGet(*h, "IOID");
            const bool output = !io || std::strcmp(io, "Output") == 0;
            if (name && output && std::strcmp(name, "default") != 0) {
                QString label = desc ? QString::fromUtf8(desc).replace('\n', QStringLiteral(" — ")) : QString::fromUtf8(name);
                list.append(QVariantMap{{"id", QString::fromUtf8(name)}, {"name", label}});
            }
            std::free(name);
            std::free(desc);
            std::free(io);
        }
        alsa.hintFree(hints);
    } else if (deviceClass == QLatin1String("jack")) {
        const Jack &jack = Jack::get();
        list.append(QVariantMap{{"id", "system"}, {"name", QCoreApplication::translate("AudioOut", "System playback ports")}});
        if (!jack.ok)
            return list;
        int status = 0;
        jack_client_t *client = jack.clientOpen("Premiercro probe", kJackNoStartServer, &status);
        if (!client)
            return list;
        QStringList clients;
        for (const QString &port : jack.playbackPorts(client, QString())) {
            const QString owner = port.section(':', 0, 0);
            if (owner != QLatin1String("system") && !clients.contains(owner))
                clients.append(owner);
        }
        for (const QString &owner : clients)
            list.append(QVariantMap{{"id", owner}, {"name", owner}});
        jack.clientClose(client);
    }
    return list;
}
