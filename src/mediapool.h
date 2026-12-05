#pragma once

#include "mediainfo.h"

#include <QAbstractListModel>
#include <QJsonObject>
#include <QPointF>
#include <QSet>
#include <QTimer>

#include <atomic>
#include <memory>

// The Project panel's bin: every imported file with its probed details and
// the In and Out marks set on it in the Source monitor. Probing runs on the
// thread pool so a folder of footage doesn't freeze the window.
class MediaPool : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int pending READ pending NOTIFY pendingChanged)
    // Edit > Find Faces running, and how far along (0..1).
    Q_PROPERTY(bool findingFaces READ findingFaces NOTIFY findFacesProgress)
    Q_PROPERTY(double findFacesDone READ findFacesDone NOTIFY findFacesProgress)
    Q_PROPERTY(double stillSeconds MEMBER m_stillSeconds NOTIFY countChanged)
    // Importing a folder brings its media in as a bin of the same name,
    // with a bin for each folder inside, as Premiere does.
    Q_PROPERTY(bool importFolders MEMBER m_importFolders NOTIFY countChanged)
    // The Import dialog's Image Sequence option: a numbered still (or each
    // numbered run in an imported folder) comes in as one clip (imageseq.h).
    Q_PROPERTY(bool importImageSequence MEMBER m_importSequence NOTIFY countChanged)
    // Bins as [{id, name, parent}], in creation order.
    Q_PROPERTY(QVariantList bins READ bins NOTIFY organizationChanged)
    // Subclips: a named stretch of a file, a project item of its own.
    Q_PROPERTY(QVariantList subclips READ subclips NOTIFY organizationChanged)
    // Bumps on any change to items, bins, placement or labels, so views
    // that build their own rows know to rebuild.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // Bumps only when the set of offline items changes, for the timeline's
    // red Media Offline clips (isOffline()).
    Q_PROPERTY(int offlineRevision READ offlineRevision NOTIFY offlineChanged)
    // Tile width in the Project panel's Freeform view, saved with the project.
    Q_PROPERTY(double freeformTileSize READ freeformTileSize WRITE setFreeformTileSize NOTIFY organizationChanged)

