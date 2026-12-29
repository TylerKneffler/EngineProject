#pragma once

#include "Core/Components/Animation/FaceCapture.h"
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine::Components::FaceCapture
{
// The apps that were thought of, with the port each one sends to by default.
struct App { const char* name; int port; };
extern const std::vector<App> Apps;

// Listens for a phone's face packets (UDP), and only between Start and Stop.
class Receiver
{
public:
    struct Options
    {
        int port = 11111;
        std::string address;            // of this computer, to listen on that one only; empty: all
        // iFacialMocap sends only to who asks it: the phone's address. Empty: nothing is sent.
        std::string phone;
    };
    Receiver() = default;
    ~Receiver() { Stop(); }
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;

    bool Start(const Options& options, std::string& error);
    void Stop();
    bool Listening() const { return m_socket != ~std::uintptr_t{}; }
    // Every frame that came since the last call, in seconds since Start. Never waits.
    std::vector<Frame> Poll();
    double Now() const;                 // seconds since Start
    size_t FrameCount() const { return m_count; }
    size_t Unknown() const { return m_unknown; } // packets of no known kind
    const std::string& Sender() const { return m_sender; }
    const Options& Listened() const { return m_options; }

private:
    void Ask();
    std::uintptr_t m_socket = ~std::uintptr_t{};
    Options m_options;
    std::chrono::steady_clock::time_point m_started, m_asked;
    Frame m_frame;                      // shapes that come one by one gather here
    double m_polled = 0.;
    size_t m_count = 0, m_unknown = 0;
    std::string m_sender;
};
}
