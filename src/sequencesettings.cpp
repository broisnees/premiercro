#include "sequencesettings.h"
#include "apppaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>

#include <cmath>

QJsonObject SequenceSettings::toJson() const
{
    return QJsonObject::fromVariantMap(toMap());
}

SequenceSettings SequenceSettings::fromMap(const QVariantMap &map)
{
    return fromMap(map, SequenceSettings());
}

SequenceSettings SequenceSettings::fromJson(const QJsonObject &json)
{
    return fromMap(json.toVariantMap());
}

QVariantMap SequenceSettings::toMap() const
{
    return {{"editingMode", editingMode},       {"pixelAspect", pixelAspect},   {"fieldOrder", fieldOrder},
            {"workingColorSpace", workingColorSpace}, {"autoToneMap", autoToneMap}, {"toneMapMethod", toneMapMethod},
            {"audioRate", audioRate}, {"audioSamples", audioSamples},
            {"previewFormat", previewFormat},   {"previewWidth", previewWidth}, {"previewHeight", previewHeight},
            {"maxBitDepth", maxBitDepth},       {"maxRenderQuality", maxRenderQuality},
            {"compositeLinear", compositeLinear}, {"audioMix", audioMix}, {"panLaw", panLaw},
            {"audioChannels", audioChannels},   {"vrProjection", vrProjection}, {"vrLayout", vrLayout},
            {"vrHorizontal", vrHorizontal},     {"vrVertical", vrVertical},
            {"shutterAngle", shutterAngle},     {"shutterPhase", shutterPhase},
            {"blurSamples", blurSamples},       {"blurSampleLimit", blurSampleLimit},
            {"formatTemplate", formatTemplate}};
}

SequenceSettings SequenceSettings::fromMap(const QVariantMap &map, const SequenceSettings &base)
{
    SequenceSettings s = base;
    auto text = [&](const char *key, QString &field, const QStringList &allowed) {
        if (map.contains(key) && allowed.contains(map.value(key).toString()))
            field = map.value(key).toString();
    };
    if (map.contains("editingMode") && !map.value("editingMode").toString().isEmpty())
        s.editingMode = map.value("editingMode").toString().left(40);
    if (map.contains("pixelAspect") && map.value("pixelAspect").toDouble() > 0.1)
        s.pixelAspect = std::clamp(map.value("pixelAspect").toDouble(), 0.25, 4.0);
    text("fieldOrder", s.fieldOrder, {"progressive", "upper", "lower"});
    text("workingColorSpace", s.workingColorSpace, {"rec709", "rec2100pq", "rec2100hlg"});
    if (map.contains("autoToneMap"))
        s.autoToneMap = map.value("autoToneMap").toBool();
    text("toneMapMethod", s.toneMapMethod, {"clip", "neutral", "filmic"});
    if (const int rate = map.value("audioRate").toInt(); QList<int>{32000, 44100, 48000, 96000}.contains(rate))
        s.audioRate = rate;
    if (map.contains("audioSamples"))
        s.audioSamples = map.value("audioSamples").toBool();
    text("previewFormat", s.previewFormat, {"auto", "prores", "dnxhr", "h264"});
    if (map.contains("previewWidth"))
        s.previewWidth = qBound(0, map.value("previewWidth").toInt() / 2 * 2, 16384);
    if (map.contains("previewHeight"))
        s.previewHeight = qBound(0, map.value("previewHeight").toInt() / 2 * 2, 16384);
    if (map.contains("maxBitDepth"))
        s.maxBitDepth = map.value("maxBitDepth").toBool();
    if (map.contains("maxRenderQuality"))
        s.maxRenderQuality = map.value("maxRenderQuality").toBool();
    if (map.contains("compositeLinear"))
        s.compositeLinear = map.value("compositeLinear").toBool();
    text("audioMix", s.audioMix, {"stereo", "mono", "5.1", "multichannel"});
    text("panLaw", s.panLaw, {"balance", "-3", "-4.5", "-6"});
    if (map.contains("audioChannels"))
        s.audioChannels = qBound(1, map.value("audioChannels").toInt(), 32);
    if (s.audioMix == "mono")
        s.audioChannels = 1;
    else if (s.audioMix == "stereo")
        s.audioChannels = 2;
    else if (s.audioMix == "5.1")
        s.audioChannels = 6;
    text("vrProjection", s.vrProjection, {"none", "equirectangular"});
    text("vrLayout", s.vrLayout, {"mono", "overUnder", "sideBySide"});
    if (map.contains("vrHorizontal"))
        s.vrHorizontal = std::clamp(map.value("vrHorizontal").toDouble(), 1.0, 360.0);
    if (map.contains("vrVertical"))
        s.vrVertical = std::clamp(map.value("vrVertical").toDouble(), 1.0, 180.0);
    if (map.contains("shutterAngle"))
        s.shutterAngle = std::clamp(map.value("shutterAngle").toDouble(), 0.0, 720.0);
    if (map.contains("shutterPhase"))
        s.shutterPhase = std::clamp(map.value("shutterPhase").toDouble(), -360.0, 360.0);
    if (map.contains("blurSamples"))
        s.blurSamples = qBound(2, map.value("blurSamples").toInt(), 64);
    if (map.contains("blurSampleLimit"))
        s.blurSampleLimit = qBound(2, map.value("blurSampleLimit").toInt(), 256);
    if (map.contains("formatTemplate"))
        s.formatTemplate = map.value("formatTemplate").toString().left(40);
    return s;
}

