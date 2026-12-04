#include "transcriber.h"

#include "mediainfo.h"
#include "timeline.h"
#include "transcriptedit.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

QString findOnPath(const QStringList &names)
{
    for (const QString &name : names)
        if (const QString found = QStandardPaths::findExecutable(name); !found.isEmpty())
            return found;
    return {};
}

// whisper.cpp needs a ggml model file; look where people keep them, best
// model first.
QString findGgmlModel()
{
    const QString home = QDir::homePath();
    const QStringList folders{home + "/.cache/whisper.cpp", home + "/.local/share/whisper.cpp/models", home + "/.local/share/whisper.cpp",
                              home + "/whisper.cpp/models", home + "/.cache/whisper", home + "/models",
                              "/usr/share/whisper.cpp/models", "/usr/local/share/whisper.cpp/models", "/usr/share/whisper-cpp/models",
                              "/usr/local/share/whisper-cpp/models", "/opt/homebrew/share/whisper-cpp", "/opt/homebrew/share/whisper-cpp/models"};
    const QStringList preference{"large-v3-turbo", "large-v3", "medium", "small", "base", "tiny"};
    QString best;
    int bestRank = 1000;
    for (const QString &folder : folders) {
        const QFileInfoList files = QDir(folder).entryInfoList({"ggml-*.bin"}, QDir::Files);
        for (const QFileInfo &file : files) {
            const QString name = file.completeBaseName().mid(5); // after "ggml-"
            int rank = 500;
            for (int i = 0; i < preference.size(); ++i)
                if (name.startsWith(preference[i])) {
                    rank = i * 2 + (name.contains(".en") ? 1 : 0) + (name.contains("q5") || name.contains("q8") ? 0 : 0);
                    break;
                }
            if (rank < bestRank) {
                bestRank = rank;
                best = file.absoluteFilePath();
            }
        }
    }
    return best;
}

// Whisper writes what was meant, not what was said, unless its prompt
// shows disfluencies; this one does.
QString fillerPrompt()
{
    return QStringLiteral("Umm, let me think, uh... Hmm, so, um, I was, uh, like, thinking.");
}

double secondsOfStamp(const QString &stamp)
{
    // "00:01:02,345" or "01:02.345"
    static const QRegularExpression pattern("(?:(\\d+):)?(\\d+):(\\d+)[,.](\\d+)");
    const QRegularExpressionMatch m = pattern.match(stamp);
    if (!m.hasMatch())
        return 0;
    return m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble()
           + m.captured(4).leftJustified(3, '0').left(3).toDouble() / 1000;
}

} // namespace

Transcriber::Transcriber(Timeline *timeline, QObject *parent)
    : QObject(parent)
    , m_timeline(timeline)
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const bool ok = code == 0 && status == QProcess::NormalExit;
        const QString error = QString::fromLocal8Bit(m_process.readAllStandardError()).trimmed().section('\n', -1);
        if (m_step == 1) {
            if (!ok) {
                finish(false, tr("couldn't read its audio"));
                return;
            }
            startEngine();
            return;
        }
        finish(ok, ok ? QString() : error);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false, m_step == 1 ? tr("ffmpeg isn't installed") : tr("the speech engine didn't start"));
    });
    // Progress: whisper.cpp prints "progress = 42%" on stderr; Whisper
    // prints each segment as "[00:12.000 --> 00:15.000] text".
    auto read = [this](const QByteArray &bytes) {
        static const QRegularExpression percent("progress\\s*=\\s*(\\d+)%");
        static const QRegularExpression stamp("\\[([\\d:.,]+)\\s*-->\\s*([\\d:.,]+)\\]");
        const QString text = QString::fromLocal8Bit(bytes);
        double value = -1;
        for (auto it = percent.globalMatch(text); it.hasNext();)
            value = it.next().captured(1).toDouble() / 100;
        if (value < 0 && m_durationUs > 0)
            for (auto it = stamp.globalMatch(text); it.hasNext();)
                value = secondsOfStamp(it.next().captured(2)) / (m_durationUs / 1e6);
        if (value >= 0 && m_step == 2) {
            m_progress = 0.1 + 0.9 * qBound(0.0, value, 1.0);
            emit changed();
        }
    };
    connect(&m_process, &QProcess::readyReadStandardError, this, [this, read] { read(m_process.readAllStandardError()); });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this, read] { read(m_process.readAllStandardOutput()); });
}

