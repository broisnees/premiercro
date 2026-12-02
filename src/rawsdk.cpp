#include "rawsdk.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QMutex>

namespace rawsdk {

// The bridges (rawsdk_braw.cpp, rawsdk_r3d.cpp), when built.
#ifdef PREMIERCRO_BRAW
bool brawLoad(const QString &folder, QString *error);
std::unique_ptr<Clip> brawOpen(const QString &path, QString *error);
#endif
#ifdef PREMIERCRO_R3D
bool r3dLoad(const QString &folder, QString *error);
std::unique_ptr<Clip> r3dOpen(const QString &path, QString *error);
#endif

namespace {
QMutex &lock()
{
    static QMutex mutex;
    return mutex;
}
QHash<int, QString> &folders()
{
    static QHash<int, QString> map;
    return map;
}
} // namespace

Vendor vendorFor(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == "braw" ? Braw : suffix == "r3d" ? R3d : None;
}

QString vendorName(Vendor vendor)
{
    return vendor == Braw ? QCoreApplication::translate("rawsdk", "Blackmagic RAW")
         : vendor == R3d ? QCoreApplication::translate("rawsdk", "RED R3D") : QString();
}

bool built(Vendor vendor)
{
#ifdef PREMIERCRO_BRAW
    if (vendor == Braw)
        return true;
#endif
#ifdef PREMIERCRO_R3D
    if (vendor == R3d)
        return true;
#endif
    Q_UNUSED(vendor);
    return false;
}

void setLibraryPath(Vendor vendor, const QString &folder)
{
    QMutexLocker locker(&lock());
    folders()[vendor] = folder;
}

QString libraryPath(Vendor vendor)
{
    QMutexLocker locker(&lock());
    return folders().value(vendor);
}

bool load(Vendor vendor, QString *error)
{
    const QString folder = libraryPath(vendor);
    QString why;
    bool ok = false;
    if (!built(vendor))
        why = QCoreApplication::translate("rawsdk", "This build has no %1 support: build with the %2 SDK (qmake %3=<SDK folder>).")
                  .arg(vendorName(vendor), vendor == Braw ? "Blackmagic RAW" : "RED R3D", vendor == Braw ? "BRAW_SDK_DIR" : "R3DSDK_DIR");
#ifdef PREMIERCRO_BRAW
    else if (vendor == Braw)
        ok = brawLoad(folder, &why);
#endif
#ifdef PREMIERCRO_R3D
    else if (vendor == R3d)
        ok = r3dLoad(folder, &why);
#endif
    if (error)
        *error = why;
    return ok;
}

QString status(Vendor vendor)
{
    QString error;
    if (load(vendor, &error))
        return QCoreApplication::translate("rawsdk", "%1 SDK loaded").arg(vendorName(vendor));
    return error;
}

std::unique_ptr<Clip> open(const QString &path, QString *error)
{
    const Vendor vendor = vendorFor(path);
    QString why;
    std::unique_ptr<Clip> clip;
    if (vendor == None)
        why = QCoreApplication::translate("rawsdk", "not a camera RAW file");
    else if (load(vendor, &why)) {
#ifdef PREMIERCRO_BRAW
        if (vendor == Braw)
            clip = brawOpen(path, &why);
#endif
#ifdef PREMIERCRO_R3D
        if (vendor == R3d)
            clip = r3dOpen(path, &why);
#endif
    }
    if (error)
        *error = why;
    return clip;
}

int scaleFor(QSize full, QSize maxSize)
{
    if (maxSize.isEmpty() || full.isEmpty())
        return 1;
    int scale = 1;
    while (scale < 8 && full.width() / (scale * 2) >= maxSize.width() && full.height() / (scale * 2) >= maxSize.height())
        scale *= 2;
    return scale;
}

} // namespace rawsdk
