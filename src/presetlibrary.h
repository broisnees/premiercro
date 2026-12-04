#pragma once

#include <QJsonArray>
#include <QObject>
#include <QVariantList>

class Timeline;

// Effect presets and graphics templates on disk (JSON, in the user's data
// folder), plus the built-in templates compiled into the app, and an
// importer for Premiere Pro's .prfpst effect presets.
class PresetLibrary : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList presets READ presets NOTIFY changed)
    // The built-in audio chains (Enhance Speech, Podcast Cleanup...), listed
    // like presets, with "builtin:<key>" paths applyPreset() knows.
    Q_PROPERTY(QVariantList builtInPresets READ builtInPresets CONSTANT)
    Q_PROPERTY(QVariantList templates READ templates NOTIFY changed)
    // Lumetri looks: the built-in .cube files and the ones I've imported.
    Q_PROPERTY(QVariantList looks READ looks NOTIFY changed)
    // The Effects panel's custom bins: [{name, items: [keys]}], an item key
    // being "e:type" (effect), "t:type" (transition) or "p:path" (preset).
    Q_PROPERTY(QVariantList customBins READ customBins NOTIFY changed)
    // Local template folders (Essential Graphics' Browse > Local Templates
    // Folder): templates read in place from folders of my choosing.
    Q_PROPERTY(QStringList templateFolders READ templateFolders NOTIFY changed)

public:
    explicit PresetLibrary(Timeline *timeline, const QString &directory = {}, QObject *parent = nullptr);

    QVariantList presets() const;   // [{name, path, video, effects: [names], type, description}]
    QVariantList builtInPresets() const;
    QVariantList templates() const; // [{name, path, builtIn, description, seconds, folder}]
    QStringList templateFolders() const;
    Q_INVOKABLE bool addTemplateFolder(const QString &folder);
    Q_INVOKABLE bool removeTemplateFolder(const QString &folder);
    QVariantList looks() const;     // [{name, path, builtIn, folder}]
    // Copies a .cube into the looks folder after checking it reads; returns
    // the new path, or empty with a message.
    Q_INVOKABLE QString importLook(const QString &path);
    // Lumetri's Save .cube: the grade in `values` and `strings` (a Lumetri
    // effect's numbers and curves, as the panel holds them) as a 3D LUT.
    Q_INVOKABLE bool saveLumetriCube(const QString &path, const QVariantMap &values, const QVariantMap &strings);

    // type is Premiere's preset type: "scale", "in" or "out" (anchor to the
    // In or Out Point), with an optional description.
    Q_INVOKABLE bool savePreset(const QString &name, int clipId, const QVariantList &indexes,
                                const QString &type = "scale", const QString &description = {});
    Q_INVOKABLE bool applyPreset(const QString &path, const QVariantList &clipIds);
    // Lumetri Presets: a Lumetri Color using the look, added to each clip.
    Q_INVOKABLE bool applyLook(const QString &path, const QVariantList &clipIds);
    Q_INVOKABLE bool deletePreset(const QString &path);
    Q_INVOKABLE bool saveTemplate(const QString &name, int clipId);
    Q_INVOKABLE int insertTemplate(const QString &path, qint64 frame);
    Q_INVOKABLE bool deleteTemplate(const QString &path);
    // Graphics Templates panel: a still of the template partway through, at
    // the sequence's shape, as a file URL (cached by the template's path and
    // date). Empty when it can't be drawn.
    Q_INVOKABLE QString templateThumbnail(const QString &path);
    // Export As Motion Graphics Template: a graphic in A1Edit's own
    // template format (.pgt, JSON: layers with keyframes in seconds, the
    // fonts it needs), and Install Motion Graphics Template, which checks
    // one and copies it in among the templates. Adobe's .mogrt holds After
    // Effects projects, which I can't play.
    Q_INVOKABLE bool exportTemplate(const QString &path, int clipId);
    Q_INVOKABLE QString installTemplate(const QString &path);
    QVariantList customBins() const;
    Q_INVOKABLE int newCustomBin(const QString &name); // returns its index
    Q_INVOKABLE bool renameCustomBin(int bin, const QString &name);
    Q_INVOKABLE bool deleteCustomBin(int bin);
    Q_INVOKABLE bool addToCustomBin(int bin, const QString &key);
    Q_INVOKABLE bool removeFromCustomBin(int bin, const QString &key);
    // Imports every preset in a Premiere .prfpst file; returns a short report.
    Q_INVOKABLE QString importPremierePresets(const QString &path);
    // Preset packs: the effect presets at `presetPaths` (all of them when
    // empty) in one .a1presets file (JSON), which Import Presets reads back
    // beside Premiere's .prfpst.
    Q_INVOKABLE bool exportPresetPack(const QString &path, const QStringList &presetPaths = {});
    Q_INVOKABLE QString importPresetPack(const QString &path);

    // The parsing half of the importer, without saving: for tests.
    struct Imported {
        QString name;
        QJsonArray effects;
        QStringList skipped;
    };
    static QList<Imported> parsePremierePresets(const QByteArray &xml, double fps);

signals:
    void changed();
    void message(const QString &text);

private:
    QString presetDir() const;
    QString templateDir() const;
    QString lookDir() const;
    QString customBinsFile() const;
    QString templateFoldersFile() const;
    bool writeCustomBins(const QJsonArray &bins);
    static QJsonObject readJson(const QString &path);
    static bool writeJson(const QString &path, const QJsonObject &json);
    static QString fileNameFor(const QString &directory, const QString &name);

    Timeline *m_timeline;
    QString m_directory;
};
