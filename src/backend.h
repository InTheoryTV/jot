#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QVariantList>

// Jot's notes are plain UTF-8 text files in one folder (~/.local/share/jot),
// so the user can back them up or sync them with anything. All of them are
// held in memory: they are small, and the window reacts to every keystroke.
// The folder is watched, so a clean note follows an edit made elsewhere; a
// note with unsaved typing is the one case where Jot, and Jot alone, wins.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList notes READ notes NOTIFY notesChanged)
    Q_PROPERTY(QString currentId READ currentId NOTIFY currentIdChanged)
    Q_PROPERTY(QString currentText READ currentText NOTIFY currentTextChanged)
    // The first line, kept current by setText and the disk watch; it changes
    // with notesChanged, never on the keystroke alone.
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY notesChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    Q_PROPERTY(bool saveFailed READ saveFailed NOTIFY saveFailedChanged)

public:
    // Tests pass a temp folder; the app uses ~/.local/share/jot.
    explicit Backend(const QString &notesDirectory = {}, QObject *parent = nullptr);

    QVariantList notes() const;
    QString currentId() const { return m_currentId; }
    QString currentText() const { return m_currentText; }
    QString currentTitle() const { return m_rowTitle; }
    // Decided by comparing the text with what the file holds, so undoing
    // back to the saved text is clean again.
    bool dirty() const { return !m_currentId.isEmpty() && m_currentText != m_savedText; }
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    bool saveFailed() const { return m_saveFailed; }

    Q_INVOKABLE void newNote();
    Q_INVOKABLE void selectNote(const QString &id);
    Q_INVOKABLE void moveSelection(int delta);
    Q_INVOKABLE void setText(const QString &text);
    Q_INVOKABLE void deleteCurrent();
    Q_INVOKABLE void saveNow();

signals:
    void notesChanged();
    void currentIdChanged();
    void currentTextChanged();
    void dirtyChanged();
    void searchChanged();
    void saveFailedChanged();

private slots:
    void saveCurrent();
    // Merge in what another editor or a sync daemon did to the folder.
    void rescan();

private:
    struct Note {
        QString id;
        QString text;
        qint64 stamp = 0; // last write, or creation while still unsaved
    };

    void load();
    void sortNotes();
    // The text a note shows: the live editor text for the note being typed
    // in, the saved one for every other.
    QString shownText(const Note &note) const;
    bool matches(const Note &note) const;
    Note *find(const QString &id);
    const Note *find(const QString &id) const;
    QStringList visibleIds() const;
    QString filePath(const QString &id) const { return m_directory + u'/' + id + QStringLiteral(".txt"); }
    void setCurrent(const QString &id);
    static QString titleFor(const QString &text);
    static QString snippetFor(const QString &text);

    QString m_directory;
    QList<Note> m_notes;
    QString m_currentId;
    QString m_currentText; // what the editor holds
    QString m_savedText;   // what the file holds
    QString m_rowTitle;    // the row the list shows for m_currentText, kept
    QString m_rowSnippet;  // so each keystroke compares instead of rescanning
    QString m_search;
    bool m_saveFailed = false;
    QTimer m_autosave;
    QFileSystemWatcher m_watcher;
    QTimer m_rescan;
};
