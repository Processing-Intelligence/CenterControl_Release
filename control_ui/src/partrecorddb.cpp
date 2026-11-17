#include "partrecorddb.h"
#include <QDebug>
#include <QSqlError>
#include <QSqlQuery>

// 构造函数（复用之前的连接管理逻辑）
PartRecordDB::PartRecordDB(const QString& dbName, const QString& connectionName)
    : m_dbName(dbName), m_connectionName(connectionName)
{
}

// 析构函数
PartRecordDB::~PartRecordDB()
{
    if (m_db.isOpen()) {
        m_db.close();
        qDebug() << "数据库连接关闭：" << m_connectionName;
    }
}

bool PartRecordDB::InitDB()
{
    if (QSqlDatabase::contains(m_connectionName)) {
        m_db = QSqlDatabase::database(m_connectionName);
//        qDebug() << "复用已存在的数据库连接：" << m_connectionName;
    } else {
        m_db = QSqlDatabase::addDatabase("QSQLITE", m_connectionName);
        m_db.setDatabaseName(m_dbName);
//        qDebug() << "创建新的数据库连接：" << m_connectionName;
    }

    if (!m_db.isOpen() && !m_db.open()) {
        qCritical() << "数据库打开失败：" << m_db.lastError().text();
        return false;
    }

    initDatabase();
    return true;
}

// 初始化表结构
bool PartRecordDB::initDatabase()
{
    QSqlQuery query(m_db);
    QString createSql = R"(
        CREATE TABLE IF NOT EXISTS part_records (
            partId TEXT NOT NULL,
            userName TEXT NOT NULL,
            workerId TEXT NOT NULL,
            startTime DATETIME NOT NULL,
            endTime DATETIME,
            result TEXT,
            PRIMARY KEY (partId, startTime)
        )
    )";

    if (!query.exec(createSql)) {
        qCritical() << "表初始化失败：" << query.lastError().text();
        return false;
    }
    //qDebug() << "表结构检查完成";
    return true;
}

// 插入记录（原有功能）
bool PartRecordDB::insertRecord(const PartRecord& record)
{
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法插入记录";
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(R"(
        INSERT INTO part_records (partId, userName, workerId, startTime, endTime, result)
        VALUES (:partId, :userName, :workerId, :startTime, :endTime, :result)
    )");

    query.bindValue(":partId", record.partId);
    query.bindValue(":userName", record.userName);
    query.bindValue(":workerId", record.workerId);
    query.bindValue(":startTime", record.startTime.toString("yyyy-MM-dd HH:mm:ss"));
    query.bindValue(":endTime", record.endTime.toString("yyyy-MM-dd HH:mm:ss"));
    query.bindValue(":result", record.result);

    if (!query.exec()) {
        qWarning() << "插入记录失败：" << query.lastError().text();
        return false;
    }
    return true;
}

// 查询所有记录（原有功能）
QList<PartRecord> PartRecordDB::getAllRecords()
{
    QList<PartRecord> records;
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法查询记录";
        return records;
    }

    QSqlQuery query(m_db);
    if (!query.exec("SELECT * FROM part_records ORDER BY startTime DESC")) {
        qWarning() << "查询失败：" << query.lastError().text();
        return records;
    }

    while (query.next()) {
        PartRecord record;
        record.partId = query.value("partId").toString();
        record.userName = query.value("userName").toString();
        record.workerId = query.value("workerId").toString();
        record.startTime = QDateTime::fromString(query.value("startTime").toString(), "yyyy-MM-dd HH:mm:ss");
        record.endTime = QDateTime::fromString(query.value("endTime").toString(), "yyyy-MM-dd HH:mm:ss");
        record.result = query.value("result").toString();
        records.append(record);
    }

    return records;
}

