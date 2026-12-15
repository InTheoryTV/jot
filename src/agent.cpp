#include "agent.h"

#include <QProcess>
#include <QStandardPaths>

Agent::Agent(const QString &command, QObject *parent)
    : QObject(parent),
      m_command(command.isEmpty() ? QStandardPaths::findExecutable("omarchy-agent-prompt") : command) {}

void Agent::send(const QString &text) {
    if (m_command.isEmpty() || text.trimmed().isEmpty())
        return;
    // The note travels as an argument, not through the clipboard: Omarchy's
    // command picks the terminal and the agent's dialect for handing over a
    // prompt, and the user's clipboard stays theirs.
    QProcess::startDetached(m_command, {text});
}
