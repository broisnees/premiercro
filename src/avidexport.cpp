#include "avidexport.h"

#include "compoundfile.h"
#include "mediainfo.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QMap>
#include <QSysInfo>
#include <QUrl>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <cmath>

namespace avidexport {

namespace {

// Avid names video formats by their lines; anything else is CUSTOM.
QString videoFormat(int width, int height, double fps)
{
    if (height == 1080)
        return "1080";
    if (height == 720)
        return "720";
    if (width == 720 && height == 480)
        return "NTSC";
    if (width == 720 && height == 576)
        return "PAL";
    if (height == 2160 && width == 3840)
        return "UHD";
    Q_UNUSED(fps);
    return "CUSTOM";
}

QString rate(double fps)
{
    QString text = QString::number(fps, 'f', 2);
    while (text.endsWith('0'))
        text.chop(1);
    if (text.endsWith('.'))
        text.chop(1);
    return text;
}

QString clean(QString text)
{
    // Tabs and line breaks would start a new field or row.
    return text.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ');
}

}

QString ale(const TimelineState &state)
{
    struct Source {
        QString path, name;
        bool video = false;
        int audio = 0;
        qint64 markIn = -1, markOut = -1;
        QString comment;
    };
    // By path, so the rows come out in a stable order.
    QMap<QString, Source> sources;
    for (const Clip &clip : state.clips) {
        if (clip.kind != "media" || clip.path.isEmpty() || !state.validTrack(clip.track))
            continue;
        Source &source = sources[clip.path];
        source.path = clip.path;
        if (source.name.isEmpty())
            source.name = QFileInfo(clip.path).completeBaseName();
        const double a = clip.sourceAt(clip.start), b = clip.sourceAt(clip.end());
        const qint64 from = qMax<qint64>(0, qint64(std::floor(qMin(a, b)))), to = qint64(std::ceil(qMax(a, b)));
        source.markIn = source.markIn < 0 ? from : qMin(source.markIn, from);
        source.markOut = qMax(source.markOut, to);
        if (clip.video)
            source.video = true;
        else
            source.audio = 2;
        if (clip.name != QFileInfo(clip.path).fileName() && !clip.name.isEmpty() && source.comment.isEmpty())
            source.comment = clip.name;
    }

    auto tc = [&](qint64 frame) { return state.timecode(qMax<qint64>(0, frame)); };
    QStringList lines{"Heading", "FIELD_DELIM\tTABS", "VIDEO_FORMAT\t" + videoFormat(state.width, state.height, state.fps()),
                      "AUDIO_FORMAT\t48khz", "FPS\t" + rate(state.fps()), "", "Column",
                      "Name\tTracks\tStart\tEnd\tDuration\tMark IN\tMark OUT\tTape\tSource File\tSource Path\tVideo\tFrame Rate\tAudio SR\tComments",
                      "", "Data"};
    for (Source &source : sources) {
        const MediaInfo info = MediaInfo::probe(source.path);
        if (info.sampleRate > 0)
            source.audio = qMax(source.audio, qMin(info.channels, 8));
        if (info.width > 0)
            source.video = true;
        // The media's own length when it can be read, else what the sequence plays.
        qint64 length = source.markOut;
        for (const Clip &clip : state.clips)
            if (clip.path == source.path && clip.sourceUs >= 0)
                length = qMax(length, state.usToFrames(clip.sourceUs));
        QString tracks = source.video ? "V" : "";
        for (int i = 1; i <= source.audio; ++i)
            tracks += "A" + QString::number(i);
        const QString video = info.width > 0 ? QString("%1x%2 %3").arg(info.width).arg(info.height).arg(info.videoCodec) : QString();
        lines.append(QStringList{clean(source.name), tracks, tc(0), tc(length), tc(length), tc(source.markIn), tc(source.markOut),
                                 clean(source.name), clean(QFileInfo(source.path).fileName()), clean(source.path), clean(video),
                                 info.width > 0 ? rate(info.fps()) : QString(),
                                 info.sampleRate > 0 ? QString::number(info.sampleRate) : QString(), clean(source.comment)}
                         .join('\t'));
    }
    return lines.join('\n') + '\n';
}


// ---- AAF ----------------------------------------------------------------------------

namespace {

// AUIDs are written as Microsoft GUIDs: the first three fields little-endian.
QByteArray auid(const char *text)
{
    QByteArray bytes = QByteArray::fromHex(QByteArray(text).replace('-', ""));
    std::reverse(bytes.begin(), bytes.begin() + 4);
    std::reverse(bytes.begin() + 4, bytes.begin() + 6);
    std::reverse(bytes.begin() + 6, bytes.begin() + 8);
    return bytes;
}

QByteArray u8(int value) { return QByteArray(1, char(value)); }
template <typename T> QByteArray le(T value)
{
    QByteArray bytes(sizeof(T), '\0');
    qToLittleEndian(value, bytes.data());
    return bytes;
}
QByteArray u16(int value) { return le(quint16(value)); }
QByteArray u32(qint64 value) { return le(quint32(value)); }
QByteArray i32(int value) { return le(qint32(value)); }
QByteArray i64(qint64 value) { return le(qint64(value)); }
QByteArray rational(int num, int den) { return i32(num) + i32(den); }
QByteArray text(const QString &value)
{
    QByteArray bytes;
    for (const QChar c : value)
        bytes += u16(c.unicode());
    return bytes + u16(0);
}
QByteArray timestamp(const QDateTime &time)
{
    const QDate d = time.date();
    const QTime t = time.time();
    return u16(d.year()) + u8(d.month()) + u8(d.day()) + u8(t.hour()) + u8(t.minute()) + u8(t.second()) + u8(t.msec() / 10);
}
// A SMPTE UMID: the AAF label, then a fresh material number.
QByteArray mobId()
{
    return QByteArray::fromHex("060a2b340101010501010f2013000000") + QUuid::createUuid().toRfc4122();
}

// Storage names are at most 31 characters: long property names keep their
// ends, as the AAF toolkit shortens them.
QString mangle(const QString &name, quint16 pid, int size)
{
    const QString hex = QString::number(pid, 16);
    const int room = size - hex.size() - 2;
    QString squeezed = name;
    if (name.size() > room) {
        const int half = room / 2;
        squeezed = name.left(half) + '-' + name.right(room - half - 1);
    }
    return squeezed + '-' + hex;
}

// An AAF object: its class and its properties, in the order written.
struct Object {
    enum Form : quint16 { Data = 0x82, Strong = 0x22, Vector = 0x32, Set = 0x3A, Weak = 0x02 };
    struct Property {
        quint16 pid = 0;
        quint16 form = Data;
        QByteArray data;
        QString name;           // strong references: the storage
        QVector<Object> objects;
        quint16 keyPid = 0;     // sets: the property that keys the members
    };
    QByteArray classId;
    QVector<Property> properties;

