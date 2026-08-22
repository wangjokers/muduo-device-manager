#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "ConfigDiffEngine.h"

namespace
{

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAILED: " << message << "\n";
    }
}

ExpectedNetworkInterface makeExpectedInterface(
    const std::string &name,
    bool up,
    bool hasIpv4,
    const std::string &ipv4)
{
    ExpectedNetworkInterface interface;
    interface.name = name;
    interface.up = up;
    interface.hasIpv4 = hasIpv4;
    interface.ipv4 = ipv4;
    return interface;
}

NetworkInterfaceSnapshot makeActualInterface(
    const std::string &name,
    bool up,
    const std::string &ipv4)
{
    NetworkInterfaceSnapshot interface;
    interface.name = name;
    interface.up = up;
    interface.ipv4 = ipv4;
    return interface;
}

ExpectedNetworkConfig makeExpected()
{
    ExpectedNetworkConfig expected;
    expected.deviceId = "raspi-001";
    expected.defaultRouteDev = "wlan0";
    expected.defaultRouteVia = "192.168.92.1";
    expected.dnsServers.push_back("192.168.92.1");
    expected.dnsServers.push_back("1.1.1.1");
    expected.interfaces.push_back(
        makeExpectedInterface("wlan0", true, true, "192.168.92.100"));
    return expected;
}

ConfigSnapshotRequest makeActual()
{
    ConfigSnapshotRequest actual;
    actual.deviceId = "raspi-001";
    actual.hostname = "raspberrypi";
    actual.collectedAtEpochSeconds = 1787240000;
    actual.defaultRouteDev = "wlan0";
    actual.defaultRouteVia = "192.168.92.1";
    actual.dnsServers.push_back("192.168.92.1");
    actual.dnsServers.push_back("1.1.1.1");
    actual.interfaces.push_back(
        makeActualInterface("wlan0", true, "192.168.92.100"));
    return actual;
}

void expectSingleDifference(
    const std::vector<ConfigDifference> &differences,
    const std::string &field,
    const std::string &expected,
    const std::string &actual,
    const std::string &message)
{
    expect(differences.size() == 1, message + ": one difference");
    if (differences.size() != 1)
    {
        return;
    }
    expect(differences[0].field == field, message + ": field");
    expect(differences[0].expected == expected, message + ": expected value");
    expect(differences[0].actual == actual, message + ": actual value");
}

void testIdenticalConfigs()
{
    expect(
        compare(makeExpected(), makeActual()).empty(),
        "identical configuration has no differences");
}

void testDefaultRouteDifferences()
{
    ExpectedNetworkConfig expected = makeExpected();
    ConfigSnapshotRequest actual = makeActual();
    actual.defaultRouteDev = "eth0";
    expectSingleDifference(
        compare(expected, actual),
        "default_route_dev",
        "wlan0",
        "eth0",
        "default route interface mismatch");

    actual = makeActual();
    actual.defaultRouteVia = "192.168.92.254";
    expectSingleDifference(
        compare(expected, actual),
        "default_route_via",
        "192.168.92.1",
        "192.168.92.254",
        "default route gateway mismatch");
}

void testDnsDifferences()
{
    ExpectedNetworkConfig expected = makeExpected();
    ConfigSnapshotRequest actual = makeActual();
    actual.dnsServers.pop_back();
    expectSingleDifference(
        compare(expected, actual),
        "dns",
        "[192.168.92.1,1.1.1.1]",
        "[192.168.92.1]",
        "DNS count mismatch");

    actual = makeActual();
    std::swap(actual.dnsServers[0], actual.dnsServers[1]);
    expectSingleDifference(
        compare(expected, actual),
        "dns",
        "[192.168.92.1,1.1.1.1]",
        "[1.1.1.1,192.168.92.1]",
        "DNS order mismatch");
}

void testInterfaceDifferences()
{
    ExpectedNetworkConfig expected = makeExpected();
    ConfigSnapshotRequest actual = makeActual();
    actual.interfaces.clear();
    expectSingleDifference(
        compare(expected, actual),
        "interface.wlan0.present",
        "true",
        "false",
        "missing expected interface");

    actual = makeActual();
    actual.interfaces[0].up = false;
    expectSingleDifference(
        compare(expected, actual),
        "interface.wlan0.up",
        "true",
        "false",
        "interface state mismatch");

    actual = makeActual();
    actual.interfaces[0].ipv4 = "192.168.92.101";
    expectSingleDifference(
        compare(expected, actual),
        "interface.wlan0.ipv4",
        "192.168.92.100",
        "192.168.92.101",
        "interface IPv4 mismatch");
}

void testOptionalIpv4AndExtraInterface()
{
    ExpectedNetworkConfig expected = makeExpected();
    ConfigSnapshotRequest actual = makeActual();
    expected.interfaces[0].hasIpv4 = false;
    expected.interfaces[0].ipv4.clear();
    actual.interfaces[0].ipv4 = "192.168.92.200";
    expect(
        compare(expected, actual).empty(),
        "unconfigured expected IPv4 ignores actual IPv4");

    expected = makeExpected();
    actual = makeActual();
    actual.interfaces.push_back(
        makeActualInterface("lo", true, "127.0.0.1"));
    expect(
        compare(expected, actual).empty(),
        "extra actual interface is ignored");
}

void testStableDifferenceOrder()
{
    ExpectedNetworkConfig expected = makeExpected();
    expected.interfaces.push_back(
        makeExpectedInterface("eth0", true, false, std::string()));

    ConfigSnapshotRequest actual = makeActual();
    actual.defaultRouteDev.clear();
    actual.defaultRouteVia.clear();
    actual.dnsServers.clear();
    actual.interfaces[0].up = false;
    actual.interfaces[0].ipv4 = "192.168.92.200";

    const std::vector<ConfigDifference> differences =
        compare(expected, actual);
    const char *expectedFields[] = {
        "default_route_dev",
        "default_route_via",
        "dns",
        "interface.wlan0.up",
        "interface.eth0.present",
        "interface.wlan0.ipv4"
    };
    expect(differences.size() == 6, "multiple differences are all returned");
    if (differences.size() != 6)
    {
        return;
    }
    for (size_t index = 0; index < differences.size(); ++index)
    {
        expect(
            differences[index].field == expectedFields[index],
            "multiple differences have stable field order at index " +
                std::to_string(index));
    }
}

} // namespace

int main()
{
    testIdenticalConfigs();
    testDefaultRouteDifferences();
    testDnsDifferences();
    testInterfaceDifferences();
    testOptionalIpv4AndExtraInterface();
    testStableDifferenceOrder();

    if (failures != 0)
    {
        std::cerr << failures << " ConfigDiffEngine assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "ConfigDiffEngine tests passed\n";
    return EXIT_SUCCESS;
}
