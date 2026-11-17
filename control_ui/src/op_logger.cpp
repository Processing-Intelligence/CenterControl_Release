#include "op_logger.h"

#include <QAbstractButton>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QWidget>

namespace
{
QMutex g_mutex;
QString g_dirPath = QStringLiteral("./op_log");
QString g_fileName = QStringLiteral("op_log.log");
qint64 g_maxBytes = 2LL * 1024 * 1024;
int g_keepFiles = 10;
QString g_user = QStringLiteral("-");

// op_log.log -> op_log.3.log
QString backupName(int index)
{
    QString base = g_fileName;
    if (base.endsWith(QStringLiteral(".log"), Qt::CaseInsensitive))
        base.chop(4);
    return QStringLiteral("%1.%2.log").arg(base).arg(index);
}

// 超限轮转：op_log.N 丢弃，N-1 -> N … 当前 -> op_log.1
void rotateIfNeeded(const QDir &dir, const QString &path)
{
    QFileInfo fi(path);
    if (!fi.exists() || fi.size() < g_maxBytes)
        return;

    if (g_keepFiles <= 0)
    {
        QFile::remove(path);
        return;
    }

    QFile::remove(dir.filePath(backupName(g_keepFiles)));
    for (int i = g_keepFiles - 1; i >= 1; --i)
    {
        const QString from = dir.filePath(backupName(i));
        const QString to = dir.filePath(backupName(i + 1));
        if (QFile::exists(from))
            QFile::rename(from, to);
    }
    QFile::rename(path, dir.filePath(backupName(1)));
}

void writeLine(const QString &level, const QString &message)
{
    QMutexLocker locker(&g_mutex);

    QDir dir(g_dirPath);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
        return;

    const QString path = dir.filePath(g_fileName);
    rotateIfNeeded(dir, path);

    // 每条都立刻落盘，避免程序被杀时丢审计记录
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;

    const QString line = QStringLiteral("%1 [%2] [user=%3] %4\n")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")))
                             .arg(level)
                             .arg(g_user)
                             .arg(message);
    file.write(line.toUtf8());
    file.flush();
    file.close();
}
} // namespace

namespace OpLog
{
void init(const QString &dir, const QString &fileName, qint64 maxBytes, int keepFiles)
{
    QMutexLocker locker(&g_mutex);
    g_dirPath = dir.isEmpty() ? QStringLiteral("./op_log") : dir;
    g_fileName = fileName.isEmpty() ? QStringLiteral("op_log.log") : fileName;
    g_maxBytes = (maxBytes > 0) ? maxBytes : (2LL * 1024 * 1024);
    g_keepFiles = (keepFiles < 0) ? 0 : keepFiles;
}

void setUser(const QString &user)
{
    QMutexLocker locker(&g_mutex);
    g_user = user.isEmpty() ? QStringLiteral("-") : user;
}

QString user()
{
    QMutexLocker locker(&g_mutex);
    return g_user;
}

void action(const QString &message)
{
    writeLine(QStringLiteral("OP"), message);
}

void warn(const QString &message)
{
    writeLine(QStringLiteral("WARN"), message);
}

void error(const QString &message)
{
    writeLine(QStringLiteral("ERROR"), message);
}

void session(const QString &message)
{
    writeLine(QStringLiteral("SESSION"), message);
}
} // namespace OpLog

OpLogEventFilter::OpLogEventFilter(QObject *parent) : QObject(parent)
{
}

bool OpLogEventFilter::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease)
    {
        QAbstractButton *button = qobject_cast<QAbstractButton *>(watched);
        if (button && button->isEnabled() && button->isVisible())
        {
            const QString text = button->text().trimmed();
            const QString name = button->objectName();
            if (!text.isEmpty() || !name.isEmpty())
            {
                OpLog::action(QStringLiteral("[点击] %1 (%2)")
                                  .arg(text.isEmpty() ? QStringLiteral("-") : text)
                                  .arg(name.isEmpty() ? QStringLiteral("-") : name));
            }
        }
    }
    // 不拦截，继续交给原控件处理
    return QObject::eventFilter(watched, event);
}
