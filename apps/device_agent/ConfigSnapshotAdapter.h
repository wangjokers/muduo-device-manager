#pragma once

#include <string>

#include "ConfigSnapshot.h"
#include "NetworkStatus.h"

// 把 Linux 采集层模型转换成协议层模型。这里只做字段映射和数量边界检查，
// 不生成 key=value Body，也不发送 TCP 数据。
bool convertNetworkStatusToConfigSnapshot(
    const std::string &deviceId,
    const NetworkStatus &status,
    ConfigSnapshotRequest *snapshot,
    std::string *error);
