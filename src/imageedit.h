#pragma once

#include <QFutureWatcher>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QQuickImageProvider>
#include <QSize>
#include <QStringList>
#include <QTransform>
#include <QVariantMap>
#include <QVector>

#include <functional>

class MediaPool;
class Player;

// The Image editor (A13). An edit is a recipe, a JSON object kept per media
// file in the project (MediaPool's organization, "imageEdits"), never a
// change to the file itself. The compositor asks for the rendered recipe
// and shows that in place of the still everywhere the still is used, so
// clearing the recipe reverts the item.
//
// A recipe runs in this order, each stage in its own coordinates:
//   retouch    "retouch": [{kind: erase | heal | clone | redact, points: [[x, y]...],
//               radius, from: [dx, dy] (clone), mode: blur | pixelate (redact)}]
//               in fractions of the source picture, radius of its height
//   cut-out    "removeBackground": true, "subject": [[x, y]...] optional clicks
//   adjust     "adjust": {exposure, contrast, highlights, shadows, whites, blacks,
//               temperature, tint, vibrance, saturation, sharpness}, Lumetri's units
//   geometry   "rotate" (quarter turns), "flipH", "flipV", "straighten" (degrees),
//               "crop": [x, y, w, h] fractions of the turned picture,
//               "resize": [w, h] (0 keeps the aspect), "canvas": [w, h], "canvasColor"
//   thumbnail  "thumbnail": {text, textColor, outline, background: [c1, c2]}: a 1280x720
//               card with the cut-out subject on one side and big text on the other
//   annotate   "annotations": [{kind: arrow | box | text | highlight, from: [x, y],
//               to: [x, y], color, width, text, size}] in fractions of the result
namespace imageedit {

QImage render(const QImage &source, const QJsonObject &recipe, const std::function<bool(double)> &progress = {});

// Source pixels to result pixels for the geometry stage (no thumbnail),
// and the result's size before a thumbnail.
QTransform geometry(const QJsonObject &recipe, QSize source, QSize *result = nullptr);

// The project's recipes, keyed by media path. Thread safe: the compositor
// reads them while rendering.
QJsonObject recipe(const QString &path);
void setRecipe(const QString &path, const QJsonObject &recipe);
QJsonObject recipes();
void setRecipes(const QJsonObject &all);

// The rendered file for an edited still, made on first use and kept in the
// cache folder under a name from the file and its recipe; empty when the
// path has no recipe. `size` gets its pixel size.
QString renderedFor(const QString &path, QSize *size = nullptr);

// PNG, JPEG or WebP by `format` ("png", "jpg", "webp"); quality 0..100.
bool save(const QImage &image, const QString &path, const QString &format, int quality);

// The preview the panel shows, served as image://imageedit/<anything>.
class PreviewProvider : public QQuickImageProvider {
public:
    PreviewProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};

class Editor : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY opened)
    Q_PROPERTY(QVariantMap recipe READ recipeMap NOTIFY recipeChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY recipeChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY recipeChanged)
    Q_PROPERTY(bool edited READ edited NOTIFY recipeChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int revision READ revision NOTIFY previewChanged)
    Q_PROPERTY(QSize sourceSize READ sourceSize NOTIFY opened)
    Q_PROPERTY(QSize resultSize READ resultSize NOTIFY previewChanged)
public:
    Editor(MediaPool *pool, Player *program, QObject *parent = nullptr);
    ~Editor() override;

    QString path() const { return m_path; }
    QVariantMap recipeMap() const { return m_recipe.toVariantMap(); }
    bool canUndo() const { return m_undo.size() > 0; }
    bool canRedo() const { return m_redo.size() > 0; }
    bool edited() const { return !m_recipe.isEmpty(); }
    bool busy() const { return m_busy; }
    int revision() const { return m_revision; }
    QSize sourceSize() const { return m_source.size(); }
    QSize resultSize() const { return m_result.size(); }

    // Stills in the project, for the panel's Open list: [{path, name}].
    Q_INVOKABLE QVariantList stills() const;
    Q_INVOKABLE bool open(const QString &path);
    // Saves the Program monitor's frame into `folder`, imports it into `bin`
    // and opens it.
    Q_INVOKABLE bool grabProgramFrame(const QString &folder, int bin = 0);

    // One recipe key set to a value (null removes it); one undo step.
    Q_INVOKABLE void set(const QString &key, const QVariant &value, const QString &undoText = {});
    // Several keys at once, as one step.
    Q_INVOKABLE void setValues(const QVariantMap &values, const QString &undoText = {});
    Q_INVOKABLE void setAdjust(const QString &key, double value);
    Q_INVOKABLE void rotate(int quarterTurns);
    Q_INVOKABLE void flip(bool horizontal);
    // Crop to an aspect (width / height; 0 clears), centered and as large as fits.
    Q_INVOKABLE void cropToAspect(double aspect);
    // A retouch stroke in result fractions (what the panel shows); mapped back
    // onto the source.
    Q_INVOKABLE void addStroke(const QString &kind, const QVariantList &points, double radius, const QVariantMap &extra = {});
    Q_INVOKABLE void addAnnotation(const QVariantMap &annotation);
    Q_INVOKABLE void removeBackground(bool on);
    Q_INVOKABLE void makeThumbnail(const QString &text);
    Q_INVOKABLE void revert();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    // Writes the edited picture out; false with a toast-ready status otherwise.
    Q_INVOKABLE bool exportTo(const QString &path, const QString &format, int quality);
    // The open still's recipe onto each of `paths`; how many took it.
    Q_INVOKABLE int applyTo(const QStringList &paths);
    Q_INVOKABLE QStringList exportFormats() const;
    // Result fractions to source fractions (for the brushes).
    Q_INVOKABLE QPointF toSource(double x, double y) const;
    Q_INVOKABLE QString status() const { return m_status; }
    // Runs any pending render now (tests and export).
    Q_INVOKABLE void finish();

signals:
    void opened();
    void recipeChanged();
    void previewChanged();
    void busyChanged();
    // A recipe changed: the monitors render again.
    void changed();

private:
    void commit(const QJsonObject &next, const QString &undoText);
    void refresh();
    MediaPool *m_pool;
    Player *m_program;
    QString m_path, m_status;
    QImage m_source, m_result;
    QJsonObject m_recipe;
    QVector<QJsonObject> m_undo, m_redo;
    bool m_busy = false, m_pending = false;
    int m_revision = 0;
    QFutureWatcher<QImage> *m_watcher;
};

}
