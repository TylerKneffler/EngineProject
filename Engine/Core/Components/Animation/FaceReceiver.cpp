#include "Core/Components/Animation/FaceReceiver.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace Engine::Components::FaceCapture
{
namespace
{
// The few places where Windows' sockets differ from everyone else's.
#ifdef _WIN32
bool StartNetwork() { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data) == 0; }
void EndNetwork() { WSACleanup(); }
int NetworkError() { return WSAGetLastError(); }
bool DoNotWait(SOCKET made) { u_long on = 1; return ioctlsocket(made, FIONBIO, &on) == 0; }
void CloseSocket(SOCKET made) { closesocket(made); }
using Length = int;
constexpr int Whole = 0;    // a packet too long is an error already
constexpr int InUse = WSAEADDRINUSE, NoAccess = WSAEACCES, NoSuchAddress = WSAEADDRNOTAVAIL, Reset = WSAECONNRESET, TooLarge = WSAEMSGSIZE;
#else
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
bool StartNetwork() { return true; }
void EndNetwork() {}
int NetworkError() { return errno; }
bool DoNotWait(SOCKET made) { return fcntl(made, F_SETFL, fcntl(made, F_GETFL, 0) | O_NONBLOCK) == 0; }
void CloseSocket(SOCKET made) { close(made); }
using Length = socklen_t;
constexpr int Whole = MSG_TRUNC;    // says how long the packet was, not how much of it there was room for
constexpr int InUse = EADDRINUSE, NoAccess = EACCES, NoSuchAddress = EADDRNOTAVAIL, Reset = ECONNREFUSED, TooLarge = EMSGSIZE;
#endif
}

const std::vector<App> Apps { { "Live Link Face", 11111 }, { "iFacialMocap", 49983 }, { "VMC protocol", 39539 } };

bool Receiver::Start(const Options& options, std::string& error)
{
    Stop();
    if (options.port < 1024 || options.port > 65535) { error = "The port is from 1024 to 65535."; return false; }
    sockaddr_in own {}, phone {};
    own.sin_family = AF_INET;
    own.sin_port = htons(static_cast<uint16_t>(options.port));
    if (!options.address.empty() && inet_pton(AF_INET, options.address.c_str(), &own.sin_addr) != 1) { error = "'" + options.address + "' is not an address like 192.168.1.20."; return false; }
    if (!options.phone.empty() && inet_pton(AF_INET, options.phone.c_str(), &phone.sin_addr) != 1) { error = "'" + options.phone + "' is not an address like 192.168.1.20."; return false; }
    if (!StartNetwork()) { error = "There is no network to listen on."; return false; }
    const SOCKET made = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (made == INVALID_SOCKET || !DoNotWait(made) || bind(made, reinterpret_cast<const sockaddr*>(&own), sizeof(own)))
    {
        const int code = NetworkError();
        if (made != INVALID_SOCKET) CloseSocket(made);
        EndNetwork();
        error = "Port " + std::to_string(options.port) + (code == InUse || code == NoAccess ? " is used by another program." :
            code == NoSuchAddress ? " cannot be opened: this computer does not have the address " + options.address + "." : " cannot be opened (error " + std::to_string(code) + ").");
        return false;
    }
    m_socket = static_cast<std::uintptr_t>(made);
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
    CloseSocket(static_cast<SOCKET>(m_socket));
    EndNetwork();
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
        Length size = sizeof(from);
        const auto read = recvfrom(static_cast<SOCKET>(m_socket), packet, sizeof(packet), Whole, reinterpret_cast<sockaddr*>(&from), &size);
        if (read < 0)
        {
            // An earlier send that nobody took, or a packet that is too large, is no end.
            const int code = NetworkError();
            if (code == Reset || code == TooLarge) continue;
            break;
        }
        if (static_cast<size_t>(read) > sizeof(packet)) continue;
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
