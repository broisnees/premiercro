#include "compoundfile.h"

#include <QtEndian>

#include <algorithm>
#include <functional>

namespace {

constexpr int kSector = 4096;
constexpr int kMiniSector = 64;
constexpr int kMiniCutoff = 4096;
constexpr quint32 kFree = 0xFFFFFFFF;
constexpr quint32 kEnd = 0xFFFFFFFE;
constexpr quint32 kFatSector = 0xFFFFFFFD;
constexpr quint32 kDifatSector = 0xFFFFFFFC;
constexpr quint32 kNoStream = 0xFFFFFFFF;

void put16(QByteArray &out, int offset, quint16 value) { qToLittleEndian(value, out.data() + offset); }
void put32(QByteArray &out, int offset, quint32 value) { qToLittleEndian(value, out.data() + offset); }
void put64(QByteArray &out, int offset, quint64 value) { qToLittleEndian(value, out.data() + offset); }

// Siblings sort by name length first, then by the names in upper case.
bool lessName(const QString &a, const QString &b)
{
    if (a.size() != b.size())
        return a.size() < b.size();
    return a.toUpper() < b.toUpper();
}

}

CompoundFile::CompoundFile()
{
    Entry root;
    root.name = "Root Entry";
    root.type = 5;
    m_entries.append(root);
}

int CompoundFile::addStorage(int parent, const QString &name, const QByteArray &clsid)
{
    Entry entry;
    entry.name = name.left(31);
    entry.type = 1;
    entry.parent = parent;
    entry.clsid = clsid;
    m_entries.append(entry);
    m_entries[parent].children.append(m_entries.size() - 1);
    return m_entries.size() - 1;
}

void CompoundFile::addStream(int parent, const QString &name, const QByteArray &data)
{
    Entry entry;
    entry.name = name.left(31);
    entry.type = 2;
    entry.parent = parent;
    entry.data = data;
    m_entries.append(entry);
    m_entries[parent].children.append(m_entries.size() - 1);
}

void CompoundFile::setClassId(int storage, const QByteArray &clsid)
{
    m_entries[storage].clsid = clsid;
}

