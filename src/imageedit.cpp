#include "imageedit.h"

#include "compositor.h"
#include "inpaint.h"
#include "matte.h"
#include "mediapool.h"
#include "parallel.h"
#include "player.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLinearGradient>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace imageedit {

namespace {

QPointF point(const QJsonValue &v)
{
    const QJsonArray a = v.toArray();
    return a.size() >= 2 ? QPointF(a[0].toDouble(), a[1].toDouble()) : QPointF();
}

QJsonArray pair(QPointF p) { return QJsonArray{p.x(), p.y()}; }

QVector<QPointF> points(const QJsonValue &v)
{
    QVector<QPointF> out;
    for (const QJsonValue &p : v.toArray())
        out << point(p);
    return out;
}

// A stroke's coverage, 0..255, over a w x h picture.
QImage strokeMask(const QJsonObject &op, int w, int h)
{
    matte::Stroke stroke;
    stroke.radius = std::max(0.001, op.value("radius").toDouble(0.02));
    stroke.points = points(op.value("points"));
    const std::vector<uint8_t> painted = matte::paint({stroke}, w, h);
    QImage mask(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        uchar *line = mask.scanLine(y);
        for (int x = 0; x < w; ++x)
            line[x] = painted[size_t(y) * w + x] ? 255 : 0;
    }
    return mask;
}

// Clone stamp: the stroke's area copied from `from` (a fraction offset)
// away, with a soft edge so the patch blends in.
void clone(QImage &picture, const QImage &mask, QPointF from)
{
    const int w = picture.width(), h = picture.height();
    const int dx = int(std::lround(from.x() * w)), dy = int(std::lround(from.y() * h));
    QImage soft = mask.scaled(std::max(1, w / 4), std::max(1, h / 4), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                      .scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const QImage source = picture.copy();
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(picture.scanLine(y));
        const uchar *m = mask.constScanLine(y), *s = soft.constScanLine(y);
        const int sy = std::clamp(y + dy, 0, h - 1);
        const QRgb *from = reinterpret_cast<const QRgb *>(source.constScanLine(sy));
        for (int x = 0; x < w; ++x) {
            // Inside the stroke the copy is whole; the softened mask only
            // feathers its edge (how soft a smooth scale comes out differs
            // between platforms, so it never decides the inside).
            const int a = m[x] ? 255 : s[x];
            if (!a)
                continue;
            const QRgb c = from[std::clamp(x + dx, 0, w - 1)], o = line[x];
            auto mix = [&](int p, int q) { return (p * (255 - a) + q * a) / 255; };
            line[x] = qRgba(mix(qRed(o), qRed(c)), mix(qGreen(o), qGreen(c)), mix(qBlue(o), qBlue(c)), mix(qAlpha(o), qAlpha(c)));
        }
    }
}

// Redact: the stroke's area blurred past reading, or turned into blocks.
void redact(QImage &picture, const QImage &mask, bool pixelate)
{
    const int w = picture.width(), h = picture.height();
    const int block = std::max(6, std::max(w, h) / 60);
    QImage covered = pixelate ? picture.scaled(std::max(1, w / block), std::max(1, h / block), Qt::IgnoreAspectRatio, Qt::FastTransformation)
                                    .scaled(w, h, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                              : picture.scaled(std::max(1, w / (block * 2)), std::max(1, h / (block * 2)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                    .scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    covered = covered.convertToFormat(picture.format());
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(picture.scanLine(y));
        const QRgb *c = reinterpret_cast<const QRgb *>(covered.constScanLine(y));
        const uchar *m = mask.constScanLine(y);
        for (int x = 0; x < w; ++x)
            if (m[x])
                line[x] = c[x];
    }
}

// One-click cut-out: the subject is taken to be the middle of the picture
// unless the recipe has clicks on it, and the border is the backdrop.
QImage cutOut(const QImage &picture, const QJsonObject &recipe)
{
    QVector<matte::Stroke> strokes;
    const QVector<QPointF> clicks = points(recipe.value("subject"));
    matte::Stroke include;
    include.radius = 0.035;
    include.points = clicks.isEmpty() ? QVector<QPointF>{{0.5, 0.4}, {0.5, 0.62}} : clicks;
    if (clicks.size() == 1)
        include.points << clicks.first();
    strokes << include;
    matte::Stroke border;
    border.include = false;
    border.radius = 0.012;
    border.points = {{0.005, 0.005}, {0.995, 0.005}, {0.995, 0.995}, {0.005, 0.995}, {0.005, 0.005}};
    strokes << border;
    const QImage small = matte::working(picture);
    QImage cut = matte::cutKey(small, strokes);
    if (cut.isNull())
        return picture;
    // Refined against a guide of at most 1024 pixels, then stretched over
    // the picture with a smooth scale.
    const double factor = std::min(1.0, 1024.0 / std::max(picture.width(), picture.height()));
    const QImage guide = picture.scaled(std::max(1, int(picture.width() * factor)), std::max(1, int(picture.height() * factor)),
                                        Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    cut = matte::guided(guide, cut.scaled(guide.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation), 4, 1e-3);
    cut = matte::adjust(cut, 0, 0, 1).scaled(picture.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    QImage out = picture.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        const uchar *m = cut.constScanLine(y);
        for (int x = 0; x < out.width(); ++x)
            line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]), qAlpha(line[x]) * m[x] / 255);
    }
    return out;
}

// Unsharp mask, `amount` 0..100.
void sharpen(QImage &image, double amount)
{
    const int w = image.width(), h = image.height();
    const QImage blurred = image.scaled(std::max(1, w / 2), std::max(1, h / 2), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                               .scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                               .convertToFormat(image.format());
    const double k = amount / 100.0 * 1.5;
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            const QRgb *b = reinterpret_cast<const QRgb *>(blurred.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                auto s = [&](int o, int bl) { return std::clamp(int(std::lround(o + (o - bl) * k)), 0, 255); };
                const int a = qAlpha(line[x]);
                line[x] = qRgba(std::min(a, s(qRed(line[x]), qRed(b[x]))), std::min(a, s(qGreen(line[x]), qGreen(b[x]))),
                                std::min(a, s(qBlue(line[x]), qBlue(b[x]))), a);
            }
        }
    });
}

