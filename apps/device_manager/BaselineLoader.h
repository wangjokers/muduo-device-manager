#pragma once

#include <string>

#include "ExpectedNetworkConfig.h"

class BaselineLoader
{
public:
    // Loads regular *.conf files in filename order. On any error, configs is
    // cleared so callers never observe a partially loaded baseline set.
    static bool loadDirectory(
        const std::string &directory,
        ExpectedNetworkConfigMap *configs,
        std::string *error);
};
