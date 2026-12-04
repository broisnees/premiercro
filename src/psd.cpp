#include "psd.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QPainter>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace psd {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("psd", text); }

// Big-endian reads that turn any overrun into a failed flag instead of a
// crash, so a truncated or odd file gives an error and never garbage.
struct Reader {
    const uchar *data = nullptr;
    qint64 size = 0;
    qint64 pos = 0;
    bool failed = false;

    bool has(qint64 n) const { return !failed && n >= 0 && pos + n <= size; }
    const uchar *take(qint64 n)
    {
        if (!has(n)) {
            failed = true;
            pos = size;
            return nullptr;
        }
        const uchar *p = data + pos;
        pos += n;
        return p;
    }
    quint8 u8() { const uchar *p = take(1); return p ? *p : 0; }
    quint16 u16() { const uchar *p = take(2); return p ? qFromBigEndian<quint16>(p) : 0; }
    qint16 i16() { return qint16(u16()); }
    quint32 u32() { const uchar *p = take(4); return p ? qFromBigEndian<quint32>(p) : 0; }
    qint32 i32() { return qint32(u32()); }
    QByteArray tag() { const uchar *p = take(4); return p ? QByteArray(reinterpret_cast<const char *>(p), 4) : QByteArray(); }
    // A block that starts with its own 32-bit length.
    void skipBlock()
    {
        const quint32 length = u32();
        seek(pos + length);
    }
    void seek(qint64 to) { if (to < 0 || to > size) failed = true; pos = qBound<qint64>(0, to, size); }
    // Tagged blocks are padded to even or to four bytes depending on the
    // writer; the next signature tells which.
    void alignToSignature(qint64 end)
    {
        for (int i = 0; i < 3 && pos + 4 <= end; ++i) {
            if (!std::memcmp(data + pos, "8BIM", 4) || !std::memcmp(data + pos, "8B64", 4))
                return;
            ++pos;
        }
    }
};

struct Channel {
    qint16 id = 0;
    quint32 length = 0;
};

struct Record {
    Layer layer;
    QVector<Channel> channels;
    QRect mask;
    int maskDefault = 255;
    bool maskOn = false;
    bool invisible = false;
    int section = 0;        // lsct: 1 or 2 opens a folder (its record), 3 closes it
    bool adjustment = false;
};

// PackBits rows into `out` (exactly `bytes` long).
bool unpackBits(const uchar *in, qint64 inSize, uchar *out, qint64 bytes)
{
    qint64 i = 0, o = 0;
    while (o < bytes && i < inSize) {
        const int n = qint8(in[i++]);
        if (n >= 0) {
            const qint64 count = n + 1;
            if (i + count > inSize || o + count > bytes)
                return false;
            std::memcpy(out + o, in + i, size_t(count));
            i += count;
            o += count;
        } else if (n != -128) {
            const qint64 count = 1 - n;
            if (i >= inSize || o + count > bytes)
                return false;
            std::memset(out + o, in[i++], size_t(count));
            o += count;
        }
    }
    return o == bytes;
}

QByteArray inflate(const uchar *in, qint64 size, qint64 expected)
{
    QByteArray framed(4, 0);
    qToBigEndian<quint32>(quint32(expected), framed.data());
    framed.append(reinterpret_cast<const char *>(in), size);
    return qUncompress(framed);
}

