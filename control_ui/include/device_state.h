/**
 * @file devicestate.h
 * @brief Header file defining device state constants.
 */

#ifndef DEVICESTATE_H
#define DEVICESTATE_H

#include <map>
#include <QDebug>

class DeviceState
{
public:
    int m_process_index;
    int m_run_state;
    int m_cmd_state;
    int m_error;
    std::map<std::string, double> m_motor_params;
};


#endif // DEVICESTATE_H