    explicit Object(const char *cls = nullptr) : classId(cls ? auid(cls) : QByteArray()) {}
    Object &set(quint16 pid, const QByteArray &data)
    {
        properties.append({pid, Data, data, {}, {}, 0});
        return *this;
    }
    Object &strong(quint16 pid, const QString &name, const Object &object)
    {
        properties.append({pid, Strong, {}, mangle(name, pid, 32), {object}, 0});
        return *this;
    }
    Object &vector(quint16 pid, const QString &name, const QVector<Object> &objects)
    {
        properties.append({pid, Vector, {}, mangle(name, pid, 22), objects, 0});
        return *this;
    }
    Object &members(quint16 pid, const QString &name, const QVector<Object> &objects, quint16 keyPid)
    {
        properties.append({pid, Set, {}, mangle(name, pid, 22), objects, keyPid});
        return *this;
    }
    // A weak reference: the referenced-properties path it resolves in, the
    // key property of its target and that key.
    Object &weak(quint16 pid, int path, quint16 keyPid, const QByteArray &key)
    {
        properties.append({pid, Weak, u16(path) + u16(keyPid) + u8(key.size()) + key, {}, {}, 0});
        return *this;
    }
    Object &replace(quint16 pid, const QByteArray &data)
    {
        for (Property &p : properties)
            if (p.pid == pid)
                p.data = data;
        return *this;
    }
    QByteArray value(quint16 pid) const
    {
        for (const Property &p : properties)
            if (p.pid == pid)
                return p.data;
        return {};
    }
};

void writeObject(CompoundFile &file, int storage, const Object &object)
{
    QByteArray header = u8(0x4c) + u8(0x20) + u16(object.properties.size()), values;
    for (const Object::Property &p : object.properties) {
        const QByteArray data = p.form == Object::Data || p.form == Object::Weak ? p.data : text(p.name);
        header += u16(p.pid) + u16(p.form) + u16(data.size());
        values += data;
        if (p.form == Object::Strong) {
            writeObject(file, file.addStorage(storage, p.name, p.objects.first().classId), p.objects.first());
        } else if (p.form == Object::Vector || p.form == Object::Set) {
            // An index stream lists the members' local keys (and for sets,
            // their unique keys); each member is a storage "Name{key}".
            QByteArray index = u32(p.objects.size()) + u32(p.objects.size()) + u32(0xFFFFFFFF);
            if (p.form == Object::Set) {
                const int keySize = p.objects.isEmpty() ? 16 : p.objects.first().value(p.keyPid).size();
                index += u16(p.keyPid) + u8(keySize);
            }
            for (int i = 0; i < p.objects.size(); ++i) {
                index += u32(i);
                if (p.form == Object::Set)
                    index += u32(1) + p.objects[i].value(p.keyPid);
                const QString name = QString("%1{%2}").arg(p.name).arg(i, 0, 16);
                writeObject(file, file.addStorage(storage, name, p.objects[i].classId), p.objects[i]);
            }
            file.addStream(storage, p.name + " index", index);
        }
    }
    file.addStream(storage, "properties", header + values);
}

// Classes.
const char *kHeader = "0d010101-0101-2f00-060e-2b3402060101";
const char *kContentStorage = "0d010101-0101-1800-060e-2b3402060101";
const char *kDictionary = "0d010101-0101-2200-060e-2b3402060101";
const char *kDataDefinition = "0d010101-0101-1b00-060e-2b3402060101";
const char *kIdentification = "0d010101-0101-3000-060e-2b3402060101";
const char *kCompositionMob = "0d010101-0101-3500-060e-2b3402060101";
const char *kMasterMob = "0d010101-0101-3600-060e-2b3402060101";
const char *kSourceMob = "0d010101-0101-3700-060e-2b3402060101";
const char *kTimelineMobSlot = "0d010101-0101-3b00-060e-2b3402060101";
const char *kSequence = "0d010101-0101-0f00-060e-2b3402060101";
const char *kFiller = "0d010101-0101-0900-060e-2b3402060101";
const char *kSourceClip = "0d010101-0101-1100-060e-2b3402060101";
const char *kTimecode = "0d010101-0101-1400-060e-2b3402060101";
const char *kCommentMarker = "0d010101-0101-0800-060e-2b3402060101";
const char *kEventMobSlot = "0d010101-0101-3900-060e-2b3402060101";
const char *kTransition = "0d010101-0101-1700-060e-2b3402060101";
const char *kOperationGroup = "0d010101-0101-0a00-060e-2b3402060101";
const char *kOperationDefinition = "0d010101-0101-1c00-060e-2b3402060101";
const char *kCDCIDescriptor = "0d010101-0101-2800-060e-2b3402060101";
const char *kSoundDescriptor = "0d010101-0101-4200-060e-2b3402060101";
const char *kNetworkLocator = "0d010101-0101-3200-060e-2b3402060101";
const char *kMetaDictionary = "0d010101-0225-0000-060e-2b3402060101";
const char *kRoot = "b3b398a5-1c90-11d4-8053-080036210804";
const char *kFileKind4K = "0d010201-0200-0000-060e-2b3403020101";

// Data kinds.
const char *kPicture = "01030202-0100-0000-060e-2b3404010101";
const char *kSound = "01030202-0200-0000-060e-2b3404010101";
const char *kTimecodeKind = "01030201-0100-0000-060e-2b3404010101";
const char *kDescriptive = "01030201-1000-0000-060e-2b3404010101";

// Effects.
const char *kVideoDissolve = "0c3bea40-fc05-11d2-8a29-0050040ef7d2";
const char *kAudioDissolve = "0c3bea41-fc05-11d2-8a29-0050040ef7d2"; // mono audio dissolve

// Weak references find their targets through the referenced-properties
// paths: the dictionary's data and operation definitions.
constexpr int kDataDefinitions = 0;
constexpr int kOperationDefinitions = 1;

Object component(const char *cls, const char *kind, qint64 length)
{
    Object object(cls);
    object.weak(0x0201, kDataDefinitions, 0x1b01, auid(kind)).set(0x0202, i64(length));
    return object;
}

Object sourceClip(const char *kind, qint64 length, qint64 start, const QByteArray &source, int slot)
{
    Object clip = component(kSourceClip, kind, length);
    clip.set(0x1201, i64(start)).set(0x1101, source).set(0x1102, u32(slot));
    return clip;
}

Object slot(int id, const QString &name, int number, const TimelineState &state, const Object &segment)
{
    Object object(kTimelineMobSlot);
    object.set(0x4801, u32(id)).set(0x4802, text(name));
    if (number > 0)
        object.set(0x4804, u32(number));
    object.set(0x4b01, rational(state.fpsNum, state.fpsDen)).set(0x4b02, i64(0)).strong(0x4803, "Segment", segment);
    return object;
}

Object mob(const char *cls, const QByteArray &id, const QString &name, const QDateTime &now, const QVector<Object> &mobSlots)
{
    Object object(cls);
    object.set(0x4401, id).set(0x4402, text(name)).set(0x4405, timestamp(now)).set(0x4404, timestamp(now)).vector(0x4403, "Slots", mobSlots);
    return object;
}

}

QByteArray aaf(const QString &title, const TimelineState &state)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const qint64 duration = state.duration();