Transcriber::~Transcriber()
{
    cancelAll();
}

void Transcriber::setOptions(const Options &options)
{
    m_options = options;
    m_failed.clear();
    bump();
}

void Transcriber::bump()
{
    ++m_revision;
    emit changed();
}

QString Transcriber::engine() const
{
    if (!m_options.command.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(m_options.command);
        return !found.isEmpty() ? found : (QFileInfo(m_options.command).isExecutable() ? m_options.command : QString());
    }
    return findOnPath({"whisper-cli", "whisper-cpp", "whisper.cpp", "whisper", "whisper-ctranslate2"});
}

bool Transcriber::isCpp() const
{
    const QString name = QFileInfo(engine()).fileName();
    return name.contains("cli") || name.contains("cpp") || name == "main";
}

QString Transcriber::model() const
{
    if (!isCpp())
        return m_options.model.isEmpty() ? QStringLiteral("base") : m_options.model;
    if (!m_options.model.isEmpty() && QFileInfo::exists(m_options.model))
        return m_options.model;
    return findGgmlModel();
}

QString Transcriber::storePath(const QString &path) const
{
    if (m_options.cache == "none")
        return {};
    if (m_options.cache == "nextToMedia" && QFileInfo(QFileInfo(path).absolutePath()).isWritable())
        return path + ".transcript.json";
    const QString key = QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24));
    return QDir(m_options.cacheFolder).filePath("transcripts/" + key + ".json");
}

bool Transcriber::hasTranscript(const QString &path) const
{
    // Loaded, so a stored transcript of an older version of the file (one
    // re-encoded or replaced at the same path) doesn't count as one.
    return loadStore(path);
}

bool Transcriber::loadStore(const QString &path) const
{
    if (m_memory.contains(path))
        return true;
    const QString store = storePath(path);
    QFile file(store);
    if (store.isEmpty() || !file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value("modified").toString() != QFileInfo(path).lastModified().toString(Qt::ISODate))
        return false;
    const_cast<Transcriber *>(this)->m_memory.insert(path, root.value("segments").toArray().toVariantList());
    return true;
}

QVariantList Transcriber::transcriptOf(const QString &path) const
{
    if (!loadStore(path))
        return {};
    return m_memory.value(path);
}

bool Transcriber::replaceTranscript(const QString &path, const QVariantList &segments)
{
    if (path.isEmpty())
        return false;
    m_memory.insert(path, segments);
    writeStore(path, segments);
    bump();
    return true;
}

void Transcriber::writeStore(const QString &path, const QVariantList &segments) const
{
    const QString store = storePath(path);
    if (store.isEmpty())
        return;
    QDir().mkpath(QFileInfo(store).absolutePath());
    QSaveFile file(store);
    if (file.open(QIODevice::WriteOnly)) {
        const QJsonObject root{{"media", path}, {"modified", QFileInfo(path).lastModified().toString(Qt::ISODate)},
                               {"engine", QFileInfo(engine()).fileName()}, {"segments", QJsonArray::fromVariantList(segments)}};
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

bool Transcriber::clearTranscript(const QString &path)
{
    m_memory.remove(path);
    const QString store = storePath(path);
    const bool removed = !store.isEmpty() && QFile::remove(store);
    bump();
    return removed;
}

void Transcriber::transcribe(const QStringList &paths)
{
    for (const QString &path : paths) {
        if (path.isEmpty() || path.contains("://") || m_queue.contains(path) || path == m_current)
            continue;
        const MediaInfo info = MediaInfo::probe(path);
        if (!info.hasAudio)
            continue;
        m_queue.append(path);
    }
    emit changed();
    if (m_current.isEmpty())
        next();
}

QStringList Transcriber::sequencePathsWithout() const
{
    QStringList paths;
    const TimelineState &state = m_timeline->state();
    for (const Clip &clip : state.clips)
        if (!clip.video && !clip.path.isEmpty() && !clip.path.contains("://") && !paths.contains(clip.path)
            && !hasTranscript(clip.path) && !m_failed.contains(clip.path))
            paths.append(clip.path);
    return paths;
}

int Transcriber::transcribeSequence()
{
    const QStringList paths = sequencePathsWithout();
    transcribe(paths);
    return int(paths.size());
}

void Transcriber::cancelAll()
{
    m_queue.clear();
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
    m_current.clear();
    m_work.reset();
    emit changed();
}

void Transcriber::next()
{
    m_work.reset();
    if (m_queue.isEmpty()) {
        m_current.clear();
        emit changed();
        return;
    }
    m_current = m_queue.takeFirst();
    m_progress = 0;
    m_lastError.clear();
    if (engine().isEmpty()) {
        finish(false, tr("no speech engine is installed (whisper.cpp's whisper-cli or OpenAI Whisper)"));
        return;
    }
    if (model().isEmpty()) {
        finish(false, tr("whisper.cpp needs a model file (ggml-base.bin, say); set it in Preferences > Media Analysis & Transcription"));
        return;
    }
    m_work = std::make_unique<QTemporaryDir>();
    m_durationUs = MediaInfo::probe(m_current).durationUs;
    emit changed();
    // Step 1: the sound as 16 kHz mono, what whisper models take.
    m_step = 1;
    m_process.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-i", m_current, "-vn", "-ac", "1", "-ar", "16000",
                               "-c:a", "pcm_s16le", m_work->filePath("audio.wav")});
}

