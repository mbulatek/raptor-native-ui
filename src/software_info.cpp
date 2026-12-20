#include "raptor_ui/software_info.hpp"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>

namespace raptor::ui {

void to_json(nlohmann::json& json, const SoftwareInfoSummary& info) {
    auto modules = nlohmann::json::array();
    for (const auto& module : info.modules) {
        modules.push_back({{"id", module.id}, {"version", module.version}, {"build_date", module.build_date}});
    }
    json = {{"available", info.available}, {"modules", std::move(modules)}};
}

std::vector<std::string> software_info_lines(const SoftwareInfoSummary& info) {
    if (!info.available) return {"ESP firmware version", "Unavailable"};
    if (info.modules.empty()) return {"No ESP modules", "configured"};
    std::vector<std::string> lines;
    for (const auto& module : info.modules) {
        auto label = module.id.empty() ? std::string{"ESP"} : module.id;
        if (label.starts_with("esp")) {
            std::transform(label.begin(), label.end(), label.begin(), [](unsigned char c) {
                return c == '_' ? '-' : static_cast<char>(std::toupper(c));
            });
        }
        lines.push_back(label + " firmware version");
        lines.push_back(module.version.empty() ? "Unavailable" : module.version);
        lines.push_back("Build date (UTC)");
        const auto& date = module.build_date;
        if (date.size() == 13 && date[8] == '_') {
            lines.push_back(date.substr(0, 4) + "-" + date.substr(4, 2) + "-" + date.substr(6, 2) +
                            " " + date.substr(9, 2) + ":" + date.substr(11, 2));
        } else {
            lines.push_back(date.empty() ? "Unavailable" : date);
        }
    }
    return lines;
}

} // namespace raptor::ui
