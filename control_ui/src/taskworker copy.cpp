#include "taskworker.h"
#include "CenterControlInterface.h"

TaskWorker::TaskWorker(CenterControl *device, QObject *parent)
    : QObject(parent),
      m_device(device)
{
}

TaskWorker::~TaskWorker()
{
}

void TaskWorker::run()
{
    int result = m_device->TaskRun(m_type, m_param);
    emit finished(result);
}