    // Each source file is a master clip over file source mobs: one for its
    // picture and one for its sound, as Avid keeps them.
    struct Source {
        QString path;
        QByteArray master, picture, sound;
        bool video = false, audio = false;
        int channels = 2;
        qint64 length = 0;
        MediaInfo info;
    };
    QMap<QString, Source> sources;
    for (const Clip &clip : state.clips) {
        if (clip.kind != "media" || clip.path.isEmpty() || !state.validTrack(clip.track))
            continue;
        Source &source = sources[clip.path];
        source.path = clip.path;
        (clip.video ? source.video : source.audio) = true;
        const double a = clip.sourceAt(clip.start), b = clip.sourceAt(clip.end());
        source.length = qMax(source.length, qint64(std::ceil(qMax(a, b))));
        if (clip.sourceUs >= 0)
            source.length = qMax(source.length, state.usToFrames(clip.sourceUs));
    }
    QVector<Object> mobs;
    for (Source &source : sources) {
        source.info = MediaInfo::probe(source.path);
        source.master = mobId();
        const QString name = QFileInfo(source.path).completeBaseName();
        const QByteArray url = text(QUrl::fromLocalFile(QFileInfo(source.path).absoluteFilePath()).toString(QUrl::FullyEncoded));
        const QVector<Object> locators{Object(kNetworkLocator).set(0x4001, url)};
        QVector<Object> masterSlots;
        if (source.video) {
            source.picture = mobId();
            const int width = source.info.width > 0 ? source.info.width : state.width;
            const int height = source.info.height > 0 ? source.info.height : state.height;
            Object descriptor(kCDCIDescriptor);
            descriptor.vector(0x2f01, "Locator", locators)
                .set(0x3001, rational(state.fpsNum, state.fpsDen))
                .set(0x3002, i64(source.length))
                .set(0x3202, u32(height))
                .set(0x3203, u32(width))
                .set(0x320c, u8(0))
                .set(0x320d, i32(0) + i32(0))
                .set(0x320e, rational(width, height))
                .set(0x3301, u32(8))
                .set(0x3302, u32(2));
            Object file = mob(kSourceMob, source.picture, name, now,
                              {slot(1, "V1", 1, state, sourceClip(kPicture, source.length, 0, QByteArray(32, '\0'), 0))});
            file.strong(0x4701, "EssenceDescription", descriptor);
            mobs.append(file);
            masterSlots.append(slot(1, "V1", 1, state, sourceClip(kPicture, source.length, 0, source.picture, 1)));
        }
        if (source.audio) {
            source.sound = mobId();
            if (source.info.channels == 1)
                source.channels = 1;
            Object descriptor(kSoundDescriptor);
            descriptor.vector(0x2f01, "Locator", locators)
                .set(0x3001, rational(state.fpsNum, state.fpsDen))
                .set(0x3002, i64(source.length))
                .set(0x3d03, rational(source.info.sampleRate > 0 ? source.info.sampleRate : 48000, 1))
                .set(0x3d07, u32(source.channels))
                .set(0x3d01, u32(16));
            QVector<Object> fileSlots;
            for (int c = 1; c <= source.channels; ++c) {
                fileSlots.append(slot(c, "A" + QString::number(c), c, state, sourceClip(kSound, source.length, 0, QByteArray(32, '\0'), 0)));
                masterSlots.append(slot(1 + c, "A" + QString::number(c), c, state, sourceClip(kSound, source.length, 0, source.sound, c)));
            }
            Object file = mob(kSourceMob, source.sound, name, now, fileSlots);
            file.strong(0x4701, "EssenceDescription", descriptor);
            mobs.append(file);
        }
        mobs.append(mob(kMasterMob, source.master, name, now, masterSlots));
    }

