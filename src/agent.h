#pragma once

#include <QObject>
#include <QString>

// The note goes to the machine's default coding agent through Omarchy's own
// prompt channel (omarchy-agent-prompt), so Jot needs to know neither which
// agent that is nor how that one takes a prompt.
class Agent : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)

public:
    // Tests pass a stand-in command; the app uses Omarchy's, and outside
    // Omarchy finds none, which leaves the button hidden.
    explicit Agent(const QString &command = {}, QObject *parent = nullptr);

    bool available() const { return !m_command.isEmpty(); }

    // Hands the whole note to the agent as its opening prompt, framed as
    // shared context rather than an instruction. The command is detached:
    // the agent stays up whatever the note does afterwards.
    Q_INVOKABLE void send(const QString &text);

private:
    QString m_command;
};
