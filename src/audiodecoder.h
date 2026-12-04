#pragma once

#include "ffmpeg.h"

#include <QString>
#include <vector>

// Decodes one file's audio to interleaved stereo float at a fixed rate.
// Sequential reads decode forward; a jump seeks. Reads outside the media are
// silence, so the mixer never has to special-case edges.
class AudioDecoder {
public:
    // `channels` 2 reads stereo (folded per the mixdown type); 6 reads 5.1
    // (L, R, C, LFE, Ls, Rs) for a 5.1 track in a 5.1 sequence. With `raw`,
    // `channels` source channels come out in their own order (an Adaptive
    // track routes them), missing ones silent.
    explicit AudioDecoder(const QString &path, int sampleRate = 48000, int channels = 2, bool raw = false);
    ~AudioDecoder();

    AudioDecoder(const AudioDecoder &) = delete;
    AudioDecoder &operator=(const AudioDecoder &) = delete;

    bool isOpen() const { return m_open; }
    int sampleRate() const { return m_rate; }
    bool atEnd() const { return m_eof && available() == 0; }

    int outputChannels() const { return m_out; }
    bool raw() const { return m_raw; }
    // Fills `frames` frames (outputChannels() floats each) starting at `sample`,
    // counted from the start of the media at sampleRate().
    void read(qint64 sample, int frames, float *out);

    // Preferences > Audio > 5.1 Mixdown Type: "front", "frontRear",
    // "frontLfe" or "all". Media with more than two channels folds to stereo
    // with it; decoders already open pick it up on their next frame.
    static void setMixdown(const QString &type);
    static QString mixdown();
    // The stereo fold for `layout` under a mixdown type: 2 rows (left, right)
    // of layout.nb_channels gains each. Mono and stereo get none (empty).
    static std::vector<double> mixdownMatrix(const AVChannelLayout &layout, const QString &type);

    // One source channel alone on both sides (a clip broken out to mono
    // from 5.1 or multichannel media), or -1 for the stereo fold.
    // A second channel makes a pair: `channel` on the left, `right` on the right.
    void setPick(int channel, int right = -1);
    int pick() const { return m_pick; }
    // Modify > Audio Channels > 5.1: the first six source channels are L,
    // R, C, LFE, Ls, Rs whatever layout the file names (an 8-channel
    // broadcast file with 5.1 on 1-6, or six unnamed channels).
    void setSurround(bool on);
    bool surround() const { return m_surround; }
    // How many channels the stream has.
    // Whether this reads the media's conformed audio (.cfa) rather than decoding it.
    bool conformed() const { return m_conformed; }
    int channelCount() const { return m_codec ? m_codec->ch_layout.nb_channels : 0; }

private:
    void seek(qint64 sample);
    bool decodeMore();
    bool setUpResampler(const AVFrame *frame);
    void append(const AVFrame *frame);
    qint64 available() const { return qint64(m_fifo.size() / size_t(m_out)) - m_head; }

    int m_rate;
    int m_out = 2;
    bool m_raw = false;
    bool m_open = false;
    bool m_conformed = false;
    AVFormatContext *m_format = nullptr;
    AVCodecContext *m_codec = nullptr;
    AVPacket *m_packet = nullptr;
    AVFrame *m_frame = nullptr;
    SwrContext *m_swr = nullptr;
    int m_swrFormat = -1;
    int m_swrRate = 0;
    int m_swrMixdown = -1; // the mixdown generation m_swr was built with
    int m_pick = -1;
    int m_pickRight = -1;
    int m_swrPickRight = -1;
    int m_swrPick = -1;
    bool m_surround = false;
    bool m_swrSurround = false;
    AVChannelLayout m_swrLayout{};

    int m_stream = -1;
    AVRational m_timeBase{1, 1};
    qint64 m_startPts = 0;

    std::vector<float> m_fifo;
    qint64 m_head = 0;      // frames already consumed at the front of m_fifo
    qint64 m_fifoStart = 0; // sample number of m_fifo[m_head]
    qint64 m_floor = 0;     // nothing before this exists without a seek
    bool m_positioned = false;
    bool m_inputDone = false;
    bool m_eof = false;
    int m_failures = 0;
};