// One channel's samples, width x height x bytes per sample, big-endian,
// with the reader left wherever; the caller seeks past by length.
QByteArray decodeChannel(Reader &r, int compression, int width, int height, int bps, qint64 end)
{
    const qint64 rowBytes = qint64(width) * bps;
    const qint64 total = rowBytes * height;
    if (width <= 0 || height <= 0)
        return {};
    QByteArray out(total, 0);
    uchar *dst = reinterpret_cast<uchar *>(out.data());
    switch (compression) {
    case 0: {
        const uchar *p = r.take(total);
        if (!p)
            return {};
        std::memcpy(dst, p, size_t(total));
        return out;
    }
    case 1: {
        QVector<quint16> counts(height);
        for (int y = 0; y < height; ++y)
            counts[y] = r.u16();
        for (int y = 0; y < height; ++y) {
            const uchar *p = r.take(counts[y]);
            if (!p || !unpackBits(p, counts[y], dst + y * rowBytes, rowBytes))
                return {};
        }
        return out;
    }
    case 2:
    case 3: {
        const qint64 size = end - r.pos;
        const uchar *p = r.take(size);
        if (!p)
            return {};
        QByteArray raw = inflate(p, size, total);
        if (raw.size() < total)
            return {};
        std::memcpy(dst, raw.constData(), size_t(total));
        if (compression == 3) {
            // ZIP with prediction: each sample is stored as the step from
            // the one to its left.
            for (int y = 0; y < height; ++y) {
                uchar *row = dst + y * rowBytes;
                if (bps == 1) {
                    for (int x = 1; x < width; ++x)
                        row[x] = uchar(row[x] + row[x - 1]);
                } else {
                    quint16 prev = qFromBigEndian<quint16>(row);
                    for (int x = 1; x < width; ++x) {
                        prev = quint16(prev + qFromBigEndian<quint16>(row + x * 2));
                        qToBigEndian<quint16>(prev, row + x * 2);
                    }
                }
            }
        }
        return out;
    }
    default:
        return {};
    }
}

// Planes (R, G, B, A; gray fills all three) to an unpremultiplied image.
QImage assemble(int width, int height, int bps, const QByteArray *rgb[3], const QByteArray *alpha)
{
    QImage image(width, height, bps == 2 ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
    if (image.isNull())
        return image;
    for (int y = 0; y < height; ++y) {
        const qint64 offset = qint64(y) * width;
        if (bps == 2) {
            auto *row = reinterpret_cast<quint16 *>(image.scanLine(y));
            auto sample = [&](const QByteArray *plane, int x) -> quint16 {
                return plane ? qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(plane->constData()) + (offset + x) * 2) : 65535;
            };
            for (int x = 0; x < width; ++x) {
                row[x * 4] = sample(rgb[0], x);
                row[x * 4 + 1] = sample(rgb[1], x);
                row[x * 4 + 2] = sample(rgb[2], x);
                row[x * 4 + 3] = sample(alpha, x);
            }
        } else {
            auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
            auto sample = [&](const QByteArray *plane, int x) -> int {
                return plane ? uchar(plane->at(offset + x)) : 255;
            };
            for (int x = 0; x < width; ++x)
                row[x] = qRgba(sample(rgb[0], x), sample(rgb[1], x), sample(rgb[2], x), sample(alpha, x));
        }
    }
    return image;
}

// A layer mask multiplies the layer's alpha; outside its rectangle the
// mask's default color holds.
void applyMask(QImage &image, const QRect &layerRect, const QRect &maskRect, const QByteArray &mask, int maskDefault, int bps)
{
    for (int y = 0; y < image.height(); ++y) {
        const int docY = layerRect.top() + y;
        for (int x = 0; x < image.width(); ++x) {
            const int docX = layerRect.left() + x;
            double m = maskDefault / 255.0;
            if (maskRect.contains(docX, docY)) {
                const qint64 i = qint64(docY - maskRect.top()) * maskRect.width() + (docX - maskRect.left());
                m = bps == 2 ? qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(mask.constData()) + i * 2) / 65535.0
                             : uchar(mask.at(i)) / 255.0;
            }
            if (bps == 2) {
                quint16 *a = reinterpret_cast<quint16 *>(image.scanLine(y)) + x * 4 + 3;
                *a = quint16(*a * m + 0.5);
            } else {
                QRgb *p = reinterpret_cast<QRgb *>(image.scanLine(y)) + x;
                *p = qRgba(qRed(*p), qGreen(*p), qBlue(*p), int(qAlpha(*p) * m + 0.5));
            }
        }
    }
}

bool isAdjustmentKey(const QByteArray &key)
{
    static const QList<QByteArray> keys{"SoCo", "GdFl", "PtFl", "brit", "levl", "curv", "expA", "vibA", "hue ", "hue2",
                                        "blnc", "blwh", "phfl", "mixr", "clrL", "nvrt", "post", "thrs", "grdm", "selc"};
    return keys.contains(key);
}

