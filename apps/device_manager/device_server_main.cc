#include <signal.h>
#include <stdlib.h>

#include <iostream>
#include <string>

#include "BaselineLoader.h"
#include "DeviceServer.h"
#include "ManagementHttp.h"
#include "EventLoop.h"
#include "InetAddress.h"

namespace
{

void printUsage(const char *program)
{
    std::cerr
        << "Usage: " << program
        << " [--host 127.0.0.1] [--port 9000] [--threads 3]"
        << " [--heartbeat-timeout-seconds 0]"
        << " [--heartbeat-scan-seconds 1]"
        << " [--baseline-dir /path/to/baselines] [--web-port 8080]\n";
}

bool readValue(
    int argc,
    char *argv[],
    int *index,
    std::string *value)
{
    if (*index + 1 >= argc)
    {
        return false;
    }
    *value = argv[++(*index)];
    return true;
}

} // namespace

int main(int argc, char *argv[])
{
    std::string host = "127.0.0.1";
    uint16_t port = 9000;
    int threads = 3;
    uint16_t webPort = 0;
    int heartbeatTimeoutSeconds = 0;
    int heartbeatScanSeconds = 1;
    std::string baselineDirectory;
    bool baselineDirectorySpecified = false;

    for (int i = 1; i < argc; ++i)
    {
        std::string value;
        const std::string argument = argv[i];
        if (argument == "--host" && readValue(argc, argv, &i, &value))
        {
            host = value;
        }
        else if (argument == "--port" && readValue(argc, argv, &i, &value))
        {
            port = static_cast<uint16_t>(::strtoul(value.c_str(), nullptr, 10));
        }
        else if (argument == "--web-port" && readValue(argc, argv, &i, &value))
        {
            if (value.empty() || value.size()>5 || value.find_first_not_of("0123456789")!=std::string::npos ||
                ::strtoul(value.c_str(),nullptr,10)<1 || ::strtoul(value.c_str(),nullptr,10)>65535) {
                printUsage(argv[0]); return 2;
            }
            webPort=static_cast<uint16_t>(::strtoul(value.c_str(),nullptr,10));
        }
        else if (argument == "--threads" && readValue(argc, argv, &i, &value))
        {
            threads = static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--heartbeat-timeout-seconds" &&
                 readValue(argc, argv, &i, &value))
        {
            heartbeatTimeoutSeconds =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--heartbeat-scan-seconds" &&
                 readValue(argc, argv, &i, &value))
        {
            heartbeatScanSeconds =
                static_cast<int>(::strtol(value.c_str(), nullptr, 10));
        }
        else if (argument == "--baseline-dir" &&
                 readValue(argc, argv, &i, &value))
        {
            baselineDirectory = value;
            baselineDirectorySpecified = true;
        }
        else
        {
            printUsage(argv[0]);
            return 2;
        }
    }

    if (port == 0 || (webPort != 0 && webPort == port) ||
        threads < 0 ||
        heartbeatTimeoutSeconds < 0 ||
        heartbeatScanSeconds < 1 ||
        (baselineDirectorySpecified && baselineDirectory.empty()))
    {
        printUsage(argv[0]);
        return 2;
    }

    ExpectedNetworkConfigMap expectedConfigs;
    if (baselineDirectorySpecified)
    {
        std::string error;
        if (!BaselineLoader::loadDirectory(
                baselineDirectory,
                &expectedConfigs,
                &error))
        {
            std::cerr
                << "baseline_load_failed baseline_dir=" << baselineDirectory
                << " reason=" << error << std::endl;
            return 2;
        }
        std::cout
            << "baseline_loaded directory=" << baselineDirectory
            << " devices=" << expectedConfigs.size() << std::endl;
    }

    ::signal(SIGPIPE, SIG_IGN);
    EventLoop loop;
    InetAddress address(port, host);
    DeviceServer server(
        &loop,
        address,
        threads,
        heartbeatTimeoutSeconds,
        heartbeatScanSeconds,
        expectedConfigs,
        baselineDirectorySpecified);
    std::cout
        << "device_server_listening host=" << host
        << " port=" << port
        << " io_threads=" << threads
        << " heartbeat_timeout_seconds=" << heartbeatTimeoutSeconds
        << " heartbeat_scan_seconds=" << heartbeatScanSeconds
        << std::endl;
    std::unique_ptr<ManagementHttp> web;
    if (webPort) {
        web.reset(new ManagementHttp(&loop, webPort, server.managementState()));
        web->start();
        std::cout << "management_listening url=http://127.0.0.1:" << webPort << std::endl;
    }
    server.start();
    loop.loop();
    return 0;
}
