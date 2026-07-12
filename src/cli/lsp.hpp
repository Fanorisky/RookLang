#pragma once
#include <functional>
#include <memory>
#include <string>

namespace rook::cli {
// The editor features of the Language Server Protocol without a transport. The website of Castrel
// uses it inside a browser.
class LanguageServer {
    struct State;
    std::unique_ptr<State> state;

  public:
    // `send` gets one JSON message at a time.
    explicit LanguageServer(std::function<void(const std::string&)> send);
    ~LanguageServer();
    // Answers mistakes in a message with an error. Returns false after `exit`.
    bool receive(const std::string& message);
    bool stopped() const;
};
} // namespace rook::cli
