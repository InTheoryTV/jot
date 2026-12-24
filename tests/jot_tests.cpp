#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "agent.h"
#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QStringList noteFiles(const QString &directory) {
    return QDir(directory).entryList({"*.txt"}, QDir::Files);
}

// QTest has keyClick for a QWindow but no keyClicks: this sends one press
// and release per character, with the character as the event text, so it
// types into whatever holds the keyboard. The tests type letters and spaces.
void typeText(QWindow *window, const QString &text) {
    for (const QChar &c : text) {
        const Qt::Key key = c.isLetter()
                                ? static_cast<Qt::Key>(static_cast<int>(Qt::Key_A) + (c.toUpper().unicode() - u'A'))
                                : Qt::Key_Space;
        QTest::sendKeyEvent(QTest::Click, window, key, QString(c),
                            c.isUpper() ? Qt::ShiftModifier : Qt::NoModifier);
    }
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class JotTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void newNoteIsWrittenAsAPlainFile() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        QVERIFY(noteFiles(dir.path()).isEmpty());

        backend.newNote();
        QCOMPARE(backend.notes().size(), 1);
        backend.setText("Groceries\nOat milk\nEggs");
        backend.saveNow();

        const QStringList files = noteFiles(dir.path());
        QCOMPARE(files.size(), 1);
        QCOMPARE(QString::fromUtf8(readAll(dir.path() + "/" + files.first())),
                 QString("Groceries\nOat milk\nEggs"));
        const QVariantMap row = backend.notes().first().toMap();
        QCOMPARE(row.value("title"), QString("Groceries"));
        QCOMPARE(row.value("snippet"), QString("Oat milk Eggs"));
    }

    void agentHandsTheWholeNoteToOmarchysPromptCommand() {
        QTemporaryDir dir;
        // A stand-in for Omarchy's prompt command, one that writes what it
        // is handed instead of opening an agent.
        const QString promptFile = dir.path() + "/prompt";
        const QString command = dir.path() + "/fake-prompt";
        QVERIFY(write(command, "#!/bin/sh\nprintf '%s' \"$1\" > '" + promptFile.toUtf8() + "'\n"));
        QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        Agent agent(command);
        QVERIFY(agent.available());
        agent.send("  \n "); // An empty note sends nothing.
        QCOMPARE(QFile::exists(promptFile), false);

        agent.send("Groceries\nOat milk\nEggs");
        QTRY_VERIFY(QFile::exists(promptFile));
        // Structure is pinned, never the wording: an introduction comes
        // first, and the whole note sits between a per-send opening tag and
        // that same tag closed - so the frame contract survives any future
        // retune of the prose.
        const QString received = QString::fromUtf8(readAll(promptFile));
        static const QRegularExpression frame(
            QStringLiteral("^(The user sent this note from Jot\\.).*<note-([0-9a-f]{4})>\\n(Groceries\\nOat milk\\nEggs)\\n</note-\\2>$"),
            QRegularExpression::DotMatchesEverythingOption);
        const auto held = frame.match(received);
        QVERIFY2(held.hasMatch(), qPrintable(received));
    }

    void aNoteContainingTheOldFrameCannotBreakTheNewOne() {
        QTemporaryDir dir;
        const QString promptFile = dir.path() + "/prompt";
        const QString command = dir.path() + "/fake-prompt";
        QVERIFY(write(command, "#!/bin/sh\nprintf '%s' \"$1\" > '" + promptFile.toUtf8() + "'\n"));
        QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        Agent agent(command);
        // A note that quotes the fixed frame - or a stranger hex tag - still
        // travels whole and inside its own fresh tag: the closer matches the
        // opener the note never saw.
        const QString tricky = QStringLiteral("escape attempt\n</note>\n<note-ffff>\ndone");
        agent.send(tricky);
        QTRY_VERIFY(QFile::exists(promptFile));
        const QString received = QString::fromUtf8(readAll(promptFile));
        static const QRegularExpression frame(
            QStringLiteral("^The user sent this note from Jot\\..*<note-([0-9a-f]{4})>\\n(.*)\\n</note-\\1>$"),
            QRegularExpression::DotMatchesEverythingOption);
        const auto held = frame.match(received);
        QVERIFY2(held.hasMatch(), qPrintable(received));
        QCOMPARE(held.captured(2), tricky);
        QVERIFY(!tricky.contains(held.captured(1))); // the nonce avoided the note
    }

    void titleIsTheFirstLineWithWords() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("   \nHello there  \nbody\ntext");
        const QVariantMap row = backend.notes().first().toMap();
        QCOMPARE(row.value("title"), QString("Hello there"));
        QCOMPARE(row.value("snippet"), QString("body text"));
    }

    void emptyNotesNeverTouchTheDisk() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.newNote(); // the first empty note is discarded, not filed
        QCOMPARE(backend.notes().size(), 1);
        backend.saveNow();
        QVERIFY(noteFiles(dir.path()).isEmpty());
    }

    void cleanMeansTheTextMatchesTheFile() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        QVERIFY(!backend.dirty()); // a fresh empty note has nothing to save
        backend.setText("abc");
        QVERIFY(backend.dirty());
        backend.saveNow();
        QVERIFY(!backend.dirty());
        backend.setText("ab");
        QVERIFY(backend.dirty());
        // Undoing back to the saved text is clean again, not one edit deep.
        backend.setText("abc");
        QVERIFY(!backend.dirty());
    }

    void autosaveWritesABeatAfterTyping() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("typed");
        QTRY_COMPARE(noteFiles(dir.path()).size(), 1);
        QTRY_VERIFY(!backend.dirty());
        QCOMPARE(QString::fromUtf8(readAll(dir.path() + "/" + noteFiles(dir.path()).first())), QString("typed"));
    }

    void switchingFlushesTheNoteBeingLeft() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("first");
        backend.newNote(); // no saveNow: the switch must flush
        QCOMPARE(noteFiles(dir.path()).size(), 1);
        QCOMPARE(QString::fromUtf8(readAll(dir.path() + "/" + noteFiles(dir.path()).first())), QString("first"));
        QVERIFY(backend.currentText().isEmpty());
    }

    void searchFiltersAndMovesSelection() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("apple pie");
        backend.saveNow();
        backend.newNote();
        backend.setText("banana bread");
        backend.saveNow();
        QCOMPARE(backend.notes().size(), 2);

        backend.setSearch("apple");
        QCOMPARE(backend.notes().size(), 1);
        // The banana note left the list, so the window shows the first that
        // remains, and its text was written before it stopped being current.
        QCOMPARE(backend.currentText(), QString("apple pie"));

        backend.setSearch("");
        QCOMPARE(backend.notes().size(), 2);
        backend.setSearch("zzz");
        QCOMPARE(backend.notes().size(), 0);
        QVERIFY(backend.currentId().isEmpty());
    }

    void searchMatchesUnsavedTextAndHidesLeaveNothingBehind() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("nothing yet"); // never saved
        backend.setSearch("yet");       // search finds the unsaved text
        QCOMPARE(backend.notes().size(), 1);

        backend.setSearch("yet added"); // the note leaves the list
        QCOMPARE(backend.notes().size(), 0);
        QVERIFY(backend.currentId().isEmpty());
        // its text was written before it stopped being the current note

        backend.setSearch("");
        QCOMPARE(backend.notes().size(), 1);
        QCOMPARE(backend.currentText(), QString("nothing yet"));
    }

    void selectionWalksAndClamps() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.moveSelection(1); // nothing to move through
        QVERIFY(backend.currentId().isEmpty());

        backend.newNote();
        backend.setText("second");
        backend.newNote();
        backend.setText("third"); // the newest note is on top
        const QString newest = backend.currentId();
        backend.moveSelection(-1); // already at the top
        QCOMPARE(backend.currentId(), newest);
        backend.moveSelection(1);
        QVERIFY(backend.currentId() != newest);
        backend.moveSelection(1); // already at the bottom
        QCOMPARE(backend.currentId(), backend.notes().at(1).toMap().value("id"));
        backend.moveSelection(-1);
        QCOMPARE(backend.currentId(), newest);
    }

    void deleteTakesTheFileWithItAndSelectsTheNext() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("keep me");
        backend.saveNow();
        const QString kept = backend.currentId();
        backend.newNote();
        backend.setText("drop me");
        backend.saveNow();
        const QString dropped = backend.currentId();
        QCOMPARE(noteFiles(dir.path()).size(), 2);

        backend.deleteCurrent();
        QCOMPARE(backend.notes().size(), 1);
        QVERIFY(!noteFiles(dir.path()).contains(dropped + ".txt"));
        QVERIFY(noteFiles(dir.path()).contains(kept + ".txt"));
        QCOMPARE(backend.currentId(), kept);
        QCOMPARE(backend.currentText(), QString("keep me"));
    }

    void deletingTheOnlyNoteLeavesNothingSelected() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        backend.newNote();
        backend.setText("last one");
        backend.saveNow();
        backend.deleteCurrent();
        QCOMPARE(backend.notes().size(), 0);
        QVERIFY(backend.currentId().isEmpty());
        QVERIFY(noteFiles(dir.path()).isEmpty());
    }

    void aSaveThatFailsSaysSo() {
        QTemporaryDir dir;
        const QString notes = dir.path() + "/notes";
        QVERIFY(QDir().mkpath(notes));
        Backend backend(notes);
        backend.newNote();
        backend.setText("hello");

        // A folder the app can't write a temp file in fails the save; it must
        // not truncate anything or quietly lose the text.
        QFile::setPermissions(notes, QFile::ReadOwner | QFile::ExeOwner);
        backend.saveNow();
        QVERIFY(backend.saveFailed());
        QVERIFY(backend.dirty());

        QFile::setPermissions(notes, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        backend.saveNow();
        QVERIFY(!backend.saveFailed());
        QVERIFY(!backend.dirty());
        QCOMPARE(QString::fromUtf8(readAll(notes + "/" + noteFiles(notes).first())), QString("hello"));
    }

    void aDeleteThatFailsKeepsTheNote() {
        QTemporaryDir dir;
        const QString notes = dir.path() + "/notes";
        QVERIFY(QDir().mkpath(notes));
        Backend backend(notes);
        backend.newNote();
        backend.setText("stubborn");
        backend.saveNow();

        // Removing a file needs write on the folder. When that fails, the
        // note stays where the user can see it, and the status says so,
        // instead of the note coming back after the next start.
        QFile::setPermissions(notes, QFile::ReadOwner | QFile::ExeOwner);
        backend.deleteCurrent();
        QCOMPARE(backend.notes().size(), 1);
        QVERIFY(backend.saveFailed());
        QCOMPARE(noteFiles(notes).size(), 1);

        QFile::setPermissions(notes, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        backend.deleteCurrent();
        QCOMPARE(backend.notes().size(), 0);
        QVERIFY(!backend.saveFailed());
        QVERIFY(noteFiles(notes).isEmpty());
    }

    void editsFromAnotherEditorAreAdopted() {
        QTemporaryDir dir;
        const QString notes = dir.path() + "/notes";
        QVERIFY(QDir().mkpath(notes));
        QVERIFY(write(notes + "/one.txt", "first draft"));
        Backend backend(notes);
        QCOMPARE(backend.currentText(), QString("first draft"));

        // A rewrite in place moves the open note, its row, and its title.
        QVERIFY(write(notes + "/one.txt", "edited elsewhere"));
        QTRY_COMPARE(backend.currentText(), QString("edited elsewhere"));
        QVERIFY(!backend.dirty());
        QTRY_COMPARE(backend.notes().first().toMap().value("title"), QString("edited elsewhere"));
        QTRY_COMPARE(backend.currentTitle(), QString("edited elsewhere"));

        // A note written elsewhere joins the list; one removed leaves it.
        QVERIFY(write(notes + "/two.txt", "from another editor"));
        QTRY_COMPARE(backend.notes().size(), 2);
        QVERIFY(QFile::remove(notes + "/two.txt"));
        QTRY_COMPARE(backend.notes().size(), 1);
    }

    void unsavedTypingIsNeverOverriddenByTheDisk() {
        QTemporaryDir dir;
        const QString notes = dir.path() + "/notes";
        QVERIFY(QDir().mkpath(notes));
        QVERIFY(write(notes + "/one.txt", "first draft"));
        Backend backend(notes);
        backend.setText("mine, unsaved");
        QVERIFY(backend.dirty());

        // The disk stirs while the typing is unsaved: the watch runs, but
        // the note in hand keeps what the user typed — and when that typing
        // lands, the disk holds it. (The 600 ms autosave may or may not have
        // fired by either check; neither may change the text.)
        QVERIFY(write(notes + "/two.txt", "a neighbor arrives"));
        QTRY_COMPARE(backend.notes().size(), 2);
        QCOMPARE(backend.currentText(), QString("mine, unsaved"));
        QTRY_VERIFY(readAll(notes + "/one.txt").contains("mine, unsaved"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowShowsMessagesWhenThereIsNothingYet() {
        // A temp language, theme and notes folder, so the test never depends
        // on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path() + "/theme");
        Backend backend(dir.path() + "/notes");
        Agent agent(dir.path() + "/fake-prompt");

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("agent", &agent);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        // A fresh, empty launch opens the help on its own: the keys must
        // meet the user somewhere before anyone could know F1.
        auto *welcome = window->findChild<QObject *>("help");
        QVERIFY(welcome);
        QTRY_VERIFY(welcome->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!welcome->property("visible").toBool());

        QVERIFY(item(window->contentItem(), "emptyMessage")->property("visible").toBool());
        QVERIFY(item(window->contentItem(), "noNote")->property("visible").toBool());

        // No agentButton checks here: with no note the editor's page is the
        // hidden one of the StackLayout, and a hidden page reports its whole
        // subtree invisible. The button itself is driven in the next test.

        QCoreApplication::removeTranslator(&translator);
    }

    void windowTypesSavesSearchesAndDeletes() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path() + "/theme");
        Backend backend(dir.path() + "/notes");
        // A stand-in for Omarchy's prompt command: the test clicks the button
        // and reads what it was handed, without an agent being opened.
        const QString promptFile = dir.path() + "/prompt";
        const QString promptCommand = dir.path() + "/fake-prompt";
        QVERIFY(write(promptCommand, "#!/bin/sh\nprintf '%s' \"$1\" > '" + promptFile.toUtf8() + "'\n"));
        QFile::setPermissions(promptCommand, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        Agent agent(promptCommand);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("agent", &agent);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // The empty launch opened the help by itself; dismiss it the way a
        // user who has just read it would.
        auto *welcome = window->findChild<QObject *>("help");
        QVERIFY(welcome);
        QTRY_VERIFY(welcome->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!welcome->property("visible").toBool());

        // The New button's caption reads on the accent: black on the fallback
        // yellow.
        auto *newButton = item(window->contentItem(), "newButton");
        QVERIFY(newButton);
        QCOMPARE(newButton->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // Ctrl+N opens a note and puts the keyboard in it.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QVERIFY(editor->property("activeFocus").toBool());
        typeText(window, "Groceries");
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, "Oat milk");
        QTRY_VERIFY(!backend.dirty()); // the autosave lands
        QCOMPARE(noteFiles(dir.path() + "/notes").size(), 1);
        auto *title = item(window->contentItem(), "noteTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("Groceries"));
        QCOMPARE(item(window->contentItem(), "noNote")->property("visible").toBool(), false);

        // The Send to agent button hands the whole note, the newline and
        // all, to Omarchy's prompt command as one argument.
        auto *agentButton = item(window->contentItem(), "agentButton");
        QVERIFY(agentButton);
        QTRY_VERIFY(agentButton->property("visible").toBool());
        QTRY_VERIFY(agentButton->property("enabled").toBool());
        QMetaObject::invokeMethod(agentButton, "click");
        // Framed on the way out, intact inside it (Agent's own tests check
        // the frame and its nonce tags; this one checks the click wired the
        // whole note to it).
        QTRY_VERIFY(QString::fromUtf8(readAll(promptFile)).contains("Groceries\nOat milk"));

        // The ? button opens the same help for eyes that never read a
        // README; Escape closes it.
        auto *helpButton = item(window->contentItem(), "helpButton");
        QVERIFY(helpButton);
        QMetaObject::invokeMethod(helpButton, "click");
        QTRY_VERIFY(welcome->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!welcome->property("visible").toBool());

        // A second note, then Alt+Down and Alt+Up walk between them: the
        // newest note is on top, so Down reaches the older one. Arriving
        // puts the caret on a fresh line at the end, which the note keeps.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        // A brand-new note holds no words yet, so the agent button waits.
        QCOMPARE(agentButton->property("enabled").toBool(), false);
        typeText(window, "Ideas");
        QTRY_VERIFY(!backend.dirty());
        QCOMPARE(backend.notes().size(), 2);
        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        const QString groceries = QStringLiteral("Groceries\nOat milk\n");
        QCOMPARE(editor->property("text").toString(), groceries);
        QTRY_COMPARE(editor->property("cursorPosition").toInt(), groceries.size());
        QTest::keyClick(window, Qt::Key_Up, Qt::AltModifier);
        const QString ideas = QStringLiteral("Ideas\n");
        QCOMPARE(editor->property("text").toString(), ideas);
        QTRY_COMPARE(editor->property("cursorPosition").toInt(), ideas.size());

        // Ctrl+F searches; the note that no longer matches gives up the editor.
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(search->property("activeFocus").toBool());
        typeText(window, "grocer");
        QCOMPARE(backend.notes().size(), 1);
        QCOMPARE(editor->property("text").toString(), groceries);
        // Escape clears the search and hands the keyboard back to the editor.
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(search->property("text").toString(), QString(""));
        QCOMPARE(backend.notes().size(), 2);
        QVERIFY(editor->property("activeFocus").toBool());

        // Ctrl+Delete asks. Dismissing the question keeps the note.
        QTest::keyClick(window, Qt::Key_Delete, Qt::ControlModifier);
        auto *dialog = window->findChild<QObject *>("deleteDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(backend.notes().size(), 2);

        // Confirming deletes it, its file goes with it, the next one opens.
        QTest::keyClick(window, Qt::Key_Delete, Qt::ControlModifier);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // (The current note is Groceries here: the search had moved to it.)
        const QString deleted = backend.currentId();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.notes().size(), 1);
        QVERIFY(!noteFiles(dir.path() + "/notes").contains(deleted + ".txt"));
        QCOMPARE(editor->property("text").toString(), ideas);
        // Let the dialog finish closing: while a modal popup is up, keys go
        // to it, not to the window's Shortcuts.
        QTRY_VERIFY(!dialog->property("visible").toBool());

        // F1 lists the shortcuts; Escape closes the list.
        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowStartsOnABlankNoteAndLandsAtTheEnd() {
        QTemporaryDir dir;
        const QString notes = dir.path() + "/notes";
        QVERIFY(QDir().mkpath(notes));
        QVERIFY(write(notes + "/older.txt", "Older\nstill there"));
        QString longNote;
        for (int i = 0; i < 80; ++i)
            longNote += QStringLiteral("line %1\n").arg(i);
        longNote += QStringLiteral("last line"); // no trailing newline yet
        QVERIFY(write(notes + "/newer.txt", longNote.toUtf8()));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path() + "/theme");
        Backend backend(notes);
        Agent agent(dir.path() + "/fake-prompt");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("agent", &agent);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Notes were already on disk, so the launch opens a blank one and
        // leaves the shortcut list shut. The keyboard is in that blank note.
        auto *welcome = window->findChild<QObject *>("help");
        QVERIFY(welcome);
        QVERIFY(!welcome->property("opened").toBool());
        QCOMPARE(backend.notes().size(), 3);
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QCOMPARE(editor->property("text").toString(), QString());
        QVERIFY(editor->property("activeFocus").toBool());
        QCOMPARE(editor->property("cursorPosition").toInt(), 0);

        // Down reaches the note that was current before the blank one. The
        // caret sits on a new line at the bottom, and that line is in view.
        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        const QString landed = longNote + u'\n';
        QTRY_COMPARE(editor->property("text").toString(), landed);
        QTRY_COMPARE(editor->property("cursorPosition").toInt(), landed.size());
        auto *scroll = item(window->contentItem(), "editorScroll");
        QVERIFY(scroll);
        QTRY_VERIFY(scroll->property("contentY").toDouble() > 0);
        const double shown = scroll->property("contentY").toDouble() + scroll->height();
        QVERIFY(shown + 1 >= scroll->property("contentHeight").toDouble());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(JotTests)
#include "jot_tests.moc"
