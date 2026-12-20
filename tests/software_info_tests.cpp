#include "raptor_ui/ipc.hpp"
#include "raptor_ui/page_controller.hpp"
#include "raptor_ui/view.hpp"

#include <future>
#include <iostream>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include <zmq.h>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
struct Server {
    void* context = zmq_ctx_new();
    void* socket = zmq_socket(context, ZMQ_REP);
    std::string endpoint;
    Server() {
        int timeout = 2000, linger = 0;
        zmq_setsockopt(socket, ZMQ_RCVTIMEO, &timeout, sizeof(timeout));
        zmq_setsockopt(socket, ZMQ_LINGER, &linger, sizeof(linger));
        require(zmq_bind(socket, "tcp://127.0.0.1:*") == 0, "bind failed");
        char address[128] {};
        std::size_t size = sizeof(address);
        require(zmq_getsockopt(socket, ZMQ_LAST_ENDPOINT, address, &size) == 0, "endpoint missing");
        endpoint = address;
    }
    ~Server() { zmq_close(socket); zmq_ctx_term(context); }
    raptor::ui::SoftwareInfoSummary query(const nlohmann::json& response) {
        auto client = std::async(std::launch::async, [&] {
            return raptor::ui::ControlClient(endpoint).query_software_info("firmware-test");
        });
        char request[1024];
        const int size = zmq_recv(socket, request, sizeof(request), 0);
        require(size > 0, "firmware request missing");
        const auto command = nlohmann::json::parse(request, request + size);
        require(command.at("command") == "list-modules", "queried the wrong control command");
        const auto body = response.dump();
        require(zmq_send(socket, body.data(), body.size(), 0) >= 0, "reply failed");
        return client.get();
    }
};
}

int main() {
    try {
        using namespace raptor::ui;
        using json = nlohmann::json;
        Server server;
        const auto modules = json::array({
            {{"id", "esp-1"}, {"firmware", {{"version", "0.4.0-0123456789ab"}, {"build_date", "20261104_1146"}}}},
            {{"id", "esp-2"}, {"firmware", nullptr}},
        });
        const auto info = server.query({{"ok", true}, {"data", {{"modules", modules}}}});
        const auto lines = software_info_lines(info);
        require(info.available && info.modules.size() == 2 && lines.size() == 8, "modules lost");
        require(lines[0] == "ESP-1 firmware version" && lines[1] == "0.4.0-0123456789ab" &&
                lines[2] == "Build date (UTC)" && lines[3] == "2026-11-04 11:46", "version/date changed");
        require(lines[5] == "Unavailable" && lines[7] == "Unavailable", "missing firmware invented");
        require(json(info)["modules"][0]["build_date"] == "20261104_1146", "snapshot lost build date");
        for (const auto& response : {json{{"ok", false}}, json{{"ok", true}, {"data", {{"modules", nullptr}}}},
                                    json{{"ok", true}, {"data", {{"modules", json::array({42})}}}}}) {
            const auto unavailable = server.query(response);
            require(!unavailable.available && unavailable.modules.empty(), "failure retained stale firmware");
        }
        const auto empty = server.query({{"ok", true}, {"data", {{"modules", json::array()}}}});
        require(empty.available && software_info_lines(empty)[0] == "No ESP modules", "empty configuration misreported");
        ServiceConfig config;
        config.displays.push_back({.id = "main"});
        config.pages.push_back({.id = "settings.main", .type = "settings", .title = "Settings"});
        PageController pages(config);
        UiSnapshot snapshot;
        snapshot.display_id = "main";
        snapshot.sequencer.presentation.view = "settings";
        snapshot.sequencer.presentation.page = "settings.software";
        snapshot.sequencer.presentation.page_index = 1;
        snapshot.sequencer.presentation.page_count = 2;
        require(ViewRegistry().apply_active_view(snapshot, pages) && snapshot.page_id == "settings.software" &&
                snapshot.page_title == "Software info" && snapshot.view_page_index == 1,
                "software page requires replacing an existing device configuration");
        std::cout << "Software info IPC, missing data, UTC formatting and settings navigation passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
