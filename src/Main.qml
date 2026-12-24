import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 680
    minimumWidth: 640
    minimumHeight: 460
    // Shown only after the opening note is chosen, so the window never
    // flashes the newest note and then jumps to a blank one.
    visible: false
    title: backend.currentId === "" || backend.currentTitle === "" ? "Jot"
                                                                    : backend.currentTitle + " — Jot"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    // A fresh install, nothing to type into yet: say what the keys are once,
    // on the one screen where nobody could know them. A launch that already
    // has notes opens a blank one instead of the newest, so the first paste
    // has a place to land. Coming back to a running Jot only focuses this
    // window, and that blank note is still the one in front.
    Component.onCompleted: {
        // The blank note is chosen while the window is still hidden, then
        // the window appears. Help opens only once the window is up:
        // opening it sooner leaves Escape unable to close it.
        if (backend.notes.length !== 0)
            backend.newNote()
        visible = true
        if (backend.notes.length === 0)
            help.open()
        else
            editor.forceActiveFocus()
    }

    // Jot is an app you type into, so every shortcut carries a modifier and
    // the editor keeps the bare keys.
    Shortcut { sequence: "Ctrl+N"; onActivated: { backend.newNote(); editor.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+F"; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "Alt+Up"; onActivated: backend.moveSelection(-1) }
    Shortcut { sequence: "Alt+Down"; onActivated: backend.moveSelection(1) }
    Shortcut { sequence: "Ctrl+Delete"; enabled: backend.currentId !== ""; onActivated: deleteDialog.open() }
    Shortcut { sequence: "Ctrl+S"; onActivated: backend.saveNow() }
    Shortcut {
        sequence: "Ctrl+Return"
        enabled: agent.available && editor.text.trim().length > 0
        onActivated: agent.send(backend.currentText)
    }
    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.close() }

    Connections {
        target: backend
        // Switching notes loads the new text into the editor; typing goes the
        // other way, through setText, which never re-fires this signal.
        function onCurrentIdChanged() {
            editor.text = backend.currentText
            landAtEnd()
        }
        // A disk edit Jot adopted (only ever while the note was clean) moves
        // into the editor too; typing never triggers this signal. A trailing
        // newline the editor just added so the caret has a fresh line is the
        // same note, and must not be reloaded out from under the caret.
        function onCurrentTextChanged() {
            const body = backend.currentText
            if (editor.text !== body && editor.text !== body + "\n")
                editor.text = body
        }
    }

    // Arriving at a note leaves the caret on a fresh line at the bottom, in
    // view, so a paste continues the note. A note that already ends on its
    // own line gains no second one. An empty note stays empty.
    function landAtEnd() {
        // Written now, not a beat later, so the status line does not flip
        // to Unsaved and back just because a note was opened.
        function settle() {
            if (editor.text.length > 0 && !editor.text.endsWith("\n")) {
                editor.insert(editor.length, "\n")
                backend.saveNow()
            }
            editor.cursorPosition = editor.length
        }
        settle()
        Qt.callLater(function() {
            settle()
            const room = editorScroll.contentHeight - editorScroll.height
            editorScroll.contentY = Math.max(0, room)
        })
        // Search keeps the keyboard while a query is being typed. The help
        // and the delete question do too.
        if (!searchField.activeFocus && !help.opened && !deleteDialog.opened)
            editor.forceActiveFocus()
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // The list: a fixed width, the full height.
            Rectangle {
                Layout.preferredWidth: 320
                Layout.fillHeight: true
                color: theme.colors.lighter_background || theme.background

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        TextField {
                            id: searchField
                            objectName: "searchField"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Search")
                            Material.roundedScale: Math.min(4, theme.radius)
                            onTextChanged: backend.search = text
                            Keys.onEscapePressed: {
                                text = ""
                                backend.search = ""
                                editor.forceActiveFocus()
                            }
                        }

                        Button {
                            id: newButton
                            objectName: "newButton"
                            text: qsTr("New")
                            highlighted: true
                            // Material.roundedScale isn't inherited, and takes
                            // a binding, not a literal number.
                            Material.roundedScale: Math.min(4, theme.radius)
                            focusPolicy: Qt.NoFocus
                            onClicked: {
                                backend.newNote()
                                editor.forceActiveFocus()
                            }
                            // Material colors a highlighted button's caption by
                            // its own rule; this one must read on any accent.
                            contentItem: Label {
                                text: newButton.text
                                font: newButton.font
                                color: theme.accentForeground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: list
                            objectName: "list"
                            anchors.fill: parent
                            clip: true
                            spacing: 2
                            model: backend.notes

                            delegate: Rectangle {
                                required property var modelData
                                objectName: "noteRow"
                                width: ListView.view.width
                                height: 58
                                radius: Math.min(4, theme.radius)
                                color: modelData.id === backend.currentId ? theme.colors.selection : "transparent"

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 12
                                    spacing: 2

                                    Label {
                                        objectName: "noteTitle"
                                        Layout.fillWidth: true
                                        text: modelData.title === "" ? qsTr("Untitled") : modelData.title
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        objectName: "noteSnippet"
                                        Layout.fillWidth: true
                                        text: modelData.snippet
                                        visible: text !== ""
                                        elide: Text.ElideRight
                                        font.pixelSize: 12
                                        color: theme.colors.dark_foreground || theme.foreground
                                    }
                                    Item { Layout.fillHeight: true }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        backend.selectNote(modelData.id)
                                        editor.forceActiveFocus()
                                    }
                                }
                            }
                        }

                        // The empty state is a message, never a blank pane.
                        Label {
                            objectName: "emptyMessage"
                            anchors.centerIn: parent
                            visible: list.count === 0
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: backend.search === "" ? qsTr("Ctrl+N to write a note")
                                                        : qsTr("Nothing found")
                            color: theme.colors.muted || theme.foreground
                        }
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: backend.currentId === "" ? 1 : 0

                // The editor: the note, and what became of saving it.
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        Flickable {
                            id: editorScroll
                            objectName: "editorScroll"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            contentWidth: width
                            contentHeight: editor.height + editor.topPadding + editor.bottomPadding
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                            TextEdit {
                                id: editor
                                objectName: "editor"
                                width: editorScroll.width
                                wrapMode: TextEdit.Wrap
                                leftPadding: 28
                                rightPadding: 28
                                topPadding: 22
                                bottomPadding: 22
                                color: theme.foreground
                                selectionColor: theme.colors.selection || theme.accent
                                font.pixelSize: 16
                                focus: true
                                text: backend.currentText
                                onTextChanged: backend.setText(text)
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.leftMargin: 28
                            Layout.rightMargin: 28
                            Layout.bottomMargin: 6
                            spacing: 12

                            Label {
                                objectName: "status"
                                text: backend.saveFailed ? qsTr("The note could not be saved.")
                                                         : backend.dirty ? qsTr("Unsaved") : qsTr("Saved")
                                font.pixelSize: 12
                                color: backend.saveFailed ? (theme.colors.red || theme.foreground)
                                                          : (theme.colors.muted || theme.foreground)
                            }
                            Item { Layout.fillWidth: true }

                            // The whole note, handed to the default coding
                            // agent through Omarchy's prompt channel; the
                            // note text travels as an argument, never as a
                            // copy, so nothing leaves unless the agent answers.
                            Button {
                                id: agentButton
                                objectName: "agentButton"
                                text: qsTr("Send to agent")
                                visible: agent.available
                                // editor.text, not backend.currentText: the
                                // backend takes typing but never re-notifies
                                // it, so only the editor knows word by word.
                                enabled: editor.text.trim().length > 0
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: Math.min(4, theme.radius)
                                onClicked: agent.send(backend.currentText)
                            }

                            // The same help F1 opens, findable by an eye
                            // that never read a README.
                            Button {
                                id: helpButton
                                objectName: "helpButton"
                                text: "?"
                                flat: true
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: Math.min(4, theme.radius)
                                onClicked: help.open()
                            }
                        }
                    }
                }

                // No note to show: say so.
                Label {
                    objectName: "noNote"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.Wrap
                    padding: 40
                    text: qsTr("Select a note, or press Ctrl+N")
                    color: theme.colors.muted || theme.foreground
                }
            }
        }
    }

    // Deleting is the one thing that loses work, so it asks; dismissing the
    // question (Escape, closing it) keeps the note.
    Dialog {
        id: deleteDialog
        objectName: "deleteDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("Delete this note?")
        Material.roundedScale: theme.radius
        // Material's own dialog background leaves the content area see-through
        // with a custom window color; draw one.
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        // Enter confirms: the Delete button is focused when the question
        // opens, and a focused button answers Enter. Escape, or Cancel, keeps
        // the note.
        onOpened: deleteConfirm.forceActiveFocus()
        onAccepted: {
            backend.deleteCurrent()
            editor.forceActiveFocus()
        }

        // A dialog sizes itself to its content; a preferred width keeps the
        // question on one comfortable block.
        Label {
            Layout.preferredWidth: 300
            wrapMode: Text.Wrap
            text: qsTr("This cannot be undone.")
        }

        // Only a box assigned as the dialog's footer is connected to it: a
        // box loose in the content emits clicked but never accepts.
        footer: DialogButtonBox {
            Button {
                id: deleteConfirm
                objectName: "deleteConfirm"
                text: qsTr("Delete")
                highlighted: true
                Material.roundedScale: Math.min(4, theme.radius)
                // Enter confirms while the question is up: this button holds
                // the keyboard when it opens, and answers Enter itself.
                Keys.onReturnPressed: (event) => {
                    event.accepted = true
                    deleteConfirm.click()
                }
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                // A highlighted button colors its caption by Material's own
                // rule; this one must read on any accent.
                contentItem: Label {
                    text: deleteConfirm.text
                    font: deleteConfirm.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Button {
                text: qsTr("Cancel")
                Material.roundedScale: Math.min(4, theme.radius)
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                focusPolicy: Qt.NoFocus
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Ctrl+N", action: qsTr("New note") },
                    { keys: "Ctrl+F", action: qsTr("Search notes") },
                    { keys: "Alt+Up / Alt+Down", action: qsTr("Previous or next note") },
                    { keys: "Ctrl+Delete", action: qsTr("Delete the note") },
                    { keys: "Ctrl+S", action: qsTr("Save now") },
                    { keys: "Ctrl+Enter", action: qsTr("Send the note to the agent") },
                    { keys: "F1 / Ctrl+?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 150
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }

            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 8
                text: "Jot " + Qt.application.version
                font.pixelSize: 11
                color: theme.colors.muted || theme.foreground
            }
        }
    }
}
