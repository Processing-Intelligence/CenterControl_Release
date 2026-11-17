/**
 * @file taskworker.h
 * @brief Header file for TaskWorker class handling background tasks.
 */

#ifndef TASKWORKER_H
#define TASKWORKER_H

#include <QObject>

class CenterControl;
class TaskWorker : public QObject
{
    Q_OBJECT
public:
    explicit TaskWorker(CenterControl *device, QObject *parent = nullptr);
    ~TaskWorker();
    void setType(int type) { m_type = type; }
    void setParam(int param) { m_param = param; }
public slots:
    void run();
    void stop();
    void suspend();
    void resume();



signals:
    void finished(int result);

private:
    CenterControl *m_device;
    int m_type;
    int m_param;
};

#endif // TASKWORKER_H