// 根据工件ID查询记录（原有功能）
QList<PartRecord> PartRecordDB::getRecordsByPartId(const QString& partId)
{
    QList<PartRecord> records;
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法查询记录";
        return records;
    }

    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM part_records WHERE partId = :partId ORDER BY startTime DESC");
    query.bindValue(":partId", partId);

    if (query.exec()) {
        while (query.next()) {
            PartRecord record;
            record.partId = query.value("partId").toString();
            record.userName = query.value("userName").toString();
            record.workerId = query.value("workerId").toString();
            record.startTime = QDateTime::fromString(query.value("startTime").toString(), "yyyy-MM-dd HH:mm:ss");
            record.endTime = QDateTime::fromString(query.value("endTime").toString(), "yyyy-MM-dd HH:mm:ss");
            record.result = query.value("result").toString();
            records.append(record);
        }
    } else {
        qWarning() << "查询失败：" << query.lastError().text();
    }

    return records;
}

// 根据工号查询记录（原有功能）
QList<PartRecord> PartRecordDB::getRecordsByWorkerId(const QString& workerId)
{
    QList<PartRecord> records;
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法查询记录";
        return records;
    }

    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM part_records WHERE workerId = :workerId ORDER BY startTime DESC");
    query.bindValue(":workerId", workerId);

    if (query.exec()) {
        while (query.next()) {
            PartRecord record = {
                query.value("partId").toString(),
                query.value("userName").toString(),
                query.value("workerId").toString(),
                QDateTime::fromString(query.value("startTime").toString(), "yyyy-MM-dd HH:mm:ss"),
                QDateTime::fromString(query.value("endTime").toString(), "yyyy-MM-dd HH:mm:ss"),
                query.value("result").toString()
            };
            records.append(record);
        }
    } else {
        qWarning() << "查询失败：" << query.lastError().text();
    }

    return records;
}

// 更新记录结果（原有功能）
bool PartRecordDB::updateRecordResult(const QString& partId, const QDateTime& startTime, const QString& newResult)
{
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法更新记录";
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(R"(
        UPDATE part_records
        SET result = :newResult
        WHERE partId = :partId AND startTime = :startTime
    )");
    query.bindValue(":newResult", newResult);
    query.bindValue(":partId", partId);
    query.bindValue(":startTime", startTime.toString("yyyy-MM-dd HH:mm:ss"));

    if (!query.exec()) {
        qWarning() << "更新失败：" << query.lastError().text();
        return false;
    }

    return query.numRowsAffected() > 0;
}

bool PartRecordDB::updateEndTimeAndResultByPartId(const QString& partId,
                                                const QDateTime& newEndTime,
                                                const QString& newResult)
{
    // 检查数据库连接状态
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法更新记录";
        return false;
    }

    // 先检查工件是否存在
    if (!isPartExists(partId)) {
        qWarning() << "工件" << partId << "不存在，无需更新";
        return false;
    }

    // 准备SQL语句：更新该partId的所有记录
    QSqlQuery query(m_db);
    query.prepare(R"(
        UPDATE part_records
        SET endTime = :newEndTime,
            result = :newResult
        WHERE partId = :partId
    )");

    // 绑定参数
    query.bindValue(":newEndTime", newEndTime.toString("yyyy-MM-dd HH:mm:ss"));
    query.bindValue(":newResult", newResult);
    query.bindValue(":partId", partId);

    // 执行更新并检查结果
    if (!query.exec()) {
        qWarning() << "批量更新失败：" << query.lastError().text();
        return false;
    }

    // 检查影响的记录数
    int affectedRows = query.numRowsAffected();
    if (affectedRows <= 0) {
        qDebug() << "未更新任何记录，partId=" << partId;
        return false;
    }

    //qDebug() << "批量更新成功，共更新" << affectedRows << "条记录（partId=" << partId << "）";
    return true;
}

// 删除单条记录（原有功能）
bool PartRecordDB::deleteRecord(const QString& partId, const QDateTime& startTime)
{
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法删除记录";
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(R"(
        DELETE FROM part_records
        WHERE partId = :partId AND startTime = :startTime
    )");
    query.bindValue(":partId", partId);
    query.bindValue(":startTime", startTime.toString("yyyy-MM-dd HH:mm:ss"));

    if (!query.exec()) {
        qWarning() << "删除失败：" << query.lastError().text();
        return false;
    }

    return query.numRowsAffected() > 0;
}