// ---- Presets ------------------------------------------------------------------------

namespace {

struct Format {
    QString name;
    int width, height, num, den;
    double par = 1;
    QString fields = "progressive";
    QString note;
};

constexpr double kDvNtsc = 10.0 / 11, kDvNtscWide = 40.0 / 33, kDvPal = 59.0 / 54, kDvPalWide = 118.0 / 81;

QVariantMap preset(const QString &family, const Format &f, const QString &mode)
{
    const double rate = double(f.num) / f.den;
    const QString rateText = QString::number(rate, 'f', std::abs(rate - std::round(rate)) < 0.001 ? 0 : 3);
    const QString fieldsText = f.fields == "upper" ? QObject::tr("Upper field first") : f.fields == "lower"
                                   ? QObject::tr("Lower field first") : QObject::tr("No fields (Progressive Scan)");
    const QString parText = std::abs(f.par - 1) < 0.001 ? QObject::tr("Square Pixels (1.0)") : QString::number(f.par, 'f', 4);
    QString description = f.note.isEmpty() ? QString() : f.note + "\n\n";
    description += QObject::tr("General\n  Editing mode: %1\n  Timebase: %2 fps\n\nVideo Settings\n  Frame size: %3h %4v (%5)\n"
                               "  Frame rate: %2 frames/second\n  Pixel Aspect Ratio: %6\n  Fields: %7\n\n"
                               "Audio Settings\n  Sample rate: 48000 samples/second")
                       .arg(mode, rateText).arg(f.width).arg(f.height)
                       .arg(QString::number(double(f.width) * f.par / f.height, 'f', 4)).arg(parText, fieldsText);
    return {{"family", family},  {"name", f.name},     {"description", description}, {"width", f.width},
            {"height", f.height}, {"fpsNum", f.num},   {"fpsDen", f.den},           {"pixelAspect", f.par},
            {"fieldOrder", f.fields}, {"editingMode", mode}, {"audioRate", 48000}};
}

}