QString Transcriber::promptText() const
{
    // The project's vocabulary (names, product terms) leads, so whisper
    // spells them as I do; the filler sample keeps "um" and "uh".
    QStringList parts;
    if (!m_options.vocabulary.trimmed().isEmpty())
        parts << m_options.vocabulary.trimmed();
    if (m_options.keepFillers)
        parts << fillerPrompt();
    return parts.join(' ');
}

QString Transcriber::vadModel() const
{
    if (!isCpp() || !m_options.skipSilence)
        return {};
    if (m_vadChecked != engine()) {
        m_vadChecked = engine();
        QProcess help;
        help.start(engine(), {"--help"});
        help.waitForFinished(5000);
        const QByteArray text = help.readAllStandardOutput() + help.readAllStandardError();
        m_vadFound.clear();
        if (text.contains("--vad")) {
            const QString home = QDir::homePath();
            for (const QString &folder : {QFileInfo(model()).absolutePath(), home + "/.cache/whisper.cpp", home + "/.local/share/whisper.cpp/models",
                                          QString("/usr/share/whisper.cpp/models"), QString("/usr/local/share/whisper.cpp/models")}) {
                const QFileInfoList files = QDir(folder).entryInfoList({"ggml-silero*.bin", "*vad*.bin"}, QDir::Files);
                if (!files.isEmpty()) {
                    m_vadFound = files.first().absoluteFilePath();
                    break;
                }
            }
        }
    }
    return m_vadFound;
}

// Without whisper's VAD, an energy gate: the quiet stretches come out of
// the audio before decoding (less to decode, fewer hallucinated words in
// the silence), and the times are mapped back afterwards.
void Transcriber::gateSilence(const QString &wav)
{
    m_gate.clear();
    if (!m_options.skipSilence || !vadModel().isEmpty())
        return;
    QFile file(wav);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray bytes = file.readAll();
    file.close();
    const qsizetype dataAt = bytes.indexOf("data");
    if (dataAt < 0 || bytes.size() < dataAt + 8)
        return;
    const qsizetype start = dataAt + 8;
    const qsizetype count = (bytes.size() - start) / 2;
    QVector<float> samples(count);
    const auto *pcm = reinterpret_cast<const qint16 *>(bytes.constData() + start);
    for (qsizetype i = 0; i < count; ++i)
        samples[i] = pcm[i] / 32768.0f;
    const QVector<silence::Range> regions = silence::speechRegions(samples, 16000, -45, 16000, 4000);
    qint64 kept = 0;
    for (const silence::Range &r : regions)
        kept += r.end - r.start;
    // Not worth it for less than a tenth cut, or when it would cut it all.
    if (regions.isEmpty() || kept > count * 9 / 10)
        return;
    QByteArray out = bytes.left(start);
    for (const silence::Range &r : regions)
        out.append(bytes.constData() + start + r.start * 2, (r.end - r.start) * 2);
    const quint32 dataBytes = quint32(kept * 2), riff = quint32(out.size() - 8);
    memcpy(out.data() + dataAt + 4, &dataBytes, 4);
    memcpy(out.data() + 4, &riff, 4);
    QSaveFile gated(wav);
    if (gated.open(QIODevice::WriteOnly) && gated.write(out) == out.size() && gated.commit())
        m_gate = regions;
}

