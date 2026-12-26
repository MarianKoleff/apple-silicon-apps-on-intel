#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <fstream>
namespace fs=std::filesystem;
extern "C" __attribute__((visibility("default"))) int work(){ fs::path p("/usr/lib/some-rather-long-directory-name/another/libthing.tar.gz"); std::ostringstream o; o<<p.filename()<<" "<<p.extension()<<" "<<p.parent_path()<<" "<<p.root_directory()<<" "<<fs::path("a").filename()<<" "<<fs::path("/tmp/../etc").lexically_normal(); int n=0; for(const auto&e:p) n+=(int)e.string().size(); std::map<std::string,int> m; for(int i=0;i<50;i++) m["key number "+std::to_string(i)+" long enough"]=i; std::cout<<o.str()<<" parts "<<n<<" map "<<m.size()<<" "<<m.rbegin()->first<<std::endl; return 0; }
