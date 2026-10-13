#pragma once
#include <list>
#include <map>
#include <mutex>
#include "ConfigDiffEngine.h"
#include "DeviceSession.h"

// Value-only projection: never owns a Session or TcpConnection.
struct ManagedDevice {
    std::string id, connectionName, lastSeen;
    bool online = false;
    DeviceStatusSnapshot status;
    DeviceConfigSnapshotState config;
};
struct ConfigDiagnosis {
    bool hasBaseline = false;
    std::vector<ConfigDifference> differences;
};
class ManagementState {
public:
    explicit ManagementState(const ExpectedNetworkConfigMap &baselines,
                             size_t offlineLimit = 1000);
    void registered(const std::string &id, const std::string &connection);
    void disconnected(const std::string &id, const std::string &connection);
    void heartbeat(const std::string &id, const std::string &connection, Timestamp time);
    void status(const std::string &id, const std::string &connection,
                const DeviceStatusSnapshot &value);
    ConfigDiagnosis config(const std::string &id, const std::string &connection,
                           const DeviceConfigSnapshotState &value);
    bool updateDns(const std::string &id, const std::vector<std::string> &dns,
                   std::string *error);
    std::string json() const;
private:
    mutable std::mutex mutex_;
    ExpectedNetworkConfigMap baselines_;
    std::map<std::string, ManagedDevice> devices_;
    std::list<std::string> offlineOrder_;
    size_t offlineLimit_;
};
std::string jsonString(const std::string &value);