QByteArray CompoundFile::save(const QByteArray &headerClsid) const
{
    const int count = m_entries.size();
    QVector<quint32> start(count, kEnd);

    // Small streams go in the mini stream, 64 bytes at a time.
    QByteArray mini;
    QVector<quint32> miniFat;
    QVector<int> big;
    for (int i = 0; i < count; ++i) {
        const Entry &entry = m_entries[i];
        if (entry.type != 2 || entry.data.isEmpty())
            continue;
        if (entry.data.size() >= kMiniCutoff) {
            big.append(i);
            continue;
        }
        const int first = miniFat.size(), sectors = (entry.data.size() + kMiniSector - 1) / kMiniSector;
        start[i] = quint32(first);
        for (int s = 0; s < sectors; ++s)
            miniFat.append(s + 1 < sectors ? quint32(first + s + 1) : kEnd);
        mini.append(entry.data);
        mini.append(QByteArray(sectors * kMiniSector - entry.data.size(), '\0'));
    }

    auto sectorsFor = [](qint64 bytes) { return int((bytes + kSector - 1) / kSector); };
    int bigSectors = 0;
    for (const int i : big)
        bigSectors += sectorsFor(m_entries[i].data.size());
    const int miniSectors = sectorsFor(mini.size());
    const int miniFatSectors = sectorsFor(qint64(miniFat.size()) * 4);
    const int dirSectors = sectorsFor(qint64(count) * 128);
    const int data = bigSectors + miniSectors + miniFatSectors + dirSectors;
    // The FAT covers itself and the DIFAT sectors past the header's 109.
    int fatSectors = 1, difatSectors = 0;
    for (;;) {
        difatSectors = fatSectors > 109 ? (fatSectors - 109 + 1022) / 1023 : 0;
        if (qint64(fatSectors) * (kSector / 4) >= data + fatSectors + difatSectors)
            break;
        ++fatSectors;
    }
    const int total = data + fatSectors + difatSectors;
    QVector<quint32> fat(fatSectors * (kSector / 4), kFree);
    int next = 0;
    auto chain = [&](int sectors) {
        const int first = next;
        for (int s = 0; s < sectors; ++s)
            fat[first + s] = s + 1 < sectors ? quint32(first + s + 1) : kEnd;
        next += sectors;
        return sectors ? quint32(first) : kEnd;
    };
    for (const int i : big)
        start[i] = chain(sectorsFor(m_entries[i].data.size()));
    const quint32 miniStart = chain(miniSectors);
    const quint32 miniFatStart = chain(miniFatSectors);
    const quint32 dirStart = chain(dirSectors);
    QVector<quint32> fatIds, difatIds;
    for (int s = 0; s < fatSectors; ++s) {
        fat[next] = kFatSector;
        fatIds.append(quint32(next++));
    }
    for (int s = 0; s < difatSectors; ++s) {
        fat[next] = kDifatSector;
        difatIds.append(quint32(next++));
    }

    QByteArray out((total + 1) * qint64(kSector), '\0');
    auto sectorAt = [&](quint32 sector) { return int((sector + 1) * kSector); };

    // Header.
    out.replace(0, 8, QByteArray::fromHex("d0cf11e0a1b11ae1"));
    if (headerClsid.size() == 16)
        out.replace(8, 16, headerClsid);
    put16(out, 24, 0x3E);
    put16(out, 26, 4);
    put16(out, 28, 0xFFFE);
    put16(out, 30, 12);
    put16(out, 32, 6);
    put32(out, 40, quint32(dirSectors));
    put32(out, 44, quint32(fatSectors));
    put32(out, 48, dirStart);
    put32(out, 56, kMiniCutoff);
    put32(out, 60, miniFat.isEmpty() ? kEnd : miniFatStart);
    put32(out, 64, quint32(miniFatSectors));
    put32(out, 68, difatIds.isEmpty() ? kEnd : difatIds.first());
    put32(out, 72, quint32(difatSectors));
    for (int i = 0; i < 109; ++i)
        put32(out, 76 + i * 4, i < fatIds.size() ? fatIds[i] : kFree);
    // DIFAT sectors: 1023 FAT sector numbers and the next DIFAT sector.
    for (int d = 0; d < difatSectors; ++d) {
        const int base = sectorAt(difatIds[d]);
        for (int i = 0; i < 1023; ++i) {
            const int index = 109 + d * 1023 + i;
            put32(out, base + i * 4, index < fatIds.size() ? fatIds[index] : kFree);
        }
        put32(out, base + 1023 * 4, d + 1 < difatSectors ? difatIds[d + 1] : kEnd);
    }
    for (int i = 0; i < fat.size(); ++i)
        put32(out, sectorAt(fatIds[i / (kSector / 4)]) + (i % (kSector / 4)) * 4, fat[i]);

    // Stream data, the mini stream and the mini FAT, each in its own run of sectors.
    for (const int i : big)
        out.replace(sectorAt(start[i]), m_entries[i].data.size(), m_entries[i].data);
    if (miniSectors)
        out.replace(sectorAt(miniStart), mini.size(), mini);
    for (int i = 0; i < miniFatSectors * (kSector / 4); ++i)
        put32(out, sectorAt(miniFatStart) + i * 4, i < miniFat.size() ? miniFat[i] : kFree);

    // Each storage's children form a red-black tree. A tree built from the
    // middle out is balanced; its deepest row turns red so every path
    // counts the same number of black nodes.
    QVector<quint32> left(count, kNoStream), right(count, kNoStream), child(count, kNoStream);
    QVector<int> color(count, 1);
    for (int i = 0; i < count; ++i) {
        QVector<int> kids = m_entries[i].children;
        if (kids.isEmpty())
            continue;
        std::sort(kids.begin(), kids.end(), [&](int a, int b) { return lessName(m_entries[a].name, m_entries[b].name); });
        QVector<int> depth(count, 0);
        int deepest = 0;
        std::function<quint32(int, int, int)> build = [&](int from, int to, int level) -> quint32 {
            if (from >= to)
                return kNoStream;
            const int middle = (from + to) / 2, node = kids[middle];
            depth[node] = level;
            deepest = qMax(deepest, level);
            left[node] = build(from, middle, level + 1);
            right[node] = build(middle + 1, to, level + 1);
            return quint32(node);
        };
        child[i] = build(0, kids.size(), 0);
        for (const int node : kids)
            color[node] = deepest > 0 && depth[node] == deepest ? 0 : 1;
    }
    for (int i = 0; i < dirSectors * (kSector / 128); ++i) {
        const int base = sectorAt(dirStart) + i * 128;
        if (i >= count) {
            put32(out, base + 68, kNoStream);
            put32(out, base + 72, kNoStream);
            put32(out, base + 76, kNoStream);
            continue;
        }
        const Entry &entry = m_entries[i];
        for (int c = 0; c < entry.name.size(); ++c)
            put16(out, base + c * 2, entry.name[c].unicode());
        put16(out, base + 64, quint16((entry.name.size() + 1) * 2));
        out[base + 66] = char(entry.type);
        out[base + 67] = char(color[i]);
        put32(out, base + 68, left[i]);
        put32(out, base + 72, right[i]);
        put32(out, base + 76, child[i]);
        if (entry.clsid.size() == 16)
            out.replace(base + 80, 16, entry.clsid);
        if (entry.type == 5) {
            put32(out, base + 116, mini.isEmpty() ? kEnd : miniStart);
            put64(out, base + 120, quint64(mini.size()));
        } else if (entry.type == 2) {
            put32(out, base + 116, start[i]);
            put64(out, base + 120, quint64(entry.data.size()));
        }
    }
    return out;
}

