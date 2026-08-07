#include <cstdlib>
#include <iostream>
#include <string>

#include "ConfigSnapshotProtocol.h"
#include "DeviceProtocol.h"

namespace
{

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

ConfigSnapshotRequest makeCompleteSnapshot()
{
    ConfigSnapshotRequest request;
    request.deviceId = "raspi-001";
    request.hostname = "raspberrypi";
    request.collectedAtEpochSeconds = 1785686400;
    request.defaultRouteDev = "eth0";
    request.defaultRouteVia = "192.168.1.1";
    request.dnsServers.push_back("192.168.1.1");
    request.dnsServers.push_back("1.1.1.1");

    NetworkInterfaceSnapshot ethernet;
    ethernet.name = "eth0";
    ethernet.up = true;
    ethernet.ipv4 = "192.168.1.20";
    request.interfaces.push_back(ethernet);

    NetworkInterfaceSnapshot wifi;
    wifi.name = "wlan0";
    wifi.up = false;
    request.interfaces.push_back(wifi);

    NetworkNeighborSnapshot gateway;
    gateway.ipAddress = "192.168.1.1";
    gateway.macAddress = "02:00:00:00:00:01";
    gateway.interfaceName = "eth0";
    gateway.state = "reachable";
    request.neighbors.push_back(gateway);
    return request;
}

bool decodeBody(
    const std::string &body,
    ConfigSnapshotRequest *request,
    std::string *error)
{
    DeviceFields fields;
    return parseDeviceBody(body, &fields, error) &&
           parseConfigSnapshotRequest(fields, request, error);
}

void testCompleteRoundTrip()
{
    const ConfigSnapshotRequest original = makeCompleteSnapshot();
    std::string body;
    std::string error;
    expect(
        buildConfigSnapshotRequest(original, &body, &error),
        "complete snapshot encodes");

    ConfigSnapshotRequest decoded;
    expect(
        decodeBody(body, &decoded, &error),
        "complete snapshot decodes");
    expect(decoded.deviceId == "raspi-001", "device id round trips");
    expect(decoded.hostname == "raspberrypi", "hostname round trips");
    expect(
        decoded.collectedAtEpochSeconds == 1785686400,
        "collection timestamp round trips");
    expect(decoded.defaultRouteDev == "eth0", "route device round trips");
    expect(
        decoded.defaultRouteVia == "192.168.1.1",
        "route gateway round trips");
    expect(
        decoded.dnsServers.size() == 2 &&
            decoded.dnsServers[1] == "1.1.1.1",
        "DNS list round trips");
    expect(
        decoded.interfaces.size() == 2 &&
            decoded.interfaces[0].name == "eth0" &&
            decoded.interfaces[0].up &&
            decoded.interfaces[0].ipv4 == "192.168.1.20" &&
            !decoded.interfaces[1].up &&
            decoded.interfaces[1].ipv4.empty(),
        "interface list and optional IPv4 round trip");
    expect(
        decoded.neighbors.size() == 1 &&
            decoded.neighbors[0].ipAddress == "192.168.1.1" &&
            decoded.neighbors[0].state == "reachable",
        "neighbor list round trips");
}

void testEmptyCollectionsAndMissingDefaultRoute()
{
    ConfigSnapshotRequest request;
    request.deviceId = "offline-net-001";
    request.hostname = "isolated-host";
    request.collectedAtEpochSeconds = 1785686401;

    std::string body;
    std::string error;
    expect(
        buildConfigSnapshotRequest(request, &body, &error),
        "snapshot without route or collections encodes");

    ConfigSnapshotRequest decoded;
    expect(
        decodeBody(body, &decoded, &error),
        "snapshot without route or collections decodes");
    expect(decoded.defaultRouteDev.empty(), "missing route remains empty");
    expect(decoded.dnsServers.empty(), "empty DNS list round trips");
    expect(decoded.interfaces.empty(), "empty interface list round trips");
    expect(decoded.neighbors.empty(), "empty neighbor list round trips");
}

void testEncoderRejectsInvalidModels()
{
    std::string body;
    std::string error;

    ConfigSnapshotRequest missingRouteHalf = makeCompleteSnapshot();
    missingRouteHalf.defaultRouteVia.clear();
    expect(
        !buildConfigSnapshotRequest(missingRouteHalf, &body, &error) &&
            error == "invalid_config_snapshot_default_route",
        "encoder rejects half of a default route");

    ConfigSnapshotRequest duplicateInterface = makeCompleteSnapshot();
    duplicateInterface.interfaces.push_back(
        duplicateInterface.interfaces.front());
    expect(
        !buildConfigSnapshotRequest(duplicateInterface, &body, &error) &&
            error.find("duplicate_config_snapshot_interface") == 0,
        "encoder rejects duplicate interface names");

    ConfigSnapshotRequest unsafeHostname = makeCompleteSnapshot();
    unsafeHostname.hostname = "host\nspoofed=value";
    expect(
        !buildConfigSnapshotRequest(unsafeHostname, &body, &error) &&
            error == "invalid_config_snapshot_value:hostname",
        "encoder rejects protocol delimiter injection");

    ConfigSnapshotRequest oversized = makeCompleteSnapshot();
    oversized.dnsServers.assign(
        ConfigSnapshotRequest::kMaxDnsServers + 1,
        "8.8.8.8");
    expect(
        !buildConfigSnapshotRequest(oversized, &body, &error) &&
            error == "config_snapshot_collection_too_large",
        "encoder enforces collection limits");

    ConfigSnapshotRequest invalidDns = makeCompleteSnapshot();
    invalidDns.dnsServers[0] = "not-an-ip-address";
    expect(
        !buildConfigSnapshotRequest(invalidDns, &body, &error) &&
            error == "invalid_config_snapshot_value:dns",
        "encoder rejects an invalid DNS address");

    ConfigSnapshotRequest invalidNeighbor = makeCompleteSnapshot();
    invalidNeighbor.neighbors[0].macAddress = "bad-mac";
    expect(
        !buildConfigSnapshotRequest(invalidNeighbor, &body, &error) &&
            error == "invalid_config_snapshot_neighbor",
        "encoder rejects an invalid neighbor MAC address");
}

void testDecoderRejectsMalformedBodies()
{
    const std::string common =
        "type=config_snapshot\n"
        "device_id=raspi-bad\n"
        "hostname=raspberrypi\n"
        "collected_at_epoch_seconds=1785686400\n";

    ConfigSnapshotRequest request;
    std::string error;
    expect(
        !decodeBody(
            common +
                "dns_count=9\n"
                "interface_count=0\n"
                "neighbor_count=0",
            &request,
            &error) &&
            error == "invalid_config_snapshot_count:dns_count",
        "decoder rejects an excessive count");

    expect(
        !decodeBody(
            common +
                "dns_count=1\n"
                "interface_count=0\n"
                "neighbor_count=0",
            &request,
            &error) &&
            error == "missing_or_invalid_config_snapshot_field:dns_0",
        "decoder rejects a missing indexed item");

    expect(
        !decodeBody(
            common +
                "dns_count=0\n"
                "interface_count=1\n"
                "interface_0_name=eth0\n"
                "interface_0_up=yes\n"
                "neighbor_count=0",
            &request,
            &error) &&
            error == "invalid_config_snapshot_boolean:interface_0_up",
        "decoder accepts only canonical boolean values");

    expect(
        !decodeBody(
            common +
                "dns_count=0\n"
                "interface_count=0\n"
                "neighbor_count=0\n"
                "interface_0_name=hidden-extra",
            &request,
            &error) &&
            error ==
                "unexpected_config_snapshot_field:interface_0_name",
        "decoder rejects fields hidden beyond the declared count");
}

void testAckEncoding()
{
    DeviceFields fields;
    std::string error;
    expect(
        parseDeviceBody(
            buildConfigSnapshotAck(
                "raspi-001",
                "2026/08/02 12:00:00"),
            &fields,
            &error),
        "config snapshot ack parses as a normal body");
    expect(fields["type"] == "config_snapshot_ack", "ack type");
    expect(fields["status"] == "ok", "ack status");
    expect(fields["device_id"] == "raspi-001", "ack device id");
}

} // namespace

int main()
{
    testCompleteRoundTrip();
    testEmptyCollectionsAndMissingDefaultRoute();
    testEncoderRejectsInvalidModels();
    testDecoderRejectsMalformedBodies();
    testAckEncoding();

    if (failures != 0)
    {
        std::cerr << failures
                  << " config snapshot protocol assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "ConfigSnapshotProtocol tests passed: 5 groups\n";
    return EXIT_SUCCESS;
}