void Transcriber::startEngine()
{
    m_step = 2;
    m_progress = 0.1;
    emit changed();
    const QString wav = m_work->filePath("audio.wav");
    gateSilence(wav);
    QStringList args;
    if (isCpp()) {
        // Full JSON: each token's time, for word-level editing.
        args << "-m" << model() << "-f" << wav << "-ojf" << "-of" << m_work->filePath("out") << "-pp"
             << "-l" << (m_options.autoLanguage ? QStringLiteral("auto") : m_options.language)
             << "-t" << QString::number(qBound(1, QThread::idealThreadCount() - 1, 8));
        // Speaker turns need a tinydiarize model.
        if (m_options.speakers && model().contains("tdrz"))
            args << "-tdrz";
        if (const QString prompt = promptText(); !prompt.isEmpty())
            args << "--prompt" << prompt;
        // whisper.cpp's own voice activity detection skips silence before
        // decoding, when this build has it and a VAD model is installed.
        if (const QString vad = vadModel(); !vad.isEmpty())
            args << "--vad" << "-vm" << vad;
    } else {
        args << wav << "--model" << model() << "--output_format" << "json" << "--output_dir" << m_work->path()
             << "--verbose" << "True" << "--fp16" << "False" << "--word_timestamps" << "True";
        if (const QString prompt = promptText(); !prompt.isEmpty())
            args << "--initial_prompt" << prompt;
        if (!m_options.autoLanguage)
            args << "--language" << m_options.language;
    }
    m_process.start(engine(), args);
}

void Transcriber::finish(bool ok, const QString &error)
{
    const QString path = m_current;
    QVariantList segments;
    if (ok && m_work) {
        QFile out(m_work->filePath(isCpp() ? "out.json" : "audio.json"));
        if (out.open(QIODevice::ReadOnly))
            segments = isCpp() ? parseWhisperCpp(out.readAll()) : parseWhisper(out.readAll());
        else
            ok = false;
    }
    if (ok && !m_gate.isEmpty())
        segments = transcript::ungate(segments, m_gate, 16000);
    if (ok) {
        m_memory.insert(path, segments);
        writeStore(path, segments);
        emit message(tr("Transcribed %1").arg(QFileInfo(path).fileName()));
        emit transcribed(path);
    } else if (!path.isEmpty()) {
        m_failed.insert(path);
        m_lastError = error.isEmpty() ? tr("the speech engine stopped") : error;
        emit message(tr("Couldn't transcribe %1: %2").arg(QFileInfo(path).fileName(), m_lastError));
    }
    m_current.clear();
    m_step = 0;
    bump();
    next();
}

QVariantList Transcriber::parseWhisperCpp(const QByteArray &json)
{
    QVariantList segments;
    int speaker = 1;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).object().value("transcription").toArray()) {
        const QJsonObject s = value.toObject();
        const QJsonObject offsets = s.value("offsets").toObject();
        const double start = offsets.contains("from") ? offsets.value("from").toDouble() / 1000 : secondsOfStamp(s.value("timestamps").toObject().value("from").toString());
        const double end = offsets.contains("to") ? offsets.value("to").toDouble() / 1000 : secondsOfStamp(s.value("timestamps").toObject().value("to").toString());
        const QString text = s.value("text").toString().trimmed();
        if (text.isEmpty() || (text.startsWith("[") && text.endsWith("]")))
            continue; // [BLANK_AUDIO], [Music]
        QVariantMap segment{{"start", start}, {"end", qMax(end, start + 0.1)}, {"text", text}, {"speaker", speaker}};
        // -ojf: tokens with times; a token starting with a space starts a
        // word, the rest join the word before.
        QVariantList words;
        QString word;
        double wordStart = 0, wordEnd = 0;
        // A word is as sure as its least sure token.
        double wordP = 1;
        auto flush = [&] {
            if (!word.trimmed().isEmpty())
                words.append(QVariantMap{{"start", wordStart}, {"end", qMax(wordEnd, wordStart + 0.02)}, {"text", word.trimmed()},
                                         {"p", std::round(wordP * 1000) / 1000}});
            word.clear();
            wordP = 1;
        };
        for (const QJsonValue &t : s.value("tokens").toArray()) {
            const QJsonObject token = t.toObject();
            const QString piece = token.value("text").toString();
            if (piece.startsWith("[_") || piece.isEmpty())
                continue; // [_BEG_], [_TT_150], [_SOT_]...
            const QJsonObject at = token.value("offsets").toObject();
            const double from = at.value("from").toDouble() / 1000, to = at.value("to").toDouble() / 1000;
            if (piece.startsWith(' ') || word.isEmpty()) {
                flush();
                wordStart = from;
            }
            word += piece;
            wordEnd = to;
            if (token.contains("p"))
                wordP = qMin(wordP, token.value("p").toDouble());
        }
        flush();
        if (!words.isEmpty())
            segment.insert("words", words);
        segments.append(segment);
        if (s.value("speaker_turn_next").toBool())
            ++speaker;
    }
    return segments;
}

