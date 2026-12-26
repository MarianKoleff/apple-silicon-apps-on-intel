#include <iostream>
#include <map>
#include <regex>
#include <stdexcept>
#include <thread>
#include <sstream>
int main(){ std::map<std::string,int> m; std::regex r("([a-z]+)(\\d+)"); std::smatch k; std::string s="abc42"; if(std::regex_match(s,k,r)) m[k[1]]=std::stoi(k[2]); try{ throw std::runtime_error("boom"); }catch(const std::exception&e){ std::ostringstream o; o<<e.what()<<m["abc"]; std::thread t([&]{ std::cout<<"cxx ok "<<o.str()<<std::endl; }); t.join(); } }