void adjust(QImage &image, const QJsonObject &a)
{
    ColorParams c;
    c.exposure = float(a.value("exposure").toDouble());
    c.contrast = float(a.value("contrast").toDouble());
    c.highlights = float(a.value("highlights").toDouble());
    c.shadows = float(a.value("shadows").toDouble());
    c.whites = float(a.value("whites").toDouble());
    c.blacks = float(a.value("blacks").toDouble());
    c.temperature = float(a.value("temperature").toDouble());
    c.tint = float(a.value("tint").toDouble());
    c.vibrance = float(a.value("vibrance").toDouble());
    c.saturation = float(a.value("saturation").toDouble(100));
    c.active = true;
    const bool any = c.exposure || c.contrast || c.highlights || c.shadows || c.whites || c.blacks || c.temperature || c.tint || c.vibrance
                     || c.saturation != 100;
    if (any) {
        QImage graded = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        Compositor::grade(graded, c);
        image = graded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    if (const double s = a.value("sharpness").toDouble(); s > 0)
        sharpen(image, s);
}

QColor color(const QJsonValue &v, const QColor &fallback)
{
    const QColor c(v.toString());
    return c.isValid() ? c : fallback;
}

void annotate(QImage &image, const QJsonArray &list)
{
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const double w = image.width(), h = image.height(), unit = std::max(1.0, std::min(w, h) / 360.0);
    for (const QJsonValue &value : list) {
        const QJsonObject a = value.toObject();
        const QString kind = a.value("kind").toString();
        const QPointF from(point(a.value("from")).x() * w, point(a.value("from")).y() * h);
        const QPointF to(point(a.value("to")).x() * w, point(a.value("to")).y() * h);
        const QColor c = color(a.value("color"), QColor(230, 40, 40));
        const double width = a.value("width").toDouble(3) * unit;
        if (kind == "highlight") {
            QColor fill = color(a.value("color"), QColor(255, 230, 0));
            fill.setAlphaF(0.4);
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.setCompositionMode(QPainter::CompositionMode_Multiply);
            painter.drawRect(QRectF(from, to).normalized());
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        } else if (kind == "box") {
            painter.setPen(QPen(c, width, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(from, to).normalized());
        } else if (kind == "arrow") {
            painter.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF d = to - from;
            const double length = std::hypot(d.x(), d.y());
            if (length < 1)
                continue;
            const QPointF u = d / length, n(-u.y(), u.x());
            const double head = std::min(length * 0.45, width * 4.5);
            painter.drawLine(from, to - u * head * 0.6);
            QPainterPath tip;
            tip.moveTo(to);
            tip.lineTo(to - u * head + n * head * 0.55);
            tip.lineTo(to - u * head - n * head * 0.55);
            tip.closeSubpath();
            painter.setPen(Qt::NoPen);
            painter.setBrush(c);
            painter.drawPath(tip);
        } else if (kind == "text") {
            QFont font;
            font.setBold(true);
            font.setPixelSize(std::max(6, int(std::lround(a.value("size").toDouble(0.06) * h))));
            QPainterPath path;
            path.addText(from, font, a.value("text").toString());
            painter.setPen(QPen(QColor(0, 0, 0, 200), std::max(1.0, font.pixelSize() / 10.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(path);
            painter.fillPath(path, c);
        }
    }
}

QImage thumbnail(const QImage &subject, const QJsonObject &t)
{
    QImage card(1280, 720, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&card);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QJsonArray background = t.value("background").toArray();
    QLinearGradient gradient(0, 0, 1280, 720);
    gradient.setColorAt(0, color(background.at(0), QColor(255, 196, 0)));
    gradient.setColorAt(1, color(background.at(1), QColor(255, 72, 0)));
    painter.fillRect(card.rect(), gradient);
    // The subject on the right, as tall as the card.
    if (!subject.isNull()) {
        const QSizeF size = QSizeF(subject.size()).scaled(QSizeF(640, 720), Qt::KeepAspectRatio);
        const QRectF place(1280 - size.width() - 20, 720 - size.height(), size.width(), size.height());
        painter.drawImage(place, subject);
    }
    // Big outlined text on the left, wrapped to its half and shrunk to fit.
    const QString text = t.value("text").toString().toUpper();
    if (!text.isEmpty()) {
        QFont font;
        font.setBold(true);
        font.setWeight(QFont::Black);
        const QRectF box(48, 48, 640, 624);
        int pixels = 150;
        QStringList lines;
        for (; pixels > 24; pixels -= 6) {
            font.setPixelSize(pixels);
            const QFontMetricsF metrics(font);
            lines.clear();
            QString line;
            for (const QString &word : text.split(' ', Qt::SkipEmptyParts)) {
                const QString next = line.isEmpty() ? word : line + ' ' + word;
                if (!line.isEmpty() && metrics.horizontalAdvance(next) > box.width()) {
                    lines << line;
                    line = word;
                } else {
                    line = next;
                }
            }
            if (!line.isEmpty())
                lines << line;
            double widest = 0;
            for (const QString &l : lines)
                widest = std::max(widest, metrics.horizontalAdvance(l));
            if (widest <= box.width() && lines.size() * metrics.lineSpacing() <= box.height())
                break;
        }
        const QFontMetricsF metrics(font);
        QPainterPath path;
        double y = box.top() + (box.height() - lines.size() * metrics.lineSpacing()) / 2 + metrics.ascent();
        for (const QString &l : lines) {
            path.addText(box.left(), y, font, l);
            y += metrics.lineSpacing();
        }
        painter.setPen(QPen(color(t.value("outline"), Qt::black), pixels / 7.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
        painter.fillPath(path, color(t.value("textColor"), Qt::white));
    }
    painter.end();
    return card;
}

struct Registry {
    QMutex mutex;
    QJsonObject recipes;
    QHash<QString, QPair<QString, QSize>> rendered; // signature to file and size
};
Registry &registry()
{
    static Registry r;
    return r;
}

QImage readImage(const QString &path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    return reader.read();
}

} // namespace

QTransform geometry(const QJsonObject &recipe, QSize source, QSize *result)
{
    const double W = source.width(), H = source.height();
    QTransform t;
    // Quarter turns and flips round the center, then moved back to 0,0.
    const int turns = ((recipe.value("rotate").toInt() % 4) + 4) % 4;
    const bool sideways = turns % 2;
    const double w = sideways ? H : W, h = sideways ? W : H;
    QTransform orient;
    orient.translate(w / 2, h / 2);
    orient.rotate(90.0 * turns);
    orient.scale(recipe.value("flipH").toBool() ? -1 : 1, recipe.value("flipV").toBool() ? -1 : 1);
    orient.translate(-W / 2, -H / 2);
    t = orient;
    // Straighten: turned round the center and enlarged just enough that no
    // corner shows.
    if (const double degrees = recipe.value("straighten").toDouble(); std::abs(degrees) > 1e-3) {
        const double a = std::abs(degrees) * M_PI / 180, c = std::cos(a), s = std::sin(a);
        const double scale = std::max((w * c + h * s) / w, (w * s + h * c) / h);
        QTransform straighten;
        straighten.translate(w / 2, h / 2);
        straighten.rotate(degrees);
        straighten.scale(scale, scale);
        straighten.translate(-w / 2, -h / 2);
        t = t * straighten;
    }
    QRectF crop(0, 0, w, h);
    if (const QJsonArray c = recipe.value("crop").toArray(); c.size() == 4) {
        crop = QRectF(c[0].toDouble() * w, c[1].toDouble() * h, c[2].toDouble() * w, c[3].toDouble() * h).intersected(QRectF(0, 0, w, h));
        if (crop.width() < 1 || crop.height() < 1)
            crop = QRectF(0, 0, w, h);
    }
    t = t * QTransform::fromTranslate(-crop.x(), -crop.y());
    QSizeF size = crop.size();
    if (const QJsonArray r = recipe.value("resize").toArray(); r.size() == 2 && (r[0].toDouble() > 0 || r[1].toDouble() > 0)) {
        double rw = r[0].toDouble(), rh = r[1].toDouble();
        if (rw <= 0)
            rw = rh * size.width() / size.height();
        if (rh <= 0)
            rh = rw * size.height() / size.width();
        t = t * QTransform::fromScale(rw / size.width(), rh / size.height());
        size = QSizeF(rw, rh);
    }
    if (const QJsonArray c = recipe.value("canvas").toArray(); c.size() == 2 && c[0].toDouble() > 0 && c[1].toDouble() > 0) {
        const QSizeF canvas(c[0].toDouble(), c[1].toDouble());
        t = t * QTransform::fromTranslate((canvas.width() - size.width()) / 2, (canvas.height() - size.height()) / 2);
        size = canvas;
    }
    if (result)
        *result = QSize(std::max(1, int(std::lround(size.width()))), std::max(1, int(std::lround(size.height()))));
    return t;
}

QImage render(const QImage &sourceIn, const QJsonObject &recipe, const std::function<bool(double)> &progress)
{
    if (sourceIn.isNull())
        return {};
    QImage picture = sourceIn.convertToFormat(QImage::Format_ARGB32);
    const int w = picture.width(), h = picture.height();
    const QJsonArray retouch = recipe.value("retouch").toArray();
    for (int i = 0; i < retouch.size(); ++i) {
        const QJsonObject op = retouch[i].toObject();
        const QString kind = op.value("kind").toString();
        const QImage mask = strokeMask(op, w, h);
        if (kind == "erase" || kind == "heal") {
            const auto step = [&](double f) { return !progress || progress((i + f) / std::max<qsizetype>(1, retouch.size()) * 0.7); };
            picture = inpaint::fill(picture, mask, step).convertToFormat(QImage::Format_ARGB32);
        } else if (kind == "clone") {
            clone(picture, mask, point(op.value("from")));
        } else if (kind == "redact") {
            redact(picture, mask, op.value("mode").toString() == "pixelate");
        }
        if (progress && !progress((i + 1.0) / retouch.size() * 0.7))
            return {};
    }
    if (recipe.value("removeBackground").toBool() || recipe.contains("thumbnail"))
        picture = cutOut(picture, recipe);
    picture = picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (recipe.contains("adjust"))
        adjust(picture, recipe.value("adjust").toObject());

    QSize size;
    const QTransform t = geometry(recipe, picture.size(), &size);
    QImage out;
    if (t.isIdentity() && size == picture.size()) {
        out = picture;
    } else {
        out = QImage(size, QImage::Format_ARGB32_Premultiplied);
        out.fill(recipe.contains("canvas") ? color(recipe.value("canvasColor"), Qt::black) : QColor(Qt::black));
        if (recipe.contains("canvas") && recipe.value("canvasColor").toString() == "transparent")
            out.fill(Qt::transparent);
        QPainter painter(&out);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        painter.setTransform(t);
        painter.drawImage(0, 0, picture);
    }
    if (recipe.contains("thumbnail"))
        out = thumbnail(out, recipe.value("thumbnail").toObject());
    if (recipe.contains("annotations"))
        annotate(out, recipe.value("annotations").toArray());
    if (progress)
        progress(1);
    return out;
}

QJsonObject recipe(const QString &path)
{
    QMutexLocker lock(&registry().mutex);
    return registry().recipes.value(path).toObject();
}

void setRecipe(const QString &path, const QJsonObject &recipe)
{
    QMutexLocker lock(&registry().mutex);
    if (recipe.isEmpty())
        registry().recipes.remove(path);
    else
        registry().recipes.insert(path, recipe);
}

QJsonObject recipes()
{
    QMutexLocker lock(&registry().mutex);
    return registry().recipes;
}

void setRecipes(const QJsonObject &all)
{
    QMutexLocker lock(&registry().mutex);
    registry().recipes = all;
}

QString renderedFor(const QString &path, QSize *size)
{
    const QJsonObject r = recipe(path);
    if (r.isEmpty())
        return {};
    const QFileInfo file(path);
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(path.toUtf8());
    hash.addData(QByteArray::number(file.lastModified().toMSecsSinceEpoch()));
    hash.addData(QJsonDocument(r).toJson(QJsonDocument::Compact));
    const QString signature = QString::fromLatin1(hash.result().toHex());
    QMutexLocker lock(&registry().mutex);
    if (auto it = registry().rendered.find(signature); it != registry().rendered.end() && QFileInfo::exists(it->first)) {
        if (size)
            *size = it->second;
        return it->first;
    }
    // Rendered while the lock is held so two renderers never write the
    // same file at once; a still only renders once per recipe.
    const QString folder = Compositor::cacheDirectoryPath() + "/imageedit";
    QDir().mkpath(folder);
    const QString out = folder + "/" + signature + ".png";
    QImage image;
    if (QFileInfo::exists(out)) {
        image = QImage(out);
    } else {
        image = render(readImage(path), r);
        if (image.isNull() || !image.save(out + ".part.png") || !QFile::rename(out + ".part.png", out))
            return {};
    }
    registry().rendered.insert(signature, {out, image.size()});
    if (size)
        *size = image.size();
    return out;
}

bool save(const QImage &image, const QString &path, const QString &format, int quality)
{
    if (image.isNull())
        return false;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QImageWriter writer(path, format == "jpg" ? QByteArray("jpeg") : format.toLatin1());
    writer.setQuality(std::clamp(quality, 0, 100));
    // JPEG has no alpha: flattened on white rather than black.
    if (format == "jpg" && image.hasAlphaChannel()) {
        QImage flat(image.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter painter(&flat);
        painter.drawImage(0, 0, image);
        painter.end();
        return writer.write(flat);
    }
    return writer.write(image);
}

// ---- The panel's preview -----------------------------------------------------------

namespace {
QMutex previewMutex;
QImage previewImage;
}

QImage PreviewProvider::requestImage(const QString &, QSize *size, const QSize &requested)
{
    QMutexLocker lock(&previewMutex);
    QImage image = previewImage;
    if (size)
        *size = image.size();
    if (requested.isValid() && !image.isNull() && (requested.width() < image.width() || requested.height() < image.height()))
        image = image.scaled(requested, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

// ---- Editor -------------------------------------------------------------------------

Editor::Editor(MediaPool *pool, Player *program, QObject *parent)
    : QObject(parent), m_pool(pool), m_program(program), m_watcher(new QFutureWatcher<QImage>(this))
{
    connect(m_watcher, &QFutureWatcher<QImage>::finished, this, [this] {
        m_result = m_watcher->result();
        {
            QMutexLocker lock(&previewMutex);
            previewImage = m_result;
        }
        ++m_revision;
        emit previewChanged();
        if (m_pending) {
            m_pending = false;
            refresh();
            return;
        }
        m_busy = false;
        emit busyChanged();
    });
}

Editor::~Editor()
{
    m_pending = false;
    m_watcher->waitForFinished();
}

QVariantList Editor::stills() const
{
    QVariantList out;
    for (const QString &path : m_pool->paths()) {
        const QVariantMap item = m_pool->get(path);
        if (item.value("isStill").toBool())
            out.append(QVariantMap{{"path", path}, {"name", QFileInfo(path).fileName()}});
    }
    return out;
}

bool Editor::open(const QString &path)
{
    const QImage source = readImage(path);
    if (source.isNull()) {
        m_status = tr("Couldn't open %1 as a picture.").arg(QFileInfo(path).fileName());
        return false;
    }
    m_path = path;
    m_source = source.convertToFormat(QImage::Format_ARGB32);
    m_recipe = recipe(path);
    m_undo.clear();
    m_redo.clear();
    emit opened();
    emit recipeChanged();
    refresh();
    return true;
}

bool Editor::grabProgramFrame(const QString &folder, int bin)
{
    if (!m_program)
        return false;
    QString base = folder;
    if (base.isEmpty())
        base = Compositor::cacheDirectoryPath() + "/frame-grabs";
    QDir().mkpath(base);
    const QString file = QDir(base).filePath(QStringLiteral("Frame %1 %2.png")
                                                 .arg(m_program->position())
                                                 .arg(QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss")));
    if (!m_program->saveFrame(file)) {
        m_status = tr("Couldn't grab the Program monitor's frame.");
        return false;
    }
    m_pool->addNow(file, bin);
    return open(file);
}

void Editor::commit(const QJsonObject &next, const QString &)
{
    if (m_path.isEmpty() || next == m_recipe)
        return;
    m_undo.append(m_recipe);
    if (m_undo.size() > 100)
        m_undo.removeFirst();
    m_redo.clear();
    m_recipe = next;
    setRecipe(m_path, m_recipe);
    emit recipeChanged();
    emit m_pool->edited();
    emit changed();
    refresh();
}

void Editor::refresh()
{
    if (m_source.isNull())
        return;
    if (m_watcher->isRunning()) {
        m_pending = true;
        return;
    }
    if (!m_busy) {
        m_busy = true;
        emit busyChanged();
    }
    const QImage source = m_source;
    const QJsonObject r = m_recipe;
    m_watcher->setFuture(QtConcurrent::run([source, r] { return render(source, r); }));
}

void Editor::finish()
{
    while (m_watcher->isRunning() || m_pending) {
        m_watcher->waitForFinished();
        QCoreApplication::sendPostedEvents(m_watcher);
        QCoreApplication::processEvents();
    }
}

void Editor::set(const QString &key, const QVariant &value, const QString &undoText)
{
    QJsonObject next = m_recipe;
    const QJsonValue v = QJsonValue::fromVariant(value);
    if (v.isNull() || v.isUndefined())
        next.remove(key);
    else
        next.insert(key, v);
    commit(next, undoText);
}

void Editor::setValues(const QVariantMap &values, const QString &undoText)
{
    QJsonObject next = m_recipe;
    for (auto it = values.begin(); it != values.end(); ++it) {
        const QJsonValue v = QJsonValue::fromVariant(it.value());
        if (v.isNull() || v.isUndefined())
            next.remove(it.key());
        else
            next.insert(it.key(), v);
    }
    commit(next, undoText);
}

void Editor::setAdjust(const QString &key, double value)
{
    QJsonObject next = m_recipe;
    QJsonObject a = next.value("adjust").toObject();
    const double neutral = key == "saturation" ? 100 : 0;
    if (std::abs(value - neutral) < 1e-9)
        a.remove(key);
    else
        a.insert(key, value);
    if (a.isEmpty())
        next.remove("adjust");
    else
        next.insert("adjust", a);
    commit(next, tr("Adjust"));
}

void Editor::rotate(int quarterTurns)
{
    QJsonObject next = m_recipe;
    const int turns = (((next.value("rotate").toInt() + quarterTurns) % 4) + 4) % 4;
    if (turns)
        next.insert("rotate", turns);
    else
        next.remove("rotate");
    // A crop was of the old orientation.
    next.remove("crop");
    commit(next, tr("Rotate"));
}

void Editor::flip(bool horizontal)
{
    QJsonObject next = m_recipe;
    const QString key = horizontal ? "flipH" : "flipV";
    if (next.value(key).toBool())
        next.remove(key);
    else
        next.insert(key, true);
    commit(next, tr("Flip"));
}

void Editor::cropToAspect(double aspect)
{
    QJsonObject next = m_recipe;
    if (aspect <= 0 || m_source.isNull()) {
        next.remove("crop");
        commit(next, tr("Crop"));
        return;
    }
    const bool sideways = next.value("rotate").toInt() % 2;
    const double w = sideways ? m_source.height() : m_source.width(), h = sideways ? m_source.width() : m_source.height();
    double cw = 1, ch = 1;
    if (w / h > aspect)
        cw = aspect * h / w;
    else
        ch = w / aspect / h;
    next.insert("crop", QJsonArray{(1 - cw) / 2, (1 - ch) / 2, cw, ch});
    commit(next, tr("Crop"));
}

QPointF Editor::toSource(double x, double y) const
{
    if (m_source.isNull())
        return {x, y};
    QSize size;
    const QTransform t = geometry(m_recipe, m_source.size(), &size);
    const QPointF p = t.inverted().map(QPointF(x * size.width(), y * size.height()));
    return {p.x() / m_source.width(), p.y() / m_source.height()};
}

void Editor::addStroke(const QString &kind, const QVariantList &list, double radius, const QVariantMap &extra)
{
    if (m_source.isNull() || list.isEmpty())
        return;
    QJsonArray pts;
    QSize size;
    geometry(m_recipe, m_source.size(), &size);
    for (const QVariant &v : list) {
        const QVariantMap m = v.toMap();
        pts.append(pair(toSource(m.value("x").toDouble(), m.value("y").toDouble())));
    }
    // The radius is of the shown picture's height; the source's may differ.
    const double scale = double(size.height()) / m_source.height();
    QJsonObject op{{"kind", kind}, {"points", pts}, {"radius", radius / std::max(1e-6, scale)}};
    if (kind == "clone") {
        const QVariantMap from = extra.value("from").toMap();
        const QPointF a = toSource(0, 0), b = toSource(from.value("x").toDouble(), from.value("y").toDouble());
        op.insert("from", pair(b - a));
    }
    if (kind == "redact")
        op.insert("mode", extra.value("mode", "blur").toString());
    QJsonObject next = m_recipe;
    QJsonArray retouch = next.value("retouch").toArray();
    retouch.append(op);
    next.insert("retouch", retouch);
    commit(next, kind == "erase" ? tr("Erase Object") : kind == "heal" ? tr("Spot Heal") : kind == "clone" ? tr("Clone Stamp") : tr("Redact"));
}

void Editor::addAnnotation(const QVariantMap &annotation)
{
    QJsonObject next = m_recipe;
    QJsonArray list = next.value("annotations").toArray();
    list.append(QJsonObject::fromVariantMap(annotation));
    next.insert("annotations", list);
    commit(next, tr("Annotate"));
}

void Editor::removeBackground(bool on)
{
    QJsonObject next = m_recipe;
    if (on)
        next.insert("removeBackground", true);
    else
        next.remove("removeBackground");
    commit(next, tr("Remove Background"));
}

void Editor::makeThumbnail(const QString &text)
{
    QJsonObject next = m_recipe;
    if (text.isNull()) {
        next.remove("thumbnail");
    } else {
        QJsonObject t = next.value("thumbnail").toObject();
        t.insert("text", text);
        next.insert("thumbnail", t);
    }
    commit(next, tr("Thumbnail"));
}

void Editor::revert()
{
    commit({}, tr("Revert"));
}

void Editor::undo()
{
    if (m_undo.isEmpty())
        return;
    m_redo.append(m_recipe);
    m_recipe = m_undo.takeLast();
    setRecipe(m_path, m_recipe);
    emit recipeChanged();
    emit m_pool->edited();
    emit changed();
    refresh();
}

void Editor::redo()
{
    if (m_redo.isEmpty())
        return;
    m_undo.append(m_recipe);
    m_recipe = m_redo.takeLast();
    setRecipe(m_path, m_recipe);
    emit recipeChanged();
    emit m_pool->edited();
    emit changed();
    refresh();
}

bool Editor::exportTo(const QString &path, const QString &format, int quality)
{
    if (m_source.isNull()) {
        m_status = tr("Open a picture first.");
        return false;
    }
    finish();
    if (!save(m_result, path, format, quality)) {
        m_status = tr("Couldn't write %1.").arg(QFileInfo(path).fileName());
        return false;
    }
    m_status = tr("Saved %1").arg(QFileInfo(path).fileName());
    return true;
}

int Editor::applyTo(const QStringList &paths)
{
    int count = 0;
    for (const QString &path : paths) {
        if (path == m_path || !QFileInfo::exists(path))
            continue;
        setRecipe(path, m_recipe);
        ++count;
    }
    if (count) {
        emit m_pool->edited();
        emit changed();
    }
    return count;
}

QStringList Editor::exportFormats() const
{
    QStringList out;
    const QList<QByteArray> known = QImageWriter::supportedImageFormats();
    for (const char *f : {"png", "jpg", "webp"})
        if (known.contains(f) || (QByteArray(f) == "jpg" && known.contains("jpeg")))
            out << f;
    return out;
}

}