// 新增：删除指定partId的所有记录
bool PartRecordDB::deleteRecordsByPartId(const QString& partId)
{
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法删除记录";
        return false;
    }

    // 先检查该工件是否存在，不存在则直接返回true（避免误判）
    if (!isPartExists(partId)) {
        qDebug() << "工件" << partId << "不存在，无需删除";
        return true;
    }

    QSqlQuery query(m_db);
    // 执行删除该partId的所有记录
    query.prepare("DELETE FROM part_records WHERE partId = :partId");
    query.bindValue(":partId", partId);

    if (!query.exec()) {
        qWarning() << "删除工件" << partId << "的所有记录失败：" << query.lastError().text();
        return false;
    }

    int affected = query.numRowsAffected();
    //qDebug() << "删除工件" << partId << "的记录成功，共删除" << affected << "条";
    return affected > 0;
}

// 检查工件是否存在（原有功能）
bool PartRecordDB::isPartExists(const QString& partId)
{
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法检查工件存在性";
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare("SELECT COUNT(*) FROM part_records WHERE partId = :partId");
    query.bindValue(":partId", partId);

    if (query.exec() && query.next()) {
        return query.value(0).toInt() > 0;
    } else {
        qWarning() << "检查存在性失败：" << query.lastError().text();
        return false;
    }
}

// 查找最近的指定数量的工件ID（原有功能）
QList<QString> PartRecordDB::getRecentPartIds(int count)
{
    QList<QString> recentPartIds;
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法查询最近工件ID";
        return recentPartIds;
    }

    if (count <= 0) {
        qWarning() << "查询数量必须大于0";
        return recentPartIds;
    }

    QSqlQuery query(m_db);
    QString sql = QString(R"(
        SELECT DISTINCT partId
        FROM part_records
        ORDER BY startTime DESC
        LIMIT %1
    )").arg(count);

    if (query.exec(sql)) {
        while (query.next()) {
            recentPartIds.append(query.value("partId").toString());
        }
    } else {
        qWarning() << "查询最近工件ID失败：" << query.lastError().text();
    }

    return recentPartIds;
}

// 按日期区间查询记录（startTime在[start, end]范围内）
QList<PartRecord> PartRecordDB::getRecordsByDateRange(const QDateTime& start, const QDateTime& end)
{
    QList<PartRecord> records;
    if (!m_db.isOpen()) {
        qWarning() << "数据库未打开，无法查询记录";
        return records;
    }

    // 检查日期有效性（开始时间不能晚于结束时间）
    if (start > end) {
        //qWarning() << "日期区间无效：开始时间晚于结束时间";
        return records;
    }

    QSqlQuery query(m_db);
    // 查询startTime在[start, end]范围内的所有记录
    query.prepare(R"(
        SELECT * FROM part_records
        WHERE startTime BETWEEN :start AND :end
        ORDER BY startTime DESC
    )");
    // 绑定日期参数（使用ISO格式确保时间比较正确）
    query.bindValue(":start", start.toString("yyyy-MM-dd HH:mm:ss"));
    query.bindValue(":end", end.toString("yyyy-MM-dd HH:mm:ss"));

    if (query.exec()) {
        while (query.next()) {
            PartRecord record;
            record.partId = query.value("partId").toString();
            record.userName = query.value("userName").toString();
            record.workerId = query.value("workerId").toString();
            record.startTime = QDateTime::fromString(query.value("startTime").toString(), "yyyy-MM-dd HH:mm:ss");
            record.endTime = QDateTime::fromString(query.value("endTime").toString(), "yyyy-MM-dd HH:mm:ss");
            record.result = query.value("result").toString();
            records.append(record);
        }
    } else {
        qWarning() << "日期区间查询失败：" << query.lastError().text();
    }

    return records;
}