// The layer records and their pixels, from a Layer Info block (the layer
// and mask section's own, or an Lr16 / Lr32 tagged block).
bool readLayerInfo(Reader &r, qint64 end, int mode, int bps, bool pixels, Document &doc, bool *transparency)
{
    const qint16 count = r.i16();
    if (transparency)
        *transparency = count < 0;
    const int layers = std::abs(int(count));
    QVector<Record> records(layers);
    for (Record &rec : records) {
        const qint32 top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
        rec.layer.rect = QRect(QPoint(left, top), QPoint(right - 1, bottom - 1));
        const int channels = r.u16();
        if (channels > 56)
            return false;
        rec.channels.resize(channels);
        for (Channel &c : rec.channels) {
            c.id = r.i16();
            c.length = r.u32();
        }
        if (r.tag() != "8BIM")
            return false;
        rec.layer.blendMode = r.tag();
        rec.layer.opacity = r.u8();
        r.u8(); // clipping
        const quint8 flags = r.u8();
        rec.invisible = flags & 0x02;
        r.u8();
        const quint32 extra = r.u32();
        const qint64 extraEnd = r.pos + extra;
        const quint32 maskLength = r.u32();
        const qint64 maskEnd = r.pos + maskLength;
        if (maskLength >= 18) {
            const qint32 mt = r.i32(), ml = r.i32(), mb = r.i32(), mr = r.i32();
            rec.mask = QRect(QPoint(ml, mt), QPoint(mr - 1, mb - 1));
            rec.maskDefault = r.u8();
            rec.maskOn = !(r.u8() & 0x02);
        }
        r.seek(maskEnd);
        r.skipBlock(); // blending ranges
        const int nameLength = r.u8();
        const uchar *name = r.take(nameLength);
        if (name)
            rec.layer.name = QString::fromLatin1(reinterpret_cast<const char *>(name), nameLength);
        r.seek(r.pos + ((4 - (1 + nameLength) % 4) % 4));
        while (r.pos + 12 <= extraEnd && !r.failed) {
            r.alignToSignature(extraEnd);
            const QByteArray sig = r.tag();
            if (sig != "8BIM" && sig != "8B64")
                break;
            const QByteArray key = r.tag();
            const quint32 length = r.u32();
            const qint64 blockEnd = r.pos + length;
            if (key == "luni") {
                const quint32 chars = r.u32();
                if (chars < 4096 && r.has(qint64(chars) * 2)) {
                    QString text(int(chars), Qt::Uninitialized);
                    for (quint32 i = 0; i < chars; ++i)
                        text[int(i)] = QChar(r.u16());
                    while (text.endsWith(QChar(0)))
                        text.chop(1);
                    rec.layer.name = text;
                }
            } else if (key == "lsct" || key == "lsdk") {
                rec.section = int(r.u32());
            } else if (isAdjustmentKey(key)) {
                rec.adjustment = true;
            }
            r.seek(blockEnd);
        }
        r.seek(extraEnd);
        if (r.failed)
            return false;
    }

    // Folders and visibility: records run bottom to top, so walking them
    // top down meets each folder before what's inside it.
    QStringList folders;
    QVector<bool> shown{true};
    for (int i = layers - 1; i >= 0; --i) {
        Record &rec = records[i];
        if (rec.section == 1 || rec.section == 2) {
            folders.append(rec.layer.name);
            shown.append(shown.last() && !rec.invisible);
            continue;
        }
        if (rec.section == 3) {
            if (!folders.isEmpty())
                folders.removeLast();
            if (shown.size() > 1)
                shown.removeLast();
            continue;
        }
        rec.layer.visible = shown.last() && !rec.invisible;
        rec.layer.folder = folders.join('/');
    }

    // Channel data, in record order.
    const int colorChannels = mode == 1 ? 1 : 3;
    for (Record &rec : records) {
        QHash<int, QByteArray> planes;
        for (const Channel &c : rec.channels) {
            const qint64 start = r.pos;
            const qint64 channelEnd = start + c.length;
            if (pixels && c.length >= 2) {
                const int compression = r.u16();
                const QRect area = c.id == -2 ? rec.mask : rec.layer.rect;
                if ((c.id >= -2 && c.id < colorChannels) && area.width() > 0 && area.height() > 0)
                    planes.insert(c.id, decodeChannel(r, compression, area.width(), area.height(), bps, channelEnd));
            }
            r.seek(channelEnd);
            if (r.failed || r.pos > end)
                return false;
        }
        const bool hasPixels = !rec.layer.rect.isEmpty() && rec.section == 0 && !rec.adjustment;
        if (!hasPixels)
            continue;
        if (pixels) {
            const QByteArray *rgb[3];
            for (int k = 0; k < 3; ++k) {
                const auto it = planes.constFind(colorChannels == 1 ? 0 : k);
                rgb[k] = it != planes.constEnd() && !it->isEmpty() ? &*it : nullptr;
            }
            const auto alphaIt = planes.constFind(-1);
            const QByteArray *alpha = alphaIt != planes.constEnd() && !alphaIt->isEmpty() ? &*alphaIt : nullptr;
            rec.layer.image = assemble(rec.layer.rect.width(), rec.layer.rect.height(), bps, rgb, alpha);
            const auto maskIt = planes.constFind(-2);
            if (rec.maskOn && maskIt != planes.constEnd() && !maskIt->isEmpty() && !rec.layer.image.isNull())
                applyMask(rec.layer.image, rec.layer.rect, rec.mask, *maskIt, rec.maskDefault, bps);
        }
        doc.layers.append(rec.layer);
    }
    return true;
}

}

