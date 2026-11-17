#pragma once
#include <tuple>
#include <string>
std::tuple<int, int> GetImage(const std::string &ip,int port, double mapcoeff,double mapcoeffinit,int search_count,int32_t type);

