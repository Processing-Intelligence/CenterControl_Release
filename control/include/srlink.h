#pragma once
#include <tuple>
#include <vector>
std::tuple<int, int> GetLink(const std::string &ip,double mapcoeff,double mapcoeffinit,std::vector<int> &data,std::vector<int> &usedata);
std::tuple<int, std::vector<std::vector<double>>> GetLinkForErrorCorrection(const std::string &ip,const std::vector<double> &coordinate,const std::vector<int> &cutzone,int32_t type,std::vector<int> &data,std::vector<int> &usedata);
std::tuple<int, double> GetLinkForHigh(const std::string &ip,std::vector<int> &data,std::vector<int> &usedata);
