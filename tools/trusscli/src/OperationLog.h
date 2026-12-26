#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>

// Interfaces install their diagnostic sink; an operation temporarily captures
// resolver messages for its result and progress callback.
namespace projectOps {
// Output/ErrorOutput are ordered byte chunks, including their own newlines;
// the other kinds are complete messages presented by the caller.
enum class MessageKind { Log, Warning, Diagnostic, Output, ErrorOutput };
using DiagnosticCallback = std::function<void(const std::string&, MessageKind)>;
inline thread_local DiagnosticCallback diagnosticCallback;
inline thread_local std::shared_ptr<std::set<std::string>> diagnosticKeys;
class ScopedDiagnostics {
public:
    explicit ScopedDiagnostics(DiagnosticCallback callback)
        : previous_(std::move(diagnosticCallback)), previousKeys_(diagnosticKeys) {
        if (!diagnosticKeys) diagnosticKeys = std::make_shared<std::set<std::string>>();
        diagnosticCallback = std::move(callback);
    }
    ~ScopedDiagnostics() {
        diagnosticCallback = std::move(previous_);
        diagnosticKeys = std::move(previousKeys_);
    }
    ScopedDiagnostics(const ScopedDiagnostics&) = delete;
    ScopedDiagnostics& operator=(const ScopedDiagnostics&) = delete;
private:
    DiagnosticCallback previous_;
    std::shared_ptr<std::set<std::string>> previousKeys_;
};
inline void diagnostic(const std::string& message, MessageKind kind = MessageKind::Log) {
    if (diagnosticCallback) diagnosticCallback(message, kind);
}
// Nested operations share the command's keys; a new outer scope starts fresh.
inline void diagnosticOnce(const std::string& key, const std::string& message, MessageKind kind) {
    if (diagnosticCallback && (!diagnosticKeys || diagnosticKeys->insert(key).second))
        diagnostic(message, kind);
}
}
