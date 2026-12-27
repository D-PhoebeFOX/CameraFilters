#pragma once
#include <atomic>
#include <mutex>
#include <map>
#include <string>
#include <cstdio>
namespace cfx::feedback {
inline std::atomic<bool> recording{false};
inline std::atomic<unsigned> dropped{0};
inline std::atomic<unsigned> dx11{0},dx12{0};
inline std::mutex lock;
inline std::map<unsigned,unsigned> created;
inline void creation(unsigned crc){
    if(!recording.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> l(lock);
    if(!recording)return;
    if(created.size()>=4096&&created.find(crc)==created.end()){++dropped;return;}
    ++created[crc];
}
inline void draw(std::atomic<unsigned>& count){
    if(recording.load(std::memory_order_relaxed))count.fetch_add(1,std::memory_order_relaxed);
}
}
