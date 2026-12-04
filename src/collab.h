#pragma once

#include "assetlibrary.h"
#include "production.h"
#include "reviewnotes.h"
#include "settings.h"
#include "teamproject.h"

#include <QQmlContext>

// Productions, Team Projects, review notes and the asset library, made
// together and kept in step with Preferences (my name, the library folder,
// live-save timing). QML sees them as production, teamProject,
// reviewNotes and assetLibrary.
class Collab {
public:
    Collab(Project *project, Timeline *timeline, MediaPool *pool, Settings *prefs)
        : production(project, timeline, pool, prefs), team(project), notes(project, timeline), assets(timeline, pool), m_prefs(prefs)
    {
        apply(QString());
        QObject::connect(prefs, &Settings::changed, &team, [this](const QString &key) { apply(key); });
    }

    void expose(QQmlContext *context)
    {
        context->setContextProperty("production", &production);
        context->setContextProperty("teamProject", &team);
        context->setContextProperty("reviewNotes", &notes);
        context->setContextProperty("assetLibrary", &assets);
    }

    Production production;
    TeamProject team;
    ReviewNotes notes;
    AssetLibrary assets;

private:
    void apply(const QString &key)
    {
        if (key.isEmpty() || key == "collabAuthor") {
            const QString name = m_prefs->get("collabAuthor").toString();
            production.setAuthor(name);
            team.setAuthor(name);
            notes.setAuthor(name);
            assets.setAuthor(name);
        }
        if (key.isEmpty() || key == "libraryFolder")
            assets.setFolder(m_prefs->get("libraryFolder").toString());
        if (key.isEmpty() || key == "teamAutoSaveSeconds")
            team.setAutoSaveSeconds(m_prefs->get("teamAutoSaveSeconds").toInt());
    }
    Settings *m_prefs;
};
