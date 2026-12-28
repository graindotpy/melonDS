/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

#ifndef SOCKETCOMPAT_H
#define SOCKETCOMPAT_H

// Project PM's bridge is written against Winsock. Off Windows, this maps the
// few calls it uses onto POSIX sockets, so the bridge also builds (and can be
// tested) on Linux and macOS. Include it instead of the Winsock headers.

#ifdef _WIN32

#include <winsock2.h>
#include <ws2tcpip.h>

#else

#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <ctime>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

typedef int SOCKET;
typedef int BOOL;
typedef melonDS::u32 DWORD;
struct WSADATA {};

constexpr SOCKET INVALID_SOCKET = -1;
constexpr int SOCKET_ERROR = -1;
constexpr int WSAEWOULDBLOCK = EWOULDBLOCK;
#ifndef TRUE
#define TRUE 1
#endif
#ifndef MAKEWORD
#define MAKEWORD(a, b) (((b) << 8) | (a))
#endif

inline int WSAStartup(int, WSADATA*)
{
    // Winsock reports a dead peer as an error; don't let it kill us here
    signal(SIGPIPE, SIG_IGN);
    return 0;
}

inline int WSAGetLastError()
{
    // Winsock uses one code for "would block" and "connect in progress"
    return (errno == EAGAIN || errno == EINPROGRESS) ? WSAEWOULDBLOCK : errno;
}

inline int closesocket(SOCKET s) { return ::close(s); }

inline int ioctlsocket(SOCKET s, unsigned long request, u_long* arg)
{
    int value = (int)*arg;
    return ::ioctl(s, request, &value);
}

inline melonDS::u32 GetTickCount()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (melonDS::u32)(ts.tv_sec * 1000ull + ts.tv_nsec / 1000000);
}

inline BOOL GetComputerNameA(char* name, DWORD* size)
{
    if (gethostname(name, *size) != 0) return 0;
    name[*size - 1] = 0;
    *size = (DWORD)strlen(name);
    return 1;
}

#endif

#endif // SOCKETCOMPAT_H
