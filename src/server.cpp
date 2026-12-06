#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>


int main(int argc, char** argv){
    
    struct sockaddr_in serverConnection;
    serverConnection.sin_family = AF_INET;
    serverConnection.sin_addr.s_addr = inet_addr("127.0.0.1");
    serverConnection.sin_port = htons(8888);

    int serverSocket = socket(AF_INET,SOCK_STREAM,0);
    if(bind(serverSocket, (struct sockaddr*)&serverConnection, sizeof(serverConnection)) == -1){
        //print error message
    }

    struct sockaddr_in clientConn;
    clientConn.sin_addr.s_addr = INADDR_ANY;

    //main server loop
    while(true){

    }
    
    
    
    
    
    
    
    
    
    
    
    return 0;
}