QVariantList SequencePresets::families()
{
    struct Family {
        QString name;
        QString mode;
        QList<Format> formats;
    };
    const QList<Family> list{
        {"HD and UHD", "Custom", {
            {"HD 1080p 23.976", 1920, 1080, 24000, 1001}, {"HD 1080p 24", 1920, 1080, 24, 1}, {"HD 1080p 25", 1920, 1080, 25, 1},
            {"HD 1080p 29.97", 1920, 1080, 30000, 1001}, {"HD 1080p 30", 1920, 1080, 30, 1}, {"HD 1080p 50", 1920, 1080, 50, 1},
            {"HD 1080p 59.94", 1920, 1080, 60000, 1001}, {"HD 1080p 60", 1920, 1080, 60, 1}, {"HD 720p 30", 1280, 720, 30, 1},
            {"UHD 4K 23.976", 3840, 2160, 24000, 1001}, {"UHD 4K 24", 3840, 2160, 24, 1}, {"UHD 4K 25", 3840, 2160, 25, 1},
            {"UHD 4K 29.97", 3840, 2160, 30000, 1001}, {"UHD 4K 30", 3840, 2160, 30, 1}, {"UHD 4K 60", 3840, 2160, 60, 1}}},
        {"ARRI", "ARRI Cinema", {
            {"ARRI 1080p 23.976", 1920, 1080, 24000, 1001}, {"ARRI 1080p 24", 1920, 1080, 24, 1}, {"ARRI 1080p 25", 1920, 1080, 25, 1},
            {"ARRI 1080p 29.97", 1920, 1080, 30000, 1001}, {"ARRI 1080p 50", 1920, 1080, 50, 1}, {"ARRI 1080p 59.94", 1920, 1080, 60000, 1001},
            {"ARRI 2.8K 24", 2880, 1620, 24, 1}, {"ARRI 3.2K 24", 3200, 1800, 24, 1}, {"ARRI 4K UHD 24", 3840, 2160, 24, 1},
            {"ARRI 4K UHD 25", 3840, 2160, 25, 1}, {"ARRI 4.6K 24", 4608, 2592, 24, 1}}},
        {"AVC-Intra", "AVC-Intra", {
            {"AVC-Intra 50 1080i50", 1440, 1080, 25, 1, 4.0 / 3, "upper"}, {"AVC-Intra 50 1080i60", 1440, 1080, 30000, 1001, 4.0 / 3, "upper"},
            {"AVC-Intra 50 720p50", 960, 720, 50, 1, 4.0 / 3}, {"AVC-Intra 50 720p60", 960, 720, 60000, 1001, 4.0 / 3},
            {"AVC-Intra 100 1080i50", 1920, 1080, 25, 1, 1, "upper"}, {"AVC-Intra 100 1080i60", 1920, 1080, 30000, 1001, 1, "upper"},
            {"AVC-Intra 100 1080p24", 1920, 1080, 24000, 1001}, {"AVC-Intra 100 1080p25", 1920, 1080, 25, 1},
            {"AVC-Intra 100 1080p30", 1920, 1080, 30000, 1001}, {"AVC-Intra 100 720p50", 1280, 720, 50, 1},
            {"AVC-Intra 100 720p60", 1280, 720, 60000, 1001}}},
        {"AVCHD", "AVCHD", {
            {"AVCHD 1080i25 (50i)", 1920, 1080, 25, 1, 1, "upper"}, {"AVCHD 1080i30 (60i)", 1920, 1080, 30000, 1001, 1, "upper"},
            {"AVCHD 1080i25 Anamorphic", 1440, 1080, 25, 1, 4.0 / 3, "upper"}, {"AVCHD 1080i30 Anamorphic", 1440, 1080, 30000, 1001, 4.0 / 3, "upper"},
            {"AVCHD 1080p24", 1920, 1080, 24000, 1001}, {"AVCHD 1080p25", 1920, 1080, 25, 1}, {"AVCHD 1080p30", 1920, 1080, 30000, 1001},
            {"AVCHD 1080p50", 1920, 1080, 50, 1}, {"AVCHD 1080p60", 1920, 1080, 60000, 1001}, {"AVCHD 720p50", 1280, 720, 50, 1},
            {"AVCHD 720p60", 1280, 720, 60000, 1001}}},
        {"Canon XF", "Canon XF MPEG2", {
            {"XF MPEG2 1080i25", 1920, 1080, 25, 1, 1, "upper"}, {"XF MPEG2 1080i30", 1920, 1080, 30000, 1001, 1, "upper"},
            {"XF MPEG2 1080p24", 1920, 1080, 24000, 1001}, {"XF MPEG2 1080p25", 1920, 1080, 25, 1},
            {"XF MPEG2 1080p30", 1920, 1080, 30000, 1001}, {"XF MPEG2 720p25", 1280, 720, 25, 1}, {"XF MPEG2 720p50", 1280, 720, 50, 1},
            {"XF MPEG2 720p60", 1280, 720, 60000, 1001}}},
        {"Digital SLR", "Digital SLR", {
            {"DSLR 1080p24", 1920, 1080, 24000, 1001}, {"DSLR 1080p25", 1920, 1080, 25, 1}, {"DSLR 1080p30", 1920, 1080, 30000, 1001},
            {"DSLR 720p50", 1280, 720, 50, 1}, {"DSLR 720p60", 1280, 720, 60000, 1001}, {"DSLR 480p30", 640, 480, 30000, 1001},
            {"DSLR 4K 24", 3840, 2160, 24000, 1001}, {"DSLR 4K 25", 3840, 2160, 25, 1}, {"DSLR 4K 30", 3840, 2160, 30000, 1001}}},
        {"DNxHD/DNxHR", "DNxHR/DNxHD", {
            {"DNxHD 1080p 23.976", 1920, 1080, 24000, 1001}, {"DNxHD 1080p 25", 1920, 1080, 25, 1},
            {"DNxHD 1080p 29.97", 1920, 1080, 30000, 1001}, {"DNxHD 1080i 50", 1920, 1080, 25, 1, 1, "upper"},
            {"DNxHD 1080i 59.94", 1920, 1080, 30000, 1001, 1, "upper"}, {"DNxHD 720p 59.94", 1280, 720, 60000, 1001},
            {"DNxHR UHD 23.976", 3840, 2160, 24000, 1001}, {"DNxHR UHD 25", 3840, 2160, 25, 1}, {"DNxHR UHD 29.97", 3840, 2160, 30000, 1001},
            {"DNxHR 4K 24", 4096, 2160, 24, 1}, {"DNxHR UHD 59.94", 3840, 2160, 60000, 1001}}},
        {"DV-24p", "DV 24p", {
            {"DV-24p Standard 48kHz", 720, 480, 24000, 1001, kDvNtsc, "progressive", QObject::tr("24p DV, 4:3, with 2:3 pulldown removed.")},
            {"DV-24p Widescreen 48kHz", 720, 480, 24000, 1001, kDvNtscWide, "progressive", QObject::tr("24p DV, 16:9 anamorphic.")}}},
        {"DV-NTSC", "DV NTSC", {
            {"DV-NTSC Standard 32kHz", 720, 480, 30000, 1001, kDvNtsc, "lower"},
            {"DV-NTSC Standard 48kHz", 720, 480, 30000, 1001, kDvNtsc, "lower"},
            {"DV-NTSC Widescreen 32kHz", 720, 480, 30000, 1001, kDvNtscWide, "lower"},
            {"DV-NTSC Widescreen 48kHz", 720, 480, 30000, 1001, kDvNtscWide, "lower"}}},
        {"DV-PAL", "DV PAL", {
            {"DV-PAL Standard 32kHz", 720, 576, 25, 1, kDvPal, "lower"}, {"DV-PAL Standard 48kHz", 720, 576, 25, 1, kDvPal, "lower"},
            {"DV-PAL Widescreen 32kHz", 720, 576, 25, 1, kDvPalWide, "lower"},
            {"DV-PAL Widescreen 48kHz", 720, 576, 25, 1, kDvPalWide, "lower"}}},
        {"DVCPRO50", "DVCPRO50", {
            {"DVCPRO50 480i Standard", 720, 480, 30000, 1001, kDvNtsc, "lower"},
            {"DVCPRO50 480i Widescreen", 720, 480, 30000, 1001, kDvNtscWide, "lower"},
            {"DVCPRO50 576i Standard", 720, 576, 25, 1, kDvPal, "lower"},
            {"DVCPRO50 576i Widescreen", 720, 576, 25, 1, kDvPalWide, "lower"}}},
        {"DVCPROHD", "DVCPROHD", {
            {"DVCPROHD 1080i50", 1440, 1080, 25, 1, 4.0 / 3, "upper"}, {"DVCPROHD 1080i60", 1280, 1080, 30000, 1001, 1.5, "upper"},
            {"DVCPROHD 1080p24", 1280, 1080, 24000, 1001, 1.5}, {"DVCPROHD 1080p25", 1440, 1080, 25, 1, 4.0 / 3},
            {"DVCPROHD 720p24", 960, 720, 24000, 1001, 4.0 / 3}, {"DVCPROHD 720p50", 960, 720, 50, 1, 4.0 / 3},
            {"DVCPROHD 720p60", 960, 720, 60000, 1001, 4.0 / 3}}},
        {"HDV", "HDV", {
            {"HDV 1080i25 (50i)", 1440, 1080, 25, 1, 4.0 / 3, "upper"}, {"HDV 1080i30 (60i)", 1440, 1080, 30000, 1001, 4.0 / 3, "upper"},
            {"HDV 1080p24", 1440, 1080, 24000, 1001, 4.0 / 3}, {"HDV 1080p25", 1440, 1080, 25, 1, 4.0 / 3},
            {"HDV 1080p30", 1440, 1080, 30000, 1001, 4.0 / 3}, {"HDV 720p24", 1280, 720, 24000, 1001},
            {"HDV 720p25", 1280, 720, 25, 1}, {"HDV 720p30", 1280, 720, 30000, 1001}, {"HDV 720p50", 1280, 720, 50, 1},
            {"HDV 720p60", 1280, 720, 60000, 1001}}},
        {"Mobile and devices", "Custom", {
            {"Phone Vertical 1080 × 1920 30", 1080, 1920, 30, 1}, {"Phone Vertical 720 × 1280 30", 720, 1280, 30, 1},
            {"Tablet 1080p 30", 1920, 1080, 30, 1}, {"Tablet 720p 30", 1280, 720, 30, 1}, {"Mobile 640 × 360 30", 640, 360, 30, 1}}},
        {"RED", "RED R3D", {
            {"RED 4K 23.976", 4096, 2160, 24000, 1001}, {"RED 4K 24", 4096, 2160, 24, 1}, {"RED 4K 25", 4096, 2160, 25, 1},
            {"RED 4K 29.97", 4096, 2160, 30000, 1001}, {"RED 5K 24", 5120, 2700, 24, 1}, {"RED 6K 24", 6144, 3160, 24, 1},
            {"RED 8K 24", 8192, 4320, 24, 1}, {"RED UHD 23.976", 3840, 2160, 24000, 1001}, {"RED 2K 24", 2048, 1080, 24, 1}}},
        {"Social Media", "Custom", {
            {"Social Square 1080 × 1080 23.976", 1080, 1080, 24000, 1001}, {"Social Square 1080 × 1080 25", 1080, 1080, 25, 1},
            {"Social Square 1080 × 1080 29.97", 1080, 1080, 30000, 1001}, {"Social Vertical 1080 × 1920 23.976", 1080, 1920, 24000, 1001},
            {"Social Vertical 1080 × 1920 25", 1080, 1920, 25, 1}, {"Social Vertical 1080 × 1920 29.97", 1080, 1920, 30000, 1001},
            {"Social Portrait 4:5 1080 × 1350 29.97", 1080, 1350, 30000, 1001},
            {"Social Horizontal 1920 × 1080 29.97", 1920, 1080, 30000, 1001}}},
        {"XDCAM EX", "XDCAM EX", {
            {"XDCAM EX 1080i50 (35 Mb/s VBR)", 1920, 1080, 25, 1, 1, "upper"}, {"XDCAM EX 1080i60 (35 Mb/s VBR)", 1920, 1080, 30000, 1001, 1, "upper"},
            {"XDCAM EX 1080p24", 1920, 1080, 24000, 1001}, {"XDCAM EX 1080p25", 1920, 1080, 25, 1}, {"XDCAM EX 1080p30", 1920, 1080, 30000, 1001},
            {"XDCAM EX 720p24", 1280, 720, 24000, 1001}, {"XDCAM EX 720p25", 1280, 720, 25, 1}, {"XDCAM EX 720p30", 1280, 720, 30000, 1001},
            {"XDCAM EX 720p50", 1280, 720, 50, 1}, {"XDCAM EX 720p60", 1280, 720, 60000, 1001}}},
        {"XDCAM HD422", "XDCAM HD422", {
            {"XDCAM HD422 1080i50 (50 Mb/s)", 1920, 1080, 25, 1, 1, "upper"}, {"XDCAM HD422 1080i60 (50 Mb/s)", 1920, 1080, 30000, 1001, 1, "upper"},
            {"XDCAM HD422 1080p24 (50 Mb/s)", 1920, 1080, 24000, 1001}, {"XDCAM HD422 1080p25 (50 Mb/s)", 1920, 1080, 25, 1},
            {"XDCAM HD422 1080p30 (50 Mb/s)", 1920, 1080, 30000, 1001}, {"XDCAM HD422 720p50 (50 Mb/s)", 1280, 720, 50, 1},
            {"XDCAM HD422 720p60 (50 Mb/s)", 1280, 720, 60000, 1001}}},
        {"XDCAM HD", "XDCAM HD", {
            {"XDCAM HD 50i (35 Mb/s VBR)", 1440, 1080, 25, 1, 4.0 / 3, "upper"}, {"XDCAM HD 60i (35 Mb/s VBR)", 1440, 1080, 30000, 1001, 4.0 / 3, "upper"},
            {"XDCAM HD 24p (35 Mb/s VBR)", 1440, 1080, 24000, 1001, 4.0 / 3}, {"XDCAM HD 25p (35 Mb/s VBR)", 1440, 1080, 25, 1, 4.0 / 3},
            {"XDCAM HD 30p (35 Mb/s VBR)", 1440, 1080, 30000, 1001, 4.0 / 3}, {"XDCAM HD 50i (25 Mb/s CBR)", 1440, 1080, 25, 1, 4.0 / 3, "upper"},
            {"XDCAM HD 60i (25 Mb/s CBR)", 1440, 1080, 30000, 1001, 4.0 / 3, "upper"}}}};
    QVariantList out;
    for (const Family &family : list) {
        QVariantList presets;
        for (const Format &f : family.formats)
            presets.append(preset(family.name, f, family.mode));
        out.append(QVariantMap{{"name", family.name}, {"presets", presets}});
    }
    return out;
}