public:
    enum Role {
        PathRole = Qt::UserRole + 1, NameRole, DurationUsRole, DurationTextRole, HasVideoRole, HasAudioRole,
        StillRole, WidthRole, HeightRole, FpsRole, SummaryRole, OfflineRole, InUsRole, OutUsRole, CodecRole,
        VideoInfoRole, AudioInfoRole, BinRole, LabelRole
    };

    explicit MediaPool(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_items.size(); }
    int pending() const { return m_pending; }
    const MediaInfo *info(const QString &path) const;
    Q_INVOKABLE QStringList paths() const;
    QHash<QString, QPair<qint64, qint64>> marks() const;

    // Used when opening a project: probes synchronously so the timeline can
    // be placed right after.
    void load(const QStringList &paths, const QHash<QString, QPair<qint64, qint64>> &marks);
    void clear();

    // `sequence`: -1 follows importImageSequence, 0 imports numbered stills
    // one by one, 1 as image sequences.
    Q_INVOKABLE void importFiles(const QVariantList &pathsOrUrls, int bin = 0, int sequence = -1);
    // The image sequence a numbered still belongs to, or "" (imageseq.h).
    Q_INVOKABLE static QString imageSequenceOf(const QString &file);
    // Import Layered File: a PSD's size and its pixel layers, bottom to top,
    // as {valid, error, width, height, depth, layers: [{index, name, folder,
    // visible, x, y, width, height, opacity}]}.
    Q_INVOKABLE static QVariantMap layeredFile(const QString &path);
    // Brings a PSD in the way the dialog chose. `mode` is "document" (Merge
    // All Layers: the file's flattened picture), "merged" (the chosen layers
    // as one still), "individual" (each chosen layer a still in a bin named
    // after the file) or "sequence" (the same bin, for a sequence stacking
    // them). Layer stills keep the document's size, the layer where it sits
    // and transparent around it. Returns {paths (bottom to top), bin, width,
    // height} or {error}.
    Q_INVOKABLE QVariantMap importLayered(const QString &path, const QString &mode, const QVariantList &layers, int bin = 0);
    Q_INVOKABLE void remove(const QString &path);
    // Probes and adds one file right away (recordings), into `bin`.
    Q_INVOKABLE bool addNow(const QString &path, int bin = 0);
    Q_INVOKABLE QVariantMap get(const QString &path) const;
    // Everything a probe of the file says, imported or not (Properties).
    Q_INVOKABLE static QVariantMap probe(const QString &path);
    Q_INVOKABLE void setMarks(const QString &path, qint64 inUs, qint64 outUs);
    // Markers on the media itself: the Source Monitor's, as Premiere's
    // master clip markers. Each {us, name, comment, color}, in time order.
    // A clip edited in from the media takes them as its clip markers.
    Q_INVOKABLE QVariantList markers(const QString &path) const { return m_markers.value(path); }
    Q_INVOKABLE bool addMarker(const QString &path, qint64 us);
    Q_INVOKABLE bool removeMarker(const QString &path, qint64 us);
    Q_INVOKABLE bool clearMarkers(const QString &path);
    // Bumped on any marker change, for bindings.
    Q_PROPERTY(int markersRevision READ markersRevision NOTIFY markersChanged)
    int markersRevision() const { return m_markersRevision; }
    Q_INVOKABLE QStringList offlinePaths() const;
    Q_INVOKABLE bool isOffline(const QString &path) const { return m_offlineSet.contains(path); }
    int offlineRevision() const { return m_offlineRevision; }
    // Replaces an item's file with another (Link Media), re-probing it.
    bool relink(const QString &from, const QString &to);
    Q_INVOKABLE static QString formatDuration(qint64 us, double fps);
    Q_INVOKABLE QVariantList items() const; // every item as get() returns it
    // Edit > Find Faces: looks through `paths` (all video and stills when
    // empty) for faces, a few frames each, in the background; facesFound
    // gives the ones with faces. False if a search is already running.
    Q_INVOKABLE bool findFaces(const QStringList &paths = {});
    Q_INVOKABLE void cancelFindFaces();
    // Preferences > Media > Camera RAW: per SDK {built, loaded, text}.
    Q_INVOKABLE QVariantMap rawSdkStatus() const;
    bool findingFaces() const { return m_findingFaces; }
    double findFacesDone() const { return m_findFacesDone; }

    // ---- Bins and labels ----
    // Items are keyed by media path, or "sequence:<id>" for sequences.
    QVariantList bins() const;
    int revision() const { return m_revision; }
    Q_INVOKABLE int newBin(const QString &name, int parent = 0);
    Q_INVOKABLE bool renameBin(int id, const QString &name);
    // Deleting a bin moves what's inside to its parent; nothing is lost.
    Q_INVOKABLE bool deleteBin(int id);
    Q_INVOKABLE bool moveToBin(const QStringList &keys, int bin);
    Q_INVOKABLE bool moveBin(int id, int parent);
    Q_INVOKABLE int binOf(const QString &key) const { return m_binOf.value(key, 0); }
    Q_INVOKABLE QString binName(int id) const;
    Q_INVOKABLE int binParent(int id) const;
    Q_INVOKABLE bool isInside(int bin, int ancestor) const;
    Q_INVOKABLE int labelOf(const QString &key) const { return m_labelOf.value(key, -1); }
    Q_INVOKABLE void setLabel(const QStringList &keys, int label);
    // Project panel Hide / View Hidden: hidden items stay in the project
    // but drop out of the bins until View Hidden is on.
    Q_INVOKABLE bool isHidden(const QString &key) const { return m_hidden.contains(key); }
    Q_INVOKABLE void setHidden(const QStringList &keys, bool hidden);
    Q_INVOKABLE int hiddenCount() const { return int(m_hidden.size()); }
    // Source Settings: the color space a file is taken to be (-1 detect,
    // 0 Rec. 709, 3.. a camera log), and what detection finds.
    Q_INVOKABLE void setColorOverride(const QStringList &paths, int transfer);
    Q_INVOKABLE int colorOverride(const QString &path) const { return m_colorOverrides.value(path, -1); }
    // Color Management > Source Clip > Input LUT: a .cube each use of the
    // file goes through first ("" for none).
    Q_INVOKABLE void setInputLut(const QStringList &paths, const QString &lut);
    Q_INVOKABLE QString inputLut(const QString &path) const { return m_inputLuts.value(path); }
    // Modify > Audio Channels: how the media's audio goes into a sequence,
    // over the Default Audio Tracks preference. -1 follows the preference,
    // 0 keeps it one clip, 1 is a mono clip per channel, 2 stereo pairs,
    // 3 mono played as stereo.
    Q_INVOKABLE void setAudioFormat(const QStringList &paths, int format);
    Q_INVOKABLE int audioFormat(const QString &path) const { return m_audioFormats.value(path, -1); }
    // Speed/Duration on master clips: the speed (1 normal) and direction new
    // instances of the media get when placed; ones already placed keep theirs.
    Q_INVOKABLE void setMasterSpeed(const QStringList &paths, double speed, bool reverse);
    Q_INVOKABLE double masterSpeed(const QString &path) const { return m_masterSpeeds.value(path, {1.0, false}).first; }
    Q_INVOKABLE bool masterReverse(const QString &path) const { return m_masterSpeeds.value(path, {1.0, false}).second; }
    Q_INVOKABLE int detectedLog(const QString &path) const;
    Q_INVOKABLE QString logName(int transfer) const;
    QVariantList subclips() const; // [{key, id, name, path, inUs, outUs}]
    Q_INVOKABLE QString makeSubclip(const QString &path, const QString &name, qint64 inUs, qint64 outUs, int bin = 0);
    Q_INVOKABLE bool removeSubclip(const QString &key);
    Q_INVOKABLE bool renameSubclip(const QString &key, const QString &name);
    // Clip > Edit Subclip: new start and end inside the file.
    Q_INVOKABLE bool setSubclipRange(const QString &key, qint64 inUs, qint64 outUs);
    // Make Offline: the file is left alone but the project stops using it
    // until it's linked again.
    Q_INVOKABLE void makeOffline(const QStringList &paths);
    // Interpret Footage: num 0 goes back to the file's own rate.
    Q_INVOKABLE void interpret(const QStringList &paths, int num, int den);
    Q_INVOKABLE QVariantMap interpretation(const QString &path) const; // {num, den, nativeNum, nativeDen}
    Q_INVOKABLE bool isForcedOffline(const QString &path) const { return m_forcedOffline.contains(path); }
    // Interpret Footage > Pixel Aspect Ratio (0 uses the file's) and Field
    // Order ("" uses the file's; "none", "upper" or "lower" otherwise).
    Q_INVOKABLE void interpretFormat(const QStringList &paths, double pixelAspect, const QString &fieldOrder);
    // Interpret Footage > Alpha Channel ("", "ignore", "invert", "premultiplied").
    Q_INVOKABLE void interpretAlpha(const QStringList &paths, const QString &mode);
    // New > Offline File: a placeholder for media I don't have yet, with the
    // format and length I give it ({name, folder, width, height, fpsNum, fpsDen,
    // durationUs, hasVideo, hasAudio, sampleRate, channels}). It stays
    // offline until Link Media finds the real file; returns its path.
    Q_INVOKABLE QString addOfflineFile(const QVariantMap &spec, int bin = 0);
    // Edit Offline: new settings for an offline item (an Offline File, or
    // media that went missing), and what they are now.
    Q_INVOKABLE bool editOfflineFile(const QString &path, const QVariantMap &spec);
    Q_INVOKABLE QVariantMap offlineSpec(const QString &path) const;

    // ---- Freeform view ----
    // Where each item sits on a bin's freeform canvas, in tile widths, so a
    // bigger tile size spreads the layout out instead of piling tiles up.
    Q_INVOKABLE QVariantMap freeformPositions() const;
    Q_INVOKABLE void setFreeformPositions(const QVariantMap &positions); // key -> {x, y}
    Q_INVOKABLE void clearFreeformPositions(const QStringList &keys);
    // Align to Grid: each item to the nearest free cell of a cellW x cellH grid.
    Q_INVOKABLE void alignFreeformToGrid(const QStringList &keys, double cellW, double cellH);
    // Reset to Grid: the items in order, `columns` to a row.
    Q_INVOKABLE void resetFreeformToGrid(const QStringList &keys, int columns, double cellW, double cellH);
    // View state that belongs to the project rather than to me, such as the
    // Program Monitor's guides per sequence ("guides:<id>"). Saved with the
    // organization; any JSON value.
    Q_INVOKABLE QVariant viewState(const QString &key) const { return m_viewState.value(key).toVariant(); }
    Q_INVOKABLE void setViewState(const QString &key, const QVariant &value);
    double freeformTileSize() const { return m_freeformTileSize; }
    void setFreeformTileSize(double size);
    QJsonObject organization() const;
    void setOrganization(const QJsonObject &json);
    // Rewrites keys after files move (Link Media, Project Manager).
    static QJsonObject remapOrganization(const QJsonObject &json, const QHash<QString, QString> &paths);
    // Growing files (Preferences > Media): files still being written are
    // probed again every `seconds` while their size changes. refreshGrowing
    // does one pass and returns how many grew.
    void setGrowingRefresh(bool on, int seconds);
    Q_INVOKABLE int refreshGrowing();
    // A file changed on disk (an audio editor saved it): read it again.
    Q_INVOKABLE bool reprobe(const QString &path);