QVariantList Transcriber::parseWhisper(const QByteArray &json)
{
    QVariantList segments;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).object().value("segments").toArray()) {
        const QJsonObject s = value.toObject();
        const QString text = s.value("text").toString().trimmed();
        if (text.isEmpty())
            continue;
        QVariantMap segment{{"start", s.value("start").toDouble()}, {"end", s.value("end").toDouble()}, {"text", text},
                            {"speaker", s.contains("speaker") ? s.value("speaker").toVariant() : QVariant(1)}};
        // --word_timestamps True.
        QVariantList words;
        for (const QJsonValue &w : s.value("words").toArray()) {
            const QJsonObject o = w.toObject();
            const QString word = o.value("word").toString().trimmed();
            if (!word.isEmpty())
                words.append(QVariantMap{{"start", o.value("start").toDouble()}, {"end", o.value("end").toDouble()}, {"text", word},
                                         {"p", o.value("probability").toDouble(1)}});
        }
        if (!words.isEmpty())
            segment.insert("words", words);
        segments.append(segment);
    }
    return segments;
}

QVariantList Transcriber::sequenceTranscript() const
{
    struct Line {
        qint64 start, end;
        QString text;
        QVariant speaker;
        int clipId;
        QString path;
        QVariantList words;
        int segment;
    };
    QVector<Line> lines;
    const TimelineState &state = m_timeline->state();
    const double fps = qMax(1.0, state.fps());
    QSet<QString> seen; // a stereo pair broken out to mono clips says it once
    for (const Clip &clip : state.clips) {
        if (clip.video || !clip.enabled || clip.ignoreTranscript || clip.path.isEmpty() || clip.reverse || qAbs(clip.speed - 1) > 1e-6)
            continue;
        if (state.validTrack(clip.track) && state.tracks[clip.track].muted)
            continue;
        const QString key = clip.path + "@" + QString::number(clip.start) + "/" + QString::number(clip.in);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        const QVariantList segments = transcriptOf(clip.path);
        for (int segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
            const QVariantMap s = segments[segmentIndex].toMap();
            const qint64 from = qint64(std::floor(s.value("start").toDouble() * fps)), to = qint64(std::ceil(s.value("end").toDouble() * fps));
            const qint64 a = qMax(from, clip.in), b = qMin(to, clip.in + clip.duration);
            if (b <= a)
                continue;
            // Its words, in sequence frames; those trimmed off the clip go.
            QVariantList words;
            const QVariantList sourceWords = wordsOf(s);
            for (int wordIndex = 0; wordIndex < sourceWords.size(); ++wordIndex) {
                const QVariantMap word = sourceWords[wordIndex].toMap();
                const qint64 wa = qMax(qint64(std::floor(word.value("start").toDouble() * fps)), clip.in);
                const qint64 wb = qMin(qint64(std::ceil(word.value("end").toDouble() * fps)), clip.in + clip.duration);
                if (wb <= wa)
                    continue;
                const QString text = word.value("text").toString();
                // Where the word lives in the file's transcript (to fix it)
                // and how sure whisper was of it.
                words.append(QVariantMap{{"start", wa - clip.in + clip.start}, {"end", wb - clip.in + clip.start},
                                         {"text", text}, {"filler", isFiller(text)}, {"word", wordIndex},
                                         {"p", word.value("p", 1.0)}});
            }
            lines.append({a - clip.in + clip.start, b - clip.in + clip.start, s.value("text").toString(), s.value("speaker"), clip.id, clip.path, words,
                          segmentIndex});
        }
    }
    std::sort(lines.begin(), lines.end(), [](const Line &x, const Line &y) { return x.start < y.start; });
    QVariantList result;
    for (const Line &line : lines)
        result.append(QVariantMap{{"start", line.start}, {"end", line.end}, {"text", line.text}, {"speaker", line.speaker},
                                  {"clipId", line.clipId}, {"path", line.path}, {"words", line.words}, {"segment", line.segment}});
    return result;
}

