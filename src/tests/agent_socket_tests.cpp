#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "../editor/agent_socket.hpp"
#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/session.hpp"

namespace {

#if defined(_WIN32)
using SocketHandle = SOCKET;
using SocketLength = int;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;

void close_socket(SocketHandle socket) {
    if (socket != kInvalidSocket) {
        closesocket(socket);
    }
}

class NetworkRuntime {
public:
    NetworkRuntime() {
        WSADATA data{};
        available_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~NetworkRuntime() {
        if (available_) {
            WSACleanup();
        }
    }
    bool available() const noexcept { return available_; }

private:
    bool available_{false};
};
#else
using SocketHandle = int;
using SocketLength = socklen_t;
constexpr SocketHandle kInvalidSocket = -1;

void close_socket(SocketHandle socket) {
    if (socket != kInvalidSocket) {
        ::close(socket);
    }
}

class NetworkRuntime {
public:
    bool available() const noexcept { return true; }
};
#endif

class SocketOwner {
public:
    explicit SocketOwner(SocketHandle socket = kInvalidSocket) : socket_(socket) {}
    ~SocketOwner() { close_socket(socket_); }
    SocketOwner(const SocketOwner&) = delete;
    SocketOwner& operator=(const SocketOwner&) = delete;

    SocketHandle get() const noexcept { return socket_; }
    bool valid() const noexcept { return socket_ != kInvalidSocket; }

private:
    SocketHandle socket_{kInvalidSocket};
};

std::uint16_t reserve_loopback_port() {
    SocketOwner probe(::socket(AF_INET, SOCK_STREAM, 0));
    if (!probe.valid()) {
        throw std::runtime_error("failed to create loopback port probe");
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (::bind(
            probe.get(),
            reinterpret_cast<const sockaddr*>(&address),
            static_cast<SocketLength>(sizeof(address))) != 0) {
        throw std::runtime_error("failed to bind loopback port probe");
    }
    SocketLength address_length = static_cast<SocketLength>(sizeof(address));
    if (::getsockname(
            probe.get(),
            reinterpret_cast<sockaddr*>(&address),
            &address_length) != 0) {
        throw std::runtime_error("failed to inspect loopback port probe");
    }
    return ntohs(address.sin_port);
}

SocketOwner connect_with_retry(std::uint16_t port) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        SocketHandle raw = ::socket(AF_INET, SOCK_STREAM, 0);
        if (raw == kInvalidSocket) {
            throw std::runtime_error("failed to create test client socket");
        }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(port);
        if (::connect(
                raw,
                reinterpret_cast<const sockaddr*>(&address),
                static_cast<SocketLength>(sizeof(address))) == 0) {
            return SocketOwner(raw);
        }
        close_socket(raw);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    throw std::runtime_error("agent listener did not accept connections in time");
}

void send_one_byte_at_a_time(SocketHandle socket, std::string_view bytes) {
    for (const char byte : bytes) {
        const int sent = ::send(socket, &byte, 1, 0);
        if (sent != 1) {
            throw std::runtime_error("partial-auth test send failed");
        }
    }
}

void stop_waiting_after_5_s(SocketHandle socket) {
#if defined(_WIN32)
    const DWORD timeout = 5000;
#else
    const timeval timeout{5, 0};
#endif
    ::setsockopt(
        socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
}

void close_sending_side(SocketHandle socket) {
#if defined(_WIN32)
    ::shutdown(socket, SD_SEND);
#else
    ::shutdown(socket, SHUT_WR);
#endif
}

std::string receive_line(SocketHandle socket) {
    stop_waiting_after_5_s(socket);
    std::string result;
    std::array<char, 128U> buffer{};
    while (result.find('\n') == std::string::npos) {
        const int received = ::recv(
            socket,
            buffer.data(),
            static_cast<int>(buffer.size()),
            0);
        if (received <= 0) {
            throw std::runtime_error("test client did not receive a complete line");
        }
        result.append(buffer.data(), static_cast<std::size_t>(received));
    }
    return result;
}

void expect(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

void test_partial_auth_and_orderly_close() {
    const std::uint16_t port = reserve_loopback_port();
    marrow::editor::shell::AgentSocketServer server;
    expect(server.start(static_cast<int>(port), "split-token"),
           "server should start once");
    {
        SocketOwner client = connect_with_retry(port);
        send_one_byte_at_a_time(client.get(), "split-token\n");
        const std::string response = receive_line(client.get());
        expect(response.find("authenticated") != std::string::npos,
               "partial token should authenticate without changing framing");
    }
    server.stop();
    expect(!server.is_running(), "server should stop after orderly client close");
}

void test_unauthorized_client_is_rejected() {
    const std::uint16_t port = reserve_loopback_port();
    marrow::editor::shell::AgentSocketServer server;
    expect(server.start(static_cast<int>(port), "expected-token"),
           "server should start for unauthorized test");
    {
        SocketOwner client = connect_with_retry(port);
        send_one_byte_at_a_time(client.get(), "wrong-token\n");
        const std::string response = receive_line(client.get());
        expect(response.find("Unauthorized") != std::string::npos,
               "wrong token should preserve the existing authentication error");
    }
    server.stop();
}

void test_repeated_start_stop() {
    marrow::editor::shell::AgentSocketServer server;
    for (int iteration = 0; iteration < 20; ++iteration) {
        const std::uint16_t port = reserve_loopback_port();
        expect(server.start(static_cast<int>(port)),
               "each repeated lifecycle should start");
        SocketOwner client = connect_with_retry(port);
        server.stop();
        expect(!server.is_running(), "each repeated lifecycle should stop");
    }
}

void test_restart_discards_stale_requests() {
    // A command that arrives just before stop() must not be executed by a
    // later session: start() begins from empty request/response queues.
    marrow::editor::EditorSession session;
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{session, control};

    marrow::editor::shell::AgentSocketServer server;
    const std::uint16_t port = reserve_loopback_port();
    expect(server.start(static_cast<int>(port)), "zombie test server should start");
    {
        SocketOwner client = connect_with_retry(port);
        const std::string_view command = "{\"op\":\"agent.pause\"}\n";
        const int sent = ::send(
            client.get(),
            command.data(),
            static_cast<int>(command.size()),
            0);
        expect(
            sent == static_cast<int>(command.size()),
            "zombie test send should complete");
        // Give the listener time to park the request before stopping.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        server.stop();
    }
    expect(!server.is_running(), "zombie test server should stop");

    const std::uint16_t second_port = reserve_loopback_port();
    expect(
        server.start(static_cast<int>(second_port)),
        "zombie test server should restart");
    const std::size_t drained = server.drain_commands(context);
    server.stop();

    expect(drained == 0U, "restart must not execute commands from a previous session");
    expect(!control.paused, "a stale command must not mutate agent control state");
}

void send_text(SocketHandle socket, std::string_view text) {
    while (!text.empty()) {
        const auto sent = ::send(socket, text.data(), static_cast<int>(text.size()), 0);
        expect(sent > 0, "test client send failed");
        text.remove_prefix(static_cast<std::size_t>(sent));
    }
}

/// @brief All the server sends until it closes the connection.
std::string receive_until_closed(SocketHandle socket) {
    stop_waiting_after_5_s(socket);
    std::string result;
    std::array<char, 256U> buffer{};
    for (;;) {
        const auto received =
            ::recv(socket, buffer.data(), static_cast<int>(buffer.size()), 0);
        expect(received >= 0, "the server should close the connection");
        if (received == 0) {
            return result;
        }
        result.append(buffer.data(), static_cast<std::size_t>(received));
    }
}

void expect_one_parse_error(const std::string& response) {
    expect(
        response.find("-32700") != std::string::npos && !response.empty() &&
            response.find('\n') == response.size() - 1U,
        "one parse-error line and nothing else: " + response);
}

/// @brief Sends one command and answers it on this thread, as the editor's frame does.
std::string ask(
    marrow::editor::shell::AgentSocketServer& server,
    marrow::editor::AgentCommandContext& context,
    SocketHandle socket,
    std::string_view command) {
    send_text(socket, std::string(command) + "\n");
    for (int attempt = 0; attempt < 1000 && server.drain_commands(context) == 0U; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return receive_line(socket);
}

void test_unparsable_line_closes_the_connection() {
    marrow::editor::EditorSession session;
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{session, control};
    marrow::editor::shell::AgentSocketServer server;
    const std::uint16_t port = reserve_loopback_port();
    expect(server.start(static_cast<int>(port)), "parse-error test server should start");
    {
        // What a browser sends when a web page posts to this port.
        SocketOwner client = connect_with_retry(port);
        send_text(client.get(), "POST / HTTP/1.1\r\nHost: x\r\n\r\n{\"op\":\"agent.pause\"}\n");
        expect_one_parse_error(receive_until_closed(client.get()));
        // A command that got through would be waiting for the editor's next frame.
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        expect(server.drain_commands(context) == 0U, "the body should not become a command");
        expect(!control.paused, "the body should not run");
    }
    {
        SocketOwner client = connect_with_retry(port);
        send_text(client.get(), std::string(100000U, '[') + "\n");
        expect_one_parse_error(receive_until_closed(client.get()));
    }
    {
        SocketOwner client = connect_with_retry(port);
        const std::string response =
            ask(server, context, client.get(), "{\"op\":\"agent.pause\"}");
        expect(
            response.find("\"ok\":true") != std::string::npos && control.paused,
            "the next client should be answered: " + response);
    }
    server.stop();
}

void test_command_nobody_took_is_withdrawn() {
    marrow::editor::EditorSession session;
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{session, control};
    marrow::editor::shell::AgentSocketServer server(std::chrono::milliseconds(250));
    const std::uint16_t port = reserve_loopback_port();
    expect(server.start(static_cast<int>(port)), "busy test server should start");
    SocketOwner client = connect_with_retry(port);
    send_text(client.get(), "{\"id\":\"1\",\"op\":\"agent.pause\"}\n");
    const std::string response = receive_line(client.get());
    expect(
        response.find("\"code\":\"editor_busy\"") != std::string::npos &&
            response.find("\"id\":\"1\"") != std::string::npos,
        "the client should be told: " + response);
    expect(server.drain_commands(context) == 0U && !control.paused, "the command should not run");

    // The editor has this one long before it is done. To call it withdrawn would be a lie.
    std::string batch = "{\"op\":\"batch\",\"args\":{\"commands\":[";
    for (int index = 0; index < 200; ++index) {
        batch += (index == 0 ? "" : ",") +
            ("{\"op\":\"animation.set_duration\",\"args\":{\"animation\":\"idle\",\"duration\":" +
             std::to_string(2 + index) + "}}");
    }
    expect(
        static_cast<bool>(session.open("assets/fixtures/player_idle.marrow")),
        "the fixture should open");
    const std::string done = ask(server, context, client.get(), batch + "]}}");
    expect(
        done.find("\"ok\":true") != std::string::npos,
        "the batch should apply: " + done.substr(0U, 300U));
    server.stop();
}

void test_command_of_a_client_that_left_does_not_run() {
    marrow::editor::EditorSession session;
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{session, control};
    marrow::editor::shell::AgentSocketServer server;
    const std::uint16_t port = reserve_loopback_port();
    expect(server.start(static_cast<int>(port)), "server should start");
    const auto let_the_server_see_it = [] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    };
    const auto send_pause_and_leave = [&] {
        {
            SocketOwner client = connect_with_retry(port);
            send_text(client.get(), "{\"op\":\"agent.pause\"}\n");
            let_the_server_see_it();
        }
        let_the_server_see_it();
    };
    {
        // The server reads from one client at a time.
        SocketOwner first = connect_with_retry(port);
        let_the_server_see_it();
        send_pause_and_leave();
    }
    send_pause_and_leave();
    {
        SocketOwner half = connect_with_retry(port);
        send_text(half.get(), "{\"op\":\"agent.pause\"}\n");
        close_sending_side(half.get());
        const std::string response = receive_line(half.get());
        expect(
            response.find("\"code\":\"connection_closed\"") != std::string::npos,
            "a client that still listens should be told: " + response);
    }
    SocketOwner next = connect_with_retry(port);
    const std::string response =
        ask(server, context, next.get(), "{\"op\":\"agent.permissions.describe\"}");
    expect(response.find("\"ok\":true") != std::string::npos, "the next client: " + response);
    expect(!control.paused, "nobody waits for these commands any more");
    server.stop();
}

void test_save_waits_for_a_review() {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() /
        ("marrow-agent-socket-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    expect(fs::create_directory(directory), "could not reserve " + directory.string());
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } const cleanup{directory};
    for (const char* name :
         {"player_idle.marrow", "player_idle.mskl", "player_idle.matl", "player_fixture.png"}) {
        fs::copy_file(fs::path("assets/fixtures") / name, directory / name);
    }
    const fs::path project = directory / "player_idle.marrow";
    const auto bytes = [&] {
        std::ifstream input(project, std::ios::binary);
        return std::string{
            std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    };
    const std::string before = bytes();

    marrow::editor::EditorSession session;
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{session, control};
    expect(static_cast<bool>(session.open(project)), "the copied project should open");
    marrow::editor::shell::AgentSocketServer server;
    const std::uint16_t port = reserve_loopback_port();
    expect(server.start(static_cast<int>(port)), "review test server should start");
    SocketOwner client = connect_with_retry(port);
    const std::string edited = ask(
        server, context, client.get(),
        "{\"op\":\"set_transform\",\"args\":{\"animation\":\"idle\",\"bone\":\"spine\","
        "\"channel\":\"rotate\",\"time\":0.25,\"angle\":40}}");
    expect(edited.find("\"ok\":true") != std::string::npos, "the edit should apply: " + edited);
    const std::string response = ask(server, context, client.get(), "{\"op\":\"save\"}");
    expect(
        response.find("\"review\":{") != std::string::npos &&
            control.review_queue.size() == 1U,
        "a save over the socket should wait for a review: " + response);
    expect(
        bytes() == before && !fs::exists(directory / ".marrow-backups"),
        "a save over the socket should write nothing");
    server.stop();
}

} // namespace

int main() {
    NetworkRuntime network;
    if (!network.available()) {
        std::cerr << "Agent socket tests: network runtime initialization failed\n";
        return 1;
    }

    try {
        test_partial_auth_and_orderly_close();
        std::cout << "PASS: partial auth and orderly close\n";
        test_unauthorized_client_is_rejected();
        std::cout << "PASS: unauthorized client rejection\n";
        test_repeated_start_stop();
        std::cout << "PASS: 20 repeated server lifecycles\n";
        test_restart_discards_stale_requests();
        std::cout << "PASS: restart discards stale requests\n";
        test_unparsable_line_closes_the_connection();
        std::cout << "PASS: an unparsable line closes the connection\n";
        test_command_nobody_took_is_withdrawn();
        std::cout << "PASS: a command that nobody took is withdrawn\n";
        test_command_of_a_client_that_left_does_not_run();
        std::cout << "PASS: a command of a client that left does not run\n";
        test_save_waits_for_a_review();
        std::cout << "PASS: a save waits for a review\n";
    } catch (const std::exception& exception) {
        std::cerr << "Agent socket tests failed: " << exception.what() << '\n';
        return 1;
    }

    std::cout << "Agent socket tests: 8 cases passed\n";
    return 0;
}
