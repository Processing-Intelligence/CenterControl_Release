/**
 * 操作日志（op log）
 *
 * 记录"谁、什么时候、点了什么、改了什么"，独立于设备日志 log/CenterControl.log。
 * 默认落在程序工作目录下的 ./op_log/op_log.log，写满 maxBytes 自动轮转，
 * 历史文件为 op_log.1.log（最新备份）… op_log.N.log（最旧），最多保留 keepFiles 份。
 */

#ifndef _OP_LOGGER_H_
#define _OP_LOGGER_H_

#include <QObject>
#include <QString>
#include <QtGlobal>

namespace OpLog
{
// 初始化：目录、文件名、单文件上限、保留备份份数；可重复调用（改配置用）
void init(const QString &dir = QStringLiteral("./op_log"),
          const QString &fileName = QStringLiteral("op_log.log"),
          qint64 maxBytes = 2LL * 1024 * 1024,
          int keepFiles = 10);

// 当前操作员，写进每一条记录
void setUser(const QString &user);
QString user();

// 用户操作
void action(const QString &message);
void warn(const QString &message);
void error(const QString &message);
// 会话分隔（程序启动/退出）
void session(const QString &message);
} // namespace OpLog

/**
 * 全局点击记录：装在 QApplication 上，界面上任意按钮被点击都自动落一条，
 * 不需要在每个槽函数里再写一遍。
 */
class OpLogEventFilter : public QObject
{
    Q_OBJECT

public:
    explicit OpLogEventFilter(QObject *parent = nullptr);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
};

#endif // _OP_LOGGER_H_
