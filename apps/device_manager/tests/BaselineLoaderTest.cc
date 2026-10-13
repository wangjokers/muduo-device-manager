#include <stdlib.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "BaselineLoader.h"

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

class TempDirectory
{
public:
    TempDirectory()
    {
        const char *tmp = ::getenv("TMPDIR");
        const std::string pattern = std::string(tmp ? tmp : "/tmp") +
            "/muduo-baseline-loader-test-XXXXXX";
        std::vector<char> path(pattern.begin(), pattern.end());
        path.push_back('\0');
        const char *created = ::mkdtemp(path.data());
        if (created != nullptr)
        {
            path_ = created;
        }
    }

    ~TempDirectory()
    {
        for (size_t index = 0; index < files_.size(); ++index)
        {
            ::unlink(files_[index].c_str());
        }
        if (!path_.empty())
        {
            ::rmdir(path_.c_str());
        }
    }

    bool valid() const
    {
        return !path_.empty();
    }

    const std::string &path() const
    {
        return path_;
    }

    std::string writeFile(
        const std::string &name,
        const std::string &contents)
    {
        const std::string filePath = path_ + "/" + name;
        std::ofstream output(filePath.c_str(), std::ios::binary);
        output << contents;
        output.close();
        files_.push_back(filePath);
        return filePath;
    }

private:
    std::string path_;
    std::vector<std::string> files_;
};

std::string minimalBaseline(const std::string &deviceId)
{
    return
        "device_id=" + deviceId + "\n"
        "dns_count=0\n"
        "interface_count=0";
}

void expectInvalidBaseline(
    const std::string &contents,
    const std::string &expectedError,
    const std::string &message)
{
    TempDirectory directory;
    expect(directory.valid(), message + ": creates temporary directory");
    if (!directory.valid())
    {
        return;
    }
    directory.writeFile("invalid.conf", contents);

    ExpectedNetworkConfigMap configs;
    std::string error;
    expect(
        !BaselineLoader::loadDirectory(directory.path(), &configs, &error),
        message + ": load fails");
    expect(
        error.find(expectedError) != std::string::npos,
        message + ": error identifies cause: " + error);
    expect(configs.empty(), message + ": partial results are not returned");
}

void testLoadsMultipleBaselines()
{
    TempDirectory directory;
    expect(directory.valid(), "valid load creates temporary directory");
    if (!directory.valid())
    {
        return;
    }

    directory.writeFile(
        "raspi-001.conf",
        "device_id=raspi-001\n"
        "default_route_dev=wlan0\n"
        "default_route_via=192.168.22.26\n"
        "dns_count=2\n"
        "dns_0=192.168.22.26\n"
        "dns_1=2001:4860:4860::8888\n"
        "interface_count=1\n"
        "interface_0_name=wlan0\n"
        "interface_0_up=true\n"
        "interface_0_ipv4=192.168.22.100");
    directory.writeFile(
        "edge-002.conf",
        "device_id=edge-002\n"
        "dns_count=0\n"
        "interface_count=1\n"
        "interface_0_name=eth0\n"
        "interface_0_up=false");
    directory.writeFile("README.txt", "this file must be ignored");

    ExpectedNetworkConfigMap configs;
    std::string error;
    expect(
        BaselineLoader::loadDirectory(directory.path(), &configs, &error),
        "valid directory loads: " + error);
    expect(configs.size() == 2, "only .conf files are loaded");

    const ExpectedNetworkConfigMap::const_iterator raspi =
        configs.find("raspi-001");
    expect(raspi != configs.end(), "raspi baseline is indexed by device id");
    if (raspi != configs.end())
    {
        expect(
            raspi->second.defaultRouteDev == "wlan0" &&
                raspi->second.defaultRouteVia == "192.168.22.26",
            "default route loads");
        expect(
            raspi->second.dnsServers.size() == 2 &&
                raspi->second.dnsServers[1] == "2001:4860:4860::8888",
            "ordered IPv4 and IPv6 DNS servers load");
        expect(
            raspi->second.interfaces.size() == 1 &&
                raspi->second.interfaces[0].name == "wlan0" &&
                raspi->second.interfaces[0].up &&
                raspi->second.interfaces[0].hasIpv4 &&
                raspi->second.interfaces[0].ipv4 == "192.168.22.100",
            "interface and optional IPv4 load");
    }

    const ExpectedNetworkConfigMap::const_iterator edge =
        configs.find("edge-002");
    expect(edge != configs.end(), "baseline without a default route loads");
    if (edge != configs.end())
    {
        expect(
            edge->second.defaultRouteDev.empty() &&
                !edge->second.interfaces[0].hasIpv4,
            "route and interface IPv4 remain optional");
    }
}

void testEmptyDirectory()
{
    TempDirectory directory;
    ExpectedNetworkConfigMap configs;
    std::string error;
    expect(
        directory.valid() &&
            BaselineLoader::loadDirectory(directory.path(), &configs, &error),
        "empty directory loads successfully: " + error);
    expect(configs.empty(), "empty directory returns no baselines");
}