SequencePresets::SequencePresets(QObject *parent)
    : QObject(parent)
{
}

QString SequencePresets::folder()
{
    return apppaths::writable(QStandardPaths::AppDataLocation) + "/Sequence Presets";
}

namespace {
QString fileFor(const QString &name)
{
    QString safe = name.trimmed();
    safe.replace(QRegularExpression("[/\\\\:*?\"<>|]"), "_");
    return SequencePresets::folder() + "/" + safe + ".json";
}
}

QVariantList SequencePresets::custom() const
{
    QVariantList list;
    const QDir dir(folder());
    for (const QString &file : dir.entryList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        QVariantMap preset = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
        if (preset.value("width").toInt() < 16 || preset.value("height").toInt() < 16)
            continue;
        preset["family"] = "Custom";
        preset["custom"] = true;
        if (preset.value("name").toString().isEmpty())
            preset["name"] = QFileInfo(file).completeBaseName();
        list.append(preset);
    }
    return list;
}

bool SequencePresets::save(const QVariantMap &preset)
{
    const QString name = preset.value("name").toString().trimmed();
    if (name.isEmpty() || preset.value("width").toInt() < 16 || preset.value("height").toInt() < 16)
        return false;
    QDir().mkpath(folder());
    QVariantMap clean = preset;
    clean["name"] = name;
    clean.remove("custom");
    clean.remove("family");
    QSaveFile file(fileFor(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(QJsonObject::fromVariantMap(clean)).toJson()) < 0
        || !file.commit())
        return false;
    emit customChanged();
    return true;
}