Document parse(const QByteArray &data, bool pixels)
{
    Document doc;
    Reader r{reinterpret_cast<const uchar *>(data.constData()), data.size()};
    if (r.tag() != "8BPS") {
        doc.error = tr("Not a Photoshop document.");
        return doc;
    }
    if (r.u16() != 1) {
        doc.error = tr("Large Document Format (PSB) files can't be read; save as PSD.");
        return doc;
    }
    r.take(6);
    const int channels = r.u16();
    const int height = int(r.u32());
    const int width = int(r.u32());
    doc.depth = r.u16();
    const int mode = r.u16();
    if (r.failed || width <= 0 || height <= 0 || width > 300000 || height > 300000) {
        doc.error = tr("The document's header can't be read.");
        return doc;
    }
    if (doc.depth != 8 && doc.depth != 16) {
        doc.error = tr("%1-bit documents can't be read; save as 8 or 16 bits.").arg(doc.depth);
        return doc;
    }
    if (mode != 1 && mode != 3) {
        doc.error = tr("Only RGB and Grayscale documents can be read.");
        return doc;
    }
    const int bps = doc.depth / 8;
    doc.size = QSize(width, height);
    r.skipBlock(); // color mode data
    r.skipBlock(); // image resources
    const quint32 sectionLength = r.u32();
    const qint64 sectionEnd = r.pos + sectionLength;
    bool transparency = false;
    if (sectionLength > 0) {
        const quint32 infoLength = r.u32();
        const qint64 infoEnd = r.pos + infoLength;
        if (infoLength > 0 && !readLayerInfo(r, infoEnd, mode, bps, pixels, doc, &transparency)) {
            doc.error = tr("The document's layers can't be read.");
            return doc;
        }
        r.seek(infoEnd);
        if (r.pos + 4 <= sectionEnd)
            r.skipBlock(); // global layer mask
        // 16 and 32-bit documents keep their layers in a tagged block here.
        while (doc.layers.isEmpty() && r.pos + 12 <= sectionEnd && !r.failed) {
            r.alignToSignature(sectionEnd);
            const QByteArray sig = r.tag();
            if (sig != "8BIM" && sig != "8B64")
                break;
            const QByteArray key = r.tag();
            const quint32 length = r.u32();
            const qint64 blockEnd = r.pos + length;
            if ((key == "Lr16" || key == "Lr32" || key == "Layr") && !readLayerInfo(r, blockEnd, mode, bps, pixels, doc, &transparency)) {
                doc.error = tr("The document's layers can't be read.");
                return doc;
            }
            r.seek(blockEnd);
        }
    }
    r.seek(sectionEnd);
    if (r.failed) {
        doc.error = tr("The document is cut short.");
        return doc;
    }
    if (pixels) {
        // The flattened picture: every channel's rows, one channel after
        // another; RLE puts all the row lengths first.
        const int compression = r.u16();
        const int colorChannels = mode == 1 ? 1 : 3;
        const int used = qMin(channels, colorChannels + (transparency || doc.layers.isEmpty() ? 1 : 0));
        const qint64 rowBytes = qint64(width) * bps;
        QVector<QByteArray> planes(used);
        if (compression == 0) {
            for (int c = 0; c < used; ++c)
                if (const uchar *p = r.take(rowBytes * height))
                    planes[c] = QByteArray(reinterpret_cast<const char *>(p), rowBytes * height);
        } else if (compression == 1) {
            QVector<quint16> counts(qint64(channels) * height);
            for (quint16 &count : counts)
                count = r.u16();
            for (int c = 0; c < used && !r.failed; ++c) {
                QByteArray plane(rowBytes * height, 0);
                bool ok = true;
                for (int y = 0; y < height && ok; ++y) {
                    const quint16 count = counts[qint64(c) * height + y];
                    const uchar *p = r.take(count);
                    ok = p && unpackBits(p, count, reinterpret_cast<uchar *>(plane.data()) + y * rowBytes, rowBytes);
                }
                if (ok)
                    planes[c] = plane;
            }
        }
        if (used >= colorChannels && std::all_of(planes.begin(), planes.begin() + colorChannels, [](const QByteArray &p) { return !p.isEmpty(); })) {
            const QByteArray *rgb[3] = {&planes[0], &planes[colorChannels == 1 ? 0 : 1], &planes[colorChannels == 1 ? 0 : 2]};
            const QByteArray *alpha = used > colorChannels && !planes[colorChannels].isEmpty() ? &planes[colorChannels] : nullptr;
            doc.composite = assemble(width, height, bps, rgb, alpha);
        }
    }
    doc.valid = true;
    return doc;
}