    // The sequence: timecode, then the video tracks, then a mono track per
    // channel of each audio track.
    QVector<Object> mobSlots;
    Object timecode = component(kTimecode, kTimecodeKind, duration);
    timecode.set(0x1501, i64(0)).set(0x1502, u16(qRound(state.fps()))).set(0x1503, u8(state.usesDropFrame() ? 1 : 0));
    mobSlots.append(slot(1, "TC1", 1, state, timecode));
    // channel: 0 picture, 1 or 2 the left or right of a stereo track.
    auto track = [&](int index, int channel) {
        const char *kind = channel ? kSound : kPicture;
        QVector<const Clip *> clips;
        for (const int i : state.clipsOnTrack(index))
            if (state.clips[i].enabled)
                clips.append(&state.clips[i]);
        std::sort(clips.begin(), clips.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
        QVector<Object> components;
        qint64 at = 0;
        auto sourceOf = [&](const Clip *clip) -> const Source * {
            const Source *source = sources.contains(clip->path) && clip->kind == "media" ? &sources[clip->path] : nullptr;
            return source && (channel ? !source->sound.isEmpty() : !source->picture.isEmpty()) ? source : nullptr;
        };
        const Clip *previous = nullptr;
        for (const Clip *clip : clips) {
            if (clip->end() <= at)
                continue;
            qint64 from = qMax(at, clip->start);
            if (from > at)
                components.append(component(kFiller, kind, from - at));
            const Source *source = sourceOf(clip);
            // A dissolve centered on the cut overlaps both clips: the
            // outgoing one runs on past the cut and the incoming one starts
            // early, when their media has the frames for it.
            const qint64 length = qMin(clip->transIn, qMin(clip->duration, previous ? previous->duration : 0));
            if (source && previous && previous->end() == from && from == clip->start && length > 1 && sourceOf(previous)
                && clip->transInType != "dipBlack" && clip->transInType != "dipWhite") {
                const qint64 half = length / 2;
                const double outgoing = previous->sourceAt(from + length - half), incoming = clip->sourceAt(from - half);
                if (!previous->reverse && !clip->reverse && outgoing <= sourceOf(previous)->length && incoming >= 0) {
                    Object &last = components.last();
                    last.replace(0x0202, i64(qFromLittleEndian<qint64>(last.value(0x0202).constData()) + length - half));
                    Object group = component(kOperationGroup, kind, length);
                    group.weak(0x0b01, kOperationDefinitions, 0x1b01, auid(channel ? kAudioDissolve : kVideoDissolve));
                    Object transition = component(kTransition, kind, length);
                    transition.strong(0x1801, "OperationGroup", group).set(0x1802, i64(half));
                    components.append(transition);
                    from -= half;
                }
            }
            previous = clip;
            if (source) {
                const qint64 start = qMax<qint64>(0, qRound64(clip->sourceAt(from)));
                const int sourceSlot = channel ? 1 + qMin(channel, source->channels) : 1;
                components.append(sourceClip(kind, clip->end() - from, start, source->master, sourceSlot));
            } else {
                // Titles, mattes and nested sequences have no file to link.
                components.append(component(kFiller, kind, clip->end() - from));
            }
            at = clip->end();
        }
        if (at < duration)
            components.append(component(kFiller, kind, duration - at));
        Object sequence = component(kSequence, kind, qMax(at, duration));
        sequence.vector(0x1001, "Components", components);
        return sequence;
    };
    int video = 0, audio = 0;
    for (int i = 0; i < state.tracks.size(); ++i)
        if (state.tracks[i].video) {
            ++video;
            mobSlots.append(slot(mobSlots.size() + 1, state.trackLabel(i), video, state, track(i, 0)));
        }
    for (int i = 0; i < state.tracks.size(); ++i)
        if (!state.tracks[i].video) {
            const bool mono = state.tracks[i].kind == "mono";
            for (int channel = 1; channel <= (mono ? 1 : 2); ++channel) {
                ++audio;
                const QString name = mono ? state.trackLabel(i) : state.trackLabel(i) + (channel == 1 ? " L" : " R");
                mobSlots.append(slot(mobSlots.size() + 1, name, audio, state, track(i, channel)));
            }
        }
    // Sequence markers become comment markers on an event slot, which
    // Avid shows as locators.
    if (!state.markers.isEmpty()) {
        QVector<Object> markers;
        for (const Marker &marker : state.markers) {
            Object event = component(kCommentMarker, kDescriptive, qMax<qint64>(1, marker.duration));
            const QString comment = marker.comment.isEmpty() ? marker.name : marker.name.isEmpty() ? marker.comment
                                                                                                  : marker.name + ": " + marker.comment;
            event.set(0x0601, i64(marker.frame)).set(0x0602, text(comment));
            markers.append(event);
        }
        Object sequence = component(kSequence, kDescriptive, duration);
        sequence.vector(0x1001, "Components", markers);
        Object events(kEventMobSlot);
        events.set(0x4801, u32(mobSlots.size() + 1))
            .set(0x4802, text("Markers"))
            .set(0x4901, rational(state.fpsNum, state.fpsDen))
            .strong(0x4803, "Segment", sequence);
        mobSlots.append(events);
    }
    Object composition = mob(kCompositionMob, mobId(), title, now, mobSlots);
    composition.set(0x4408, auid("0d010102-0101-0700-060e-2b3404010101")); // Usage_TopLevel
    mobs.prepend(composition);

    auto dataDefinition = [](const char *id, const QString &name, const QString &description) {
        Object object(kDataDefinition);
        object.set(0x1b01, auid(id)).set(0x1b02, text(name)).set(0x1b03, text(description));
        return object;
    };
    Object dictionary(kDictionary);
    dictionary.members(0x2605, "DataDefinitions",
                       {dataDefinition(kPicture, "DataDef_Picture", "Picture data"), dataDefinition(kSound, "DataDef_Sound", "Sound data"),
                        dataDefinition(kTimecodeKind, "DataDef_Timecode", "Timecode data"),
                        dataDefinition(kDescriptive, "DataDef_DescriptiveMetadata", "Descriptive metadata")},
                       0x1b01);
    auto operation = [](const char *id, const char *kind, const QString &name, const QString &description) {
        Object object(kOperationDefinition);
        object.set(0x1b01, auid(id))
            .set(0x1b02, text(name))
            .set(0x1b03, text(description))
            .weak(0x1e01, kDataDefinitions, 0x1b01, auid(kind))
            .set(0x1e02, u8(0))
            .set(0x1e07, i32(2))
            .set(0x1e08, u32(1));
        return object;
    };
    dictionary.members(0x2603, "OperationDefinitions",
                       {operation(kVideoDissolve, kPicture, "Video Dissolve", "Video Dissolve"),
                        operation(kAudioDissolve, kSound, "Mono Audio Dissolve", "Mono Audio Dissolve")},
                       0x1b01);
    Object identification(kIdentification);
    identification.set(0x3c01, text("A1Edit"))
        .set(0x3c02, text("A1Edit"))
        .set(0x3c04, text(QCoreApplication::applicationVersion().isEmpty() ? QString("1.0") : QCoreApplication::applicationVersion()))
        .set(0x3c05, auid("6c1a4f2e-8b3d-4e57-9a0c-5072656d6965"))
        .set(0x3c06, timestamp(now))
        .set(0x3c08, text(QSysInfo::kernelType()))
        .set(0x3c09, auid(QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1().constData()));
    Object content(kContentStorage);
    content.members(0x1901, "Mobs", mobs, 0x4401);
    Object header(kHeader);
    header.set(0x3b01, u16(0x4949))
        .set(0x3b02, timestamp(now))
        .strong(0x3b03, "Content", content)
        .strong(0x3b04, "Dictionary", dictionary)
        .set(0x3b05, u8(1) + u8(1))
        .vector(0x3b06, "IdentificationList", {identification})
        .set(0x3b07, u32(1))
        .set(0x3b09, auid("0d011201-0100-0000-060e-2b3404010105")); // OP_EditProtocol
    // Only baseline classes and types are used, which readers know, so the
    // meta dictionary's sets are empty.
    Object meta(kMetaDictionary);
    meta.members(0x0003, "ClassDefinitions", {}, 0x0005).members(0x0004, "TypeDefinitions", {}, 0x0005);
    Object root(kRoot);
    root.strong(0x0001, "MetaDictionary", meta).strong(0x0002, "Header", header);

    CompoundFile file;
    file.setClassId(0, root.classId);
    writeObject(file, 0, root);
    // Weak references name the property paths they resolve in: Header >
    // Dictionary > DataDefinitions, then OperationDefinitions.
    const QVector<quint16> path{0x0002, 0x3b04, 0x2605, 0x0000, 0x0002, 0x3b04, 0x2603, 0x0000};
    QByteArray referenced = u8(0x4c) + u16(2) + u32(path.size());
    for (const quint16 pid : path)
        referenced += u16(pid);
    file.addStream(0, "referenced properties", referenced);
    return file.save(auid(kFileKind4K));
}

}

