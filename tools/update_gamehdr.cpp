// Native database-only installer. No network, registry, INI or profile writes.
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <vector>
#include <stdexcept>
#include <string>
namespace fs=std::filesystem;
static void require(bool ok,const char* reason){
    if(!ok) throw std::runtime_error(reason);
}
static std::string digest(const fs::path& file){
    std::ifstream input(file,std::ios::binary);
    require(input.good(),"Missing ASI or database.");
    BCRYPT_ALG_HANDLE alg=nullptr;
    BCRYPT_HASH_HANDLE hash=nullptr;
    require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,"SHA-256 unavailable.");
    bool ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)==0;
    unsigned char buffer[65536],out[32];
    while(ok && input){
        input.read(reinterpret_cast<char*>(buffer),sizeof(buffer));
        if(input.gcount()) ok=BCryptHashData(hash,buffer,ULONG(input.gcount()),0)==0;
    }
    ok=ok && input.eof() && !input.bad() && BCryptFinishHash(hash,out,sizeof(out),0)==0;
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    require(ok,"Cannot read or hash file.");
    std::string result;
    for(unsigned char byte:out){
        char hex[3];std::snprintf(hex,3,"%02x",byte);result+=hex;
    }
    return result;
}
int wmain(int argc,wchar_t** argv){
    fs::path stage;
    bool staged=false;
    try{
        const bool rollback=argc==2 && std::wstring(argv[1])==L"--rollback";
        require(argc==1||rollback,"Usage: Update-GameHDR.exe [--rollback]");
        wchar_t exe[32768]={};
        auto n=GetModuleFileNameW(nullptr,exe,32768);
        require(n && n<32768,"Unknown installer location.");
        auto dir=fs::path(exe).parent_path();
        auto plugins=dir.parent_path(),base=plugins/"CameraFilters";
        require(digest(plugins/"CameraFilters.asi")==EXPECTED_ASI,"Incompatible ASI. Install the matching full package first.");
        auto active=base/"GameHDR.cfpak",backup=base/"GameHDR.previous.cfpak";
        fs::create_directories(base);
        stage=base/("GameHDR."+std::to_string(GetCurrentProcessId())+".tmp");
        require(fs::copy_file(rollback?backup:dir/"GameHDR.cfpak",stage),"Cannot stage update.");
        staged=true;
        auto hash=digest(stage);
        auto receipt=base/"GameHDR.previous.sha256";
        if(rollback){
            std::ifstream in(receipt);
            std::string expected;
            require((in>>expected) && expected==hash,"Missing or damaged previous database.");
        }
        require(rollback||hash==EXPECTED_DB,"Damaged database update.");
        {
            std::ifstream in(stage,std::ios::binary);
            char magic[8];
            require(in.read(magic,8) && !memcmp(magic,"CFPAK001",8),"Invalid database.");
        }
        if(fs::exists(active)){
            auto old=digest(active);
            if(old==hash){
                fs::remove(stage);
                puts("Already current.");return 0;
            }
            auto pending=stage;
            pending+=".sha256";
            {
                std::ofstream out(pending);
                out<<old;
                out.close();
                require(out.good(),"Cannot write rollback checksum.");
            }
            require(ReplaceFileW(active.c_str(),stage.c_str(),backup.c_str(),0,nullptr,nullptr)!=0,
                    "Could not replace database. Close the game and check permissions.");
            require(MoveFileExW(pending.c_str(),receipt.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
                    "Database installed but rollback checksum unavailable.");
        } else fs::rename(stage,active);
        puts("Database changed. Settings retained. Restart the game.");
        return 0;
    }catch(const std::exception& e){
        if(staged){std::error_code ec;fs::remove(stage,ec);}
        fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
