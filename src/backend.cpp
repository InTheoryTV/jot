#include "backend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace {

// Typing saves itself a beat after the last keystroke.
const int autosaveMs = 600;

// A snippet is shown on one elided line and kept in memory; a cap keeps the
// list light without ever cutting a visible line short.
const int snippetLimit = 400;

} // namespace

Backend::Backend(const QString &notesDirectory, QObject *parent)
    : QObject(parent),
      m_directory(notesDirectory.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                           : notesDirectory) {
    QDir().mkpath(m_directory);
    load();

    m_autosave.setSingleShot(true);
    m_autosave.setInterval(autosaveMs);
    connect(&m_autosave, &QTimer::timeout, this, &Backend::saveCurrent);
    // Quitting must not lose the last half-second of typing.
    connect(qApp, &QCoreApplication::aboutToQuit, this, &Backend::saveCurrent);
}

void Backend::load() {
    m_notes.clear();
    const QDir directory(m_directory);
    for (const QFileInfo &info : directory.entryInfoList({QStringLiteral("*.txt")}, QDir::Files)) {
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        Note note;
        note.id = info.completeBaseName();
        note.text = QString::fromUtf8(file.readAll());
        const QDateTime born = info.birthTime().isValid() ? info.birthTime() : info.lastModified();
        note.stamp = born.toMSecsSinceEpoch();
        m_notes.append(note);
    }
    sortNotes();
    if (!m_notes.isEmpty()) {
        // Before the QML bindings exist, so plain member writes carry the
        // first note into the window.
        m_currentId = m_notes.first().id;
        m_currentText = m_savedText = m_notes.first().text;
        m_rowTitle = titleFor(m_currentText);
        m_rowSnippet = snippetFor(m_currentText);
    }
}

void Backend::sortNotes() {
    std::stable_sort(m_notes.begin(), m_notes.end(),
                     [](const Note &a, const Note &b) { return a.stamp > b.stamp; });
}

QString Backend::shownText(const Note &note) const {
    return note.id == m_currentId ? m_currentText : note.text;
}

bool Backend::matches(const Note &note) const {
    const QString needle = m_search.trimmed();
    return needle.isEmpty() || shownText(note).contains(needle, Qt::CaseInsensitive);
}

QVariantList Backend::notes() const {
    QVariantList list;
    for (const Note &note : m_notes)
        if (matches(note))
            list << QVariantMap{{QStringLiteral("id"), note.id},
                                {QStringLiteral("title"), titleFor(shownText(note))},
                                {QStringLiteral("snippet"), snippetFor(shownText(note))}};
    return list;
}

QString Backend::titleFor(const QString &text) {
    for (const QString &line : text.split(u'\n')) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty())
            return trimmed;
    }
    return {};
}

QString Backend::snippetFor(const QString &text) {
    // Everything after the title line, on one line. Find the title line the
    // same way titleFor does, so a note opening with blank lines gets no
    // snippet that repeats its title. Whitespace runs collapse to one space
    // as the snippet is built, and the scan stops at the cap: the row shows
    // one elided line either way, and this runs on every keystroke.
    qsizetype offset = 0;
    while (offset < text.size()) {
        const qsizetype end = text.indexOf(u'\n', offset);
        const qsizetype length = end < 0 ? text.size() - offset : end - offset;
        if (!QStringView(text).mid(offset, length).trimmed().isEmpty()) {
            if (end < 0)
                return {};
            QString snippet;
            bool space = false; // a run of whitespace waiting to become one space
            for (qsizetype i = end + 1; i < text.size() && snippet.size() < snippetLimit; ++i) {
                if (text.at(i).isSpace()) {
                    space = true;
                    continue;
                }
                if (space && !snippet.isEmpty())
                    snippet += u' ';
                space = false;
                snippet += text.at(i);
            }
            return snippet.left(snippetLimit);
        }
        if (end < 0)
            break;
        offset = end + 1;
    }
    return {};
}

QStringList Backend::visibleIds() const {
    QStringList ids;
    for (const Note &note : m_notes)
        if (matches(note))
            ids << note.id;
    return ids;
}

Backend::Note *Backend::find(const QString &id) {
    for (Note &note : m_notes)
        if (note.id == id)
            return &note;
    return nullptr;
}

const Backend::Note *Backend::find(const QString &id) const {
    for (const Note &note : m_notes)
        if (note.id == id)
            return &note;
    return nullptr;
}

