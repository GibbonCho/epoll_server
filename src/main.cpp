#include "EpollTCPServer.h"

int main()
{
    EpollTCPServer server(8080);
    server.start();
    
    return 0;
}
