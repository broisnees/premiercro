#pragma once

#include "commandregistry.h"

#include <QObject>
#include <QTemporaryDir>
#include <memory>

class MediaPool;
class Timeline;
class Project;
class Transcriber;
class TranscriptTools;
class PresetLibrary;
class Settings;

// A project opened with no window: the same MediaPool, Timeline, Project
// and Transcriber the app builds, for `a1edit mcp` and `a1edit run` on a
// .a1edit file. Edits go through the undo stack as in the app, and the
// file is saved after each request that changed it.
class AgentSession : public QObject {
    Q_OBJECT
public:
    // `prefsFile` empty reads the app's own Preferences (whisper's path and
    // model, the media cache), so transcripts the app made are found.
    explicit AgentSession(const QString &prefsFile = {}, QObject *parent = nullptr);
    ~AgentSession() override;

    // Opens `path`, or starts a new project there when it doesn't exist.
    bool open(const QString &path, QString *error);
    bool saveIfChanged(QString *error = nullptr);
    agent::Context &context() { return m_context; }
    Timeline *timeline() const { return m_timeline.get(); }
    Project *project() const { return m_project.get(); }

private:
    QTemporaryDir m_state;
    std::unique_ptr<Settings> m_prefs;
    std::unique_ptr<MediaPool> m_pool;
    std::unique_ptr<Timeline> m_timeline;
    std::unique_ptr<Project> m_project;
    std::unique_ptr<Transcriber> m_transcriber;
    std::unique_ptr<TranscriptTools> m_tools;
    std::unique_ptr<PresetLibrary> m_presets;
    agent::Context m_context;
};
