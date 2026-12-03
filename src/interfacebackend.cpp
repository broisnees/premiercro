#include "interfacebackend.h"

#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <memory>
#include <rhi/qrhi.h>

namespace interfacebackend {

namespace {
bool g_software = false;
QString g_rasterizer;

bool looksLikeCpu(const QRhiDriverInfo &info)
{
    if (info.deviceType == QRhiDriverInfo::CpuDevice)
        return true;
    // Not every backend sets the type; these are the CPU rasterizers by name.
    const QString name = QString::fromUtf8(info.deviceName).toLower();
    for (const char *cpu : {"llvmpipe", "softpipe", "lavapipe", "swrast", "software rasterizer", "swiftshader",
                            "microsoft basic render"})
        if (name.contains(QLatin1String(cpu)))
            return true;
    return false;
}
}

QString cpuRasterizer()
{
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
        return {};
    // The surface outlives the device made on it.
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<QRhi> rhi;
#if defined(Q_OS_WIN)
    // Qt Quick's default there; WARP stands in when no driver is installed.
    QRhiD3D11InitParams params;
    rhi.reset(QRhi::create(QRhi::D3D11, &params));
#elif defined(Q_OS_MACOS)
    // Every Mac that runs Qt 6 has a Metal GPU.
    return {};
#elif QT_CONFIG(opengl)
    // OpenGL is Qt Quick's default on Linux; asking costs a context, a few
    // milliseconds.
    surface.reset(QRhiGles2InitParams::newFallbackSurface());
    if (!surface)
        return {};
    QRhiGles2InitParams params;
    params.fallbackSurface = surface.get();
    rhi.reset(QRhi::create(QRhi::OpenGLES2, &params));
#endif
    if (!rhi)
        return {};
    const QRhiDriverInfo info = rhi->driverInfo();
    return looksLikeCpu(info) ? QString::fromUtf8(info.deviceName) : QString();
}

void choose(const QString &preference)
{
    // Set by hand: that's what the person wants (or a test needs).
    if (!qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND") || !qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND")) {
        g_software = qEnvironmentVariable("QT_QUICK_BACKEND") == QLatin1String("software");
        return;
    }
    bool software = preference == QLatin1String("software") || qEnvironmentVariable("A1EDIT_GPU") == QLatin1String("off");
    QString cpu;
    if (!software && preference != QLatin1String("gpu")) {
        cpu = cpuRasterizer();
        software = !cpu.isEmpty();
    }
    if (software)
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    g_software = software;
    g_rasterizer = cpu;
}

bool software()
{
    return g_software;
}

QString rasterizer()
{
    return g_rasterizer;
}

}
