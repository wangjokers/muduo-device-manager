#include <iostream>

#include "Logger.h"
#include "Timestamp.h"

// 获取日志唯一的实例对象 单例
Logger &Logger::instance()
{
    static Logger logger;
    return logger;
}

// 写日志 [级别信息] time : msg
void Logger::log(LogLevel level, const std::string &msg)
{
    std::string pre = "";
    switch (level)
    {
    case INFO:
        pre = "[INFO]";
        break;
    case ERROR:
        pre = "[ERROR]";
        break;
    case FATAL:
        pre = "[FATAL]";
        break;
    case DEBUG:
        pre = "[DEBUG]";
        break;
    default:
        break;
    }

    // 打印时间和msg
    std::lock_guard<std::mutex> lock(outputMutex_);
    std::cout << pre + Timestamp::now().toString() << " : " << msg << std::endl;
}
