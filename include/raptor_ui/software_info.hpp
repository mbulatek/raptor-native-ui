#pragma once

#include <string>
#include <vector>
#include <nlohmann/json_fwd.hpp>

namespace raptor::ui {

struct EspModuleInfo {
    std::string id;
    std::string version;
    std::string build_date; // YYYYMMDD_HHMM, UTC.
};

struct SoftwareInfoSummary {
    bool available {false};
    std::vector<EspModuleInfo> modules;
};

std::vector<std::string> software_info_lines(const SoftwareInfoSummary& info);
void to_json(nlohmann::json& json, const SoftwareInfoSummary& info);

} // namespace raptor::ui
