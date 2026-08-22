#pragma once

#include <string>
#include <vector>

#include "ConfigSnapshot.h"
#include "ExpectedNetworkConfig.h"

struct ConfigDifference
{
    std::string field;
    std::string expected;
    std::string actual;
};

std::vector<ConfigDifference> compare(
    const ExpectedNetworkConfig &expected,
    const ConfigSnapshotRequest &actual);
