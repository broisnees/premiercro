#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>

// A writer for Microsoft's Compound File Binary format (structured
// storage), the container AAF files use: storages hold streams and other
// storages, like folders and files. Version 4 with 4096-byte sectors, as
// the AAF SDK and pyaaf2 write it.
class CompoundFile
{
public:
    CompoundFile();

    // The root storage is 0. `clsid` is 16 bytes, or empty.
    int addStorage(int parent, const QString &name, const QByteArray &clsid = {});
    void addStream(int parent, const QString &name, const QByteArray &data);
    void setClassId(int storage, const QByteArray &clsid);

    // The whole file, with `clsid` in the header.
    QByteArray save(const QByteArray &headerClsid = {}) const;

private:
    struct Entry {
        QString name;
        int type = 0; // 1 storage, 2 stream, 5 root
        int parent = -1;
        QByteArray clsid;
        QByteArray data;
        QVector<int> children;
    };
    QVector<Entry> m_entries;
};

// A reader for the same format, versions 3 and 4 (512- and 4096-byte
// sectors), as any AAF writer makes them. Bounds and chains are checked:
// a damaged file reads as empty streams, never past its end.
class CompoundReader
{
public:
    // False when `bytes` isn't a compound file.
    bool open(const QByteArray &bytes);
    // Entry 0 is the root storage; -1 is none.
    int child(int storage, const QString &name) const;
    QByteArray classId(int entry) const;
    QByteArray stream(int entry) const;
    int count() const { return int(m_entries.size()); }

private:
    struct Entry {
        QString name;
        int type = 0;
        quint32 left = 0, right = 0, child = 0, start = 0;
        quint64 size = 0;
        QByteArray clsid;
        QHash<QString, int> children; // by upper-case name
    };
    QByteArray chain(quint32 start, quint64 size, bool mini) const;
    QByteArray m_bytes;
    int m_sector = 512;
    quint32 m_miniCutoff = 4096;
    QVector<quint32> m_fat, m_miniFat;
    QByteArray m_mini;
    QVector<Entry> m_entries;
};
