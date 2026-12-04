#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>
#include <QVector>

// Three-way merge of two project files (.a1edit JSON) against the version
// both started from, for Team Projects. Changes are combined per sequence,
// clip, caption, marker, bin, media item, setting and review note: edits
// to different things on each side both land, and only the same thing
// changed differently on both sides (or changed on one side and deleted on
// the other) is a conflict. Things both sides added under the same id are
// renumbered on their side, links and groups included, so nothing is lost.
namespace teammerge {

struct Conflict {
    QString path;  // where in the file, the key for a choice
    QString label; // for people: "Clip \"a.mp4\" in Sequence 01"
    QString kind;  // "edit", "deletedMine" or "deletedTheirs"
    QJsonValue base, mine, theirs;
};

struct Result {
    QJsonObject merged;
    // What both sides changed differently. Unless `choices` says "theirs"
    // for its path, the merge keeps mine.
    QVector<Conflict> conflicts;
};

Result merge(const QJsonObject &base, const QJsonObject &mine, const QJsonObject &theirs,
             const QHash<QString, QString> &choices = {});

// Short lines saying what changed between two versions, for the version
// history ("Sequence 01: 2 clips added, 1 changed").
QStringList describeChanges(const QJsonObject &before, const QJsonObject &after);

// The sequence ids whose content differs between two versions (added,
// removed or edited), for sequence locks.
QList<int> changedSequences(const QJsonObject &before, const QJsonObject &after);

} // namespace teammerge
