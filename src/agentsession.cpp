#include "agentsession.h"

#include "compositor.h"
#include "mediapool.h"
#include "presetlibrary.h"
#include "project.h"
#include "settings.h"
#include "timeline.h"
#include "transcriber.h"
#include "transcriptedit.h"

#include <QFileInfo>

AgentSession::AgentSession(const QString &prefsFile, QObject *parent) : QObject(parent)
{
    m_prefs = std::make_unique<Settings>(prefsFile);
    m_pool = std::make_unique<MediaPool>();
    m_timeline = std::make_unique<Timeline>(m_pool.get());
    // Autosave and crash recovery files go to a scratch folder of this
    // process, so a headless run never offers itself back to the app.
    m_project = std::make_unique<Project>(m_pool.get(), m_timeline.get(), m_state.path());
    m_transcriber = std::make_unique<Transcriber>(m_timeline.get());
    m_tools = std::make_unique<TranscriptTools>(m_transcriber.get(), m_timeline.get(), m_project.get());
    m_presets = std::make_unique<PresetLibrary>(m_timeline.get());

    auto applyTranscription = [this] {
        Transcriber::Options o;
        o.command = m_prefs->get("transcribeCommand").toString();
        o.model = m_prefs->get("transcribeModel").toString();
        o.language = m_prefs->get("transcribeLanguage").toString();
        o.autoLanguage = m_prefs->get("transcribeAutoLanguage").toBool();
        o.speakers = m_prefs->get("transcribeSpeakers").toString() == "auto";
        o.cache = m_prefs->get("analysisCache").toString();
        o.cacheFolder = Compositor::cacheDirectoryPath();
        o.vocabulary = m_project->settings().value("transcriptVocabulary").toString();
        o.skipSilence = m_prefs->get("transcribeSkipSilence").toBool();
        m_transcriber->setOptions(o);
    };
    applyTranscription();
    connect(m_project.get(), &Project::settingsChanged, this, applyTranscription);

    m_context.timeline = m_timeline.get();
    m_context.pool = m_pool.get();
    m_context.project = m_project.get();
    m_context.transcriber = m_transcriber.get();
    m_context.presets = m_presets.get();
    m_context.headless = true;
    m_context.objects = {{"timeline", m_timeline.get()},   {"mediaPool", m_pool.get()}, {"project", m_project.get()},
                         {"transcriber", m_transcriber.get()}, {"transcriptTools", m_tools.get()},
                         {"presets", m_presets.get()}};
}

AgentSession::~AgentSession()
{
    m_transcriber->cancelAll();
}

bool AgentSession::open(const QString &path, QString *error)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (!QFileInfo::exists(absolute)) {
        // A new project: an empty default sequence, saved at once so the
        // file exists for the next command.
        m_project->newProject();
        if (!m_project->save(absolute)) {
            *error = "couldn't create " + absolute;
            return false;
        }
        return true;
    }
    QString message;
    auto connection = connect(m_project.get(), &Project::message, this, [&](const QString &text) { message = text; });
    const bool ok = m_project->open(absolute);
    disconnect(connection);
    if (!ok)
        *error = message.isEmpty() ? "couldn't open " + absolute : message;
    return ok;
}

bool AgentSession::saveIfChanged(QString *error)
{
    if (!m_project->dirty() || m_context.readOnly)
        return true;
    if (m_project->save())
        return true;
    if (error)
        *error = "couldn't save " + m_project->path();
    return false;
}
