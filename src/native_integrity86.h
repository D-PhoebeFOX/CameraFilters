#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <string>

namespace cfx::native81 {
// Detect partial updates and damaged files. A local checksum is not publisher authentication.
inline bool digestMatches(const std::wstring& path,const wchar_t* key,const std::wstring& index){
    wchar_t expected[66]{};
    if(GetPrivateProfileStringW(L"SHA256",key,L"",expected,66,index.c_str())!=64)return false;
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    HCRYPTPROV ctx=0;
    HCRYPTHASH hash=0;
    BY_HANDLE_FILE_INFORMATION info{};
    bool ok=GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
        &&!info.nFileSizeHigh&&info.nFileSizeLow&&info.nFileSizeLow<=128u*1024*1024
        &&CryptAcquireContextW(&ctx,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)
        &&CryptCreateHash(ctx,CALG_SHA_256,0,0,&hash);
    BYTE buf[16384],out[32];
    DWORD size=sizeof(out),count=0;
    while(ok){
        DWORD n=0;
        if(!ReadFile(file,buf,sizeof(buf),&n,nullptr)){ok=false;break;}
        if(!n)break;
        count+=n;
        ok=CryptHashData(hash,buf,n,0)!=FALSE;
    }
    ok=ok&&count==info.nFileSizeLow&&CryptGetHashParam(hash,HP_HASHVAL,out,&size,0)&&size==sizeof(out);
    if(hash)CryptDestroyHash(hash);
    if(ctx)CryptReleaseContext(ctx,0);
    CloseHandle(file);
    constexpr wchar_t hex[]=L"0123456789abcdef";
    for(unsigned i=0;ok&&i<32;i++)
        ok=towlower(expected[i*2])==hex[out[i]>>4]&&towlower(expected[i*2+1])==hex[out[i]&15];
    return ok;
}
inline bool onlySelectedAddon(const std::wstring& base,const std::wstring& addon){
    WIN32_FIND_DATAW data{};
    HANDLE search=FindFirstFileW((base+L"*").c_str(),&data);
    if(search==INVALID_HANDLE_VALUE)return false;
    bool ok=true;
    do{
        auto ext=wcsrchr(data.cFileName,L'.');
        if(ext&&(!_wcsicmp(ext,L".addon64")||!_wcsicmp(ext,L".addon"))&&
           _wcsicmp((base+data.cFileName).c_str(),addon.c_str())){ok=false;break;}
    }while(FindNextFileW(search,&data));
    ok=ok&&GetLastError()==ERROR_NO_MORE_FILES;
    FindClose(search);
    return ok;
}
}
