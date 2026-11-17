#pragma once
#include <iostream>
#include <cstring>
#include <unistd.h>  
#include <arpa/inet.h>  
#include <sys/socket.h>  
#include <errno.h>  
#include <thread>
#include <chrono>  
#include <stdint.h>
#include <string.h>
#define SOCKETMAXLEN 1024
class TcpClient {  
public:  
    TcpClient(const std::string& server_ip, int server_port)  
        : server_ip_(server_ip), server_port_(server_port), sockfd_(-1) {}  

    ~TcpClient() {  
        if (sockfd_ != -1) {  
            close(sockfd_);  
        }  
    }  

    void connectToServer() {  
        while (true) {  
            sockfd_ = socket(AF_INET, SOCK_STREAM, 0);  
            if (sockfd_ < 0) {  
                std::cerr << "Socket creation failed: " << strerror(errno) << std::endl;  
                return;  
            }  

            sockaddr_in server_addr;  
            std::memset(&server_addr, 0, sizeof(server_addr));  
            server_addr.sin_family = AF_INET;  
            server_addr.sin_port = htons(server_port_);  
            if (inet_pton(AF_INET, server_ip_.c_str(), &server_addr.sin_addr) <= 0) {  
                std::cerr << "Invalid address: " << server_ip_ << std::endl;  
                close(sockfd_);  
                return;  
            }  

            // 鐏忔繆鐦潻鐐村复閸掔増婀囬崝鈥虫珤
            if (connect(sockfd_, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {  
                std::cerr << "Connection failed: " << strerror(errno) << std::endl;  
                close(sockfd_);  
                std::cout << "Retrying in 2 seconds..." << std::endl;
                std::this_thread::sleep_for(std::chrono::seconds(2)); // 缁涘绶  5 缁夋帒鎮楅柌宥堢槸
                continue; // 缂佈呯敾闁插秷鐦潻鐐村复
            }  

            std::cout << "Connected to server: " << server_ip_ << ":" << server_port_ << std::endl;  
            break; // 鏉╃偞甯撮幋鎰閿涘矂锟斤拷閸戝搫鎯婇悳锟
        }  
    }  

    int sendMessage(const uint8_t* buf,int size) {
        int ret=0;
        while(true)
        {
            if (sockfd_ != -1) {  
                ret=send(sockfd_, buf, size, 0);
            }
            if ( ret<= 0)
            {
                if (0==ret)
                {
                    return ret;
                }
                else if (errno==EINTR||errno==EWOULDBLOCK||errno==EAGAIN)
                {
                    continue;
                }
                else if (-1==ret&&errno==ECONNRESET)
                {
                    return 0;
                }
                printf("command_action: Server Recieve Data Failed! ret=%d,errno=%d(%s)\n",ret,errno,strerror(errno));
            }
            break;
        }
        return ret;
    }  

    int receiveMessages(void(*deal_function)(const uint8_t* ,int)) { 
        uint8_t buffer[SOCKETMAXLEN]; 
        std::memset(buffer, 0, sizeof(buffer)); // 濞撳懐鈹栫紓鎾冲暱閸栵拷
        ssize_t ret = recv(sockfd_, buffer, SOCKETMAXLEN - 1, 0);
        if ( ret<= 0)
        {
            if (0==ret)
            {
                return ret;
            }
            else if (errno==EINTR||errno==EWOULDBLOCK||errno==EAGAIN)
            {
                return 1;
            }
            else if (-1==ret&&errno==ECONNRESET)
            {
                return 0;
            }
            printf("command_action: Server Recieve Data Failed! ret=%ld,errno=%d(%s)\n",ret,errno,strerror(errno));
            return ret;
        }
        deal_function(buffer,ret);
        return ret;
    }  

    int receiveMessages(uint8_t* buffer) {
        ssize_t ret=0;
        while (true)
        {
            ret = recv(sockfd_, buffer, SOCKETMAXLEN - 1, 0);
            if ( ret<= 0)
            {
                if (0==ret)
                {
                    return ret;
                }
                else if (errno==EINTR||errno==EWOULDBLOCK||errno==EAGAIN)
                {
                    continue;
                }
                else if (-1==ret&&errno==ECONNRESET)
                {
                    return 0;
                }
                printf("command_action: Server Recieve Data Failed! ret=%ld,errno=%d(%s)\n",ret,errno,strerror(errno));
                
            }
            break;
        }
        
        return ret;
    }

    void disconnect() {  
        std::cout << "Attempting to reconnect..." << std::endl;  
        close(sockfd_); // 閸忔娊妫磋ぐ鎾冲 socket
    }  

private:  
    std::string server_ip_;  
    int server_port_;  
    int sockfd_;
};  