void Backend::setCurrent(const QString &id) {
    if (id == m_currentId)
        return;
    const Note *note = find(id);
    m_currentId = id;
    m_currentText = m_savedText = note ? note->text : QString();
    m_rowTitle = titleFor(m_currentText);
    m_rowSnippet = snippetFor(m_currentText);
    emit currentIdChanged();
    emit currentTextChanged();
    emit dirtyChanged();
}

void Backend::newNote() {
    saveCurrent();
    // An empty note the user walked away from earns no file and no row.
    if (!m_currentId.isEmpty() && m_currentText.isEmpty() && !QFile::exists(filePath(m_currentId))) {
        m_notes.removeIf([this](const Note &note) { return note.id == m_currentId; });
        setCurrent({});
        emit notesChanged();
    }
    Note note;
    note.id = QStringLiteral("%1-%2").arg(QDateTime::currentMSecsSinceEpoch(), 0, 36)
                                     .arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0'));
    note.stamp = QDateTime::currentMSecsSinceEpoch();
    m_notes.prepend(note);
    emit notesChanged();
    setCurrent(note.id);
}

void Backend::selectNote(const QString &id) {
    if (id == m_currentId)
        return;
    saveCurrent();
    setCurrent(id);
}

void Backend::moveSelection(int delta) {
    const QStringList ids = visibleIds();
    if (ids.isEmpty())
        return;
    const int from = ids.indexOf(m_currentId);
    const int to = from < 0 ? 0 : qBound(0, from + delta, static_cast<int>(ids.size()) - 1);
    if (to != from)
        selectNote(ids.at(to));
}

void Backend::setText(const QString &text) {
    if (m_currentId.isEmpty() || text == m_currentText)
        return;
    // The list shows the first line as the title, so retyping it changes the
    // row the moment it changes. The row shown for the previous text is kept,
    // so a keystroke costs one pass over the text rather than two.
    m_currentText = text;
    const QString title = titleFor(text), snippet = snippetFor(text);
    const bool rowChanged = title != m_rowTitle || snippet != m_rowSnippet;
    m_rowTitle = title;
    m_rowSnippet = snippet;
    m_autosave.start();
    emit dirtyChanged();
    if (rowChanged)
        emit notesChanged();
}

void Backend::setSearch(const QString &search) {
    if (search == m_search)
        return;
    m_search = search;
    emit searchChanged();
    // The note being edited may have just left the filtered list. Write it
    // before it stops being the current one, then show the first note that
    // is still there.
    const Note *note = find(m_currentId);
    const bool keep = note && matches(*note);
    emit notesChanged();
    if (!keep) {
        saveCurrent();
        const QStringList ids = visibleIds();
        setCurrent(ids.isEmpty() ? QString() : ids.first());
    }
}

void Backend::deleteCurrent() {
    if (m_currentId.isEmpty())
        return;
    m_autosave.stop();
    QFile::remove(filePath(m_currentId));
    m_notes.removeIf([this](const Note &note) { return note.id == m_currentId; });
    m_saveFailed = false;
    const QStringList ids = visibleIds();
    setCurrent(ids.isEmpty() ? QString() : ids.first());
    emit notesChanged();
    emit saveFailedChanged();
}

void Backend::saveNow() {
    m_autosave.stop();
    saveCurrent();
}

void Backend::saveCurrent() {
    if (m_currentId.isEmpty() || m_currentText == m_savedText)
        return;
    const QString path = filePath(m_currentId);
    // An empty note that has never had a file stays fileless.
    if (m_currentText.isEmpty() && !QFile::exists(path))
        return;

    QSaveFile file(path);
    // Without a direct-write fallback a folder we can't write a temp file in
    // fails the save rather than leaving the note truncated.
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(m_currentText.toUtf8()) < 0 || !file.commit()) {
        m_saveFailed = true;
        emit saveFailedChanged();
        return;
    }

    Note *entry = find(m_currentId);
    entry->text = m_currentText;
    const QFileInfo saved(path);
    entry->stamp = saved.birthTime().isValid() ? saved.birthTime().toMSecsSinceEpoch()
                                               : saved.lastModified().toMSecsSinceEpoch();
    m_savedText = m_currentText;
    m_saveFailed = false;
    // No notesChanged here: the row shows the text, and setText already said
    // when the row changed. Emitting on every autosave would rebuild the
    // whole list while the user is in the middle of typing.
    emit saveFailedChanged();
    emit dirtyChanged();
}
