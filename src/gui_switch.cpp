// SPDX-License-Identifier: GPL-2.0-or-later
#include "nx2link/language.hpp"
#include <switch.h>
#include "gui.hpp"
#include "nx2link/update.hpp"
#include "nx2link/http.hpp"
#include "nx2link/layout.hpp"
#include "nx2link/version.hpp"
#include "launch_trace.hpp"
#include "nx2link/frame_acquire.hpp"
extern "C" { struct CpuWindow; CpuWindow* cpuwinGet(NWindow*); Result cpuwinWaitImage(CpuWindow*,u32); Result cpuwinPresentImage(CpuWindow*,u32); u32 cpuwinPixelOffset(u32,u32,u32); }
#include "nx2link/input.hpp"
#include "nx2link/program.hpp"
#include "nx2link/loader_probe.hpp"
#include "nx2link/cache.hpp"
#include "nx2link/crypto.hpp"
#include "nx2link/sw1_container.hpp"
#include "lfs/lfs_run.h"
#include "lfs/standin_nso.h"
extern "C" {
#include "compat_core.h"
void sha_begin(Sha* s){sha256ContextCreate(reinterpret_cast<Sha256Context*>(s->opaque));}
void sha_add(Sha* s,const void* p,size_t n){sha256ContextUpdate(reinterpret_cast<Sha256Context*>(s->opaque),p,n);}
void sha_end(Sha* s,u8 out[32]){sha256ContextGetHash(reinterpret_cast<Sha256Context*>(s->opaque),out);}
}
static_assert(sizeof(Sha256Context)<=sizeof(Sha::opaque));
#include <atomic>
#include <memory>
#include <new>
#include <mutex>
#include <cstring>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <vector>
#include <algorithm>
#include <cstdlib>
#include <map>
extern "C" const unsigned char nl_runtime_begin[],nl_runtime_end[];
extern "C" const unsigned char nl_sw1_runtime_begin[],nl_sw1_runtime_end[];
namespace {
void remove_tree_horizon(const std::filesystem::path& p){
    namespace fs=std::filesystem;
    std::error_code ec;
    if(!fs::exists(p,ec)||ec)return;
    if(fs::is_directory(p,ec)&&!ec){
        std::vector<fs::path> kids;
        {
            for(auto it=fs::directory_iterator(p,ec);!ec&&it!=fs::directory_iterator();it.increment(ec))
                kids.push_back(it->path());
        }
        for(const auto& k:kids)remove_tree_horizon(k);
    }
    fs::remove(p,ec);
}
bool copy_tree_horizon(const std::filesystem::path& src,const std::filesystem::path& dst){
    namespace fs=std::filesystem;
    std::error_code ec;
    if(!fs::is_directory(src,ec)||ec)return false;
    fs::create_directories(dst,ec);
    if(ec)return false;
    std::vector<std::pair<fs::path,bool>> kids;
    {
        for(auto it=fs::directory_iterator(src,ec);!ec&&it!=fs::directory_iterator();it.increment(ec)){
            std::error_code tec;
            kids.push_back({it->path(),it->is_directory(tec)&&!tec});
        }
    }
    if(ec)return false;
    std::vector<char> buf(65536);
    for(const auto& [kp,is_dir]:kids){
        const fs::path out_p=dst/kp.filename();
        if(is_dir){
            if(!copy_tree_horizon(kp,out_p))return false;
        }else{
            FILE* in=std::fopen(kp.string().c_str(),"rb");
            if(!in)return false;
            FILE* out=std::fopen(out_p.string().c_str(),"wb");
            if(!out){std::fclose(in);return false;}
            bool ok=true;
            for(;;){
                const size_t n=std::fread(buf.data(),1,buf.size(),in);
                if(n>0&&std::fwrite(buf.data(),1,n,out)!=n){ok=false;break;}
                if(n<buf.size()){if(std::ferror(in))ok=false;break;}
            }
            if(std::fclose(out)!=0)ok=false;
            std::fclose(in);
            if(!ok)return false;
        }
    }
    return true;
}
void install_embedded_runtime(const char* name,const unsigned char* begin,const unsigned char* end){
    nlauncher::launch_trace("runtime.install.begin",name);
    namespace fs=std::filesystem;
    fs::create_directories("sdmc:/switch/n-launcher/.runtime");
    nlauncher::launch_trace("runtime.directory.ready",name);
    const fs::path final=fs::path("sdmc:/switch/n-launcher/.runtime")/name;
    const fs::path temp=final.string()+".tmp",old=final.string()+".previous";
    auto size=static_cast<size_t>(reinterpret_cast<uintptr_t>(end)-reinterpret_cast<uintptr_t>(begin));
    nlauncher::launch_trace("runtime.embedded.ready",std::to_string(size));
    {std::error_code ec;if(fs::file_size(final,ec)==size&&!ec){std::ifstream in(final,std::ios::binary);std::vector<uint8_t> existing(size);in.read(reinterpret_cast<char*>(existing.data()),std::streamsize(size));if(in&&nx2link::digest256(existing.data(),existing.size())==nx2link::digest256(begin,size))return;}}
    {std::ofstream out(temp,std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(begin),std::streamsize(size));out.close();if(!out)throw std::runtime_error(nx2link::say("Não foi possível gravar o carregador no SD","Could not write the loader to the SD card"));}
    nlauncher::launch_trace("runtime.file.written",name);
    bool previous=fs::exists(final);
    if(previous){fs::remove(old);fs::rename(final,old);}
    try{fs::rename(temp,final);}catch(...){if(previous)fs::rename(old,final);throw;}
    if(previous)fs::remove(old);
    nlauncher::launch_trace("runtime.install.ready",name);
}
void install_runtime(){install_embedded_runtime("n-launcher-game.nro",nl_runtime_begin,nl_runtime_end);}
void install_sw1_runtime(){install_embedded_runtime("n-launcher-sw1.nro",nl_sw1_runtime_begin,nl_sw1_runtime_end);}
bool compat_files_present(){
    auto has_all=[](const std::string& dir){
        std::error_code ec;
        return std::filesystem::exists(dir+"/compat0.nso.zst",ec)&&
               std::filesystem::exists(dir+"/compat1.nso.zst",ec)&&
               std::filesystem::exists(dir+"/compat2.nso.zst",ec);
    };
    return has_all("sdmc:/switch/n-launcher/compat")||has_all("sdmc:/nx2-flow/compat");
}
struct Job {
    Thread thread{};std::mutex lock;std::atomic<bool> done{},cancel{};
    nlauncher::Request request;std::string message,result;bool success{},automatic{},english{},beta{};std::atomic<float> fraction{-1};
    nx2link::UpdateManifest manifest;std::filesystem::path executable;bool newer{};
    nx2link::Sw1ExtractInfo sw1_info{};std::string sw1_home,sw1_data,sw1_saves,sw1_name,sw1_aoc;
    void status(std::string s){std::lock_guard<std::mutex> guard(lock);message=std::move(s);}
    const char* tr(const char* pt,const char* en)const{return english?en:pt;}
};
void extract_compat_modules(Job& job){
    job.status(job.tr("Procurando módulos compat na memória…","Scanning memory for compat modules…"));
    static Piece pieces[256];
    u32 count=0;u64 at=0;
    for(int rounds=0;rounds<100000;++rounds){
        MemoryInfo mi{};u32 pi=0;
        if(R_FAILED(svcQueryMemory(&mi,&pi,at)))break;
        const u32 type=mi.type&0xFFu;
        if((type==MemType_CodeStatic||type==MemType_CodeMutable)&&count<256){
            pieces[count++]=Piece{reinterpret_cast<const u8*>(mi.addr),mi.addr,mi.size,mi.perm&7u,type};
        }
        const u64 next=mi.addr+mi.size;
        if(next<=at)break;
        at=next;
    }
    Module mods[COMPAT_MODULES]{};
    char why[300]{};
    const int found=compat_find(pieces,count,mods,why,sizeof why);
    if(found!=COMPAT_MODULES){
        throw std::runtime_error(job.tr(
            "Módulos compat de Switch 1 não encontrados na memória deste título.\n\nPara extrair automaticamente (uma única vez):\n1. Abra o hbmenu segurando R sobre qualquer jogo de Switch 1 instalado.\n2. Abra o N Launcher e vá em L → Ajustes → Módulos compat SW1 (ou tente iniciar o jogo em Boot direto).\n\nDepois disso o Boot direto funcionará sobre qualquer título (inclusive Switch 2). Ou mude o jogo de volta para LayeredFS em Y → Opções.",
            "Switch 1 compat modules were not found in this host title's memory.\n\nTo extract them automatically (one-time setup):\n1. Open hbmenu holding R over any installed Switch 1 game.\n2. Open N Launcher and go to L → Settings → SW1 compat modules (or launch the game in Direct Boot).\n\nAfterwards Direct Boot works over any host title (including Switch 2). Or switch this game back to LayeredFS in Y → Options."));
    }
    for(const Module& m:mods){
        if(m.relocated){
            throw std::runtime_error(job.tr(
                "Este jogo já usou os módulos compat. Feche o jogo (HOME → X) e abra-o novamente segurando R para entrar direto no hbmenu.",
                "This host game already relocated the compat modules. Close it (HOME → X) and launch it again holding R to enter hbmenu directly."));
        }
    }
    std::filesystem::create_directories("sdmc:/switch/n-launcher/compat");
    struct ProgCtx { Job* job; int idx; };
    auto on_prog=[](void* arg,int permille){
        auto* ctx=static_cast<ProgCtx*>(arg);
        const float frac=ctx->idx<2?(0.02f*float(ctx->idx+1)):(0.04f+0.96f*float(permille)/1000.0f);
        ctx->job->fraction.store(frac);
    };
    for(int k=0;k<COMPAT_MODULES;++k){
        if(job.cancel.load())throw std::runtime_error(job.tr("Extração de compat cancelada.","Compat extraction canceled."));
        char label[96];
        std::snprintf(label,sizeof label,"%s (%d/3: %s)…",job.tr("Extraindo módulos compat SW1","Extracting SW1 compat modules"),k+1,compat_names[k]);
        job.status(label);
        char path[128];
        std::snprintf(path,sizeof path,"sdmc:/switch/n-launcher/compat/compat%d.nso.zst",k);
        ProgCtx pctx{&job,k};
        if(compat_write(&mods[k],path,9,on_prog,&pctx,why,sizeof why)!=0){
            throw std::runtime_error(why[0]?std::string(why):std::string(job.tr("Falha ao gravar módulo compat no SD.","Failed to write compat module to SD.")));
        }
    }
    u64 program=0;
    svcGetInfo(&program,InfoType_ProgramId,CUR_PROCESS_HANDLE,0);
    if(std::FILE* f=std::fopen("sdmc:/switch/n-launcher/compat/info.txt","w")){
        std::fprintf(f,"extracted by N Launcher %s over %016llx\n",NX2LINK_VERSION,static_cast<unsigned long long>(program));
        for(int k=0;k<COMPAT_MODULES;++k){
            std::fprintf(f,"compat%d %s, build id ",k,compat_names[k]);
            for(const u8 b:mods[k].build_id)std::fprintf(f,"%02x",b);
            std::fputc('\n',f);
        }
        std::fclose(f);
    }
}
// The game's DLC packages extracted into <its folder>/aoc: each one's data as a folder of parts, served to the game from the
// card by the service stand-in; nothing is installed on the console. Of several packages of one DLC, the newest (its content
// meta's version; when equal, the one already extracted). One that can't be used (another game's, compressed, unreadable) is
// left out and named in the note returned; the game still starts.
std::string extract_dlcs(Job& job,const nx2link::KeySet& keys,const std::string& tid,const std::vector<std::string>& dlcs){
    const uint64_t app=std::strtoull(tid.c_str(),nullptr,16);
    job.sw1_aoc=job.sw1_data+"/aoc";
    const auto name_of=[](const std::string& p){const auto at=p.find_last_of('/');return at==std::string::npos?p:p.substr(at+1);};
    const auto canceled=[&]{
        if(job.cancel.load())throw std::runtime_error(job.tr("Extração cancelada. O arquivo original foi preservado.","Extraction canceled. The original file was preserved."));
    };
    const auto extracted_nca=[&](uint32_t index){
        char name[8];std::snprintf(name,sizeof name,"%04x",unsigned(index));
        std::ifstream ok(std::filesystem::u8path(job.sw1_aoc+"/"+name+"/.ok"),std::ios::binary);
        std::string line;std::getline(ok,line);
        return line.rfind("nca=",0)==0?line.substr(4):std::string{};
    };
    struct Pick{std::string path;nx2link::AocIdentity id;};
    std::map<uint32_t,Pick> chosen;
    std::string notes;
    for(const auto& dlc:dlcs){
        canceled();
        job.status(std::string(job.tr("Lendo DLC","Reading DLC"))+" ("+name_of(dlc)+")");
        nx2link::AocIdentity id;std::string err;
        try{
            const nx2link::Input in{std::filesystem::u8path(Flow::OnCard(dlc))};
            if(!nx2link::read_aoc_identity(in,keys,app,id,err)){notes+="\nDLC "+name_of(dlc)+": "+err;continue;}
        }catch(const std::exception& e){notes+="\nDLC "+name_of(dlc)+": "+e.what();continue;}
        const auto it=chosen.find(id.index);
        if(it==chosen.end()){chosen.emplace(id.index,Pick{dlc,id});continue;}
        const bool newer=id.version>it->second.id.version||
                         (id.version==it->second.id.version&&id.nca!=it->second.id.nca&&extracted_nca(id.index)==id.nca);
        if(newer)it->second=Pick{dlc,id};
    }
    for(const auto& [index,pick]:chosen){
        canceled();
        const std::string dname=name_of(pick.path);
        uint32_t got=0;std::string derr;
        const nx2link::Input din{std::filesystem::u8path(Flow::OnCard(pick.path))};
        if(!nx2link::extract_aoc_for_layered(din,keys,std::filesystem::u8path(job.sw1_aoc),app,got,
            [&](const std::string& step,double frac){canceled();job.status(step+" ("+dname+")");job.fraction.store(float(frac));},derr))
            notes+="\nDLC "+dname+": "+derr;
    }
    return notes.empty()?notes:std::string(job.tr("\n\nDLC deixado de fora:","\n\nDLC left out:"))+notes;
}
void work(void* arg){
    auto& job=*static_cast<Job*>(arg);
    FILE* log=nullptr;
    try{
        const bool launching=job.request.action==nlauncher::Action::Launch;
        if(launching)nlauncher::launch_trace("worker.started");
        std::filesystem::create_directories("sdmc:/switch/n-launcher/logs");
        const bool updating=job.request.action==nlauncher::Action::CheckUpdate||job.request.action==nlauncher::Action::InstallUpdate;
        log=std::fopen(updating?"sdmc:/switch/n-launcher/logs/update-operation.log":"sdmc:/switch/n-launcher/logs/menu-operation.log","wb");
        auto fetch=[&](const std::string& url,const nx2link::UpdateSink& sink,uint64_t limit){nx2link::fetch_update_https(url,[&](const uint8_t* bytes,size_t n){if(job.cancel.load())throw std::runtime_error(job.tr("Atualização cancelada; aplicativo atual preservado","Update canceled; current application preserved"));sink(bytes,n);},limit);};
        if(job.request.action==nlauncher::Action::CheckUpdate){
            const auto channel=job.beta?nx2link::UpdateChannel::Beta:nx2link::UpdateChannel::Stable;
            job.status(job.beta?job.tr("Consultando build de testes (Beta) no GitHub…","Checking test build (Beta) on GitHub…"):job.tr("Consultando a versão pública no GitHub…","Checking public release on GitHub…"));
            job.manifest=nx2link::check_update(fetch,channel);
            job.newer=nx2link::update_available(job.manifest,NX2LINK_VERSION,job.executable,channel);
            job.result=std::string(job.beta?job.tr("Você já usa o build beta mais recente: ","You are already on the latest beta build: "):job.tr("Você já usa a versão mais recente: ","You are already on the latest version: "))+NX2LINK_VERSION;
        }else if(job.request.action==nlauncher::Action::InstallUpdate){
            const auto channel=job.beta?nx2link::UpdateChannel::Beta:nx2link::UpdateChannel::Stable;
            nx2link::install_update(job.manifest,NX2LINK_VERSION,job.executable,fetch,[&](const std::string& step,double fraction){if(job.cancel.load())throw std::runtime_error(job.tr("Atualização cancelada; aplicativo atual preservado","Update canceled; current application preserved"));job.status(step);job.fraction.store(float(fraction));},channel);job.result=job.tr("Atualização verificada e instalada. Reabra o aplicativo.","Update verified and installed. Reopen the application.");
        }else if(job.request.action==nlauncher::Action::Probe){job.status(job.tr("Testando o carregador da sessão ativa…","Testing the active session loader…"));job.result=nx2link::run_loader_probe();}
        else if(job.request.action==nlauncher::Action::ExtractCompat){
            extract_compat_modules(job);
            job.result=job.tr("Módulos compat extraídos com sucesso em /switch/n-launcher/compat/!\n\nAgora você pode usar o Boot direto 64-bit em jogos Switch 1 sobre qualquer título (inclusive Switch 2).",
                              "Compat modules extracted successfully to /switch/n-launcher/compat/!\n\nYou can now use Direct 64-bit boot for Switch 1 games over any host title (including Switch 2).");
        }else if(job.request.action==nlauncher::Action::LaunchSw1Direct){
            if(lfs_in_place()){char rmsg[384]{};lfs_put_back(rmsg,sizeof rmsg);}
            if(!compat_files_present()){
                extract_compat_modules(job);
            }
            if(!job.request.path.empty()){
                nx2link::KeySet keys;std::string kpath,kerr;
                if(!nx2link::load_default_prod_keys("sdmc:",keys,kpath,kerr))throw std::runtime_error(kerr);
            }
            job.status(job.tr("Preparando carregador direto SW1…","Preparing SW1 direct loader…"));
            install_sw1_runtime();
            job.result=job.tr("Carregador direto SW1 pronto.","SW1 direct loader ready.");
        }
        else if(job.request.action==nlauncher::Action::LaunchSw1||
                (job.request.action==nlauncher::Action::Prepare&&(job.request.path.empty()||
                 nx2link::detect_container_kind(job.request.path)!=nx2link::ContainerKind::Nup||
                 (job.request.id.size()>=2&&job.request.id[0]=='0'&&job.request.id[1]=='1')||
                 (!job.request.id.empty()&&Flow::ReadSettings(std::string(Flow::kHome)+"/"+job.request.id+"/game.cfg")["force_lfs"]=="1")))){
            if(lfs_in_place()){
                char rmsg[384]{};
                lfs_put_back(rmsg,sizeof rmsg);
            }
            const bool launch_after=job.request.action==nlauncher::Action::LaunchSw1;
            if(launch_after){
                job.status(job.tr("Verificando LayeredFS do kaiHEN…","Checking kaiHEN LayeredFS…"));
                LfsSupport lfs{};lfs_support(&lfs);
                if(!lfs.usable)throw std::runtime_error(lfs.why[0]?lfs.why:job.tr("kaiHEN LayeredFS indisponível (atualize para 20261128.1+)","kaiHEN LayeredFS unavailable (update to 20261128.1+)"));
            }
            std::string tid=job.request.id;
            std::string dlc_notes;
            if(job.request.path.empty()){
                if(tid.empty())throw std::runtime_error(job.tr("Title ID indisponível para jogo extraído","Title ID unavailable for extracted game"));
                job.sw1_data="sdmc:/switch/n-launcher/"+tid;
                job.sw1_home=job.sw1_data+"/game";
                job.sw1_saves=job.sw1_data+"/lfs-save";
                job.sw1_name=job.request.title.empty()?tid:job.request.title;
                if(!nx2link::read_extracted_sw1_info(std::filesystem::u8path(job.sw1_home),job.sw1_info))
                    throw std::runtime_error(job.tr("Pasta extraída do jogo não encontrada ou incompleta.","Extracted game folder missing or incomplete."));
                if(!job.request.dlc_off&&!job.request.dlc_paths.empty()){  // (its DLC packages still on the card)
                    nx2link::KeySet keys;std::string kpath,kerr;
                    if(!nx2link::load_default_prod_keys("sdmc:",keys,kpath,kerr))throw std::runtime_error(kerr);
                    dlc_notes=extract_dlcs(job,keys,tid,job.request.dlc_paths);
                }
            }else if(nx2link::detect_container_kind(job.request.path)==nx2link::ContainerKind::Nup){
                nx2link::Input input{std::filesystem::u8path(Flow::OnCard(job.request.path))};
                if(tid.empty()){
                    auto inv=nx2link::inspect(input);
                    uint64_t btid=0;
                    auto rank=[](uint64_t t){return (uint32_t((t>>56)==0x04)<<4)|(t?uint32_t(t&0xFu):0u);};
                    for(const auto& p:inv.packages)if(p.kind==0&&p.title){if(!btid||rank(p.title)>rank(btid))btid=p.title;}
                    if(!btid)for(const auto& p:inv.packages)if(p.kind==1&&p.title){if(!btid||rank(p.title)>rank(btid))btid=p.title;}
                    if(!btid)throw std::runtime_error(job.tr("Title ID indisponível no NUP","Title ID unavailable in NUP"));
                    char hex[20];std::snprintf(hex,sizeof hex,"%016llx",static_cast<unsigned long long>(btid));tid=hex;
                }
                job.sw1_data="sdmc:/switch/n-launcher/"+tid;
                job.sw1_home=job.sw1_data+"/game";
                job.sw1_saves=job.sw1_data+"/lfs-save";
                job.sw1_name=job.request.title.empty()?tid:job.request.title;
                std::string eerr;
                if(!nx2link::extract_nup_for_layered(input,std::filesystem::u8path(job.sw1_home),job.sw1_info,
                    [&](const std::string& step,double frac){
                        if(job.cancel.load())throw std::runtime_error(job.tr("Extração cancelada. O arquivo original foi preservado.","Extraction canceled. The original file was preserved."));
                        job.status(step);job.fraction.store(float(frac));
                    },eerr,!launch_after))throw std::runtime_error(eerr);
            }else{
                nx2link::KeySet keys;std::string kpath,kerr;
                if(!nx2link::load_default_prod_keys("sdmc:",keys,kpath,kerr))throw std::runtime_error(kerr);
                nx2link::Input input{std::filesystem::u8path(Flow::OnCard(job.request.path))};
                if(tid.empty()){
                    nx2link::Sw1Metadata meta;std::string merr;
                    if(!nx2link::read_sw1_metadata(input,keys,meta,merr)||meta.base_title_id==0)throw std::runtime_error(merr.empty()?nx2link::say("Title ID indisponível","Title ID unavailable"):merr);
                    char hex[20];std::snprintf(hex,sizeof hex,"%016llx",static_cast<unsigned long long>(meta.base_title_id));tid=hex;
                }
                job.sw1_data="sdmc:/switch/n-launcher/"+tid;
                job.sw1_home=job.sw1_data+"/game";
                job.sw1_saves=job.sw1_data+"/lfs-save";
                job.sw1_name=job.request.title.empty()?tid:job.request.title;
                std::unique_ptr<nx2link::Input> upd_in;
                std::vector<std::string> dlcs=job.request.dlc_paths;
                if(!job.request.update_path.empty()){
                    auto in=std::make_unique<nx2link::Input>(std::filesystem::u8path(Flow::OnCard(job.request.update_path)));
                    nx2link::Sw1Metadata um;std::string ue;
                    // (a DLC chosen as the update, as before the picker told them apart: extracted as DLC)
                    if(nx2link::read_sw1_metadata(*in,keys,um,ue)&&um.is_dlc){
                        if(std::find(dlcs.begin(),dlcs.end(),job.request.update_path)==dlcs.end())dlcs.push_back(job.request.update_path);
                    }else upd_in=std::move(in);
                }
                std::string eerr;
                if(!nx2link::extract_sw1_for_layered(input,keys,std::filesystem::u8path(job.sw1_home),job.sw1_info,
                    [&](const std::string& step,double frac){
                        if(job.cancel.load())throw std::runtime_error(job.tr("Extração cancelada. O arquivo original foi preservado.","Extraction canceled. The original file was preserved."));
                        job.status(step);job.fraction.store(float(frac));
                    },eerr,upd_in.get(),!launch_after))throw std::runtime_error(eerr);
                if(!job.request.dlc_off)dlc_notes=extract_dlcs(job,keys,tid,dlcs);
            }
            job.result=std::string(launch_after
                ?job.tr("Jogo pronto para iniciar via LayeredFS.","Game ready to launch via LayeredFS.")
                :job.tr("Jogo extraído e pronto! Você já pode iniciar ou excluir o arquivo original em Y → Opções.","Game extracted and ready! You can now play or delete the original file in Y → Options."))+dlc_notes;
        }
        else{
            nx2link::Input input{std::filesystem::u8path(Flow::OnCard(job.request.path))};
            if(job.request.action==nlauncher::Action::Prepare||job.request.action==nlauncher::Action::Launch){
                if(launching)nlauncher::launch_trace("program.begin");
                auto n=nx2link::prepare_program(input,[&](const std::string& line){
                    if(log){std::fprintf(log,"%s\n",line.c_str());std::fflush(log);}
                    if(launching)nlauncher::launch_trace("program.step",line);
                    if(job.cancel.load())throw std::runtime_error(job.tr("Operação cancelada. O NUP original foi preservado.","Operation canceled. The original NUP was preserved."));
                    job.status(line);
                });
                if(launching)nlauncher::launch_trace("program.ready");
                if(launching)nlauncher::launch_trace("cache.begin");
                auto cached=nx2link::prepare_cache(input,"sdmc:/switch/n-launcher/content",[&](const std::string& message,double value){
                    if(job.cancel.load())throw std::runtime_error(job.tr("Preparação cancelada. O NUP original foi preservado.","Preparation canceled. The original NUP was preserved."));
                    job.status(message);job.fraction.store(float(value));
                });
                if(launching)nlauncher::launch_trace("cache.ready",std::to_string(cached));
                if(job.cancel.load())throw std::runtime_error(job.tr("Preparação cancelada antes de iniciar o jogo. Cache verificado preservado.","Preparation canceled before launching the game. Verified cache preserved."));
                if(job.request.action==nlauncher::Action::Launch)install_runtime();
                job.result=std::string(job.tr("Programa preparado: ","Program prepared: "))+std::to_string(n)+job.tr(" módulos.\nCache: "," modules.\nCache: ")+std::to_string(cached)+job.tr(" arquivos grandes verificados."," large files verified.");
            }else{auto info=nx2link::inspect(input);job.result=std::string(job.tr("Índice SHA-256 válido.\n","Valid SHA-256 index.\n"))+std::to_string(input.parts().size())+job.tr(" partes · "," parts · ")+std::to_string(info.packages.size())+job.tr(" pacotes · "," packages · ")+std::to_string(info.files)+job.tr(" arquivos.\nO conteúdo de cada arquivo ainda não foi verificado."," files.\nIndividual file contents have not been verified yet.");}
        }
        job.success=true;
    }catch(const std::exception& e){job.result=e.what();if(job.request.action==nlauncher::Action::Launch)nlauncher::launch_trace("worker.error",job.result);}
    if(log){std::fprintf(log,"%s\n",job.result.c_str());std::fclose(log);}
    if(job.request.action==nlauncher::Action::Launch)nlauncher::launch_trace("worker.finished",job.success?"success":"failed");
    job.done.store(true);
}
// The picture on the screen, at the console's own resolution: 1920x1080 handheld, the TV's setting docked (up to 3840x2160).
struct Display {
    Framebuffer fb{};
    std::unique_ptr<SwitchFrontend::Ui::Canvas> canvas=std::make_unique<SwitchFrontend::Ui::Canvas>();
    u32 wanted_width{},wanted_height{};
    // Follows the console when it is docked, undocked or the TV's setting changes; true in `changed` when the canvas is a new,
    // empty one. Smaller when there is no memory for that size. False when no picture can be shown at all.
    bool follow(bool& changed){
        changed=false;u32 w=0,h=0;
        // (asking also sets the window's size: an older framebuffer must not be presented after it)
        if(R_FAILED(nwindowGetDimensions(nwindowGetDefault(),&w,&h))||w*9!=h*16||h<720||h>2160){w=1280;h=720;}
        if(fb.has_init&&w==wanted_width&&h==wanted_height)return true;
        framebufferClose(&fb);wanted_width=w;wanted_height=h;changed=true;
        const u32 sizes[][2]={{w,h},{1920,1080},{1280,720}};
        for(const auto& size:sizes){
            if(size[1]>h)continue;
            try{canvas->Resize(int(size[0]),int(size[1]));}catch(const std::bad_alloc&){continue;}
            const Result rc=framebufferCreate(&fb,nwindowGetDefault(),size[0],size[1],PIXEL_FORMAT_RGBA_8888,2);
            nlauncher::launch_trace("display.size",std::to_string(size[0])+"x"+std::to_string(size[1])+" rc="+std::to_string(rc));
            if(R_SUCCEEDED(rc))return true;
        }
        return false;
    }
    // False when the picture can't be shown any more; `shown` is false when it only has to be tried again.
    bool present(bool& shown){
        shown=false;void* image=nullptr;auto* window=cpuwinGet(fb.win);
        const Result rc=nx2link::acquire_cpu_frame(fb,image,[&](u32 slot)->Result {
            return window?cpuwinWaitImage(window,slot):MAKERESULT(Module_Libnx,LibnxError_NotInitialized);
        });
        if(R_FAILED(rc)){
            static unsigned said=0;
            if(said++<8)nlauncher::launch_trace("display.acquire.failed",std::to_string(rc));
            // Keep the pending image untouched. The event/job loop gets control again,
            // so preparation, cancellation and handoff can progress despite a late frame.
            return rc==KERNELRESULT(TimedOut);
        }
        const u32 width=u32(canvas->Width());
        nx2link::copy_frame(image,canvas->Data(),width,u32(canvas->Height()),[&](u32 x,u32 y){return cpuwinPixelOffset(width,x,y);});
        armDCacheFlush(image,fb.fb_size);
        shown=R_SUCCEEDED(cpuwinPresentImage(window,u32(fb.win->cur_slot)));return shown;
    }
};
u64 now_ms(){return armTicksToNs(armGetSystemTick())/1000000;}
}
int main(int argc,char** argv){
    using namespace nlauncher;
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);PadState pad;padInitializeDefault(&pad);
    Flow::SetCardRoot("sdmc:");nwindowSetModeDimensions(nwindowGetDefault(),0,0,0,0); // (each mode's own resolution; 1280x720 if refused)
    Display display;bool redraw=true;if(!display.follow(redraw))return 1;
    Menu menu;std::unique_ptr<Job> job;
    std::string menu_path=argc>0&&argv&&argv[0]?argv[0]:Flow::OnCard(Flow::kMenuNro);
    bool startup_error=false;nx2link::set_english(Flow::ReadSettings(Flow::kMenuCfg)["language"]=="en"); // (for an error before the menu starts)
    try{
        auto migration=nx2link::migrate_layout("sdmc:/",menu_path);menu_path=migration.executable;
        nx2link::confirm_update(std::filesystem::u8path(menu_path),NX2LINK_VERSION);
        if(lfs_in_place()){char rmsg[512]{};lfs_put_back(rmsg,sizeof rmsg);}
        menu.start();
    }
    catch(const std::exception& e){startup_error=true;menu.report(nx2link::say("Dados preservados","Data preserved"),std::string(e.what())+nx2link::say(". Feche o aplicativo para organizar as pastas.",". Close the application to organize the folders."));}
    nx2link::UpdateManifest pending_update;
    bool leave=false;Repeat up,down,left,right;
    // The menu is drawn when something in it may have changed, not all the time: a 4K picture is a lot of work for the CPU.
    u64 drawn_at=0,draw_cost=0;
    const auto show=[&]{
        const u64 begin=now_ms();menu.draw(*display.canvas);bool shown=false;
        if(!display.present(shown))return false;
        redraw=!shown||menu.loading();drawn_at=now_ms();draw_cost=drawn_at-begin;return true;
    };
    while(appletMainLoop()){
        bool resized=false;if(!display.follow(resized))break;
        redraw|=resized;
        padUpdate(&pad);auto bits=padGetButtonsDown(&pad);Keys k;
        k.a=bits&HidNpadButton_A;k.b=bits&HidNpadButton_B;k.x=bits&HidNpadButton_X;k.y=bits&HidNpadButton_Y;k.plus=bits&HidNpadButton_Plus;k.minus=bits&HidNpadButton_Minus;
        k.r=bits&HidNpadButton_R;k.l=bits&HidNpadButton_L;k.zl=bits&HidNpadButton_ZL;k.zr=bits&HidNpadButton_ZR;
        if(startup_error){if(k.b||k.plus)break;if(redraw||now_ms()-drawn_at>=1000){if(!show())break;}else svcSleepThread(8000000);continue;}
        // Directions repeat while held. Left and right only in the library: elsewhere they change values.
        const auto held=padGetButtons(&pad);const auto now=now_ms();const bool across=menu.in_library();
        k.up=up.step(bits&HidNpadButton_AnyUp,held&HidNpadButton_AnyUp,now);k.down=down.step(bits&HidNpadButton_AnyDown,held&HidNpadButton_AnyDown,now);
        k.left=left.step(bits&HidNpadButton_AnyLeft,across&&(held&HidNpadButton_AnyLeft),now);k.right=right.step(bits&HidNpadButton_AnyRight,across&&(held&HidNpadButton_AnyRight),now);
        redraw|=bits||k.up||k.down||k.left||k.right;
        bool completed_job=false;
        if(job){
            if(k.b)job->cancel.store(true);
            if(job->done.load()){
                threadWaitForExit(&job->thread);threadClose(&job->thread);
                if(job->success&&job->cancel.load()&&job->request.action==Action::Launch){job->success=false;job->result=menu.tr("Preparação cancelada antes de iniciar o jogo. Cache verificado preservado.","Preparation canceled before launching the game. Verified cache preserved.");}
                if(job->success&&job->request.action==Action::Launch){
                    const auto loader=Flow::OnCard(Flow::kGameNro);
                    const std::string args=nx2link::launch_arguments(loader,Flow::OnCard(job->request.path),menu_path,job->request.memory.loader_mb,menu.game_language_code());
                    launch_trace("handoff.begin",loader);
                    const auto next_rc=envSetNextLoad(loader.c_str(),args.c_str());
                    launch_trace("handoff.result",std::to_string(next_rc));
                    if(R_SUCCEEDED(next_rc))leave=true;
                    else{job->success=false;job->result=menu.tr("O hbmenu não aceitou iniciar o carregador. Consulte os registros.","hbmenu refused to start the loader. Check the logs.");}
                }
                if(job->success&&job->request.action==Action::LaunchSw1Direct){
                    const std::string loader="sdmc:/switch/n-launcher/.runtime/n-launcher-sw1.nro";
                    const std::string target=!job->request.path.empty()
                        ?Flow::OnCard(job->request.path)
                        :("sdmc:/switch/n-launcher/"+job->request.id+"/game");
                    auto q=[](const std::string& s){return "\""+s+"\"";};
                    std::string args=q(loader)+" "+q(target)+" "+q("menu="+menu_path)+" "+q(std::string("by=N-Launcher-")+NX2LINK_VERSION);
                    if(!job->request.id.empty()){
                        auto dcfg=Flow::ReadSettings(std::string(Flow::kHome)+"/"+job->request.id+"/game.cfg");
                        if(!dcfg["sw1_program"].empty()){
                            const unsigned long pi=std::strtoul(dcfg["sw1_program"].c_str(),nullptr,10);
                            if(pi>0&&pi<=15)args+=" "+q("program="+std::to_string(pi));
                        }
                    }
                    launch_trace("handoff.sw1direct.begin",loader);
                    const auto next_rc=envSetNextLoad(loader.c_str(),args.c_str());
                    launch_trace("handoff.sw1direct.result",std::to_string(next_rc));
                    if(R_SUCCEEDED(next_rc))leave=true;
                    else{job->success=false;job->result=menu.tr("O hbmenu não aceitou iniciar o carregador direto SW1. Consulte os registros.","hbmenu refused to start the SW1 direct loader. Check the logs.");}
                }
                if(job->success&&job->request.action==Action::LaunchSw1){
                    lfs_ensure_standin_nso();
                    lfs_set_allow_exploit_manual(menu.allow_exploit_manual()?1:0);
                    LfsGame lg{};
                    lg.home=job->sw1_home.c_str();
                    lg.data=job->sw1_data.c_str();
                    lg.saves=job->sw1_saves.c_str();
                    job->sw1_aoc=job->sw1_data+"/aoc";  // (the game's DLC on the card, if any: lfs_run looks)
                    lg.aoc=job->sw1_aoc.c_str();
                    lg.aoc_off=job->request.dlc_off?1:0;
                    lg.mods=nullptr;
                    lg.name=job->sw1_name.c_str();
                    lg.title=job->sw1_info.title_id;
                    lg.kind=job->sw1_info.kind;
                    lg.aspace=job->sw1_info.aspace;
                    lg.save=job->sw1_info.save_size;
                    lg.journal=job->sw1_info.journal_size;
                    lg.mode=0;lg.chosen=0;lg.self=0;lg.warned=1;lg.bits_ok=1;
                    lg.whole=1;lg.self_saves=nullptr;lg.card_save=0;lg.ngc=0;lg.standin=1;lg.sdsaves=1;lg.svc_ok=1;
                    std::string sw1_mods_base=job->sw1_data+"/mods";
                    std::string sw1_mods_arg;
                    bool mods_on=true;
                    std::string mods_enabled;
                    bool has_mods_enabled=false;
                    if(!job->request.id.empty()){
                        auto dcfg=Flow::ReadSettings(std::string(Flow::kHome)+"/"+job->request.id+"/game.cfg");
                        if(dcfg["donor_mode"]=="chosen"&&!dcfg["donor_id"].empty()){
                            lg.mode=3;
                            lg.chosen=std::strtoull(dcfg["donor_id"].c_str(),nullptr,16);
                        }
                        if(dcfg["standin"]=="0"){lg.standin=0;lg.sdsaves=0;}
                        else if(dcfg["sd_saves"]=="0")lg.sdsaves=0;
                        if(dcfg["mods"]=="0")mods_on=false;
                        if(dcfg.find("mods_enabled")!=dcfg.end()){
                            has_mods_enabled=true;
                            mods_enabled=dcfg["mods_enabled"];
                        }
                        if(!dcfg["gpu_mb"].empty()){
                            const unsigned long gm=std::strtoul(dcfg["gpu_mb"].c_str(),nullptr,10);
                            if(gm>=32&&gm<=512)lg.gpu_mb=static_cast<unsigned>(gm);
                        }
                    }
                    {
                        std::error_code mec;
                        if(has_mods_enabled){
                            if(mods_enabled!="NONE"&&!mods_enabled.empty()){
                                std::size_t pos=0;int added=0;
                                while(pos<=mods_enabled.size()&&added<8){
                                    const std::size_t bar=mods_enabled.find('|',pos);
                                    const std::string tok=mods_enabled.substr(pos,bar==std::string::npos?std::string::npos:bar-pos);
                                    if(!tok.empty()){
                                        const std::string dir=(tok==".")?sw1_mods_base:(sw1_mods_base+"/"+tok);
                                        if(std::filesystem::is_directory(std::filesystem::u8path(dir),mec)&&!mec){
                                            if(!sw1_mods_arg.empty())sw1_mods_arg+='\n';
                                            sw1_mods_arg+=dir;
                                            ++added;
                                        }
                                    }
                                    if(bar==std::string::npos)break;
                                    pos=bar+1;
                                }
                                if(!sw1_mods_arg.empty())lg.mods=sw1_mods_arg.c_str();
                            }
                        }else if(mods_on&&std::filesystem::is_directory(std::filesystem::u8path(sw1_mods_base),mec)&&!mec){
                            lg.mods=sw1_mods_base.c_str();
                        }
                    }
                    if(lg.sdsaves&&!job->sw1_saves.empty()){
                        std::error_code bec;
                        const auto src_p=std::filesystem::u8path(job->sw1_saves);
                        bool has_files=false;
                        if(std::filesystem::is_directory(src_p,bec)&&!bec){
                            has_files=(std::filesystem::directory_iterator(src_p,bec)!=std::filesystem::directory_iterator());
                        }
                        if(has_files){
                            const auto tmp_p=std::filesystem::u8path(job->sw1_saves+".bak.tmp");
                            const auto bak_p=std::filesystem::u8path(job->sw1_saves+".bak");
                            remove_tree_horizon(tmp_p);
                            if(copy_tree_horizon(src_p,tmp_p)){
                                remove_tree_horizon(bak_p);
                                std::filesystem::rename(tmp_p,bak_p,bec);
                            }else{
                                remove_tree_horizon(tmp_p);
                            }
                        }
                    }
                    char lmsg[512]{};
                    const int lrc=lfs_launch(&lg,lmsg,sizeof lmsg);
                    if(lrc==0){framebufferClose(&display.fb);svcExitProcess();}
                    job->success=false;
                    job->result=lmsg[0]?std::string(lmsg):std::string(menu.tr("Não foi possível iniciar via LayeredFS.","Could not launch via LayeredFS."));
                }
                if(job->success&&job->request.action==Action::CheckUpdate&&job->cancel.load()){job->success=false;job->result=menu.tr("Verificação cancelada.","Check canceled.");}
                if(job->success&&job->request.action==Action::CheckUpdate&&job->newer){pending_update=job->manifest;menu.offer_update(job->beta?(pending_update.version+" (Beta)"):pending_update.version,pending_update.size);}
                else if(job->success&&job->request.action==Action::InstallUpdate)menu.offer_restart();
                else if(job->automatic)menu.finish_auto_check(!job->success,job->cancel.load());
                else menu.finish_job(job->success?menu.tr("Operação concluída","Operation complete"):menu.tr("Operação interrompida","Operation interrupted"),job->result+menu.tr("\nRegistro: /switch/n-launcher/logs/","\nLog: /switch/n-launcher/logs/"));
                job.reset();completed_job=redraw=true;
            }else{std::lock_guard<std::mutex> guard(job->lock);menu.report(job->request.action==Action::CheckUpdate||job->request.action==Action::InstallUpdate?menu.tr("Atualizações","Updates"):menu.tr("Preparando e verificando","Preparing and verifying"),job->message,true,job->fraction.load());}
        }
        if(leave)break;
        // A newly displayed update prompt requires a fresh confirmation press.
        if(completed_job)k={};
        auto req=menu.update(k);bool automatic_request=menu.begin_startup_check(req.action,bool(job));
        if(automatic_request)req.action=Action::CheckUpdate;
        if(req.action==Action::Exit)break;
        if(req.action==Action::Restart){
            const std::string args="\""+menu_path+"\"";
            if(R_SUCCEEDED(envSetNextLoad(menu_path.c_str(),args.c_str()))){leave=true;break;}
            menu.offer_restart();
        }else if(req.action==Action::ListDonors){
            lfs_set_allow_exploit_manual(menu.allow_exploit_manual()?1:0);
            uint64_t ids[64]{};char names[64][80]{};
            const uint64_t gtid=req.id.empty()?0:std::strtoull(req.id.c_str(),nullptr,16);
            const bool is_sw2_title=(gtid>>56)==0x04;
            int dkind=is_sw2_title?2:1,daspace=-1;
            if(!req.id.empty()){
                nx2link::Sw1ExtractInfo ex{};
                if(nx2link::read_extracted_sw1_info(std::filesystem::u8path(Flow::OnCard(std::string(Flow::kHome)+"/"+req.id+"/game")),ex)){
                    if(ex.kind>0)dkind=(is_sw2_title&&ex.kind==1)?2:ex.kind;
                    daspace=ex.aspace;
                }
            }
            const int n=lfs_titles(dkind,daspace,gtid,0,ids,names,64);
            std::vector<DonorEntry> list;
            for(int i=0;i<n;++i)list.push_back({ids[i],names[i]});
            menu.open_donors(std::move(list));
        }else if(req.action==Action::Logs){
            std::ifstream in("sdmc:/switch/n-launcher/logs/menu-operation.log",std::ios::binary);std::string tail;
            if(in){in.seekg(0,std::ios::end);std::streamoff bytes=in.tellg();in.seekg(bytes>8192?bytes-8192:0);tail.assign(std::istreambuf_iterator<char>(in),{});}
            menu.report(menu.tr("Última operação","Last operation"),tail.empty()?menu.tr("Nenhum registro disponível ainda.","No logs available yet."):tail);
        }else if((req.action==Action::Launch||req.action==Action::LaunchSw1Direct)&&(!envHasNextLoad()||smGetServiceOverride(smEncodeName("ldr:ro"))==INVALID_HANDLE)){
            menu.report(menu.tr("Sessão necessária","Session required"),menu.tr("Abra pelo hbmenu com kaiHEN ativo. Esta homebrew utiliza a sessão existente; ela não instala ou reativa o kaiHEN.","Launch through hbmenu with kaiHEN active. This homebrew uses the existing session; it does not install or reactivate kaiHEN."));
        }else if(req.action==Action::Launch&&!begin_launch_trace(Flow::OnCard(req.path))){
            menu.report(menu.tr("Não foi possível iniciar","Could not start"),menu.tr("Não foi possível preservar o registro de abertura no SD. Confira o espaço livre e os arquivos de logs.","Could not write the launch trace to the SD card. Check free space and log files."));
        }else if(req.action!=Action::None){
            job=std::make_unique<Job>();job->request=req;job->automatic=automatic_request;job->english=menu.is_english();job->beta=menu.beta_channel();job->executable=std::filesystem::u8path(menu_path);if(req.action==Action::InstallUpdate)job->manifest=pending_update;
            auto rc=threadCreate(&job->thread,work,job.get(),nullptr,0x40000,0x2c,-2);
            if(R_SUCCEEDED(rc)){rc=threadStart(&job->thread);if(R_FAILED(rc))threadClose(&job->thread);}
            if(R_FAILED(rc)){job.reset();if(automatic_request)menu.finish_auto_check(true);else menu.report(menu.tr("Não foi possível iniciar","Could not start"),menu.tr("A operação não começou. Seus arquivos não foram alterados.","The operation did not start. Your files were not modified."));}
            else menu.report(automatic_request?menu.tr("Verificando atualizações ao abrir","Checking for updates on startup"):menu.tr("Iniciando verificação","Starting verification"),menu.tr("Aguarde…","Please wait…"),true);
        }
        // While a job runs its progress is shown, but drawing takes at most a fifth of the time: the rest is the job's.
        // And once a second whatever happens, should the system have dropped the picture.
        const u64 since=now_ms()-drawn_at;
        if(redraw||since>=1000||(job&&since>=std::max<u64>(16,draw_cost*4))){if(!show())break;}
        else svcSleepThread(8000000);
    }
    // Do not release shared buffers while a native worker still owns them.
    if(job){job->cancel.store(true);threadWaitForExit(&job->thread);threadClose(&job->thread);}
    if(leave)launch_trace("frontend.exit.for.next_app");
    framebufferClose(&display.fb);return 0;
}
