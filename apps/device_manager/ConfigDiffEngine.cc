#include "ConfigDiffEngine.h"

#include <sstream>

namespace
{

void appendDifference(
    std::vector<ConfigDifference> *differences,
    const std::string &field,
    const std::string &expected,
    const std::string &actual)
{
    ConfigDifference difference;
    difference.field = field;
    difference.expected = expected;
    difference.actual = actual;
    differences->push_back(difference);
}

std::string formatDnsServers(const std::vector<std::string> &servers)
{
    std::ostringstream output;
    output << '[';
    for (size_t index = 0; index < servers.size(); ++index)
    {
        if (index != 0)
        {
            output << ',';
        }
        output << servers[index];
    }
    output << ']';
    return output.str();
}

const NetworkInterfaceSnapshot *findActualInterface(
    const ConfigSnapshotRequest &actual,
    const std::string &name)
{
    for (std::vector<NetworkInterfaceSnapshot>::const_iterator it =
             actual.interfaces.begin();
         it != actual.interfaces.end();
         ++it)
    {
        if (it->name == name)
        {
            return &(*it);
        }
    }
    return nullptr;
}

std::string interfaceField(
    const std::string &name,
    const std::string &property)
{
    return "interface." + name + "." + property;
}

std::string booleanText(bool value)
{
    return value ? "true" : "false";
}

} // namespace

std::vector<ConfigDifference> compare(
    const ExpectedNetworkConfig &expected,
    const ConfigSnapshotRequest &actual)
{
    std::vector<ConfigDifference> differences;

    if (expected.defaultRouteDev != actual.defaultRouteDev)// 记录：网关不一致、预期值、实际值
    {
        appendDifference(
            &differences,
            "default_route_dev",
            expected.defaultRouteDev,
            actual.defaultRouteDev);
    }
    if (expected.defaultRouteVia != actual.defaultRouteVia)
    {
        appendDifference(
            &differences,
            "default_route_via",
            expected.defaultRouteVia,
            actual.defaultRouteVia);
    }

    if (expected.dnsServers != actual.dnsServers)
    {
        appendDifference(
            &differences,
            "dns",
            formatDnsServers(expected.dnsServers),
            formatDnsServers(actual.dnsServers));
    }

    for (std::vector<ExpectedNetworkInterface>::const_iterator it =
             expected.interfaces.begin();
         it != expected.interfaces.end();
         ++it)
    {
        const NetworkInterfaceSnapshot *actualInterface =
            findActualInterface(actual, it->name);
        if (actualInterface == nullptr)
        {
            appendDifference(
                &differences,
                interfaceField(it->name, "present"),
                "true",
                "false");
            continue;
        }
        if (it->up != actualInterface->up)
        {
            appendDifference(
                &differences,
                interfaceField(it->name, "up"),
                booleanText(it->up),
                booleanText(actualInterface->up));
        }
    }

    for (std::vector<ExpectedNetworkInterface>::const_iterator it =
             expected.interfaces.begin();
         it != expected.interfaces.end();
         ++it)
    {
        if (!it->hasIpv4)
        {
            continue;
        }
        const NetworkInterfaceSnapshot *actualInterface =
            findActualInterface(actual, it->name);
        if (actualInterface != nullptr && it->ipv4 != actualInterface->ipv4)
        {
            appendDifference(
                &differences,
                interfaceField(it->name, "ipv4"),
                it->ipv4,
                actualInterface->ipv4);
        }
    }

    return differences;
}
