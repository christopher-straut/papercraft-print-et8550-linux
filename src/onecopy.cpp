#include "onecopy.h"

#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QThread>

namespace {

/// The folder the desktop keeps for each person while they are logged in: only that person can use it.
QString folder()
{
    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return runtime.isEmpty() ? QDir::tempPath() : runtime;
}

} // namespace

OneCopy::OneCopy(QObject *parent) : QObject(parent) {}

bool OneCopy::start(const QStringList &files, const QByteArray &token)
{
    QString socket = folder() + "/papercraft-print-et8550.socket";
    // The lock says which copy was first, also when several start at once. It ends with the copy that holds it,
    // however that copy ends; no time limit, because the window may stay open for days.
    m_lock = std::make_unique<QLockFile>(folder() + "/papercraft-print-et8550.lock");
    m_lock->setStaleLockTime(0);
    QElapsedTimer waited;
    waited.start();
    do {
        if (m_lock->tryLock(0)) {
            listen(socket);
            return true;
        }
        // A lock that can't be made at all, in a folder that can't be written: no copy can hold it.
        if (m_lock->error() != QLockFile::LockFailedError) break;
        if (handOver(socket, files, token)) return false;
        // The first copy may be starting, and not listening yet; or ending, and about to let go of the lock.
        QThread::msleep(100);
    } while (waited.elapsed() < 5000);
    m_lock.reset();
    return true;
}

void OneCopy::listen(const QString &socket)
{
    // A copy that crashed leaves its socket behind.
    QLocalServer::removeServer(socket);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(socket)) {
        qWarning("A copy started later can't hand over its files: %s", qPrintable(m_server.errorString()));
        return;
    }
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *from = m_server.nextPendingConnection()) {
            connect(from, &QLocalSocket::disconnected, from, &QObject::deleteLater);
            connect(from, &QLocalSocket::readyRead, this, [this, from] {
                QDataStream stream(from);
                QStringList files;
                QByteArray token;
                stream.startTransaction();
                stream >> files >> token;
                if (!stream.commitTransaction()) return;  // the rest is on its way
                // The copy that sent the files ends once it knows they arrived.
                from->write("k");
                from->flush();
                from->disconnectFromServer();
                emit filesArrived(files, token);
            });
        }
    });
}

bool OneCopy::handOver(const QString &socket, const QStringList &files, const QByteArray &token)
{
    QLocalSocket to;
    to.connectToServer(socket);
    if (!to.waitForConnected(500)) return false;
    QDataStream stream(&to);
    stream << files << token;
    to.flush();
    // The same files sent twice, after an answer that came too late, are taken once.
    return to.waitForReadyRead(3000) && to.read(1) == "k";
}
