#include "ConfigSnapshotAdapter.h"

namespace
{

void setError(std::string *error, const std::string &message)
{
    if (error != nullptr)
    {
        *error = message;
    }
}

} // namespace
/*检查设备ID、主机名、采集时间等数据是否合法，然后转换为配置快照 */
bool convertNetworkStatusToConfigSnapshot(
    const std::string &deviceId,
    const NetworkStatus &status,
    ConfigSnapshotRequest *snapshot,
    std::string *error)
{
    if (snapshot == nullptr)
    {
        setError(error, "config_snapshot_output_is_null");
        return false;
    }
    if (deviceId.empty())
    {
        setError(error, "config_snapshot_device_id_is_empty");
        return false;
    }
    if (status.hostname.empty())
    {
        setError(error, "network_status_hostname_is_empty");
        return false;
    }
    if (status.collectedAtEpochSeconds == 0)
    {
        setError(error, "network_status_timestamp_is_invalid");
        return false;
    }
    if (status.dnsServers.size() > ConfigSnapshotRequest::kMaxDnsServers ||
        status.interfaces.size() > ConfigSnapshotRequest::kMaxInterfaces ||
        status.neighbors.size() > ConfigSnapshotRequest::kMaxNeighbors)
    {
        setError(error, "network_status_collection_too_large");
        return false;
    }
    if (status.defaultRouteDev.empty() != status.defaultRouteVia.empty())
    {
        setError(error, "network_status_default_route_is_incomplete");
        return false;
    }

    ConfigSnapshotRequest converted;
    converted.deviceId = deviceId;
    converted.hostname = status.hostname;
    converted.collectedAtEpochSeconds = status.collectedAtEpochSeconds;
    converted.defaultRouteDev = status.defaultRouteDev;
    converted.defaultRouteVia = status.defaultRouteVia;
    converted.dnsServers = status.dnsServers;

    converted.interfaces.reserve(status.interfaces.size());
    for (size_t index = 0; index < status.interfaces.size(); ++index)
    {
        const NetworkInterfaceStatus &source = status.interfaces[index];
        NetworkInterfaceSnapshot destination;
        destination.name = source.name;
        destination.up = source.up;
        destination.ipv4 = source.ipv4;
        converted.interfaces.push_back(destination);
    }

    converted.neighbors.reserve(status.neighbors.size());
    for (size_t index = 0; index < status.neighbors.size(); ++index)
    {
        const NetworkNeighborStatus &source = status.neighbors[index];
        NetworkNeighborSnapshot destination;
        destination.ipAddress = source.ipAddress;
        destination.macAddress = source.macAddress;
        destination.interfaceName = source.interfaceName;
        destination.state = source.state;
        converted.neighbors.push_back(destination);
    }

    *snapshot = converted;//把转换后的数据赋值给 ，给调用者提供配置快照对象
    return true;
}
