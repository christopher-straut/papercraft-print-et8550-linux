#pragma once

#include <QByteArray>
#include <QLocalServer>
#include <QLockFile>
#include <QObject>
#include <QStringList>
#include <memory>

/// Keeps the app to one running copy for each person logged in. The copy started first shows the window. A
/// copy started while that one runs hands its files to it and ends. One printer prints one job at a time, and
/// with one copy running, nothing else writes the settings file.
class OneCopy : public QObject {
    Q_OBJECT

public:
    explicit OneCopy(QObject *parent = nullptr);

    /// True when this copy is the one that shows the window. False when another copy runs already: it has
    /// these files now, and this copy has nothing left to do. token is what the desktop gave this start of the
    /// app to bring a window to the front with; it may be empty. A running copy that doesn't answer for five
    /// seconds counts as not running, so the files open all the same.
    bool start(const QStringList &files, const QByteArray &token);

signals:
    /// Files from a copy started later, with the token the desktop gave that copy.
    void filesArrived(const QStringList &files, const QByteArray &token);

private:
    /// Hands the files to the running copy. False when no copy answered.
    static bool handOver(const QString &socket, const QStringList &files, const QByteArray &token);
    void listen(const QString &socket);

    std::unique_ptr<QLockFile> m_lock;
    QLocalServer m_server;
};
