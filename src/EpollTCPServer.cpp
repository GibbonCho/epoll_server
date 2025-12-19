#include "EpollTCPServer.h"

#include <sys/socket.h>
#include <sys/epoll.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <unistd.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <vector>
#include <regex>

void EpollTCPServer::logError(const string& title, int fd)
{
    string errMsg = "Error: " + title + ". Description: " + strerror(errno) + ".";
    if(fd != -1)
    {
        errMsg += " Socket FD: " + to_string(fd) + ".";
    }
    m_lastErr = errMsg;
    printMsg(errMsg);
}

void EpollTCPServer::printMsg(const string& title, optional<string> data)
{
    string fullMsg = title;
    if(data.has_value())
    {
        fullMsg += ": ";
        fullMsg += *data;
    }
    fullMsg += ".";
    cout << fullMsg << endl;
}

bool EpollTCPServer::setNonBlocking(int fd)
{
    int curr_flags = fcntl(fd, F_GETFL);
    if(curr_flags == -1)
    {
        logError("getting current flags failed", fd);
        return false;
    }
    if(fcntl(fd, F_SETFL, curr_flags | O_NONBLOCK) == -1)
    {
        logError("set non-blocking flag failed", fd);
        return false;
    }
    return true;
}

void EpollTCPServer::start()
{
    // Create listen socket
    m_listenFD = ::socket(AF_INET, SOCK_STREAM, 0);
    if(m_listenFD == -1)
    {
        logError("creating listen socket failed");
        return;
    }

    // Set fast reuse option
    int opt = 1;
    if(::setsockopt(m_listenFD, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == -1)
    {
        logError("setting fast-reuse option failed", m_listenFD);
        ::close(m_listenFD);
        return;
    }

    // Bind
    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(m_port);
    server_addr.sin_addr.s_addr = INADDR_ANY;
    if(::bind(m_listenFD, reinterpret_cast<sockaddr*>(&server_addr), sizeof(server_addr)) == -1)
    {
        logError("binding failed", m_listenFD);
        ::close(m_listenFD);
        return;
    }

    // Listen
    if(::listen(m_listenFD, MAX_CONN) == -1)
    {
        logError("start listening failed", m_listenFD);
        ::close(m_listenFD);
        return;
    } 

    // Non-blocking
    if (!setNonBlocking(m_listenFD))
    {
        ::close(m_listenFD);
        return;
    }

    // Create epoll
    m_epollFD = ::epoll_create1(0);
    if (m_epollFD == -1)
    {
        logError("create epoll failed");
        ::close(m_listenFD);
        return;
    }

    epoll_event epoll_ev{};
    epoll_ev.events = EPOLLIN;
    epoll_ev.data.fd = m_listenFD;
    if (::epoll_ctl(m_epollFD, EPOLL_CTL_ADD, m_listenFD, &epoll_ev) == -1)
    {
        logError("add listen socket (FD: " + to_string(m_listenFD) + ") to epoll (FD: " + to_string(m_epollFD) + ") failed");
        ::close(m_epollFD);
        ::close(m_listenFD);
        return;
    }
    
    printMsg("Server started on port", to_string(m_port));
    m_running = true;
    eventLoop();
}

void EpollTCPServer::eventLoop()
{
    vector<epoll_event> events(MAX_EVENTS);

    while(m_running)
    {
        int n = ::epoll_wait(m_epollFD, events.data(), MAX_EVENTS, -1);
        if(n == -1)
        {
            if(errno == EINTR)
            {
                continue;
            }
            logError("epoll_wait failed", m_epollFD);
            break;
        }

        for(int i=0; i<n; ++i)
        {
            int client_fd = events[i].data.fd;
            uint32_t ev = events[i].events;

            if(client_fd == m_listenFD)
            {
                acceptClient();
            }
            else
            {
                if(ev & (EPOLLERR | EPOLLHUP))
                {
                    logError("epoll error or hangup detected", client_fd);
                    closeClient(client_fd);
                }
                else
                {
                    if(ev & EPOLLIN)
                    {
                        readFromClient(client_fd);
                    }
                }
            }
        }
    }

    stop();
}

void EpollTCPServer::acceptClient()
{
    while(true)
    {
        sockaddr_in clientAddr{};
        socklen_t len = sizeof(clientAddr);
        
        int clientFD = ::accept(m_listenFD, reinterpret_cast<sockaddr*>(&clientAddr), &len);
        if(clientFD == -1)
        {
            if(errno == EAGAIN || errno == EWOULDBLOCK)
            {
                break;
            }
            logError("accept new connection failed", m_listenFD);
            break;
        }

        if(!setNonBlocking(clientFD))
        {
            ::close(clientFD);
            break;
        }

        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = clientFD;
        if(::epoll_ctl(m_epollFD, EPOLL_CTL_ADD, clientFD, &ev) == -1)
        {
            logError("add client socket (FD: " + to_string(clientFD) + ") to epoll (FD: " + to_string(m_epollFD) + ") failed");
            ::close(clientFD);
            continue;
        }

        m_clients.emplace(clientFD, ClientStat{});
        printMsg("Client [" + to_string(clientFD) + "] connected");
    }
}

void EpollTCPServer::closeClient(int fd)
{
    ::epoll_ctl(m_epollFD, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    m_clients.erase(fd);
}

void EpollTCPServer::readFromClient(int fd)
{
    auto it = m_clients.find(fd);
    if(it == m_clients.end())
    {
        return;
    }

    char buf[BUF_SIZE + 1];
    string recvStr = "";

    while(true)
    {
        ssize_t readResult = ::read(fd, buf, BUF_SIZE);
        if(readResult == -1)
        {
            if(errno == EAGAIN || errno == EWOULDBLOCK)
            {
                break;
            }
            else
            {
                logError("read data from client [" + to_string(fd) + "] failed", fd);
                closeClient(fd);
                return;
            }
        }
        else if(readResult == 0)
        {
            printMsg("Client [" + to_string(fd) + "] disconnected");
            closeClient(fd); 
            return;
        }
        else
        {
            recvStr.append(buf, static_cast<size_t>(readResult));
        }
    }

    if(!recvStr.empty())
    {
        it->second.recvLen += recvStr.size();
        printMsg("Received message from client [" + to_string(fd) + "]", "\"" + removeCLRF(recvStr) + "\"");
        parseCommand(fd, recvStr);
        //sendToClient(fd, recvStr);
    }
}

void EpollTCPServer::sendToClient(int fd, const string& data)
{
    auto it = m_clients.find(fd);
    if(it == m_clients.end())
    {
        return;
    }

    string needToSend = data;
    while(!needToSend.empty())
    {
        ssize_t sendResult = ::write(fd, needToSend.data(), needToSend.size());
        if(sendResult == -1)
        {
            if(errno == EAGAIN || errno == EWOULDBLOCK)
            {
                break;
            }
            else
            {
                logError("send data to client [" + to_string(fd) + "] failed", fd);
                closeClient(fd);
                return;
            }
        }
        else if(sendResult > 0)
        {
            it->second.sendLen += sendResult;
            needToSend.erase(0, static_cast<size_t>(sendResult));
        }
    }
}

void EpollTCPServer::stop()
{
    if(!m_running)
    {
        return;
    }
    m_running = false;

    for(auto& [fd, _]: m_clients)
    {
        ::close(fd);
    }
    m_clients.clear();
    
    if(m_listenFD != -1)
    {
        ::close(m_listenFD);
        m_listenFD = -1;
    }

    if(m_epollFD != -1)
    {
        ::close(m_epollFD);
        m_epollFD = -1;
    }

    printMsg("Server stopped");
}

string EpollTCPServer::removeCLRF(const string& data)
{
    if(data.empty())
    {
        return "";
    }
    return regex_replace(data, regex("\r\n$"), "");
}

void EpollTCPServer::parseCommand(int fd, const string& data)
{
    auto it = m_clients.find(fd);
    if(data.empty() || it == m_clients.end())
    {
        return;
    }

    string answer = data; // echo default
    if(data[0] == '/')
    {
        string cmd = removeCLRF(data);
        if(cmd == "/stat")
        {
            answer = "Client id: " + to_string(fd) + "\r\n";
            answer += "You send: " + to_string(it->second.recvLen) + "\r\n";
            answer += "You received: " + to_string(it->second.sendLen) + "\r\n";
        }
        else if(cmd == "/time")
        {
            answer = getServerLocalTime() + "\r\n";
        }
        else if(cmd == "/shutdown")
        {
            stop();
            return;
        }
    }

    sendToClient(fd, answer);
}

string EpollTCPServer::getServerLocalTime()
{
    time_t now = time(nullptr);
    std::tm t = *std::localtime(&now);
    char buf[20];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &t);
    buf[19] = '\0';
    return buf;
}