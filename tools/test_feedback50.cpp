#include "feedback.h"
#include <iostream>
namespace cfx::perf { Snapshot Get(){return {};} }
namespace cfx::display_info { Info Get(){return {};} }
namespace cfx::gamehdr {
HdrDiagnostics Diagnostics(){HdrDiagnostics d{};d.hashMatches=7;return d;}
}
int main(int argc,char**){
    using namespace cfx::feedback;
    start(argc>1?60000:10000);
    auto end=deadline.load();
    start(1);
    if(deadline!=end)return 1;
    for(int i=0;i<200&&!recording;i++)Sleep(10);
    if(!recording)return 2;
    creation(0x12345678);draw(dx11);draw(dx12);
    if(argc==1)stop=true;
    while(status==Busy)Sleep(100);
    if(status!=Ready)return 3;
    std::ifstream f{std::filesystem::path(output()), std::ios::binary};
    std::string text((std::istreambuf_iterator<char>(f)),{});
    if(text.size()<122||text.substr(0,2)!="PK"||text.substr(30,12)!="feedback.txt")return 4;
    std::cout<<std::filesystem::path(output()).filename().string()<<std::endl;
    text=text.substr(42,text.size()-122);
    return text.find("12345678 1")==std::string::npos||text.find("dx11_calls=1 dx12_calls=1")==std::string::npos||
        text.find("matched=7")==std::string::npos||text.find(":\\")!=std::string::npos||recording||
        (argc>1&&GetTickCount64()<end);
}