// ---- Reading ----------------------------------------------------------------------

QByteArray CompoundReader::chain(quint32 start, quint64 size, bool mini) const
{
    const QVector<quint32> &table = mini ? m_miniFat : m_fat;
    const int unit = mini ? kMiniSector : m_sector;
    const qint64 limit = mini ? m_mini.size() : m_bytes.size();
    QByteArray out;
    out.reserve(int(std::min<quint64>(size, quint64(limit))));
    // A chain can't be longer than the table: anything more is a loop.
    for (qsizetype steps = 0; start < 0xFFFFFFF0 && quint64(out.size()) < size && steps <= table.size(); ++steps) {
        const qint64 at = mini ? qint64(start) * unit : (qint64(start) + 1) * unit;
        if (at < 0 || at + unit > limit)
            break;
        out.append((mini ? m_mini : m_bytes).constData() + at, unit);
        start = start < quint32(table.size()) ? table[start] : kEnd;
    }
    if (quint64(out.size()) > size)
        out.truncate(int(size));
    return out;
}

bool CompoundReader::open(const QByteArray &bytes)
{
    m_bytes = bytes;
    m_entries.clear();
    m_fat.clear();
    m_miniFat.clear();
    m_mini.clear();
    if (bytes.size() < 512 || !bytes.startsWith(QByteArray::fromHex("d0cf11e0a1b11ae1")))
        return false;
    auto get16 = [&](qint64 at) { return qFromLittleEndian<quint16>(m_bytes.constData() + at); };
    auto get32 = [&](qint64 at) { return at + 4 <= m_bytes.size() ? qFromLittleEndian<quint32>(m_bytes.constData() + at) : kEnd; };
    const int shift = get16(30);
    if (shift != 9 && shift != 12)
        return false;
    m_sector = 1 << shift;
    m_miniCutoff = get32(56);
    const quint32 fatSectors = get32(44);
    // The FAT's sectors: 109 in the header, then DIFAT sectors.
    QVector<quint32> fatIds;
    for (int i = 0; i < 109 && quint32(fatIds.size()) < fatSectors; ++i)
        fatIds.append(get32(76 + i * 4));
    const int perSector = m_sector / 4;
    quint32 difat = get32(68);
    for (int guard = 0; difat < 0xFFFFFFF0 && quint32(fatIds.size()) < fatSectors && guard < 1 << 20; ++guard) {
        const qint64 base = (qint64(difat) + 1) * m_sector;
        if (base + m_sector > m_bytes.size())
            break;
        for (int i = 0; i < perSector - 1 && quint32(fatIds.size()) < fatSectors; ++i)
            fatIds.append(get32(base + i * 4));
        difat = get32(base + (perSector - 1) * 4);
    }
    for (const quint32 id : fatIds) {
        const qint64 base = (qint64(id) + 1) * m_sector;
        if (id >= 0xFFFFFFF0 || base + m_sector > m_bytes.size())
            return false;
        for (int i = 0; i < perSector; ++i)
            m_fat.append(get32(base + i * 4));
    }
    const QByteArray directory = chain(get32(48), quint64(m_bytes.size()), false);
    for (int i = 0; i + 128 <= directory.size(); i += 128) {
        const char *d = directory.constData() + i;
        Entry entry;
        const int length = std::clamp(int(qFromLittleEndian<quint16>(d + 64)) / 2 - 1, 0, 31);
        entry.name = QString::fromUtf16(reinterpret_cast<const char16_t *>(d), length);
        entry.type = quint8(d[66]);
        entry.left = qFromLittleEndian<quint32>(d + 68);
        entry.right = qFromLittleEndian<quint32>(d + 72);
        entry.child = qFromLittleEndian<quint32>(d + 76);
        entry.clsid = QByteArray(d + 80, 16);
        entry.start = qFromLittleEndian<quint32>(d + 116);
        entry.size = qFromLittleEndian<quint64>(d + 120);
        if (shift == 9)
            entry.size &= 0xFFFFFFFF; // version 3 keeps only the low half
        m_entries.append(entry);
    }
    if (m_entries.isEmpty() || m_entries[0].type != 5)
        return false;
    // Each storage's children, from its red-black tree, walked without
    // recursion and each node once (a damaged tree can't loop).
    QVector<bool> seen(m_entries.size(), false);
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].type != 1 && m_entries[i].type != 5)
            continue;
        QVector<quint32> stack{m_entries[i].child};
        while (!stack.isEmpty()) {
            const quint32 node = stack.takeLast();
            if (node >= quint32(m_entries.size()) || seen[int(node)])
                continue;
            seen[int(node)] = true;
            m_entries[i].children.insert(m_entries[int(node)].name.toUpper(), int(node));
            stack.append(m_entries[int(node)].left);
            stack.append(m_entries[int(node)].right);
        }
    }
    const QByteArray miniFat = chain(get32(60), quint64(get32(64)) * m_sector, false);
    for (int i = 0; i + 4 <= miniFat.size(); i += 4)
        m_miniFat.append(qFromLittleEndian<quint32>(miniFat.constData() + i));
    m_mini = chain(m_entries[0].start, m_entries[0].size, false);
    return true;
}

int CompoundReader::child(int storage, const QString &name) const
{
    if (storage < 0 || storage >= m_entries.size())
        return -1;
    return m_entries[storage].children.value(name.toUpper(), -1);
}

QByteArray CompoundReader::classId(int entry) const
{
    return entry >= 0 && entry < m_entries.size() ? m_entries[entry].clsid : QByteArray();
}

QByteArray CompoundReader::stream(int entry) const
{
    if (entry < 0 || entry >= m_entries.size() || m_entries[entry].type != 2)
        return {};
    const Entry &e = m_entries[entry];
    return chain(e.start, e.size, e.size < m_miniCutoff);
}