bool SequencePresets::remove(const QString &name)
{
    if (!QFile::remove(fileFor(name)))
        return false;
    emit customChanged();
    return true;
}

int SequencePresets::importFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray bytes = file.readAll();
    if (path.endsWith(".sqpreset", Qt::CaseInsensitive)) {
        // Premiere's .sqpreset is XML; the frame size, timebase (in ticks
        // of 1/254016000000 s), pixel aspect and field type are what carry over.
        QXmlStreamReader xml(bytes);
        QVariantMap preset{{"name", QFileInfo(path).completeBaseName()}};
        QString element;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement())
                element = xml.name().toString();
            else if (xml.isCharacters() && !xml.isWhitespace()) {
                const QString value = xml.text().toString().trimmed();
                if (element == "FrameRect" || element == "FrameSize") {
                    const QStringList parts = value.split(',');
                    if (parts.size() == 4) {
                        preset["width"] = parts[2].toInt() - parts[0].toInt();
                        preset["height"] = parts[3].toInt() - parts[1].toInt();
                    }
                } else if (element == "FrameRate" || element == "VideoFrameRate") {
                    const double ticks = value.toDouble();
                    if (ticks > 0) {
                        const double fps = 254016000000.0 / ticks;
                        const bool ntsc = std::abs(fps * 1.001 - std::round(fps * 1.001)) < 0.01 && std::abs(fps - std::round(fps)) > 0.01;
                        preset["fpsNum"] = ntsc ? int(std::round(fps * 1.001)) * 1000 : int(std::round(fps));
                        preset["fpsDen"] = ntsc ? 1001 : 1;
                    }
                } else if (element == "PixelAspectRatio") {
                    const QStringList parts = value.split(':');
                    if (parts.size() == 2 && parts[1].toDouble() > 0)
                        preset["pixelAspect"] = parts[0].toDouble() / parts[1].toDouble();
                } else if (element == "FieldType") {
                    preset["fieldOrder"] = value == "1" ? "upper" : value == "2" ? "lower" : "progressive";
                } else if (element == "AudioSampleRate" || element == "SampleRate") {
                    const double rate = value.toDouble();
                    preset["audioRate"] = rate > 1000 ? int(rate) : 48000;
                } else if (element == "Description" || element == "PresetDescription") {
                    preset["description"] = value;
                }
            }
        }
        if (!preset.contains("fpsNum")) {
            preset["fpsNum"] = 30;
            preset["fpsDen"] = 1;
        }
        return save(preset) ? 1 : 0;
    }
    // Ours: one preset object or a list of them.
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    QJsonArray items = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
    int added = 0;
    for (const QJsonValue &item : items)
        added += save(item.toObject().toVariantMap()) ? 1 : 0;
    return added;
}