bool Transcriber::isFiller(const QString &word)
{
    // Hesitations, with their spellings drawn out ("ummm", "uhh").
    static const QRegularExpression filler("^(u+h*m+|u+h+|e+r+m*|a+h+|h+m+|m+h*m+|uh-?huh|mm-?hmm)$",
                                           QRegularExpression::CaseInsensitiveOption);
    QString bare = word.trimmed();
    static const QRegularExpression edges("^[^\\w]+|[^\\w]+$");
    bare.remove(edges);
    return !bare.isEmpty() && filler.match(bare).hasMatch();
}

QVariantList Transcriber::wordsOf(const QVariantMap &segment)
{
    const QVariantList own = segment.value("words").toList();
    if (!own.isEmpty())
        return own;
    // An older transcript, or an engine without word times: each word gets
    // the segment's time by its share of the letters.
    const QStringList words = segment.value("text").toString().split(' ', Qt::SkipEmptyParts);
    const double start = segment.value("start").toDouble(), end = segment.value("end").toDouble();
    qsizetype letters = 0;
    for (const QString &w : words)
        letters += w.size() + 1;
    QVariantList list;
    double at = start;
    for (const QString &w : words) {
        const double length = letters > 0 ? (end - start) * (w.size() + 1) / double(letters) : 0;
        list.append(QVariantMap{{"start", at}, {"end", at + length}, {"text", w}, {"estimated", true}});
        at += length;
    }
    return list;
}

QVariantList Transcriber::fillerWords() const
{
    QVariantList found;
    for (const QVariant &l : sequenceTranscript()) {
        const QVariantMap line = l.toMap();
        for (const QVariant &w : line.value("words").toList()) {
            QVariantMap word = w.toMap();
            if (word.value("filler").toBool()) {
                word.insert("clipId", line.value("clipId"));
                found.append(word);
            }
        }
    }
    return found;
}

QVariantList Transcriber::pauses(double minSeconds) const
{
    const double fps = qMax(1.0, m_timeline->state().fps());
    const qint64 least = qMax<qint64>(1, std::llround(minSeconds * fps));
    // Every word on the sequence, in order; a pause is a stretch no word
    // (on any clip) covers.
    QVector<QPair<qint64, qint64>> spans;
    for (const QVariant &l : sequenceTranscript())
        for (const QVariant &w : l.toMap().value("words").toList())
            spans.append({w.toMap().value("start").toLongLong(), w.toMap().value("end").toLongLong()});
    std::sort(spans.begin(), spans.end());
    QVariantList found;
    qint64 reach = -1;
    for (const auto &span : spans) {
        if (reach >= 0 && span.first - reach >= least)
            found.append(QVariantMap{{"start", reach}, {"end", span.first}});
        reach = qMax(reach, span.second);
    }
    return found;
}

int Transcriber::deleteRanges(const QVariantList &ranges, const QString &label)
{
    // Merged, then taken out last first so earlier ones keep their place.
    QVector<QPair<qint64, qint64>> spans;
    for (const QVariant &r : ranges) {
        const QVariantMap range = r.toMap();
        const qint64 a = range.value("start").toLongLong(), b = range.value("end").toLongLong();
        if (b > a && a >= 0)
            spans.append({a, b});
    }
    std::sort(spans.begin(), spans.end());
    QVector<QPair<qint64, qint64>> merged;
    for (const auto &span : spans) {
        if (!merged.isEmpty() && span.first <= merged.last().second)
            merged.last().second = qMax(merged.last().second, span.second);
        else
            merged.append(span);
    }
    if (merged.isEmpty())
        return 0;
    int count = 0;
    m_timeline->editWith(label, [&](TimelineState &state) {
        for (auto it = merged.crbegin(); it != merged.crend(); ++it)
            if (state.lift(it->first, it->second, true))
                ++count;
    });
    return count;
}