Document read(const QString &path, bool pixels)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        Document doc;
        doc.error = tr("Can't open %1.").arg(path);
        return doc;
    }
    // Mapped, so listing the layers of a large file reads only its start.
    if (uchar *mapped = file.map(0, file.size()))
        return parse(QByteArray::fromRawData(reinterpret_cast<const char *>(mapped), qsizetype(file.size())), pixels);
    return parse(file.readAll(), pixels);
}

namespace {

// Photoshop's blend modes, by their four-letter keys, as the W3C
// compositing spec writes them (which follows Photoshop): B(backdrop,
// source) per channel for the separable ones, on the whole color for Hue,
// Saturation, Color and Luminosity.
enum class Mode { Normal, Dissolve, Darken, Multiply, ColorBurn, LinearBurn, DarkerColor, Lighten, Screen, ColorDodge,
                  LinearDodge, LighterColor, Overlay, SoftLight, HardLight, VividLight, LinearLight, PinLight, HardMix,
                  Difference, Exclusion, Subtract, Divide, Hue, Saturation, Color, Luminosity };

Mode modeOf(const QByteArray &key)
{
    static const QHash<QByteArray, Mode> keys{
        {"norm", Mode::Normal},       {"pass", Mode::Normal},      {"diss", Mode::Dissolve},   {"dark", Mode::Darken},
        {"mul ", Mode::Multiply},     {"idiv", Mode::ColorBurn},   {"lbrn", Mode::LinearBurn}, {"dkCl", Mode::DarkerColor},
        {"lite", Mode::Lighten},      {"scrn", Mode::Screen},      {"div ", Mode::ColorDodge}, {"lddg", Mode::LinearDodge},
        {"lgCl", Mode::LighterColor}, {"over", Mode::Overlay},     {"sLit", Mode::SoftLight},  {"hLit", Mode::HardLight},
        {"vLit", Mode::VividLight},   {"lLit", Mode::LinearLight}, {"pLit", Mode::PinLight},   {"hMix", Mode::HardMix},
        {"diff", Mode::Difference},   {"smud", Mode::Exclusion},   {"fsub", Mode::Subtract},   {"fdiv", Mode::Divide},
        {"hue ", Mode::Hue},          {"sat ", Mode::Saturation},  {"colr", Mode::Color},      {"lum ", Mode::Luminosity}};
    return keys.value(key, Mode::Normal);
}

float channel(Mode mode, float b, float s)
{
    switch (mode) {
    case Mode::Darken: return std::min(b, s);
    case Mode::Multiply: return b * s;
    case Mode::ColorBurn: return b >= 1 ? 1 : s <= 0 ? 0 : 1 - std::min(1.0f, (1 - b) / s);
    case Mode::LinearBurn: return std::max(0.0f, b + s - 1);
    case Mode::Lighten: return std::max(b, s);
    case Mode::Screen: return b + s - b * s;
    case Mode::ColorDodge: return b <= 0 ? 0 : s >= 1 ? 1 : std::min(1.0f, b / (1 - s));
    case Mode::LinearDodge: return std::min(1.0f, b + s);
    case Mode::Overlay: return channel(Mode::HardLight, s, b);
    case Mode::SoftLight: {
        if (s <= 0.5f)
            return b - (1 - 2 * s) * b * (1 - b);
        const float d = b <= 0.25f ? ((16 * b - 12) * b + 4) * b : std::sqrt(b);
        return b + (2 * s - 1) * (d - b);
    }
    case Mode::HardLight: return s <= 0.5f ? b * 2 * s : channel(Mode::Screen, b, 2 * s - 1);
    case Mode::VividLight: return s <= 0.5f ? channel(Mode::ColorBurn, b, 2 * s) : channel(Mode::ColorDodge, b, 2 * s - 1);
    case Mode::LinearLight: return std::clamp(b + 2 * s - 1, 0.0f, 1.0f);
    case Mode::PinLight: return s <= 0.5f ? std::min(b, 2 * s) : std::max(b, 2 * s - 1);
    case Mode::HardMix: return b + s >= 1 ? 1 : 0;
    case Mode::Difference: return std::abs(b - s);
    case Mode::Exclusion: return b + s - 2 * b * s;
    case Mode::Subtract: return std::max(0.0f, b - s);
    case Mode::Divide: return s <= 0 ? (b > 0 ? 1 : 0) : std::min(1.0f, b / s);
    default: return s;
    }
}

float lum(const float c[3]) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

void clipColor(float c[3])
{
    const float l = lum(c), n = std::min({c[0], c[1], c[2]}), x = std::max({c[0], c[1], c[2]});
    for (int i = 0; i < 3; ++i) {
        if (n < 0)
            c[i] = l + (c[i] - l) * l / std::max(1e-6f, l - n);
        if (x > 1)
            c[i] = l + (c[i] - l) * (1 - l) / std::max(1e-6f, x - l);
    }
}

void setLum(float c[3], float l)
{
    const float d = l - lum(c);
    for (int i = 0; i < 3; ++i)
        c[i] += d;
    clipColor(c);
}

void setSat(float c[3], float s)
{
    int hi = 0, lo = 0;
    for (int i = 1; i < 3; ++i) {
        if (c[i] > c[hi]) hi = i;
        if (c[i] < c[lo]) lo = i;
    }
    if (hi == lo) {
        c[0] = c[1] = c[2] = 0;
        return;
    }
    const int mid = 3 - hi - lo;
    const float range = c[hi] - c[lo];
    c[mid] = (c[mid] - c[lo]) * s / range;
    c[hi] = s;
    c[lo] = 0;
}

float sat(const float c[3]) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }

