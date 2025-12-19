#include <cstdint>
#include <unordered_map>
#include <string>
#include <optional>

constexpr size_t MAX_CONN = 32;
constexpr size_t MAX_EVENTS = 64;
constexpr size_t BUF_SIZE = 128;

using namespace std;

struct ClientStat
{
    size_t recvLen{0};
    size_t sendLen{0};
};

class EpollTCPServer
{
    public: 
        explicit EpollTCPServer(uint16_t port) : m_port(port), m_listenFD(-1), m_epollFD(-1), m_running(false)
        {

        }

        ~EpollTCPServer()
        {
            stop();
        }

        void start();
        void stop();

        string lastError() {return m_lastErr;}
        bool isRunning() {return m_running;}

    private:
        uint16_t m_port;
        int m_listenFD;
        int m_epollFD;
        bool m_running;
        string m_lastErr;
        unordered_map<int, ClientStat> m_clients;

        void logError(const string& title, int fd = -1);
        void printMsg(const string& title, optional<string> data = nullopt);
        
        bool setNonBlocking(int fd);

        void eventLoop();
        void acceptClient();
        void closeClient(int fd);
        void readFromClient(int fd);
        void sendToClient(int fd, const string& data);

        string removeCLRF(const string& data);
        void parseCommand(int fd, const string& data);
        string getServerLocalTime();
};
