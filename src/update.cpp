// SPDX-License-Identifier: MIT
#include "nx2link/language.hpp"
#include "nx2link/update.hpp"
#include "nx2link/input.hpp"
#include "nx2link/stream_hash.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#ifdef __SWITCH__
#include <switch.h>
#include <unistd.h>
#endif
namespace nx2link {
namespace {
[[noreturn]] void fail(const std::string& s){throw std::runtime_error(s);}
uint64_t number(const std::string& s){
    if(s.empty()||s.size()>18||s.find_first_not_of("0123456789")!=std::string::npos)fail(say("Número inválido no pacote de atualização","Invalid number in the update package"));
    return std::stoull(s);
}
std::array<uint32_t,3> version(const std::string& s){
    if(s.empty()||s.size()>15)fail(say("Versão inválida","Invalid version"));
    std::array<uint32_t,3> out{};size_t at=0;
    for(unsigned i=0;i<3;++i){auto end=s.find('.',at);if((i<2)==(end==std::string::npos))fail(say("Versão inválida","Invalid version"));auto part=s.substr(at,end==std::string::npos?end:end-at);if(part.size()>1&&part[0]=='0')fail(say("Versão inválida","Invalid version"));auto n=number(part);if(n>999999)fail(say("Versão inválida","Invalid version"));out[i]=uint32_t(n);at=end+1;}
    return out;
}
uint64_t le(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
void range(uint64_t at,uint64_t n,uint64_t limit){if(at>limit||n>limit-at)fail(say("NRO de atualização incompleto","Incomplete update NRO"));}
FILE* open_write(const std::filesystem::path& p){
#ifdef _WIN32
    return _wfopen(p.c_str(),L"wb");
#else
    return std::fopen(p.c_str(),"wb");
#endif
}
std::array<uint8_t,32> file_sha256(const std::filesystem::path& path){
    Input input(path);if(input.parts().size()!=1)fail(say("Arquivo inválido para verificação","Invalid file for verification"));
    std::vector<uint8_t> buffer(256*1024);StreamHash hash;
    for(uint64_t at=0;at<input.size();){auto n=size_t(std::min<uint64_t>(buffer.size(),input.size()-at));input.read(at,buffer.data(),n);hash.update(buffer.data(),n);at+=n;}
    return hash.finish();
}
void verify_file(const std::filesystem::path& path,const UpdateManifest& m){
    Input input(path);if(input.parts().size()!=1||input.size()!=m.size)fail(say("Tamanho do arquivo gravado não confere","The written file's size does not match"));
    if(file_sha256(path)!=m.sha)fail(say("SHA-256 do arquivo no SD não confere","SHA-256 of the file on the SD card does not match"));
}
std::string manifest_text(const UpdateManifest& m){
    const char* hex="0123456789abcdef";std::string sha;for(auto b:m.sha){sha+=hex[b>>4];sha+=hex[b&15];}
    return "schema=1\nversion="+m.version+"\nasset="+UpdateAsset+"\nsize="+std::to_string(m.size)+"\nsha256="+sha+"\n";
}
}
bool version_newer(const std::string& a,const std::string& b){return version(a)>version(b);}
UpdateManifest parse_update_manifest(const std::string& text){
    if(text.empty()||text.size()>4096||text.find('\0')!=std::string::npos)fail(say("Manifesto de atualização inválido","Invalid update manifest"));
    std::map<std::string,std::string> fields;std::istringstream lines(text);std::string line;
    while(std::getline(lines,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(line.empty())continue;
        auto at=line.find('=');if(at==std::string::npos||!fields.emplace(line.substr(0,at),line.substr(at+1)).second)fail(say("Campo duplicado ou inválido no manifesto","Duplicate or invalid field in the manifest"));
    }
    if(fields.size()!=5||fields["schema"]!="1"||fields["asset"]!=UpdateAsset)fail(say("Formato de atualização não suportado","Unsupported update format"));
    UpdateManifest m;m.version=fields["version"];version(m.version);m.size=number(fields["size"]);
    if(m.size<0x1000||m.size>(128ull<<20))fail(say("Tamanho da atualização fora do limite","Update size out of range"));
    const auto& sha=fields["sha256"];if(sha.size()!=64||sha.find_first_not_of("0123456789abcdef")!=std::string::npos)fail(say("SHA-256 inválido no manifesto","Invalid SHA-256 in the manifest"));
    for(size_t i=0;i<32;++i)m.sha[i]=uint8_t(std::stoul(sha.substr(i*2,2),nullptr,16));
    return m;
}
bool update_available(const UpdateManifest& m,const std::string& current,const std::filesystem::path& executable,UpdateChannel channel){
    if(version_newer(m.version,current))return true;
    if(channel!=UpdateChannel::Beta)return false;
    if(m.version!=current)return true;
    std::error_code ec;
    if(!std::filesystem::is_regular_file(executable,ec))return true;
    try{return file_sha256(executable)!=m.sha;}catch(...){return true;}
}
std::string update_asset_url(const UpdateManifest& m,UpdateChannel channel){
    version(m.version);
    const std::string tag=channel==UpdateChannel::Beta?std::string(UpdateBetaTag):"v"+m.version;
    return std::string("https://github.com/")+UpdateRepository+"/releases/download/"+tag+"/"+UpdateAsset;
}
UpdateManifest check_update(const UpdateFetch& fetch,UpdateChannel channel){
    std::string text;
    const std::string url=channel==UpdateChannel::Beta?UpdateBetaManifestURL:UpdateManifestURL;
    fetch(url,[&](const uint8_t* p,size_t n){if(n>4096-text.size())fail(say("Manifesto muito grande","Manifest is too large"));text.append(reinterpret_cast<const char*>(p),n);},4096);
    return parse_update_manifest(text);
}
void validate_update_nro(const std::filesystem::path& path,const UpdateManifest& m){
    Input input(path);if(input.parts().size()!=1||input.size()!=m.size)fail(say("Tamanho do NRO não confere","NRO size does not match"));
    auto h=input.read(0,0x1000);if(std::memcmp(h.data()+16,"NRO0",4))fail(say("O arquivo baixado não é um NRO","The downloaded file is not an NRO"));
    auto mod=le(h.data()+4,4);range(mod,28,0x1000);if(std::memcmp(h.data()+mod,"MOD0",4))fail(say("Startup inválido","Invalid startup code"));
    uint64_t at=mod+28;bool found=false;
    for(unsigned i=0;i<8;++i){range(at,12,0x1000);if(!std::memcmp(h.data()+at,"OUN0",4)){if(le(h.data()+at+4,4)!=2||le(h.data()+at+8,4)!=1)fail(say("A atualização não é para Switch 2","The update is not for Switch 2"));found=true;break;}if(std::memcmp(h.data()+at,"LNY",3))fail(say("Marca de plataforma ausente","Platform marker missing"));at+=12;}
    if(!found)fail(say("Marca Switch 2 ausente","Switch 2 marker missing"));
    auto image=le(h.data()+24,4);range(image,0x38,input.size());
    for(unsigned off:{0x20u,0x28u,0x30u})range(le(h.data()+off,4),le(h.data()+off+4,4),image);
    auto aset=input.read(image,0x38);if(std::memcmp(aset.data(),"ASET",4))fail(say("Metadados da atualização ausentes","Update metadata missing"));
    auto icon=le(aset.data()+8,8),iconsize=le(aset.data()+16,8),nacp=le(aset.data()+24,8),nacpsize=le(aset.data()+32,8);
    if(iconsize<64||nacpsize!=0x4000)fail(say("Metadados da atualização inválidos","Invalid update metadata"));
    range(icon,iconsize,input.size()-image);range(nacp,nacpsize,input.size()-image);
    auto jpeg=input.read(image+icon,3);if(jpeg[0]!=255||jpeg[1]!=216||jpeg[2]!=255)fail(say("Ícone da atualização inválido","Invalid update icon"));
    auto meta=input.read(image+nacp,0x4000);const char title[]="N Launcher";
    if(std::memcmp(meta.data(),title,sizeof title))fail(say("O pacote não é do N Launcher","The package is not N Launcher"));
    char current[17]{};std::memcpy(current,meta.data()+0x3060,16);if(std::string(current)!=m.version)fail(say("A versão do pacote não corresponde ao manifesto","The package version does not match the manifest"));
}
void install_update(const UpdateManifest& m,const std::string& current,const std::filesystem::path& executable,const UpdateFetch& fetch,const UpdateProgress& progress,UpdateChannel channel){
    if(m.size<0x1000||m.size>(128ull<<20))fail(say("Tamanho de atualização inválido","Invalid update size"));
    if(channel==UpdateChannel::Stable&&!version_newer(m.version,current))fail(say("A atualização não é mais recente","The update is not newer"));
    if(channel==UpdateChannel::Beta&&!update_available(m,current,executable,channel))fail(say("Este build beta já está instalado","This beta build is already installed"));
    if(!std::filesystem::is_regular_file(executable)||executable.extension()!=".nro")fail(say("Abra um NRO salvo no SD para atualizar. O Netloader não fornece um arquivo permanente.","Open an NRO saved on the SD card to update. Netloader does not provide a permanent file."));
    auto staging=executable;staging+=".update-part";auto backup=executable;backup+=".previous";
    auto state=executable;state+=".update-state";
    if(std::filesystem::exists(backup))fail(say("Existe uma versão anterior aguardando confirmação. Reabra o aplicativo para concluir a atualização anterior.","A previous version is awaiting confirmation. Reopen the application to finish the earlier update."));
#ifdef __SWITCH__
    s64 available=0;auto* sd=fsdevGetDeviceFileSystem("sdmc");if(!sd||R_FAILED(fsFsGetFreeSpace(sd,"/",&available))||available<0||uint64_t(available)<m.size+(4u<<20))fail(say("Espaço insuficiente no SD para a atualização","Not enough space on the SD card for the update"));
#else
    if(std::filesystem::space(executable.parent_path()).available<m.size+(4u<<20))fail(say("Espaço insuficiente para atualizar","Not enough space to update"));
#endif
    uint64_t done=0;StreamHash hash;FILE* file=nullptr;
    try{
        progress(say("Baixando N Launcher ","Downloading N Launcher ")+m.version,0);file=open_write(staging);if(!file)fail(say("Não foi possível criar o download no SD","Could not create the download on the SD card"));
        fetch(update_asset_url(m,channel),[&](const uint8_t* bytes,size_t n){
            if(n>m.size-done)fail(say("Download maior que o tamanho esperado","Download is larger than expected"));
            if(std::fwrite(bytes,1,n,file)!=n)fail(say("Falha ao gravar a atualização","Could not write the update"));
            hash.update(bytes,n);done+=n;progress(say("Baixando ","Downloading ")+m.version+" · "+std::to_string(done>>10)+" / "+std::to_string(m.size>>10)+" KiB",double(done)/double(m.size));
        },m.size);
        if(std::fflush(file))fail(say("Falha ao finalizar o download","Could not finish the download"));
#ifdef __SWITCH__
        if(fsync(fileno(file)))fail(say("Falha ao sincronizar a atualização no SD","Could not sync the update to the SD card"));
#endif
        auto* closed=file;file=nullptr;if(std::fclose(closed))fail(say("Falha ao fechar o download","Could not close the download"));
        if(done!=m.size||hash.finish()!=m.sha)fail(say("A integridade da atualização não confere. A versão atual foi preservada.","The update failed its integrity check. The current version was preserved."));
        progress(say("Verificando o aplicativo baixado","Verifying the downloaded application"),1);verify_file(staging,m);validate_update_nro(staging,m);
        progress(say("Instalando atualização verificada","Installing the verified update"),1); // cancellation still allowed before any replacement
        {
            auto text=manifest_text(m);auto* record=open_write(state);if(!record)fail(say("Não foi possível preservar o estado da atualização","Could not save the update state"));
            bool ok=std::fwrite(text.data(),1,text.size(),record)==text.size()&&std::fflush(record)==0;
#ifdef __SWITCH__
            if(ok)ok=fsync(fileno(record))==0;
#endif
            if(std::fclose(record))ok=false;
            if(!ok)fail(say("Falha ao preservar o estado da atualização","Could not save the update state"));
        }
        std::filesystem::rename(executable,backup);
        try{std::filesystem::rename(staging,executable);}catch(...){std::filesystem::rename(backup,executable);throw;}
    }catch(...){if(file)std::fclose(file);std::error_code ec;std::filesystem::remove(staging,ec);if(!std::filesystem::exists(backup,ec))std::filesystem::remove(state,ec);throw;}
}
bool confirm_update(const std::filesystem::path& executable,const std::string& current){
    auto state=executable;state+=".update-state";if(!std::filesystem::exists(state))return false;
    Input record(state);if(record.size()>4096)fail(say("Estado de atualização inválido","Invalid update state"));auto bytes=record.read(0,size_t(record.size()));auto m=parse_update_manifest(std::string(bytes.begin(),bytes.end()));
    if(m.version!=current)return false; // the old process cannot acknowledge a newly installed version
    verify_file(executable,m);validate_update_nro(executable,m);
    auto backup=executable;backup+=".previous";std::filesystem::remove(backup);std::filesystem::remove(state);return true;
}
}