// B(backdrop, source) for one pixel, unpremultiplied.
void blendColor(Mode mode, const float b[3], const float s[3], float out[3])
{
    float c[3] = {s[0], s[1], s[2]};
    switch (mode) {
    case Mode::DarkerColor:
        std::copy(b, b + 3, out);
        if (lum(s) < lum(b))
            std::copy(s, s + 3, out);
        return;
    case Mode::LighterColor:
        std::copy(b, b + 3, out);
        if (lum(s) > lum(b))
            std::copy(s, s + 3, out);
        return;
    case Mode::Hue:
        setSat(c, sat(b));
        setLum(c, lum(b));
        break;
    case Mode::Saturation:
        std::copy(b, b + 3, c);
        setSat(c, sat(s));
        setLum(c, lum(b));
        break;
    case Mode::Color:
        setLum(c, lum(b));
        break;
    case Mode::Luminosity:
        std::copy(b, b + 3, c);
        setLum(c, lum(s));
        break;
    default:
        for (int i = 0; i < 3; ++i)
            c[i] = channel(mode, b[i], s[i]);
    }
    std::copy(c, c + 3, out);
}

// Draws `layer` onto the premultiplied 16-bit canvas with its blend mode:
// result = (1 - as) * backdrop + as * ((1 - ab) * source + ab * B(backdrop, source)).
void blendLayer(QImage &canvas, const Layer &layer)
{
    const QImage source = layer.image.convertToFormat(QImage::Format_RGBA64);
    const Mode mode = modeOf(layer.blendMode);
    const QRect area = layer.rect.intersected(canvas.rect());
    const float opacity = layer.opacity / 255.0f;
    quint32 seed = 0x9e3779b9u;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto *dst = reinterpret_cast<QRgba64 *>(canvas.scanLine(y));
        const auto *src = reinterpret_cast<const QRgba64 *>(source.constScanLine(y - layer.rect.top()));
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgba64 sp = src[x - layer.rect.left()];
            float as = sp.alpha() / 65535.0f * opacity;
            if (mode == Mode::Dissolve) {
                // Dissolve: each pixel is all source or all backdrop, the
                // share of source pixels its opacity.
                seed = seed * 1664525u + 1013904223u;
                as = (seed >> 8) / 16777216.0f < as ? 1.0f : 0.0f;
            }
            if (as <= 0)
                continue;
            const QRgba64 dp = dst[x];
            const float ab = dp.alpha() / 65535.0f;
            const float s[3] = {sp.red() / 65535.0f, sp.green() / 65535.0f, sp.blue() / 65535.0f};
            float b[3] = {0, 0, 0};
            if (ab > 0) {
                b[0] = dp.red() / 65535.0f / ab;
                b[1] = dp.green() / 65535.0f / ab;
                b[2] = dp.blue() / 65535.0f / ab;
            }
            float mixed[3];
            blendColor(mode == Mode::Dissolve ? Mode::Normal : mode, b, s, mixed);
            const float a = as + ab * (1 - as);
            float premul[3];
            for (int i = 0; i < 3; ++i) {
                const float shown = (1 - ab) * s[i] + ab * std::clamp(mixed[i], 0.0f, 1.0f);
                premul[i] = (1 - as) * b[i] * ab + as * shown;
            }
            const auto q = [](float v) { return quint16(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f)); };
            dst[x] = QRgba64::fromRgba64(q(premul[0]), q(premul[1]), q(premul[2]), q(a));
        }
    }
}

}

QImage merge(const Document &doc, const QList<int> &layers)
{
    const bool deep = doc.depth > 8;
    // 16 bits while stacking, so the blend modes' arithmetic doesn't band;
    // handed back at the document's depth.
    QImage canvas(doc.size, QImage::Format_RGBA64_Premultiplied);
    if (canvas.isNull())
        return {};
    canvas.fill(Qt::transparent);
    QList<int> order = layers;
    std::sort(order.begin(), order.end());
    for (const int i : order) {
        if (i < 0 || i >= doc.layers.size() || doc.layers[i].image.isNull())
            continue;
        const Layer &layer = doc.layers[i];
        if (modeOf(layer.blendMode) == Mode::Normal) {
            QPainter painter(&canvas);
            painter.setOpacity(layer.opacity / 255.0);
            painter.drawImage(layer.rect.topLeft(), layer.image);
        } else {
            blendLayer(canvas, layer);
        }
    }
    return canvas.convertToFormat(deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
}

QImage onCanvas(const Document &doc, int layer)
{
    return merge(doc, {layer});
}

int layerCount(const QString &path)
{
    const Document doc = read(path, false);
    return doc.valid ? int(doc.layers.size()) : -1;
}

}