void testMissingDirectory()
{
    ExpectedNetworkConfigMap configs;
    std::string error;
    const std::string missing =
        "/tmp/muduo-baseline-loader-directory-that-does-not-exist";
    expect(
        !BaselineLoader::loadDirectory(missing, &configs, &error),
        "missing directory is rejected");
    expect(
        error == "baseline_directory_not_found:" + missing,
        "missing directory error contains the path");
}

void testNonDirectoryPath()
{
    TempDirectory directory;
    const std::string file = directory.writeFile(
        "not-a-directory.conf",
        minimalBaseline("not-a-directory"));

    ExpectedNetworkConfigMap configs;
    std::string error;
    expect(
        !BaselineLoader::loadDirectory(file, &configs, &error),
        "regular file cannot be used as baseline directory");
    expect(
        error == "baseline_path_is_not_directory:" + file,
        "non-directory error contains the path");
}

void testMalformedAndDuplicateFields()
{
    expectInvalidBaseline(
        "device_id=raspi-001\nmalformed\ndns_count=0\ninterface_count=0",
        "malformed_field",
        "malformed line");
    expectInvalidBaseline(
        "device_id=raspi-001\ndevice_id=raspi-002\n"
        "dns_count=0\ninterface_count=0",
        "invalid_or_duplicate_field",
        "duplicate field");
}

void testMissingAndUnknownFields()
{
    expectInvalidBaseline(
        "device_id=raspi-001\ninterface_count=0",
        "missing_or_invalid_baseline_field:dns_count",
        "missing required field");
    expectInvalidBaseline(
        minimalBaseline("raspi-001") + "\nneighbor_count=0",
        "unexpected_baseline_field:neighbor_count",
        "unknown field");
}

void testInvalidDefaultRoutes()
{
    expectInvalidBaseline(
        minimalBaseline("raspi-001") + "\ndefault_route_dev=wlan0",
        "invalid_baseline_default_route",
        "half default route");
    expectInvalidBaseline(
        minimalBaseline("raspi-001") +
            "\ndefault_route_dev=wlan0\ndefault_route_via=not-an-ip",
        "invalid_baseline_default_route",
        "invalid default gateway");
}

void testInvalidDnsFields()
{
    expectInvalidBaseline(
        "device_id=raspi-001\ndns_count=9\ninterface_count=0",
        "invalid_baseline_count:dns_count",
        "excessive DNS count");
    expectInvalidBaseline(
        "device_id=raspi-001\ndns_count=1\ndns_0=not-an-ip\n"
        "interface_count=0",
        "invalid_baseline_dns:dns_0",
        "invalid DNS address");
    expectInvalidBaseline(
        minimalBaseline("raspi-001") + "\ndns_0=1.1.1.1",
        "unexpected_baseline_field:dns_0",
        "DNS hidden beyond count");
}

void testInvalidInterfaceFields()
{
    const std::string prefix =
        "device_id=raspi-001\ndns_count=0\ninterface_count=1\n"
        "interface_0_name=wlan0\n";
    expectInvalidBaseline(
        prefix + "interface_0_up=yes",
        "invalid_baseline_boolean:interface_0_up",
        "invalid interface boolean");
    expectInvalidBaseline(
        prefix + "interface_0_up=true\ninterface_0_ipv4=not-an-ip",
        "invalid_baseline_interface_ipv4:interface_0_ipv4",
        "invalid interface IPv4");
    expectInvalidBaseline(
        minimalBaseline("raspi-001") +
            "\ninterface_0_name=hidden\ninterface_0_up=true",
        "unexpected_baseline_field:interface_0_name",
        "interface hidden beyond count");
}

void testDuplicateInterfaceNames()
{
    expectInvalidBaseline(
        "device_id=raspi-001\ndns_count=0\ninterface_count=2\n"
        "interface_0_name=wlan0\ninterface_0_up=true\n"
        "interface_1_name=wlan0\ninterface_1_up=false",
        "duplicate_baseline_interface:wlan0",
        "duplicate interface name");
}

void testDuplicateDeviceIds()
{
    TempDirectory directory;
    directory.writeFile("a.conf", minimalBaseline("duplicate-001"));
    directory.writeFile("b.conf", minimalBaseline("duplicate-001"));

    ExpectedNetworkConfigMap configs;
    std::string error;
    expect(
        !BaselineLoader::loadDirectory(directory.path(), &configs, &error),
        "duplicate device id is rejected");
    expect(
        error.find("duplicate_baseline_device_id:duplicate-001:b.conf") !=
            std::string::npos,
        "duplicate device id error identifies id and second file: " + error);
    expect(configs.empty(), "duplicate device id returns no partial map");
}

} // namespace

int main()
{
    testLoadsMultipleBaselines();
    testEmptyDirectory();
    testMissingDirectory();
    testNonDirectoryPath();
    testMalformedAndDuplicateFields();
    testMissingAndUnknownFields();
    testInvalidDefaultRoutes();
    testInvalidDnsFields();
    testInvalidInterfaceFields();
    testDuplicateInterfaceNames();
    testDuplicateDeviceIds();

    if (failures != 0)
    {
        std::cerr << failures << " baseline loader assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "BaselineLoader tests passed: 11 groups\n";
    return EXIT_SUCCESS;
}