int Transcriber::deleteFillerWords()
{
    return deleteRanges(fillerWords(), tr("Delete Filler Words"));
}

int Transcriber::deletePauses(double minSeconds, int handleFrames)
{
    QVariantList trimmed;
    for (const QVariant &p : pauses(minSeconds)) {
        const QVariantMap pause = p.toMap();
        const qint64 a = pause.value("start").toLongLong() + handleFrames, b = pause.value("end").toLongLong() - handleFrames;
        if (b > a)
            trimmed.append(QVariantMap{{"start", a}, {"end", b}});
    }
    return deleteRanges(trimmed, tr("Delete Pauses"));
}

int Transcriber::createCaptions(int maxChars, bool replaceExisting)
{
    return createCaptionsWith(QVariantMap{{"maxChars", maxChars}, {"replace", replaceExisting}});
}

int Transcriber::createCaptionsWith(const QVariantMap &options)
{
    const QVariantList lines = sequenceTranscript();
    if (lines.isEmpty())
        return 0;
    // Create Captions: Maximum length in characters, Lines (single or
    // double), Minimum duration, Gap between captions, and Single word
    // (one word per caption, as social video uses).
    const bool singleWord = options.value("singleWord").toBool();
    const int maxChars = qMax(singleWord ? 1 : 16, options.value("maxChars", 42).toInt());
    const int linesPer = options.value("lines", 2).toInt() == 1 ? 1 : 2;
    const bool replaceExisting = options.value("replace").toBool();
    const TimelineState &now = m_timeline->state();
    const qint64 minFrames = std::llround(qMax(0.0, options.value("minSeconds", 0).toDouble()) * now.fps());
    const qint64 gap = qMax<qint64>(0, options.value("gapFrames", 0).toLongLong());
    int count = 0;
    m_timeline->editWith(tr("Create Captions"), [&](TimelineState &state) {
        if (replaceExisting)
            while (!state.captions.isEmpty())
                state.removeCaption(state.captions.first().id);
        qint64 lastEnd = 0;
        for (const QVariant &v : lines) {
            const QVariantMap line = v.toMap();
            const qint64 start = qMax(line.value("start").toLongLong(), lastEnd);
            const qint64 end = line.value("end").toLongLong();
            if (end <= start)
                continue;
            // Words into pieces of up to maxChars a line, each given time by
            // its share of the characters.
            const QStringList words = line.value("text").toString().split(' ', Qt::SkipEmptyParts);
            QStringList pieces;
            if (singleWord) {
                pieces = words;
            } else {
                QString piece;
                for (const QString &word : words) {
                    if (!piece.isEmpty() && piece.size() + 1 + word.size() > maxChars * linesPer) {
                        pieces.append(piece);
                        piece.clear();
                    }
                    piece += (piece.isEmpty() ? "" : " ") + word;
                }
                if (!piece.isEmpty())
                    pieces.append(piece);
            }
            qint64 total = 0;
            for (const QString &p : pieces)
                total += p.size();
            qint64 at = start;
            for (int i = 0; i < pieces.size() && at < end; ++i) {
                QString text = pieces[i];
                // Double lines: break near the middle.
                if (linesPer == 2 && !singleWord && text.size() > maxChars) {
                    int cut = text.lastIndexOf(' ', text.size() / 2 + 4);
                    if (cut <= 0)
                        cut = text.indexOf(' ', text.size() / 2);
                    if (cut > 0)
                        text[cut] = '\n';
                }
                qint64 length = i == pieces.size() - 1 ? end - at : qMax<qint64>(1, (end - start) * pieces[i].size() / qMax<qint64>(1, total));
                length = qMin(qMax(length, minFrames), end - at);
                // The gap comes out of this caption's tail, never below a frame.
                const qint64 shown = i < pieces.size() - 1 ? qMax<qint64>(1, length - gap) : length;
                if (shown <= 0)
                    break;
                state.addCaption(at, shown, text);
                at += length;
                ++count;
            }
            lastEnd = end;
        }
    });
    return count;
}