// ---- AAF import ---------------------------------------------------------------------

namespace avidexport {

namespace {

// One stored object: its class and its properties by pid (form, value).
struct Stored {
    int entry = -1;
    QByteArray classId;
    QHash<quint16, QPair<quint16, QByteArray>> properties;
    bool has(quint16 pid) const { return properties.contains(pid); }
    QByteArray value(quint16 pid) const { return properties.value(pid).second; }
    qint64 i64(quint16 pid, qint64 otherwise = 0) const
    {
        const QByteArray v = value(pid);
        return v.size() >= 8 ? qFromLittleEndian<qint64>(v.constData()) : v.size() >= 4 ? qFromLittleEndian<qint32>(v.constData()) : otherwise;
    }
    quint32 u32(quint16 pid) const
    {
        const QByteArray v = value(pid);
        return v.size() >= 4 ? qFromLittleEndian<quint32>(v.constData()) : 0;
    }
    double rational(quint16 pid) const
    {
        const QByteArray v = value(pid);
        if (v.size() < 8)
            return 0;
        const qint32 num = qFromLittleEndian<qint32>(v.constData()), den = qFromLittleEndian<qint32>(v.constData() + 4);
        return den > 0 && num > 0 ? double(num) / den : 0;
    }
    QString text(quint16 pid) const
    {
        const QByteArray v = value(pid);
        QString out;
        for (int i = 0; i + 1 < v.size(); i += 2) {
            const char16_t c = qFromLittleEndian<quint16>(v.constData() + i);
            if (c == 0)
                break;
            out.append(QChar(c));
        }
        return out;
    }
    // A weak reference's key (the data definition's AUID, say).
    QByteArray weakKey(quint16 pid) const
    {
        const QByteArray v = value(pid);
        if (v.size() < 5)
            return {};
        return v.mid(5, quint8(v[4]));
    }
};

class AafReader
{
public:
    explicit AafReader(const CompoundReader &file) : m_file(file) {}

