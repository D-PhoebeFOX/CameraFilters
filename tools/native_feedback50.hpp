// Built into the private ReShade runtime. No shader bytecode or pixels are retained.
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <map>
#include <array>
#include <cstdio>
namespace cf_feedback {
using namespace reshade;
namespace a = reshade::api;
struct Pipeline { uint32_t ps=0,cs=0; };
struct State { Pipeline p; unsigned format=0,w=0,h=0; };
static std::mutex guard;
static std::unordered_map<a::device*,std::unordered_map<uint64_t,Pipeline>> shaders;
static std::unordered_map<a::command_list*,State> bound;
static std::map<std::array<unsigned,6>,uint64_t> stats;
static std::atomic<bool> active{false};
static unsigned frames=0,unknown=0,dropped=0;
static unsigned vendor=0,driver=0,fmtOut=0,spaceOut=0;
static char adapter[256]{};
static std::atomic<unsigned> tick{0}, lastPresent{0}, lastSpace{0}, lastFormat{0};
static std::atomic<bool> sampling{false}, configured{false};
static std::unordered_map<unsigned,unsigned> stages;
static std::atomic<unsigned> lastStage[5]{};
extern "C" __declspec(dllexport) unsigned CFStatus51(unsigned op, unsigned crc, unsigned mask){
    if(op==1){
        std::lock_guard<std::mutex> l(guard);
        if(crc&&stages.size()<8192)stages[crc]|=mask;
        return unsigned(stages.size());
    }
    if(op==2){configured=true;return 1;}
    if(op==3)return lastSpace.load();
    if(op==4)return lastFormat.load();
    unsigned now=GetTickCount(),bits=0;
    if(!lastPresent||now-lastPresent.load()>5000)return 0;
    for(unsigned i=0;i<5;i++){
        auto t=lastStage[i].load();
        if(t&&now-t<=5000)bits|=1u<<i;
    }
    return bits|32;
}
static uint32_t crc(const void *ptr,size_t len){
    static const auto table=[]{
        std::array<uint32_t,256> t{};
        for(unsigned i=0;i<256;i++){unsigned x=i;for(int j=0;j<8;j++)x=(x>>1)^((x&1)?0xedb88320u:0);t[i]=x;}
        return t;
    }();
    auto p=static_cast<const unsigned char*>(ptr);
    unsigned h=~0u;
    while(len--)h=(h>>8)^table[(h^*p++)&255];
    return ~h;
}
static void init(a::device* dev,a::pipeline_layout,uint32_t count,const a::pipeline_subobject *parts,a::pipeline pipeline){
    if(!pipeline.handle||!parts)return;
    Pipeline data;
    for(unsigned i=0;i<count;i++){
        const auto& part=parts[i];
        const bool pixel=part.type==a::pipeline_subobject_type::pixel_shader;
        if(!pixel&&part.type!=a::pipeline_subobject_type::compute_shader)continue;
        if(!part.count||!part.data)continue;
        const auto& sh=*static_cast<const a::shader_desc*>(part.data);
        if(sh.code&&sh.code_size&&sh.code_size<=16777216)
            (pixel?data.ps:data.cs)=crc(sh.code,sh.code_size);
    }
    if(!data.ps&&!data.cs)return;
    std::lock_guard<std::mutex> l(guard);
    auto& map=shaders[dev];
    if(map.size()<65536)map[pipeline.handle]=data;
}
static void destroy(a::device* dev,a::pipeline p){
    std::lock_guard<std::mutex> l(guard);
    auto it=shaders.find(dev);if(it!=shaders.end())it->second.erase(p.handle);
}
static void deviceGone(a::device* dev){
    std::lock_guard<std::mutex> l(guard);shaders.erase(dev);
}
static void reset(a::command_list* cmd){
    if(!active.load(std::memory_order_relaxed)&&!sampling.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> l(guard);bound.erase(cmd);
}
static void bind(a::command_list* cmd,a::pipeline_stage stage,a::pipeline p){
    if(!active.load(std::memory_order_relaxed)&&!sampling.load(std::memory_order_relaxed))return;
    bool ps=(unsigned(stage)&unsigned(a::pipeline_stage::pixel_shader))!=0;
    bool cs=(unsigned(stage)&unsigned(a::pipeline_stage::compute_shader))!=0;
    if(!ps&&!cs)return;
    auto dev=cmd->get_device();
    std::lock_guard<std::mutex> l(guard);
    if((!active&&!sampling)||(bound.size()>=4096&&!bound.count(cmd)))return;
    Pipeline value;
    auto m=shaders.find(dev);
    if(m!=shaders.end()){
        auto it=m->second.find(p.handle);
        if(it!=m->second.end())value=it->second;
    }
    auto& x=bound[cmd].p;
    if(ps)x.ps=value.ps;
    if(cs)x.cs=value.cs;
}
static void targets(a::command_list* cmd,uint32_t n,const a::resource_view* rt,a::resource_view){
    if(!active.load(std::memory_order_relaxed)&&!sampling.load(std::memory_order_relaxed))return;
    if(!active)return;
    unsigned w=0,h=0,fmt=0;
    if(n&&rt&&rt->handle){
        auto dev=cmd->get_device();
        auto res=dev->get_resource_from_view(*rt);
        if(res.handle){
            auto desc=dev->get_resource_desc(res);
            if(desc.type==a::resource_type::texture_2d||desc.type==a::resource_type::texture_3d){
                w=desc.texture.width;h=desc.texture.height;fmt=unsigned(desc.texture.format);
            }
        }
    }
    std::lock_guard<std::mutex> l(guard);
    if((!active&&!sampling)||(bound.size()>=4096&&!bound.count(cmd)))return;
    auto& x=bound[cmd];x.w=w;x.h=h;x.format=fmt;
}
static bool record(a::command_list* cmd,unsigned kind){
    if(!active.load(std::memory_order_relaxed)&&!sampling.load(std::memory_order_relaxed))return false;
    auto api=unsigned(cmd->get_device()->get_api());
    std::lock_guard<std::mutex> l(guard);
    if(!active&&!sampling)return false;
    auto it=bound.find(cmd);
    if(it==bound.end()){unknown++;return false;}
    const auto& x=it->second;
    unsigned key=kind==2?x.p.cs:x.p.ps;
    if(!key){unknown++;return false;}
    if(configured){
        auto m=stages.find(key);
        if(m!=stages.end())for(unsigned i=0;i<5;i++)if(m->second&(1u<<i))lastStage[i]=GetTickCount();
    }
    if(!active)return false;
    std::array<unsigned,6> row={api,kind,key,kind==2?0:x.format,kind==2?0:x.w,kind==2?0:x.h};
    if(stats.size()>=8192&&stats.find(row)==stats.end()){dropped++;return false;}
    ++stats[row];return false;
}
static bool draw(a::command_list* c,uint32_t,uint32_t,uint32_t,uint32_t){return record(c,0);}
static bool indexed(a::command_list* c,uint32_t,uint32_t,uint32_t,int32_t,uint32_t){return record(c,1);}
static bool dispatch(a::command_list* c,uint32_t,uint32_t,uint32_t){return record(c,2);}
static void present(a::command_queue*,a::swapchain* sc,const a::rect*,const a::rect*,uint32_t,const a::rect*){
    if(!sc)return;
    lastPresent=GetTickCount();
    auto n=tick.fetch_add(1);
    if(!active&&!sampling&&n%90)return;
    auto dev=sc->get_device();
    unsigned format=0,space=unsigned(sc->get_color_space());
    if(sc->get_back_buffer_count()){
        auto buffer=sc->get_back_buffer(0);
        if(buffer.handle)format=unsigned(dev->get_resource_desc(buffer).texture.format);
    }
    lastFormat=format;lastSpace=space;
    std::lock_guard<std::mutex> l(guard);
    if(active){
        if(frames++==0){
            dev->get_property(a::device_properties::vendor_id,&vendor);
            dev->get_property(a::device_properties::driver_version,&driver);
            dev->get_property(a::device_properties::description,adapter);
            for(auto& c:adapter)if(c&&((unsigned char)c<32||(unsigned char)c>126))c='_';
            adapter[255]=0;
        }
        fmtOut=format;spaceOut=space;
    }else{
        bound.clear();
        sampling=configured&&n%90==0;
    }
}
template<addon_event E> void listen(typename addon_event_traits<E>::decl cb){
    auto& list=addon_event_list[static_cast<unsigned>(E)];
    auto p=reinterpret_cast<void*>(cb);
    if(std::find(list.begin(),list.end(),p)==list.end())list.insert(list.begin(),p);
}
static void install(){
    listen<addon_event::init_pipeline>(init);
    listen<addon_event::destroy_pipeline>(destroy);
    listen<addon_event::destroy_device>(deviceGone);
    listen<addon_event::bind_pipeline>(bind);
    listen<addon_event::bind_render_targets_and_depth_stencil>(targets);
    listen<addon_event::reset_command_list>(reset);
    listen<addon_event::destroy_command_list>(reset);
    listen<addon_event::draw>(draw);
    listen<addon_event::draw_indexed>(indexed);
    listen<addon_event::dispatch>(dispatch);
    listen<addon_event::present>(present);
}
extern "C" __declspec(dllexport) unsigned CFReport50(char* output,unsigned size){
    std::lock_guard<std::mutex> l(guard);
    if(!output){
        frames=unknown=dropped=vendor=driver=fmtOut=spaceOut=0;adapter[0]=0;sampling=false;bound.clear();stats.clear();active=true;return 1;
    }
    active=false;
    if(size<640)return 0;
    unsigned n=snprintf(output,size,"gpu=%s vendor=%u driver_raw=%u output_format=%u output_space=%u\npresents=%u unknown=%u dropped=%u rows=%zu\napi_hex kind shader_crc32 resource_format width height calls\n",adapter,vendor,driver,fmtOut,spaceOut,frames,unknown,dropped,stats.size());
    for(const auto& entry:stats){
        if(n+128>=size)break;
        auto& r=entry.first;
        n+=snprintf(output+n,size-n,"%x %s %08X %u %u %u %llu\n",r[0],r[1]==0?"draw":r[1]==1?"indexed":"dispatch",r[2],r[3],r[4],r[5],static_cast<unsigned long long>(entry.second));
    }
    bound.clear();stats.clear();return n;
}
}
