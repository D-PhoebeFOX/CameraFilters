#pragma once
#include <string>
#include <cstdint>
namespace cfx::feedback {
// Single stored member. No filesystem metadata, absolute paths or external compressor.
inline std::string feedbackZip(const std::string& data) {
    const std::string name="feedback.txt";
    std::string z;
    uint32_t crc=~0u;
    for(unsigned char c:data){
        crc^=c;
        for(int i=0;i<8;++i)crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));
    }
    auto u16=[&](unsigned n){z.push_back(char(n));z.push_back(char(n>>8));};
    auto u32=[&](unsigned n){u16(n);u16(n>>16);};
    auto fields=[&](){
        u16(20);u16(0);u16(0);u16(0);u16(33);
        u32(~crc);u32(data.size());u32(data.size());u16(name.size());u16(0);
    };
    u32(0x04034b50);fields();z+=name;z+=data;
    unsigned start=z.size();
    u32(0x02014b50);u16(20);fields();u16(0);u16(0);u16(0);u32(0);u32(0);z+=name;
    unsigned length=z.size()-start;
    u32(0x06054b50);u16(0);u16(0);u16(1);u16(1);u32(length);u32(start);u16(0);
    return z;
}
}
