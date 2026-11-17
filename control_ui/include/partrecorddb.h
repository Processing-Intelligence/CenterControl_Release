#ifndef PARTRECORDDB_H
#define PARTRECORDDB_H

#include <QObject>
#include <QString>
#include <QSqlDatabase>
#include <QList>
#include <QDateTime>

// 工件记录结构体
struct PartRecord {
    QString partId;       // 工件ID（字符串类型）
    QString userName;     // 姓名
    QString workerId;     // 工号
    QDateTime startTime;  // 开始时间
    QDateTime endTime;    // 结束时间
    QString result;       // 结果
};


class PartRecordDB
{
public:
    // 构造函数：支持指定数据库文件名和连接名
    explicit PartRecordDB(const QString& dbName = "./data/part_records.db",
                          const QString& connectionName = "part_db_connection");
    // 析构函数
    ~PartRecordDB();

    bool InitDB();

    // 插入工件记录
    bool insertRecord(const PartRecord& record);

    // 查询所有工件记录
    QList<PartRecord> getAllRecords();

    // 根据工件ID查询记录
    QList<PartRecord> getRecordsByPartId(const QString& partId);

    // 根据工号查询记录
    QList<PartRecord> getRecordsByWorkerId(const QString& workerId);

    // 更新记录结果
    bool updateRecordResult(const QString& partId, const QDateTime& startTime, const QString& newResult);

    // 新增：仅通过partId批量更新所有相关记录的结束时间和结果
    bool updateEndTimeAndResultByPartId(const QString& partId,
                                       const QDateTime& newEndTime,
                                       const QString& newResult);

    // 删除单条记录（按partId+startTime）
    bool deleteRecord(const QString& partId, const QDateTime& startTime);

    // 新增：删除指定partId的所有记录
    bool deleteRecordsByPartId(const QString& partId);

    // 检查工件是否存在
    bool isPartExists(const QString& partId);

    // 查找最近的指定数量的工件ID
    QList<QString> getRecentPartIds(int count);

    // 按日期区间查询记录（startTime在[start, end]范围内）
    QList<PartRecord> getRecordsByDateRange(const QDateTime& start, const QDateTime& end);


    // 检查数据库是否打开成功
    bool isOpen() const { return m_db.isOpen(); }

private:
    // 初始化数据库表结构
    bool initDatabase();

    QString m_dbName;           // 数据库文件名
    QString m_connectionName;   // 数据库连接名
    QSqlDatabase m_db;          // 数据库连接对象
};

#endif // PARTRECORDDB_H
