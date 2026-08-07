#pragma once

#include <string>

#include "ConfigSnapshot.h"
#include "DeviceProtocol.h"

// ConfigSnapshotProtocol 只处理完整 Body 中的业务字段。外层 4 字节网络序
// 长度头仍由 DeviceMessageCodec 处理，二者不能混为一层。
bool parseConfigSnapshotRequest(
    const DeviceFields &fields,
    ConfigSnapshotRequest *request,
    std::string *error);

// 编码前主动校验模型，避免 hostname 等采集值中的换行或 '=' 破坏
// key=value 协议。成功时把完整 Body 写入 body。
bool buildConfigSnapshotRequest(
    const ConfigSnapshotRequest &request,
    std::string *body,
    std::string *error);

std::string buildConfigSnapshotAck(
    const std::string &deviceId,
    const std::string &serverTime);
