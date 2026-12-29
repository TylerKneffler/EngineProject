#include "Core/Components/Animation/FaceReceiver.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")

namespace Engine::Components::FaceCapture
{
const std::vector<App> Apps { { "Live Link Face", 11111 }, { "iFacialMocap", 49983 }, { "VMC protocol", 39539 } };

bool Receiver::Start(const Options& options, std::string& error)
{
    Stop();
    if (options.port < 1024 || options.port > 65535) { error = "The port is from 1024 to 65535."; return false; }
    sockaddr_in own {}, phone {};
    own.sin_family = AF_INET;
    own.sin_port = htons(static_cast<u_short>(options.port));
    if (!options.address.empty() && inet_pton(AF_INET, options.address.c_str(), &own.sin_addr) != 1) { error = "'" + options.address + "' is not an address like 192.168.1.20."; return false; }
    if (!options.phone.empty() && inet_pton(AF_INET, options.phone.c_str(), &phone.sin_addr) != 1) { error = "'" + options.phone + "' is not an address like 192.168.1.20."; return false; }
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data)) { error = "Windows has no network to listen on."; return false; }
    const SOCKET made = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    u_long waits = 1;
    if (made == INVALID_SOCKET || ioctlsocket(made, FIONBIO, &waits) || bind(made, reinterpret_cast<const sockaddr*>(&own), sizeof(own)))
    {
        const int code = WSAGetLastError();
        if (made != INVALID_SOCKET) closesocket(made);
        WSACleanup();
        error = "Port " + std::to_string(options.port) + (code == WSAEADDRINUSE || code == WSAEACCES ? " is used by another program." :
            code == WSAEADDRNOTAVAIL ? " cannot be opened: this computer does not have the address " + options.address + "." : " cannot be opened (error " + std::to_string(code) + ").");
        return false;
    }
    m_socket = made;
    m_options = options;
    m_started = std::chrono::steady_clock::now();
    m_frame = {};
    m_polled = 0.;
    m_count = m_unknown = 0;
    m_sender.clear();
    Ask();
    return true;
}

void Receiver::Stop()
{
    if (!Listening()) return;
    closesocket(static_cast<SOCKET>(m_socket));
    WSACleanup();
    m_socket = ~std::uintptr_t{};
}

double Receiver::Now() const { return Listening() ? std::chrono::duration<double>(std::chrono::steady_clock::now() - m_started).count() : 0.; }

// iFacialMocap's word to begin; it is from the app's own guide for developers.
void Receiver::Ask()
{
    m_asked = std::chrono::steady_clock::now();
    if (m_options.phone.empty()) return;
    static constexpr char Begin[] = "iFacialMocap_sahuasouryya9218sauhuiayeta91555dy3719";
    sockaddr_in phone {};
    phone.sin_family = AF_INET;
    phone.sin_port = htons(49983);
    inet_pton(AF_INET, m_options.phone.c_str(), &phone.sin_addr);
    sendto(static_cast<SOCKET>(m_socket), Begin, sizeof(Begin) - 1, 0, reinterpret_cast<const sockaddr*>(&phone), sizeof(phone));
}

std::vector<Frame> Receiver::Poll()
{
    std::vector<Frame> frames;
    if (!Listening()) return frames;
    char packet[8192];
    // Bounded: a flood of packets must not hold up the frame.
    for (int i = 0; i < 512; ++i)
    {
        sockaddr_in from {};
        int size = sizeof(from);
        const int read = recvfrom(static_cast<SOCKET>(m_socket), packet, sizeof(packet), 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (read < 0)
        {
            // An earlier send that nobody took, or a packet that is too large, is no end.
            const int code = WSAGetLastError();
            if (code == WSAECONNRESET || code == WSAEMSGSIZE) continue;
            break;
        }
        const Packet kind = ReadPacket(std::string_view(packet, static_cast<size_t>(read)), m_frame);
        m_unknown += kind == Packet::None;
        if (kind != Packet::Complete) continue;
        char text[INET_ADDRSTRLEN] {};
        if (inet_ntop(AF_INET, &from.sin_addr, text, sizeof(text))) m_sender = text;
        frames.push_back(m_frame);
    }
    // Those that waited together came one after the other since the last time.
    const double now = Now();
    for (size_t i = 0; i < frames.size(); ++i) frames[i].time = m_polled + (now - m_polled) * static_cast<double>(i + 1) / static_cast<double>(frames.size());
    m_polled = now;
    m_count += frames.size();
    // Asked again until the phone answers, and when it went silent.
    if (!frames.empty()) m_asked = std::chrono::steady_clock::now();
    else if (std::chrono::steady_clock::now() - m_asked > std::chrono::seconds(2)) Ask();
    return frames;
}
}
