#pragma once
#include "core/Lsp.hpp"
#include "core/Proc.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <unistd.h>

// A language server for the tests to talk to: the real one, or this program itself.
namespace core = naomi::core;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

// Something running, and what it has said so far.
struct Watched {
    std::mutex lock;
    std::condition_variable rung;
    int news = 0;
    std::unique_ptr<core::Lsp> lsp;

    Watched(core::Command c, std::chrono::milliseconds patience, const std::string& folder = "/tmp") {
        lsp = std::make_unique<core::Lsp>(std::move(c), folder, [this] {
            const std::lock_guard hold(lock);
            ++news;
            rung.notify_all();
        }, patience);
    }
    static core::Command fake(const std::string& mode) {
        core::Command c;
        c.args = {"/proc/" + std::to_string(::getpid()) + "/exe", "--server", mode};
        return c;
    }
    explicit Watched(const std::string& mode, std::chrono::milliseconds patience = 10s) : Watched(fake(mode), patience) {}

    // Until one about this version comes, or it has ended.
    std::optional<core::Lsp::Found> about(int version, std::chrono::milliseconds most = 10s) {
        const auto until = Clock::now() + most;
        while (Clock::now() < until) {
            for (auto& f : lsp->found()) if (f.version == version) return std::move(f);
            if (lsp->ended()) return std::nullopt;
            std::unique_lock hold(lock);
            const int had = news;
            rung.wait_until(hold, std::min(until, Clock::now() + 50ms), [&] { return news != had; });
        }
        return std::nullopt;
    }
    // Until the question with that id is answered.
    std::optional<core::Lsp::Answer> answer(int id, std::chrono::milliseconds most = 10s) {
        const auto until = Clock::now() + most;
        while (Clock::now() < until) {
            for (auto& a : lsp->answers()) { ++answered; if (a.id == id) return std::move(a); }
            if (lsp->ended()) return std::nullopt;
            std::unique_lock hold(lock);
            const int had = news;
            rung.wait_until(hold, std::min(until, Clock::now() + 50ms), [&] { return news != had; });
        }
        return std::nullopt;
    }
    int answered = 0;
    bool indexed(std::chrono::milliseconds most = 60s) {
        for (const auto until = Clock::now() + most; Clock::now() < until && !lsp->index().done && !lsp->ended();) std::this_thread::sleep_for(5ms);
        return lsp->index().done;
    }
    std::optional<core::Lsp::Ended> end(std::chrono::milliseconds most = 10s) {
        for (const auto until = Clock::now() + most; Clock::now() < until && !lsp->ended();) std::this_thread::sleep_for(5ms);
        return lsp->ended();
    }
};
