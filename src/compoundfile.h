#pragma once

#include <QByteArray>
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