signals:
    void countChanged();
    void pendingChanged();
    void imported(const QStringList &paths);
    void edited(); // anything a save should keep
    void message(const QString &text);
    void organizationChanged();
    void revisionChanged();
    void offlineChanged();
    void grown(const QString &path, qint64 durationUs);
    void sourceSettingsChanged(); // pictures need decoding again
    void markersChanged();
    void findFacesProgress();
    void facesFound(const QStringList &paths, int searched);
    // A PSD with layers was imported: the Import Layered File dialog asks
    // how to bring it in and calls importLayered.
    void layeredFileImport(const QString &path, int bin);

private:
    struct Item {
        MediaInfo info;
        qint64 inUs = -1;
        qint64 outUs = -1;
    };
    void add(const MediaInfo &info);
    int rowOf(const QString &path) const;

    void bump();
    struct Bin {
        int id = 0;
        QString name;
        int parent = 0;
    };
    QVector<Bin> m_bins;
    QHash<QString, int> m_binOf;
    QHash<QString, int> m_labelOf;
    int m_revision = 0;
    struct Subclip { int id; QString name; QString path; qint64 inUs; qint64 outUs; };
    QVector<Subclip> m_subclips;
    QSet<QString> m_forcedOffline;
    QSet<QString> m_offlineSet;
    int m_offlineRevision = 0;
    void updateOffline();
    QSet<QString> m_hidden;
    QHash<QString, int> m_colorOverrides;
    QHash<QString, QString> m_inputLuts;
    QHash<QString, QVariantList> m_markers;
    int m_markersRevision = 0;
    QHash<QString, int> m_audioFormats;
    QHash<QString, QPair<double, bool>> m_masterSpeeds;
    QHash<QString, QPair<int, int>> m_interpreted;
    QHash<QString, double> m_aspects;      // Interpret Footage pixel aspect
    QHash<QString, QString> m_fieldOrders; // Interpret Footage field order
    QHash<QString, QString> m_alphaModes;  // Interpret Footage alpha channel
    void clearInterpretations();
    QHash<QString, QPointF> m_freeform;
    double m_freeformTileSize = 150;
    QJsonObject m_viewState;
    QHash<QString, QJsonObject> m_offlineFiles; // New > Offline File: path -> spec
    static MediaInfo offlineInfo(const QString &path, const QJsonObject &spec);
    QJsonObject offlineFilesJson() const;
    void restoreOfflineFiles(const QJsonObject &json);
    void publishOffline();
    bool m_importFolders = true;
    bool m_importSequence = false;
    // Stills made from PSD layers, which their PSD can make again when the
    // cache is cleared or the PSD changes: still path -> {psd, layers: [{index, name}]}.
    QHash<QString, QJsonObject> m_layered;
    static bool renderLayered(const QString &still, const QJsonObject &spec);
    QHash<QString, int> m_arrivingBin; // files on their way in, and the bin they go to
    void collectFolder(const QString &folder, int bin, QStringList *files, int depth);
    QVector<Item> m_items;
    mutable QHash<QString, int> m_rowCache; // path -> row, verified on use (rowOf)
    bool m_findingFaces = false;
    double m_findFacesDone = 0;
    std::shared_ptr<std::atomic<bool>> m_findFacesCancel;
    QSet<QString> m_inFlight;
    int m_pending = 0;
    double m_stillSeconds = 5;
    QTimer *m_growTimer = nullptr;
    QHash<QString, qint64> m_seenSize; // file sizes at the last growing-files pass
};
