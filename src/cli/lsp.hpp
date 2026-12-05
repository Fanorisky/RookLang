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
    // A patient server checks a change when settle() is called or a message needs the result,
    // so that the parameters of a call appear before a large project was compiled.
    explicit LanguageServer(std::function<void(const std::string&)> send, bool patient = false);
    ~LanguageServer();
    // Answers mistakes in a message with an error. Returns false after `exit`.
    bool receive(const std::string& message);
    // It gives up once `stop` says true, and goes on with the next call.
    void settle(std::function<bool()> stop = {});
    bool stopped() const;
};
} // namespace rook::cli
