#include "image_processing.h"
#include <iostream>
#include <string>
#include <sstream>
#include <stdexcept>
#include <math.h>
#include "camera.h"
#include <tuple>
#include <cstddef>
#include <iostream>
#include <string>
#include <unistd.h>
#include <stdint.h>
#include <tcpclient.h>
#include <tuple>

std::tuple<int, int> GetImage(const std::string &ip,int port, double mapcoeff,double mapcoeffinit,int search_count,int32_t type)
{
    int pos=0;
    int ret=GetPhoto();
    if (0!=ret)
    {
        printf("GetImage: GetPhoto() failure error code (%d)\n",ret);
        return std::make_tuple(-1, 0);
    }
    TcpClient client(ip,port);
    client.connectToServer();

    char buf[1024];
    memset(buf,0,sizeof(buf));
    do
    {
        std::string cmd="cmd"+std::to_string(type);
        int res=client.sendMessage((const uint8_t*)cmd.c_str(),4);
        if (res<=0)
        {
            ret=-2;
            printf("GetImage: client.sendMessage() failure error code (%d)\n",res);
            break;
        }

        res=client.receiveMessages((uint8_t*)buf);
        if (res<=0)
        {
            printf("GetImage: client.receiveMessages() failure error code (%d)\n",res);
            ret=-3;
            break;
        }
    }while (0);
    if (0==ret)
    {
        std::string input=buf;
        std::istringstream iss(input);
        std::string token;
        int values[3] = {0};
        int count = 0;

        while (std::getline(iss, token, ',') && count < 3) {
            try {
                values[count++] = std::stoi(token);
            } catch (const std::invalid_argument&) {
                printf("GetImage: invalid argument:%s(非整数格式)\n",token.c_str());
                return std::make_tuple(-1, 0);
            } catch (const std::out_of_range&) {
                printf("GetImage: invalid argument:%s(数值超出范围)\n",token.c_str());
                return std::make_tuple(-1, 0);
            }
        }
        if (count != 3 || !iss.eof()) {
            printf("GetImage: invalid argument:(格式错误: 应为 'r,x,y')\n");
            return std::make_tuple(-1, 0);
        }
        // printf("====%d,%d,%d\n",values[0],values[1],values[2]);
        if (0==values[0])
        {
            ret=-4;
        }else if (1==values[0])
        {
            pos=(int)(mapcoeff*(values[1]-mapcoeffinit));
        }else
        {
            pos=search_count;
        }
    }
    client.disconnect();

    return std::make_tuple(ret, pos);
}