    const Stored &object(int entry)
    {
        if (auto it = m_objects.constFind(entry); it != m_objects.constEnd())
            return *it;
        Stored stored;
        stored.entry = entry;
        stored.classId = m_file.classId(entry);
        const QByteArray s = m_file.stream(m_file.child(entry, "properties"));
        if (s.size() >= 4 && s[0] == char(0x4c)) {
            const int count = qFromLittleEndian<quint16>(s.constData() + 2);
            qint64 at = 4 + qint64(count) * 6;
            for (int i = 0; i < count && 4 + (i + 1) * 6 <= s.size(); ++i) {
                const char *h = s.constData() + 4 + i * 6;
                const quint16 pid = qFromLittleEndian<quint16>(h), form = qFromLittleEndian<quint16>(h + 2),
                              size = qFromLittleEndian<quint16>(h + 4);
                if (at + size > s.size())
                    break;
                stored.properties.insert(pid, {form, s.mid(at, size)});
                at += size;
            }
        }
        return *m_objects.insert(entry, stored);
    }
    // A strong reference's object, or -1.
    int strong(const Stored &object, quint16 pid)
    {
        if (!object.has(pid))
            return -1;
        return m_file.child(object.entry, object.text(pid));
    }
    // A vector's or set's members, in order.
    QVector<int> members(const Stored &object, quint16 pid)
    {
        QVector<int> out;
        if (!object.has(pid))
            return out;
        const quint16 form = object.properties.value(pid).first;
        const QString name = object.text(pid);
        const QByteArray index = m_file.stream(m_file.child(object.entry, name + " index"));
        if (index.size() < 12)
            return out;
        const quint32 count = qFromLittleEndian<quint32>(index.constData());
        int at = 12, keySize = 0, stride = 4;
        if (form == 0x3A) { // a set: the key's pid and size, then key, refcount and key per member
            if (index.size() < 15)
                return out;
            keySize = quint8(index[14]);
            at = 15;
            stride = 8 + keySize;
        }
        for (quint32 i = 0; i < count && at + stride <= index.size(); ++i, at += stride) {
            const quint32 local = qFromLittleEndian<quint32>(index.constData() + at);
            const int entry = m_file.child(object.entry, QString("%1{%2}").arg(name).arg(local, 0, 16));
            if (entry >= 0)
                out.append(entry);
        }
        return out;
    }

private:
    const CompoundReader &m_file;
    QHash<int, Stored> m_objects;
};

bool isKind(const QByteArray &key, std::initializer_list<const char *> ids)
{
    for (const char *id : ids)
        if (key == auid(id))
            return true;
    return false;
}
bool isPicture(const QByteArray &key)
{
    return isKind(key, {kPicture, "6f3c8ce1-6cef-11d2-807d-006008143e6f", "05cba731-1daa-11d3-80ad-006008143e6f"});
}
bool isSound(const QByteArray &key) { return isKind(key, {kSound, "78e1ebe1-6cef-11d2-807d-006008143e6f"}); }

struct Mob {
    int entry = -1;
    enum Kind { Composition, Master, Source, Other } kind = Other;
    QString name;
    QByteArray usage;
    QHash<quint32, int> mobSlotList; // by slot id
};

// One clip as a composition track plays it, in that track's edit units.
struct Cut {
    qint64 recordIn = 0, recordOut = 0, transIn = 0;
    double sourceSeconds = 0;
    QString path, name;
    QByteArray mob;
    quint32 sourceSlot = 0;
};

class AafImport
{
public:
    AafImport(AafReader &reader) : r(reader) {}
    AafReader &r;
    QHash<QByteArray, Mob> mobs;

    // A slot's segment, and its edit rate.
    QPair<int, double> segmentOf(int slotEntry)
    {
        const Stored &slot = r.object(slotEntry);
        const double rate = slot.has(0x4b01) ? slot.rational(0x4b01) : slot.rational(0x4901);
        return {r.strong(slot, 0x4803), rate};
    }
    // The first source clip a segment plays (through sequences, effects
    // and essence groups).
    int firstSourceClip(int entry, int depth = 0)
    {
        if (entry < 0 || depth > 32)
            return -1;
        const Stored &o = r.object(entry);
        if (o.has(0x1101))
            return entry;
        for (const quint16 pid : {quint16(0x1001), quint16(0x0b02), quint16(0x0501)})
            for (const int child : r.members(o, pid))
                if (const int found = firstSourceClip(child, depth + 1); found >= 0)
                    return found;
        if (o.has(0x0f01))
            return firstSourceClip(r.strong(o, 0x0f01), depth + 1);
        return -1;
    }
    // A master or source mob's slot followed down to a file: its path
    // when a locator gives one, the clip's name, and how far into the
    // file the slot starts.
    void resolve(const QByteArray &mobId, quint32 slotId, Cut &cut, int depth = 0)
    {
        auto it = mobs.constFind(mobId);
        if (it == mobs.constEnd() || depth > 16)
            return;
        const Mob &mob = *it;
        if (cut.name.isEmpty() || mob.kind == Mob::Master)
            cut.name = mob.name;
        if (mob.kind == Mob::Source) {
            const Stored &mobObject = r.object(mob.entry);
            const int descriptor = r.strong(mobObject, 0x4701);
            if (descriptor >= 0)
                for (const int locator : r.members(r.object(descriptor), 0x2f01)) {
                    const QString url = r.object(locator).text(0x4001);
                    if (url.isEmpty())
                        continue;
                    const QUrl parsed(url);
                    cut.path = parsed.isLocalFile() ? parsed.toLocalFile() : url;
                    return;
                }
        }
        if (mob.kind == Mob::Source && !cut.path.isEmpty())
            return;
        // On down: the clip the slot plays (a master clip's file, a file's tape).
        const int slot = mob.mobSlotList.value(slotId, -1);
        if (slot < 0)
            return;
        const auto [segment, rate] = segmentOf(slot);
        const int clip = firstSourceClip(segment);
        if (clip < 0)
            return;
        const Stored &c = r.object(clip);
        const QByteArray next = c.value(0x1101);
        if (!mobs.contains(next) || mobs[next].kind == Mob::Composition)
            return;
        // A master clip's offset into its file counts; a file's own into
        // its tape is timecode, which the import reads from the media.
        if (mob.kind == Mob::Master && rate > 0)
            cut.sourceSeconds += double(c.i64(0x1201)) / rate;
        resolve(next, c.u32(0x1102), cut, depth + 1);
    }

