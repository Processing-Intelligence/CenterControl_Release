/*
 * Timer.h
 *
 *  Created on: 2025年3月14日
 *      Author: HanBing
 */

#ifndef INCLUDE_TIMER_H_
#define INCLUDE_TIMER_H_

#include <iostream>
#include <thread>
#include <chrono>
#include <functional>

class PreciseTimer {
public:
    PreciseTimer() : isRunning(false) {}

    // 启动定时器
    void start(int interval, std::function<void()> callback) {
        isRunning = true;
        std::thread([this, interval, callback]() {
            auto nextTime = std::chrono::steady_clock::now() + std::chrono::milliseconds(interval);
            while (isRunning) {
                std::this_thread::sleep_until(nextTime); // 精确到下一个触发时间
                callback(); // 调用回调函数
                nextTime += std::chrono::milliseconds(interval); // 更新下一个触发时间
            }
        }).detach();
    }

    // 停止定时器
    void stop() {
        isRunning = false;
    }

private:
    bool isRunning; // 定时器状态
};




#endif /* INCLUDE_TIMER_H_ */