    // The cuts of one segment placed at `at`; returns its length.
    qint64 walk(int entry, qint64 at, double rate, QVector<Cut> &cuts, int depth = 0)
    {
        if (entry < 0 || depth > 32)
            return 0;
        const Stored &o = r.object(entry);
        const qint64 length = qMax<qint64>(0, o.i64(0x0202));
        if (o.has(0x1001)) {
            qint64 p = at;
            qint64 transition = 0, cutPoint = 0;
            for (const int child : r.members(o, 0x1001)) {
                const Stored &c = r.object(child);
                if (c.has(0x1801)) {
                    // A transition overlaps the segments either side.
                    transition = qMax<qint64>(0, c.i64(0x0202));
                    cutPoint = qBound<qint64>(0, c.i64(0x1802), transition);
                    p -= transition;
                    continue;
                }
                const int before = cuts.size();
                const qint64 advance = walk(child, p, rate, cuts, depth + 1);
                if (transition > 0 && cuts.size() > before) {
                    // Ours is centered: the cut at the cut point, the
                    // incoming clip from there, the outgoing one up to it.
                    Cut &incoming = cuts[before];
                    if (incoming.recordIn == p) {
                        const qint64 cutAt = p + cutPoint;
                        incoming.recordIn = cutAt;
                        incoming.sourceSeconds += rate > 0 ? cutPoint / rate : 0;
                        incoming.transIn = transition;
                        if (before > 0 && cuts[before - 1].recordOut > cutAt)
                            cuts[before - 1].recordOut = cutAt;
                    }
                }
                transition = cutPoint = 0;
                p += advance;
            }
            return length > 0 ? length : p - at;
        }
        if (o.has(0x1101)) {
            const QByteArray mobId = o.value(0x1101);
            const qint64 start = o.i64(0x1201);
            auto it = mobs.constFind(mobId);
            if (it == mobs.constEnd() || length <= 0)
                return length;
            if (it->kind == Mob::Composition) {
                // A nested composition: its cuts in the window this clip plays.
                const int slot = it->mobSlotList.value(o.u32(0x1102), -1);
                if (slot < 0 || depth > 24)
                    return length;
                const auto [segment, nestedRate] = segmentOf(slot);
                QVector<Cut> nested;
                walk(segment, 0, nestedRate > 0 ? nestedRate : rate, nested, depth + 1);
                const double scale = nestedRate > 0 ? rate / nestedRate : 1;
                for (Cut c : nested) {
                    const qint64 a = qMax(start, c.recordIn), b = qMin(start + length, c.recordOut);
                    if (b <= a)
                        continue;
                    if (rate > 0 && nestedRate > 0)
                        c.sourceSeconds += double(a - c.recordIn) / nestedRate;
                    c.recordIn = at + qint64(std::llround((a - start) * scale));
                    c.recordOut = at + qint64(std::llround((b - start) * scale));
                    c.transIn = qint64(std::llround(c.transIn * scale));
                    cuts.append(c);
                }
                return length;
            }
            Cut cut;
            cut.recordIn = at;
            cut.recordOut = at + length;
            cut.sourceSeconds = rate > 0 ? double(start) / rate : 0;
            cut.mob = mobId;
            cut.sourceSlot = o.u32(0x1102);
            resolve(mobId, cut.sourceSlot, cut);
            cuts.append(cut);
            return length;
        }
        // Effects play their first input; a selector its selection; an
        // essence group its first choice; a nested scope its last slot.
        int inner = -1;
        if (o.has(0x0b02)) {
            const QVector<int> inputs = r.members(o, 0x0b02);
            inner = inputs.isEmpty() ? -1 : inputs.first();
        } else if (o.has(0x0f01)) {
            inner = r.strong(o, 0x0f01);
        } else if (o.has(0x0501)) {
            const QVector<int> choices = r.members(o, 0x0501);
            inner = choices.isEmpty() ? -1 : choices.first();
        } else if (o.has(0x0c01)) {
            const QVector<int> mobSlotList = r.members(o, 0x0c01);
            inner = mobSlotList.isEmpty() ? -1 : mobSlotList.last();
        }
        if (inner >= 0) {
            const qint64 innerLength = walk(inner, at, rate, cuts, depth + 1);
            return length > 0 ? length : innerLength;
        }
        return length; // filler, timecode, edge code, scope reference
    }
};

}

interchange::Imported parseAaf(const QByteArray &bytes)
{
    interchange::Imported imported;
    CompoundReader file;
    if (!file.open(bytes)) {
        imported.error = QCoreApplication::translate("Timeline", "This isn't an AAF file.");
        return imported;
    }
    AafReader reader(file);
    AafImport aaf(reader);
    const int header = reader.strong(reader.object(0), 0x0002);
    const int content = header >= 0 ? reader.strong(reader.object(header), 0x3b03) : -1;
    if (content < 0) {
        imported.error = QCoreApplication::translate("Timeline", "This AAF file has no content to import.");
        return imported;
    }
    const QByteArray composition = auid(kCompositionMob), master = auid(kMasterMob), source = auid(kSourceMob);
    QVector<QByteArray> order;
    for (const int entry : reader.members(reader.object(content), 0x1901)) {
        const Stored &o = reader.object(entry);
        Mob mob;
        mob.entry = entry;
        mob.kind = o.classId == composition ? Mob::Composition
                   : o.classId == master    ? Mob::Master
                   : o.classId == source || o.has(0x4701) ? Mob::Source
                                                          : Mob::Other;
        mob.name = o.text(0x4402);
        mob.usage = o.value(0x4408);
        for (const int slot : reader.members(o, 0x4403))
            mob.mobSlotList.insert(reader.object(slot).u32(0x4801), slot);
        aaf.mobs.insert(o.value(0x4401), mob);
        order.append(o.value(0x4401));
    }
    // The top-level composition: marked so, else the first with no usage
    // (not a subclip), else the first.
    const QByteArray topLevel = auid("0d010102-0101-0700-060e-2b3404010101");
    QByteArray chosen;
    for (const int pass : {0, 1, 2})
        for (const QByteArray &id : order) {
            const Mob &m = aaf.mobs[id];
            if (chosen.isEmpty() && m.kind == Mob::Composition
                && (pass == 2 || (pass == 0 && m.usage == topLevel) || (pass == 1 && m.usage.isEmpty())))
                chosen = id;
        }
    if (chosen.isEmpty()) {
        imported.error = QCoreApplication::translate("Timeline", "This AAF file has no sequence in it.");
        return imported;
    }
    const Mob &top = aaf.mobs[chosen];
    imported.title = top.name;
    // Its tracks in slot order.
    const QVector<int> mobSlotList = reader.members(reader.object(top.entry), 0x4403);
    struct Track {
        bool video = false;
        double rate = 0;
        QVector<Cut> cuts;
    };
    QVector<Track> tracks;
    QVector<int> markerSlots;
    for (const int slot : mobSlotList) {
        const auto [segment, rate] = aaf.segmentOf(slot);
        if (segment < 0)
            continue;
        const Stored &s = reader.object(segment);
        const QByteArray kind = s.weakKey(0x0201);
        if (reader.object(slot).has(0x4901)) {
            markerSlots.append(slot);
            continue;
        }
        bool video = isPicture(kind), sound = isSound(kind);
        if (!video && !sound) {
            const QString name = reader.object(slot).text(0x4802);
            video = name.startsWith('V');
            sound = name.startsWith('A');
            if (!video && !sound)
                continue; // timecode, edge code, data
        }
        Track track;
        track.video = video;
        track.rate = rate;
        aaf.walk(segment, 0, rate, track.cuts);
        tracks.append(track);
        if (video && imported.fps <= 0 && rate > 0)
            imported.fps = rate;
    }
    for (const Track &t : tracks)
        if (imported.fps <= 0 && t.rate > 0 && t.rate < 1000)
            imported.fps = t.rate;
    if (imported.fps <= 0)
        imported.fps = 25;
    const double fps = imported.fps;
    auto frames = [&](qint64 units, double rate) { return rate > 0 ? qint64(std::llround(units * fps / rate)) : units; };

    // The two sides of a stereo pair (the same clips, the next channel,
    // or a mono source's one channel on both) become one track.
    auto pairs = [](const Track &a, const Track &b) {
        if (a.video || b.video || a.cuts.size() != b.cuts.size() || a.rate != b.rate)
            return false;
        for (int i = 0; i < a.cuts.size(); ++i) {
            const Cut &x = a.cuts[i], &y = b.cuts[i];
            if (x.mob != y.mob || x.recordIn != y.recordIn || x.recordOut != y.recordOut || (y.sourceSlot != x.sourceSlot + 1 && y.sourceSlot != x.sourceSlot))
                return false;
        }
        return true;
    };
    int videoTrack = 0, audioTrack = 0;
    for (int i = 0; i < tracks.size(); ++i) {
        const Track &t = tracks[i];
        const int number = t.video ? ++videoTrack : ++audioTrack;
        if (!t.video && i + 1 < tracks.size() && pairs(t, tracks[i + 1]))
            ++i;
        for (const Cut &cut : t.cuts) {
            if (cut.path.isEmpty() && cut.name.isEmpty())
                continue;
            interchange::Placement p;
            p.video = t.video;
            p.track = number;
            p.name = cut.name;
            p.path = cut.path;
            p.recordIn = frames(cut.recordIn, t.rate);
            p.recordOut = frames(cut.recordOut, t.rate);
            if (p.recordOut <= p.recordIn)
                continue;
            p.sourceIn = qint64(std::llround(cut.sourceSeconds * fps));
            p.sourceOut = p.sourceIn + (p.recordOut - p.recordIn);
            p.transIn = frames(cut.transIn, t.rate);
            imported.clips.append(p);
        }
    }
    // Comment markers: "name: comment" as we write them.
    for (const int slot : markerSlots) {
        const auto [segment, rate] = aaf.segmentOf(slot);
        if (segment < 0)
            continue;
        QVector<int> events = reader.members(reader.object(segment), 0x1001);
        if (events.isEmpty())
            events = {segment};
        for (const int event : events) {
            const Stored &e = reader.object(event);
            if (!e.has(0x0601))
                continue;
            Marker marker;
            marker.frame = qMax<qint64>(0, frames(e.i64(0x0601), rate));
            const qint64 length = e.i64(0x0202);
            marker.duration = length > 1 ? frames(length, rate) : 0;
            const QString text = e.text(0x0602);
            const int colon = text.indexOf(": ");
            marker.name = colon > 0 ? text.left(colon) : text;
            marker.comment = colon > 0 ? text.mid(colon + 2) : QString();
            imported.markers.append(marker);
        }
    }
    if (imported.clips.isEmpty() && imported.markers.isEmpty())
        imported.error = QCoreApplication::translate("Timeline", "The AAF's sequence has no clips in it.");
    return imported;
}

}
