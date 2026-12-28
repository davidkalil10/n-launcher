// SPDX-License-Identifier: GPL-2.0-or-later
// N Launcher frontend. Uses the nx2-flow/Toronja software canvas; upstream notices are preserved.
#include "nx2link/language.hpp"
#include "gui.hpp"
#include "images.h"
#include "nx2link/sw1_container.hpp"
#include "nx2link/version.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <stdexcept>

namespace nlauncher {
using namespace SwitchFrontend::Ui;
namespace {
const u32 bg=MakeColor(12,17,25),panel=MakeColor(22,29,40),line=MakeColor(43,54,70);
const u32 white=MakeColor(238,244,250),muted=MakeColor(144,162,184),accent=MakeColor(80,226,184);
const u32 focus_fill=MakeColor(36,72,69),well=MakeColor(35,48,63),warn=MakeColor(255,171,123),sw1_color=MakeColor(96,198,255);
// What each view has on screen: games across and rows down.
struct Shape {int columns,rows;};
constexpr Shape shape(View v){return v==View::Grid?Shape{8,3}:v==View::List?Shape{1,9}:Shape{3,3};}
// The picture at side x side, center-cropped to a square when rectangular, each new pixel the average of the old ones it covers.
Image scaled(const Image& i,int side){
    Image out;out.w=out.h=side;out.px.resize(std::size_t(side)*side);
    const int sq=std::min(i.w,i.h),ox=(i.w-sq)/2,oy=(i.h-sq)/2;
    if(side>sq){ // Larger than the picture: between its pixels.
        for(int y=0;y<side;++y)for(int x=0;x<side;++x){
            const float fx=std::clamp((x+.5f)*sq/side-.5f,0.f,float(sq-1)),fy=std::clamp((y+.5f)*sq/side-.5f,0.f,float(sq-1));
            const int x0=ox+int(fx),y0=oy+int(fy),x1=std::min(x0+1,ox+sq-1),y1=std::min(y0+1,oy+sq-1);
            const u32 wx=u32((fx-int(fx))*256),wy=u32((fy-int(fy))*256);
            const u32 p[4]={i.px[std::size_t(y0)*i.w+x0],i.px[std::size_t(y0)*i.w+x1],i.px[std::size_t(y1)*i.w+x0],i.px[std::size_t(y1)*i.w+x1]};
            u8 v[3];
            for(int k=0;k<3;++k){const auto at=[&](int n){return (p[n]>>(8*k))&0xff;};
                v[k]=u8(((at(0)*(256-wx)+at(1)*wx)*(256-wy)+(at(2)*(256-wx)+at(3)*wx)*wy+32768)>>16);}
            out.px[std::size_t(y)*side+x]=MakeColor(v[0],v[1],v[2]);
        }
        return out;
    }
    for(int y=0;y<side;++y)for(int x=0;x<side;++x){
        const int x0=ox+x*sq/side,x1=ox+std::max(x*sq/side+1,(x+1)*sq/side),y0=oy+y*sq/side,y1=oy+std::max(y*sq/side+1,(y+1)*sq/side);
        u32 sum[3]={};
        for(int yy=y0;yy<y1;++yy)for(int xx=x0;xx<x1;++xx)for(int k=0;k<3;++k)sum[k]+=(i.px[std::size_t(yy)*i.w+xx]>>(8*k))&0xff;
        const u32 n=u32(x1-x0)*u32(y1-y0);
        out.px[std::size_t(y)*side+x]=MakeColor(u8(sum[0]/n),u8(sum[1]/n),u8(sum[2]/n));
    }
    return out;
}
std::string lower_ext(const std::string& name){
    const auto dot=name.rfind('.');
    if(dot==std::string::npos)return {};
    std::string ext=name.substr(dot);
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char ch){return char(std::tolower(ch));});
    return ext;
}
bool is_cover_image(const std::string& name){
    const auto ext=lower_ext(name);
    return ext==".jpg"||ext==".jpeg"||ext==".png";
}
std::string custom_cover_path(const std::string& id){
    if(id.empty())return {};
    for(const char* ext:{".jpg",".jpeg",".png"}){
        const std::string p=std::string(Flow::kCovers)+"/"+id+ext;
        if(Flow::Exists(p))return p;
    }
    return {};
}
bool copy_card_file(const std::string& from_card,const std::string& to_card,std::string& err){
    std::FILE* in=std::fopen(Flow::OnCard(from_card).c_str(),"rb");
    if(!in){err="Could not open source file";return false;}
    std::FILE* out=std::fopen(Flow::OnCard(to_card).c_str(),"wb");
    if(!out){std::fclose(in);err="Could not create destination file";return false;}
    std::vector<char> buf(64*1024);
    bool ok=true;
    for(;;){
        const std::size_t n=std::fread(buf.data(),1,buf.size(),in);
        if(n==0){ok=std::ferror(in)==0;break;}
        if(std::fwrite(buf.data(),1,n,out)!=n){ok=false;break;}
    }
    std::fclose(in);
    if(std::fclose(out)!=0||!ok){
        std::remove(Flow::OnCard(to_card).c_str());
        err="Could not write destination file";
        return false;
    }
    return true;
}
bool clear_custom_cover(const std::string& id){
    if(id.empty())return false;
    bool removed=false;
    for(const char* ext:{".jpg",".jpeg",".png"}){
        const std::string p=std::string(Flow::kCovers)+"/"+id+ext;
        if(std::remove(Flow::OnCard(p).c_str())==0)removed=true;
    }
    return removed;
}
}
// The canvas in the menu's units, 1280x720 whatever its size. Edges are rounded to pixels, not widths, so that what touches
// in one size touches in every size.
class Surface {
public:
    explicit Surface(Canvas& canvas):c(canvas),scale(float(canvas.Height())/kPanelH){}
    int px(int units)const{return int(std::lround(units*scale));}
    Canvas& canvas(){return c;}
    void Clear(u32 color){c.Clear(color);}
    void FillRect(int x,int y,int w,int h,u32 color){
        const int x0=px(x),y0=px(y),x1=px(x+w),y1=px(y+h);const u32 alpha=color>>24;
        if(alpha==0xff){c.FillRect(x0,y0,x1-x0,y1-y0,color);return;}
        // The shade behind a window covers the whole screen: what Canvas::Blend gives, from a table.
        const u32 a=alpha*alpha/255;u32 table[3][256];
        for(u32 k=0;k<3;++k)for(u32 v=0;v<256;++v)table[k][v]=((((color>>(8*k))&0xff)*a+v*(255-a))/255)<<(8*k);
        for(int yy=std::max(0,y0);yy<std::min(c.Height(),y1);++yy){
            u32* row=c.Data()+std::size_t(yy)*c.Width();
            for(int xx=std::max(0,x0);xx<std::min(c.Width(),x1);++xx)row[xx]=0xff000000u|table[0][row[xx]&0xff]|table[1][(row[xx]>>8)&0xff]|table[2][(row[xx]>>16)&0xff];
        }
    }
    void FillRoundRect(int x,int y,int w,int h,int r,u32 color){const int x0=px(x),y0=px(y);c.FillRoundRect(x0,y0,px(x+w)-x0,px(y+h)-y0,px(r),color);}
private:
    Canvas& c;
    float scale;
};
namespace {
// Drawn as it is, its corners cut the way Canvas::FillRoundRect cuts them.
void image(Surface& s,const Image& i,int ux,int uy,int ur=0){
    Canvas& c=s.canvas();const int x=s.px(ux),y=s.px(uy),r=s.px(ur);
    for(int row=0;row<i.h;++row){
        const int t=row<r?r-1-row:row>=i.h-r?row-(i.h-r):-1;
        const int cut=t<0?0:r-int(std::sqrt(float(r*r-t*t)));
        std::copy_n(i.px.data()+std::size_t(row)*i.w+cut,i.w-2*cut,c.Data()+std::size_t(y+row)*c.Width()+x+cut);
    }
}
Flow::Settings game_settings(const Flow::Game& game){
    auto path=game.Folder()+"/game.cfg";auto file=std::filesystem::u8path(Flow::OnCard(path));auto backup=file;backup+=".profile-backup";
    if(!std::filesystem::exists(file)&&std::filesystem::exists(backup))std::filesystem::rename(backup,file);
    return Flow::ReadSettings(path);
}
void save_memory(const Flow::Game& game,const nx2link::MemoryProfile& memory){
    auto path=game.Folder()+"/game.cfg";auto cfg=game_settings(game);cfg["memory"]=memory.game_mb?std::to_string(memory.game_mb):"";cfg["room"]=memory.loader_mb?std::to_string(memory.loader_mb):"";
    auto expected=cfg;for(auto it=expected.begin();it!=expected.end();)if(it->second.empty())it=expected.erase(it);else ++it;
    auto stage=path+".profile-part";
    if(!Flow::WriteSettings(stage,cfg)||Flow::ReadSettings(stage)!=expected)throw std::runtime_error(nx2link::say("Não foi possível conferir o perfil gravado","Could not verify the saved profile"));
    auto file=std::filesystem::u8path(Flow::OnCard(path)),temporary=std::filesystem::u8path(Flow::OnCard(stage));auto backup=file;backup+=".profile-backup";
    bool existed=std::filesystem::exists(file);if(existed){std::filesystem::remove(backup);std::filesystem::rename(file,backup);}
    try{std::filesystem::rename(temporary,file);}catch(...){if(existed)std::filesystem::rename(backup,file);throw;}
    std::error_code ec;std::filesystem::remove(backup,ec);
    auto told_path=std::filesystem::u8path(Flow::OnCard(game.Folder()+"/told"));
    if(memory.game_mb){
        std::ofstream tf(told_path,std::ios::binary|std::ios::trunc);
        if(tf)tf<<memory.game_mb<<"\n";
    }else{
        std::filesystem::remove(told_path,ec);
    }
}
std::string parent(std::string p){auto n=p.find_last_of('/');return n==0?"/":p.substr(0,n);}
bool sw1_extracted(const Flow::Game& g){return !g.id.empty()&&Flow::Exists(g.Folder()+"/game/info.txt");}
std::string effective_update(const Flow::Game& g){
    if(!g.id.empty()){
        auto cfg=game_settings(g);
        if(cfg["update_path"]=="off")return {};
        if(!cfg["update_path"].empty()&&Flow::Exists(cfg["update_path"]))return cfg["update_path"];
    }
    return g.update_path;
}
bool update_is_disabled(const Flow::Game& g){
    return !g.id.empty()&&game_settings(g)["update_path"]=="off";
}
// The game's DLC files chosen in the update picker (game.cfg dlc_paths, card paths joined by '|'), those still on the card.
std::vector<std::string> picked_dlcs(const Flow::Game& g){
    std::vector<std::string> out;
    if(g.id.empty())return out;
    const std::string all=game_settings(g)["dlc_paths"];
    for(size_t at=0;at<all.size();){
        const size_t end=std::min(all.find('|',at),all.size());
        const std::string one=all.substr(at,end-at);
        if(!one.empty()&&Flow::Exists(one)&&std::find(out.begin(),out.end(),one)==out.end())out.push_back(one);
        at=end+1;
    }
    return out;
}
// Every DLC package of the game: those found in the games folder (the library pairs them by id) and those picked by hand.
std::vector<std::string> game_dlcs(const Flow::Game& g){
    auto out=picked_dlcs(g);
    for(const auto& one:g.dlc_paths)if(std::find(out.begin(),out.end(),one)==out.end())out.push_back(one);
    return out;
}
// The game's DLC turned off (game.cfg dlc=0): none extracted, and the game is told it has none. On by default.
bool dlc_is_off(const Flow::Game& g){return !g.id.empty()&&game_settings(g)["dlc"]=="0";}
bool sw1_direct_supported(const Flow::Game& g){return g.is_switch1&&(g.format=="nsp"||g.format=="xci"||g.format=="sw1");}
bool sw1_direct_enabled(const Flow::Game& g){return sw1_direct_supported(g)&&!g.id.empty()&&game_settings(g)["sw1_direct"]=="1";}
bool sw1_overlay_enabled(const Flow::Game& g){return !g.id.empty()&&game_settings(g)["overlay"]=="on";}
int sw1_program_index(const Flow::Game& g){
    if(g.id.empty())return 0;
    const std::string v=game_settings(g)["sw1_program"];
    if(v.empty())return 0;
    const unsigned long n=std::strtoul(v.c_str(),nullptr,10);
    return n<=15?int(n):0;
}
bool compat_modules_ready(){
    auto has_all=[](const std::string& dir){
        return Flow::Exists(dir+"/compat0.nso.zst")&&Flow::Exists(dir+"/compat1.nso.zst")&&Flow::Exists(dir+"/compat2.nso.zst");
    };
    return has_all(std::string(Flow::kHome)+"/compat")||has_all("/nx2-flow/compat");
}
// What a Switch 1 package on the card is to a game: 1 an update, 2 one of its DLC, 3 another game's DLC, 0 neither or not
// read (no prod.keys, not a Switch 1 package).
int package_role(const std::string& card_path,const std::string& game_id){
    try{
        nx2link::KeySet keys;std::string kp,ke,e;
        if(!nx2link::load_default_prod_keys(Flow::CardRoot(),keys,kp,ke))return 0;
        nx2link::Input in{std::filesystem::u8path(Flow::OnCard(card_path))};
        nx2link::Sw1Metadata m;
        if(!nx2link::read_sw1_metadata(in,keys,m,e))return 0;
        if(m.is_dlc){
            char hex[20];std::snprintf(hex,sizeof hex,"%016llx",static_cast<unsigned long long>(nx2link::aoc_application_of(m.title_id)));
            std::string id=game_id;for(auto& c:id)c=char(std::tolower(static_cast<unsigned char>(c)));
            return id==hex?2:3;
        }
        return m.is_update?1:0;
    }catch(const std::exception&){return 0;}
}
std::string basename_of(const std::string& p){auto n=p.find_last_of('/');return n==std::string::npos?p:p.substr(n+1);}
struct GameLangOption { const char* code; const char* pt; const char* en; };
constexpr GameLangOption kGameLangs[]={
    {"","Sistema (padrão)","System (default)"},
    {"pt-BR","Português (BR)","Portuguese (BR)"},
    {"es-419","Español (LatAm)","Spanish (LatAm)"},
    {"es","Español (ES)","Spanish (ES)"},
    {"en-US","English (US)","English (US)"},
    {"en-GB","English (UK)","English (UK)"},
    {"fr","Français (FR)","French (FR)"},
    {"fr-CA","Français (CA)","French (CA)"},
    {"de","Deutsch","German"},
    {"it","Italiano","Italian"},
    {"nl","Nederlands","Dutch"},
    {"ru","Russian (ru)","Russian (ru)"},
    {"ja","Japanese (ja)","Japanese (ja)"},
    {"ko","Korean (ko)","Korean (ko)"},
    {"zh-Hans","Chinese Simp.","Chinese Simp."},
    {"zh-Hant","Chinese Trad.","Chinese Trad."}
};
constexpr int kGameLangCount=int(sizeof(kGameLangs)/sizeof(kGameLangs[0]));
int find_game_lang(const std::string& code){
    for(int i=0;i<kGameLangCount;++i)if(code==kGameLangs[i].code)return i;
    return 0;
}
bool remove_tree_safe(const std::filesystem::path& p,std::string& err,int depth=0){
    if(depth>32){err="Directory too deep";return false;}
    std::error_code ec;
    if(!std::filesystem::exists(p,ec))return true;
    if(std::filesystem::is_directory(p,ec)){
        std::vector<std::filesystem::path> children;
        {
            std::filesystem::directory_iterator it(p,ec);
            if(ec){err=ec.message();return false;}
            for(;it!=std::filesystem::directory_iterator();it.increment(ec)){
                if(ec){err=ec.message();return false;}
                children.push_back(it->path());
            }
        }
        // Directory handle must be closed before unlinking children on Horizon OS sdmc:.
        for(const auto& ch:children){
            if(!remove_tree_safe(ch,err,depth+1))return false;
        }
    }
    std::filesystem::remove(p,ec);
    if(ec){
        std::error_code ec2;
        if(std::filesystem::exists(p,ec2)){err=ec.message();return false;}
    }
    return true;
}
}
void Menu::text(Surface& c,int x,int y,std::string_view s,int size,u32 color){font.Draw(c.canvas(),c.px(x),c.px(y),s,c.px(size),color?color:white);}
int Menu::px(int units)const{return int(std::lround(units*scale));}
// In the menu's units, by the letters as they are drawn at this resolution.
int Menu::measure(std::string_view s,int size){return int(std::ceil(font.Measure(s,px(size))/scale));}
std::vector<std::string> Menu::wrap(std::string_view s,int size,int width){return WrapLines(font,s,px(size),px(width));}
std::string Menu::fit(std::string s,int width,int size){
    if(measure(s,size)<=width)return s;
    while(!s.empty()&&measure(s+"…",size)>width){auto pos=s.size()-1;while(pos>0&&(static_cast<unsigned char>(s[pos])&0xc0)==0x80)--pos;s.resize(pos);}
    return s+"…";
}
void Menu::save(){auto cfg=Flow::ReadSettings(Flow::kMenuCfg);cfg["games"]=folder;Flow::WriteSettings(Flow::kMenuCfg,cfg);}
bool Menu::set_view(View next){
    auto cfg=Flow::ReadSettings(Flow::kMenuCfg);
    cfg["library_view"]=next==View::Grid?"grid":next==View::List?"list":"cards";
    if(!Flow::WriteSettings(Flow::kMenuCfg,cfg))return false;
    view=next;return true;
}
const char* Menu::view_label()const{return view==View::Grid?tr("Capas","Covers"):view==View::List?tr("Lista","List"):tr("Cartões","Cards");}
// The first game on screen. Cards turn page by page; the other views scroll by rows, with the selected one near the middle.
int Menu::first_shown()const{
    const auto [columns,rows]=shape(view);
    if(view==View::Cards)return selected/(columns*rows)*(columns*rows);
    const int total=(int(games.size())+columns-1)/columns;
    return std::clamp(selected/columns-rows/2,0,std::max(0,total-rows))*columns;
}
void Menu::move_selection(const Keys& k){
    const auto [columns,rows]=shape(view);
    const int last=int(games.size())-1,side=view==View::List?rows:1; // (a list has no columns: left and right turn pages)
    if(k.right)selected=std::min(selected+side,last);
    if(k.left)selected=std::max(0,selected-side);
    if(k.down&&selected/columns<last/columns)selected=std::min(selected+columns,last);
    if(k.up&&selected>=columns)selected-=columns;
}
// The game's cover at this size, or null when it has none (or none yet: `budget` is how many may still be read in this frame).
const Image* Menu::cover(const Flow::Game& g,int side,int& budget){
    const std::string key=!g.id.empty()?g.id:g.path;
    auto it=icons.find(key);
    if(it==icons.end()){
        if(budget<=0){covers_left=true;return nullptr;}
        it=icons.try_emplace(key).first;
        if(!g.id.empty()){
            --budget;
            const std::string custom=custom_cover_path(g.id);
            const std::string art_path=!custom.empty()?custom:(std::string(Flow::kCache)+"/"+g.id+".jpg");
            Images::LoadFile(Flow::OnCard(art_path),it->second.full,scale>2?512:256);
        }
    }
    auto& c=it->second;
    if(c.full.Empty())return nullptr;
    if(c.shown.w!=px(side))c.shown=scaled(c.full,px(side));
    return &c.shown;
}
// A game in one line, for the views without a card of details.
std::string Menu::summary(const Flow::Game& g)const{
    if(!g.error.empty())return tr("VERIFICAR ARQUIVO","CHECK FILE");
    if(sw1_direct_enabled(g))return badge(g)+tr(" · DIRETO"," · DIRECT");
    return badge(g)+(g.is_switch1&&g.format!="sw1"&&sw1_extracted(g)?tr(" · PRONTO"," · READY"):"");
}
std::string Menu::badge(const Flow::Game& g)const{
    std::string out=g.format=="nup"?(g.is_switch1?"SW1 · NUP":"SW2 · NUP"):(g.format=="xci"?"SW1 · XCI":g.format=="nsz"?"SW1 · NSZ":g.format=="sw1"?tr("SW1 · PRONTO","SW1 · READY"):"SW1 · NSP");
    if(g.parts>1)out+=" · "+std::to_string(g.parts)+tr("P","P");
    if(!g.update_path.empty())out+=" · +UPD";
    if(!g.dlc_paths.empty())out+=" · +DLC";
    return out;
}
void Menu::scan(){
    const auto before=selected<int(games.size())?games[selected]:Flow::Game{};
    games=Flow::ScanGames(folder);
    for(auto& g:games){
        if(!g.is_switch1&&g.format=="nup"&&!g.id.empty()&&Flow::ReadSettings(g.Folder()+"/game.cfg")["force_lfs"]=="1")
            g.is_switch1=true;
    }
    if(library_filter==1){
        games.erase(std::remove_if(games.begin(),games.end(),[](const Flow::Game& g){return g.path.empty();}),games.end());
    }else if(library_filter==2){
        games.erase(std::remove_if(games.begin(),games.end(),[](const Flow::Game& g){return !g.is_switch1||!sw1_extracted(g);}),games.end());
    }
    // Stay on the same game when the list around it changed.
    const auto same=std::find_if(games.begin(),games.end(),[&](const Flow::Game& g){return g.path==before.path&&g.id==before.id;});
    selected=same!=games.end()?int(same-games.begin()):std::min(selected,std::max(0,int(games.size())-1));
    icons.clear();
}
std::string Menu::game_language_code()const{
    return (game_lang>=0&&game_lang<kGameLangCount)?std::string(kGameLangs[game_lang].code):std::string{};
}
void Menu::start(){auto cfg=Flow::ReadSettings(Flow::kMenuCfg);automatic_updates=cfg["check_updates"]!="0";startup_check_pending=automatic_updates;english=cfg["language"]=="en";nx2link::set_english(english);beta_updates=cfg["update_channel"]=="beta";allow_exploit_donors=cfg["allow_exploit_donors"]=="1";library_filter=cfg["library_filter"]=="folder"?1:cfg["library_filter"]=="extracted"?2:0;view=cfg["library_view"]=="grid"?View::Grid:cfg["library_view"]=="list"?View::List:View::Cards;game_lang=find_game_lang(cfg["game_language"]);if(cfg.count("games")&&Flow::IsFolder(cfg["games"]))folder=cfg["games"];scan();}
void Menu::folders(){dirs=Flow::ListFolders(picker);dirs.erase(std::remove_if(dirs.begin(),dirs.end(),[](const std::string& s){auto tail=s.size()>=4?s.substr(s.size()-4):"";std::transform(tail.begin(),tail.end(),tail.begin(),[](unsigned char c){return std::tolower(c);});return tail==".nup"||tail==".nsp"||tail==".nsz"||tail==".xci";}),dirs.end());folder_cursor=0;}
std::vector<std::string> Menu::message_lines(){
    std::vector<std::string> lines;std::istringstream input(detail);std::string paragraph;
    while(std::getline(input,paragraph)){auto wrapped=wrap(paragraph,19,720);if(wrapped.empty())lines.emplace_back();else lines.insert(lines.end(),wrapped.begin(),wrapped.end());}
    return lines;
}
void Menu::report(std::string t,std::string d,bool b,float f){title=std::move(t);detail=std::move(d);if(!working||!b)cancel=false;working=b;progress=f;message_scroll=0;screen=Screen::Message;}
void Menu::finish_job(std::string t,std::string d){report(std::move(t),std::move(d));}
Request Menu::request(Action action){
    if(action==Action::None)return {};
    const auto upd=games[selected].format!="nup"?effective_update(games[selected]):std::string{};
    const auto dlcs=games[selected].format!="nup"?game_dlcs(games[selected]):std::vector<std::string>{};
    const bool dlc_off=games[selected].format!="nup"&&dlc_is_off(games[selected]);
    if(action==Action::LaunchSw1||action==Action::ListDonors){return {action,games[selected].path,games[selected].id,games[selected].title,{},upd,dlcs,dlc_off};}
    try{auto cfg=game_settings(games[selected]);return {action,games[selected].path,games[selected].id,games[selected].title,{nx2link::parse_memory(cfg["memory"],true),nx2link::parse_memory(cfg["room"],false)},upd,dlcs,dlc_off};}
    catch(const std::exception& e){report(tr("Perfil de memória inválido","Invalid memory profile"),std::string(e.what())+tr(". Abra Memória por jogo para restaurar o automático.",". Open Per-game memory to restore Automatic."));return {};}
}
void Menu::load_update_entries(){
    upd_entries.clear();
    upd_entries.push_back(std::string("[OFF] ")+tr("Desativar update (usar apenas jogo base)","Disable update (base game only)"));
    std::vector<std::string> files;
    auto subs=Flow::ListFolders(upd_picker,&files);
    for(const auto& d:subs){
        const auto ck=nx2link::detect_container_kind(d);
        if(ck==nx2link::ContainerKind::Nsp||ck==nx2link::ContainerKind::Nsz)upd_entries.push_back("[UPD] "+d);
        else if(ck==nx2link::ContainerKind::Unknown)upd_entries.push_back("[DIR] "+d);
    }
    for(const auto& f:files){
        const auto ck=nx2link::detect_container_kind(f);
        if(ck==nx2link::ContainerKind::Nsp||ck==nx2link::ContainerKind::Nsz)upd_entries.push_back("[UPD] "+f);
    }
    upd_cursor=0;
}
void Menu::open_update_picker(){
    upd_picker=Flow::IsFolder(folder)?folder:"/";
    load_update_entries();
    screen=Screen::UpdatePicker;
}
void Menu::load_cover_entries(){
    cover_entries.clear();
    if(!games.empty()&&!custom_cover_path(games[selected].id).empty()){
        cover_entries.push_back(std::string("[ORIG] ")+tr("Restaurar capa original (apaga a personalizada)","Restore original cover (deletes custom)"));
    }
    std::vector<std::string> files;
    auto subs=Flow::ListFolders(cover_picker,&files);
    for(const auto& d:subs)cover_entries.push_back("[DIR] "+d);
    for(const auto& f:files)if(is_cover_image(f))cover_entries.push_back("[IMG] "+f);
    cover_cursor=0;
}
void Menu::open_cover_picker(){
    const auto& g=games[selected];
    if(g.id.empty()){
        report(tr("Capa do jogo","Game cover"),tr("Abra ou prepare este jogo uma vez para identificar o Title ID primeiro.","Open or prepare this game once to identify its Title ID first."));
        return;
    }
    Flow::MakeFolders(Flow::kCovers);
    cover_confirm_restore=false;
    cover_picker=Flow::kCovers;
    load_cover_entries();
    // If /switch/n-launcher/covers has no images or subfolders yet, open at SD root so the user can browse directly.
    const bool has_nav=std::any_of(cover_entries.begin(),cover_entries.end(),[](const std::string& e){return e.rfind("[IMG] ",0)==0||e.rfind("[DIR] ",0)==0;});
    if(!has_nav){cover_picker="/";load_cover_entries();}
    screen=Screen::CoverPicker;
}
void Menu::open_memory(){
    if(games[selected].id.empty()){report(tr("Título não identificado","Unidentified title"),tr("Verifique o NUP antes de configurar o perfil.","Inspect the NUP before configuring its profile."));return;}
    try{auto cfg=game_settings(games[selected]);
        try{memory={nx2link::parse_memory(cfg["memory"],true),nx2link::parse_memory(cfg["room"],false)};}catch(...){memory={};}
        memory_cursor=0;screen=Screen::Memory;
    }catch(const std::exception& e){report(tr("Não foi possível abrir o perfil","Could not open profile"),e.what());}
}
void Menu::offer_update(const std::string& version,uint64_t size){working=false;update_version=version;update_size=size;screen=Screen::Update;}
void Menu::offer_restart(){working=false;screen=Screen::Restart;}
void Menu::load_game_mods(const Flow::Game& g){
    mod_entries.clear();
    if(g.id.empty())return;
    std::error_code ec;
    const auto mp=std::filesystem::u8path(Flow::OnCard(g.Folder()+"/mods"));
    if(!std::filesystem::is_directory(mp,ec)||ec)return;
    auto dir_has_file=[](const std::filesystem::path& p){
        std::error_code fec;
        if(!std::filesystem::is_directory(p,fec)||fec)return false;
        for(auto it=std::filesystem::recursive_directory_iterator(p,std::filesystem::directory_options::skip_permission_denied,fec);
            !fec&&it!=std::filesystem::recursive_directory_iterator();it.increment(fec)){
            if(it->is_regular_file(fec)&&!fec)return true;
        }
        return false;
    };
    std::vector<std::string> names;
    bool has_root=false;
    for(auto it=std::filesystem::directory_iterator(mp,ec);!ec&&it!=std::filesystem::directory_iterator();it.increment(ec)){
        std::error_code tec;
        const std::string nm=it->path().filename().u8string();
        if(nm.empty()||nm[0]=='.')continue;
        if(it->is_directory(tec)&&!tec){
            if(nm=="romfs"||nm=="exefs"){
                if(dir_has_file(it->path()))has_root=true;
            }else if(dir_has_file(it->path())){
                names.push_back(nm);
            }
        }else if(it->is_regular_file(tec)&&!tec){
            has_root=true;
        }
    }
    std::sort(names.begin(),names.end());
    if(has_root)names.push_back(".");
    if(names.empty())return;
    auto gcfg=game_settings(g);
    const auto it_en=gcfg.find("mods_enabled");
    if(it_en!=gcfg.end()){
        const std::string& v=it_en->second;
        for(const auto& nm:names){
            bool on=false;
            if(v!="NONE"){
                std::size_t pos=0;
                while(pos<=v.size()){
                    const std::size_t bar=v.find('|',pos);
                    const std::string tok=v.substr(pos,bar==std::string::npos?std::string::npos:bar-pos);
                    if(tok==nm){on=true;break;}
                    if(bar==std::string::npos)break;
                    pos=bar+1;
                }
            }
            mod_entries.push_back({nm,on});
        }
    }else{
        const bool def_on=(gcfg["mods"]!="0");
        for(const auto& nm:names)mod_entries.push_back({nm,def_on});
    }
}
void Menu::save_game_mods(const Flow::Game& g){
    if(g.id.empty())return;
    std::string val;
    for(const auto& m:mod_entries){
        if(!m.enabled)continue;
        if(!val.empty())val+='|';
        val+=m.name;
    }
    if(val.empty())val="NONE";
    auto cfg=game_settings(g);
    cfg["mods_enabled"]=val;
    cfg.erase("mods");
    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
}
void Menu::show_mods_help(const Flow::Game& g){
    const std::string base_rel=g.Folder()+"/mods";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(Flow::OnCard(base_rel)),ec);
    std::string msg=tr("Pasta de mods pronta!\n\nJogo: ","Mods folder ready!\n\nGame: ");
    msg+=g.title+" ("+g.id+")\n";
    msg+=tr("Pasta: SD:","Folder: SD:")+base_rel+"/\n\n";
    msg+=english
        ?("How to add mods (works the same for Switch 1 & Switch 2):\n"
          "1. Copy each mod's own folder (with romfs/ and/or exefs/*.ips) directly into:\n"
          "   SD:"+base_rel+"/\n"
          "   Example: SD:"+base_rel+"/GerudoJoueuse/romfs/...\n"
          "2. Reopen Y -> Game options -> Mods to see every mod in a checklist.\n"
          "3. Press A to enable or disable each mod individually without deleting files.")
        :("Como adicionar mods (funciona igual no Switch 1 e Switch 2):\n"
          "1. Copie a pasta mãe de cada mod (com romfs/ e/ou exefs/*.ips) diretamente para dentro de:\n"
          "   SD:"+base_rel+"/\n"
          "   Exemplo: SD:"+base_rel+"/GerudoJoueuse/romfs/...\n"
          "2. Volte em Y -> Opções do jogo -> Mods para ver todos os mods em lista.\n"
          "3. Aperte A para ativar ou desativar cada mod individualmente sem apagar os arquivos.");
    report(tr("Mods do jogo","Game mods"),msg);
}
void Menu::open_donors(std::vector<DonorEntry> list){
    working=false;donors=std::move(list);donor_cursor=0;selected_donor=0;donor_reqs.clear();
    if(!games.empty()&&!games[selected].id.empty()){
        auto cfg=game_settings(games[selected]);
        if(cfg["donor_mode"]=="chosen"&&!cfg["donor_id"].empty()){
            selected_donor=std::strtoull(cfg["donor_id"].c_str(),nullptr,16);
            for(size_t i=0;i<donors.size();++i)if(donors[i].id==selected_donor){donor_cursor=int(i)+1;break;}
        }
        nx2link::Sw1ExtractInfo ex;
        if(nx2link::read_extracted_sw1_info(std::filesystem::u8path(Flow::OnCard(games[selected].Folder()+"/game")),ex)){
            donor_reqs=nx2link::format_sw1_donor_reqs(ex,english);
        }else{
            donor_reqs=tr("Extraia o jogo uma vez para ver os requisitos de doador (SysRes / serviços).",
                          "Extract the game once to inspect donor requirements (SysRes / services).");
        }
    }
    screen=Screen::Donor;
}
bool Menu::begin_startup_check(Action requested,bool operation_active){
    if(!automatic_updates||requested==Action::CheckUpdate)startup_check_pending=false;
    if(!startup_check_pending||operation_active||!in_library()||requested!=Action::None)return false;
    startup_check_pending=false;return true;
}
void Menu::finish_auto_check(bool failed,bool canceled){working=false;cancel=false;screen=Screen::Library;update_notice=failed&&!canceled?tr("Não foi possível verificar atualizações. R permite tentar novamente.","Could not check for updates. Press R to try again."):"";}
Request Menu::update(Keys k){
    if(working){if(k.b)cancel=true;return {};}
    if(screen==Screen::Settings){
        if(k.b){screen=Screen::Library;return {};}
        if(k.up)settings_cursor=(settings_cursor+7)%8;
        if(k.down)settings_cursor=(settings_cursor+1)%8;
        if(k.a||k.left||k.right){
            auto cfg=Flow::ReadSettings(Flow::kMenuCfg);
            if(settings_cursor==0){
                cfg["check_updates"]=automatic_updates?"0":"1";
                if(Flow::WriteSettings(Flow::kMenuCfg,cfg))automatic_updates=!automatic_updates;
                else report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(settings_cursor==1){
                cfg["language"]=english?"pt":"en";
                if(Flow::WriteSettings(Flow::kMenuCfg,cfg)){english=!english;nx2link::set_english(english);scan();} // (a file's error is text too)
                else report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(settings_cursor==2){
                cfg["update_channel"]=beta_updates?"stable":"beta";
                if(Flow::WriteSettings(Flow::kMenuCfg,cfg))beta_updates=!beta_updates;
                else report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(settings_cursor==3){
                const int next=(library_filter+(k.left?2:1))%3;
                cfg["library_filter"]=next==1?"folder":next==2?"extracted":"all";
                if(Flow::WriteSettings(Flow::kMenuCfg,cfg)){library_filter=next;scan();}
                else report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(settings_cursor==4){
                if(!set_view(View((int(view)+(k.left?2:1))%3)))report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(settings_cursor==5){
                const int next=(game_lang+(k.left?kGameLangCount-1:1))%kGameLangCount;
                cfg["game_language"]=kGameLangs[next].code;
                if(Flow::WriteSettings(Flow::kMenuCfg,cfg))game_lang=next;
                else report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(settings_cursor==6){
                const bool next=!allow_exploit_donors;
                cfg["allow_exploit_donors"]=next?"1":"0";
                if(Flow::WriteSettings(Flow::kMenuCfg,cfg)){
                    allow_exploit_donors=next;
                    if(next){
                        report(tr("Atenção — risco ao desbloqueio","Warning — exploit risk"),
                               tr("Jogos de exploit (Civilization VII, SmileBASIC 4 e Seedsow Lullaby) agora aparecem na escolha MANUAL de doador (Y → Doador) com a marca [EXPLOIT!].\n\nEles NUNCA são escolhidos no modo automático.\n\nUse APENAS um título que você NÃO usa para ativar o desbloqueio — usar o jogo do seu exploit como doador pode afetar ou sobrescrever o save do desbloqueio!",
                                  "Exploit titles (Civilization VII, SmileBASIC 4, and Seedsow Lullaby) now appear in MANUAL donor selection (Y → Donor) marked [EXPLOIT!].\n\nThey are NEVER chosen in automatic mode.\n\nOnly pick a title you do NOT use to trigger your exploit — using your active exploit title as a donor may affect or overwrite its exploit save!"));
                    }
                }else report(tr("Não foi possível salvar","Could not save"),tr("A preferência anterior foi mantida.","The previous preference was kept."));
            }else if(k.a){
                screen=Screen::Library;
                return {Action::ExtractCompat,{},{}};
            }
        }
        return {};
    }
    if(screen==Screen::Message){
        if(k.a||k.b)screen=Screen::Library;
        if(k.up&&message_scroll>0)--message_scroll;
        auto count=message_lines().size();if(k.down&&message_scroll+9<count)++message_scroll;
        return {};
    }
    if(screen==Screen::Update){if(k.b)screen=Screen::Library;if(k.a)return {Action::InstallUpdate,{},{}};return {};}
    if(screen==Screen::Restart){if(k.a)return {Action::Restart,{},{}};if(k.b||k.plus)return {Action::Exit,{},{}};return {};}
    if(screen==Screen::UpdatePicker){
        if(k.up&&upd_cursor>0)--upd_cursor;
        if(k.down&&upd_cursor+1<int(upd_entries.size()))++upd_cursor;
        if(k.x){
            try{
                auto cfg=game_settings(games[selected]);cfg["update_path"]="";cfg["dlc_paths"]="";
                Flow::WriteSettings(games[selected].Folder()+"/game.cfg",cfg);
                report(tr("Update restaurado","Update reset"),tr("Seleção manual de update e DLC removida (voltou para detecção automática). DLC já extraído continua no cartão até re-extrair.","Manual update and DLC selection cleared (back to automatic detection). DLC already extracted stays on the card until re-extracted."));
            }catch(const std::exception& e){report(tr("Não foi possível salvar","Could not save"),e.what());}
            return {};
        }
        if(k.b){if(upd_picker=="/"||upd_picker==folder)screen=Screen::Options;else{upd_picker=parent(upd_picker);load_update_entries();}return {};}
        if(k.a&&!upd_entries.empty()){
            const std::string& item=upd_entries[upd_cursor];
            if(item.rfind("[OFF] ",0)==0){
                try{
                    auto cfg=game_settings(games[selected]);cfg["update_path"]="off";
                    if(!Flow::WriteSettings(games[selected].Folder()+"/game.cfg",cfg))throw std::runtime_error(tr("Não foi possível gravar game.cfg","Could not write game.cfg"));
                    report(tr("Update desativado","Update disabled"),tr("Este jogo será extraído sem update (apenas jogo base). Use X aqui para voltar ao automático.","This game will extract without updates (base game only). Press X here to restore automatic."));
                }catch(const std::exception& e){report(tr("Não foi possível salvar","Could not save"),e.what());}
                return {};
            }
            const bool is_dir=item.rfind("[DIR] ",0)==0;
            const std::string name=item.substr(6);
            const std::string full=(upd_picker=="/"?"":upd_picker)+"/"+name;
            if(is_dir){upd_picker=full;load_update_entries();}
            else{
                try{
                    auto cfg=game_settings(games[selected]);
                    const int role=package_role(full,games[selected].id);
                    if(role==3){report(tr("DLC de outro jogo","Another game's DLC"),name+tr("\nEste DLC não é deste jogo.","\nThis DLC belongs to another game."));return {};}
                    if(role==2){
                        auto list=picked_dlcs(games[selected]);
                        if(std::find(list.begin(),list.end(),full)==list.end())list.push_back(full);
                        std::string joined;for(const auto& one:list)joined+=(joined.empty()?"":"|")+one;
                        cfg["dlc_paths"]=joined;
                        if(cfg["update_path"]==full)cfg["update_path"]="";
                    }else cfg["update_path"]=full;
                    if(!Flow::WriteSettings(games[selected].Folder()+"/game.cfg",cfg))throw std::runtime_error(tr("Não foi possível gravar game.cfg","Could not write game.cfg"));
                    if(role==2)report(tr("DLC adicionado","DLC added"),name+tr("\nÉ extraído para o cartão (pasta aoc do jogo) ao iniciar ou em Y → Re-extrair; nada é instalado no console.","\nIt is extracted to the card (the game's aoc folder) when you launch or with Y → Re-extract; nothing is installed on the console."));
                    else report(tr("Update selecionado","Update selected"),name+tr("\nUse Y → Aplicar update / Re-extrair para instalar.","\nUse Y → Apply update / Re-extract to install."));
                }catch(const std::exception& e){report(tr("Não foi possível salvar","Could not save"),e.what());}
            }
        }
        return {};
    }
    if(screen==Screen::CoverPicker){
        if(cover_confirm_restore){
            if(k.b){cover_confirm_restore=false;return {};}
            if(k.a){
                cover_confirm_restore=false;
                const auto& g=games[selected];
                clear_custom_cover(g.id);
                icons.erase(g.id);
                report(tr("Capa original restaurada","Original cover restored"),
                       tr("A imagem personalizada foi apagada definitivamente. O jogo voltou a usar a capa original do arquivo.",
                          "The custom image has been permanently deleted. The game is back to using the original cover from the file."));
            }
            return {};
        }
        if(k.up&&cover_cursor>0)--cover_cursor;
        if(k.down&&cover_cursor+1<int(cover_entries.size()))++cover_cursor;
        auto ask_restore=[&]{
            const auto& g=games[selected];
            if(custom_cover_path(g.id).empty()){
                report(tr("Capa original","Original cover"),tr("Este jogo já está usando a capa original do arquivo.","This game is already using the original cover from the file."));
                return;
            }
            cover_confirm_restore=true;
        };
        if(k.x){ask_restore();return {};}
        if(k.b){if(cover_picker=="/")screen=Screen::Options;else{cover_picker=parent(cover_picker);load_cover_entries();}return {};}
        if(k.a&&!cover_entries.empty()){
            const std::string& item=cover_entries[cover_cursor];
            if(item.rfind("[ORIG] ",0)==0){ask_restore();return {};}
            const bool is_dir=item.rfind("[DIR] ",0)==0;
            const std::string name=item.substr(6);
            const std::string full=(cover_picker=="/"?"":cover_picker)+"/"+name;
            if(is_dir){cover_picker=full;load_cover_entries();return {};}
            const auto& g=games[selected];
            SwitchFrontend::Ui::Image probe;
            if(!Images::LoadFile(Flow::OnCard(full),probe,64)||probe.Empty()){
                report(tr("Imagem inválida","Invalid image"),name+tr("\nNão foi possível ler esta imagem. Use um arquivo .jpg ou .png válido.","\nCould not read this image. Please choose a valid .jpg or .png file."));
                return {};
            }
            const std::string ext=lower_ext(name)==".png"?".png":".jpg";
            const std::string dest=std::string(Flow::kCovers)+"/"+g.id+ext;
            Flow::MakeFolders(Flow::kCovers);
            if(full!=dest){
                std::string cerr;
                if(!copy_card_file(full,dest,cerr)){report(tr("Não foi possível salvar a capa","Could not save cover"),cerr);return {};}
                for(const char* other:{".jpg",".jpeg",".png"}){
                    const std::string p=std::string(Flow::kCovers)+"/"+g.id+other;
                    if(p!=dest)std::remove(Flow::OnCard(p).c_str());
                }
            }
            icons.erase(g.id);
            report(tr("Capa personalizada aplicada","Custom cover applied"),
                   name+tr("\nSalva em SD:/switch/n-launcher/covers/. Você pode restaurar a capa original do arquivo quando quiser em Y → Opções → Capa do jogo.",
                           "\nSaved to SD:/switch/n-launcher/covers/. You can restore the original cover from the file anytime in Y → Options → Game cover."));
        }
        return {};
    }
    if(screen==Screen::DeleteConfirm){
        if(k.b){screen=Screen::Options;return {};}
        const auto& g=games[selected];
        const bool has_orig=!g.path.empty(),has_prep=g.is_switch1&&sw1_extracted(g);
        std::vector<int> modes;
        if(has_orig&&has_prep)modes.push_back(0); // delete original only
        if(has_prep)modes.push_back(1);           // delete extracted game/ only
        if(has_orig)modes.push_back(2);           // delete original (+ extracted if any)
        if(modes.empty()){screen=Screen::Options;return {};}
        if(delete_cursor>=int(modes.size()))delete_cursor=int(modes.size())-1;
        if(k.up&&delete_cursor>0)--delete_cursor;
        if(k.down&&delete_cursor+1<int(modes.size()))++delete_cursor;
        if(k.a){
            try{
                const int mode=modes[delete_cursor];
                std::string derr;
                if(mode==0||mode==2){
                    if(!remove_tree_safe(std::filesystem::u8path(Flow::OnCard(g.path)),derr))throw std::runtime_error(derr);
                }
                if(mode==1||(mode==2&&has_prep)){
                    if(!remove_tree_safe(std::filesystem::u8path(Flow::OnCard(g.Folder()+"/game")),derr))throw std::runtime_error(derr);
                }
                scan();
                if(mode==0)report(tr("Arquivo original excluído","Original file deleted"),
                                  tr("Espaço liberado no cartão SD. A preparação extraída e os saves foram preservados.",
                                     "SD card space freed. The extracted game and saves were preserved."));
                else if(mode==1)report(tr("Preparação excluída","Preparation deleted"),
                                       has_orig?tr("Dados extraídos removidos. O arquivo original e os saves foram preservados.",
                                                   "Extracted data removed. The original file and saves were preserved.")
                                               :tr("Jogo removido da biblioteca. Os saves em lfs-save foram preservados.",
                                                   "Game removed from library. Saves in lfs-save were preserved."));
                else report(tr("Arquivos excluídos","Files deleted"),
                            tr("Jogo removido da biblioteca para liberar espaço no SD. Os saves foram preservados.",
                               "Game removed from library to free SD space. Saves were preserved."));
            }catch(const std::exception& e){report(tr("Não foi possível excluir","Could not delete"),e.what());}
        }
        return {};
    }
    if(screen==Screen::Donor){
        if(k.b){screen=Screen::Options;return {};}
        const int total=int(donors.size())+1; // 0 = Automatic, 1..N = installed Switch 1 titles
        if(k.up&&donor_cursor>0)--donor_cursor;
        if(k.down&&donor_cursor+1<total)++donor_cursor;
        if(k.a){
            try{
                auto cfg=game_settings(games[selected]);
                if(donor_cursor==0){cfg["donor_mode"]="auto";cfg["donor_id"]="";}
                else{
                    char hex[20];std::snprintf(hex,sizeof hex,"%016llx",static_cast<unsigned long long>(donors[donor_cursor-1].id));
                    cfg["donor_mode"]="chosen";cfg["donor_id"]=hex;
                }
                const auto path=games[selected].Folder()+"/game.cfg";
                if(!Flow::WriteSettings(path,cfg))throw std::runtime_error(tr("Não foi possível gravar game.cfg","Could not write game.cfg"));
                report(tr("Doador salvo","Donor saved"),donor_cursor==0?tr("Modo automático restaurado para este jogo.","Automatic donor restored for this game."):(std::string(tr("Doador definido: ","Donor set: "))+donors[donor_cursor-1].name));
            }catch(const std::exception& e){report(tr("Não foi possível salvar","Could not save"),e.what());}
        }
        return {};
    }
    if(screen==Screen::Memory){
        if(k.b){screen=Screen::Options;return {};}
        if(k.up||k.down)memory_cursor=1-memory_cursor;
        if(k.left||k.right){auto& v=memory_cursor==0?memory.game_mb:memory.loader_mb;v=nx2link::step_memory(v,k.right?1:-1,memory_cursor==0);}
        if(k.x)memory={};
        if(k.a){try{save_memory(games[selected],memory);report(tr("Perfil salvo","Profile saved"),tr("As reservas serão usadas ao abrir este jogo. O cache existente será mantido.","These reservations will be used when launching this game. Existing cache is preserved."));}catch(const std::exception& e){report(tr("Não foi possível salvar","Could not save"),std::string(e.what())+tr(". O perfil anterior foi preservado.",". The previous profile was preserved."));}}
        return {};
    }
    if(screen==Screen::Picker){
        if(k.up&&folder_cursor>0)--folder_cursor;
        if(k.down&&folder_cursor+1<int(dirs.size()))++folder_cursor;
        if(k.a&&!dirs.empty()){picker+=(picker=="/"?"":"/")+dirs[folder_cursor];folders();}
        if(k.b){if(picker=="/")screen=Screen::Library;else{picker=parent(picker);folders();}}
        if(k.y){folder=picker;save();scan();screen=Screen::Library;}
        return {};
    }
    if(screen==Screen::Mods){
        if(k.b){screen=Screen::Options;return {};}
        if(k.up&&mods_cursor>0)--mods_cursor;
        if(k.down&&mods_cursor+1<int(mod_entries.size()))++mods_cursor;
        if(k.a&&!mod_entries.empty()&&!games.empty()){
            mod_entries[mods_cursor].enabled=!mod_entries[mods_cursor].enabled;
            save_game_mods(games[selected]);
            return {};
        }
        if(k.x&&!games.empty()){show_mods_help(games[selected]);return {};}
        return {};
    }
    if(screen==Screen::Options){
        if(k.b){screen=Screen::Library;return {};}
        const int max_row=(!games.empty()&&games[selected].is_switch1&&games[selected].format!="nup")?(opt_sw1_direct?12:10):9;
        if(cursor>max_row)cursor=max_row;
        if(k.up&&cursor>0)--cursor;
        if(k.down&&cursor<max_row)++cursor;
        if((k.left||k.right)&&!games.empty()&&games[selected].is_switch1&&games[selected].format!="nup"&&opt_sw1_direct&&cursor==12&&!games[selected].id.empty()){
            opt_sw1_program=(opt_sw1_program+(k.left?7:1))%8;
            auto cfg=game_settings(games[selected]);
            if(opt_sw1_program>0)cfg["sw1_program"]=std::to_string(opt_sw1_program);
            else cfg.erase("sw1_program");
            Flow::WriteSettings(games[selected].Folder()+"/game.cfg",cfg);
            return {};
        }
        if(k.a){
            auto& g=games[selected];
            auto handle_mods=[&]()->Request{
                if(g.id.empty()){
                    report(tr("Mods","Mods"),tr("Abra ou prepare este jogo uma vez para identificar o Title ID e criar a pasta de mods.","Open or prepare this game once to identify its Title ID and create the mods folder."));
                    return {};
                }
                load_game_mods(g);
                if(mod_entries.empty()){
                    show_mods_help(g);
                    return {};
                }
                mods_cursor=0;
                screen=Screen::Mods;
                return {};
            };
            if(g.is_switch1){
                if(cursor==0){screen=Screen::Library;return request(Action::ListDonors);}
                if(cursor==1){screen=Screen::Library;return request(Action::Prepare);}
                if(cursor==2){
                    if(g.format!="nup"){open_update_picker();return {};}
                    if(g.id.size()>=2&&!(g.id[0]=='0'&&g.id[1]=='1')){
                        auto cfg=game_settings(g);
                        cfg.erase("force_lfs");
                        Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                        g.is_switch1=false;
                        opt_debug_log=!g.id.empty()&&Flow::Exists(g.Folder()+"/debug");
                        cursor=0;
                    }
                    return {};
                }
                if(cursor==3){
                    if(!g.path.empty()||sw1_extracted(g)){delete_cursor=0;screen=Screen::DeleteConfirm;return {};}
                    return {};
                }
                if(cursor==4){screen=Screen::Library;return request(Action::Logs);}
                if(cursor==5&&!g.id.empty()){
                    auto cfg=game_settings(g);
                    if(opt_standin&&opt_sd_saves){opt_standin=true;opt_sd_saves=false;}
                    else if(opt_standin&&!opt_sd_saves){opt_standin=false;opt_sd_saves=false;}
                    else{opt_standin=true;opt_sd_saves=true;}
                    cfg["standin"]=opt_standin?"1":"0";
                    cfg["sd_saves"]=opt_sd_saves?"1":"0";
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    return {};
                }
                if(cursor==6&&!g.id.empty()){
                    static constexpr unsigned kGpuSteps[]={0,32,64,96,128,192,256,384,512};
                    unsigned next=0;
                    for(std::size_t idx=0;idx<sizeof(kGpuSteps)/sizeof(kGpuSteps[0]);++idx){
                        if(kGpuSteps[idx]==opt_gpu_mb){next=kGpuSteps[(idx+1)%(sizeof(kGpuSteps)/sizeof(kGpuSteps[0]))];break;}
                    }
                    opt_gpu_mb=next;
                    auto cfg=game_settings(g);
                    if(opt_gpu_mb)cfg["gpu_mb"]=std::to_string(opt_gpu_mb);
                    else cfg.erase("gpu_mb");
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    return {};
                }
                if(cursor==7)return handle_mods();
                if(cursor==8&&!g.id.empty()&&g.format!="nup"){
                    auto cfg=game_settings(g);
                    if(cfg["dlc"]=="0")cfg.erase("dlc");else cfg["dlc"]="0";
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    return {};
                }
                if(cursor==8)return {};
                if(cursor==9){open_cover_picker();return {};}
                if(cursor==10&&g.format!="nup"){
                    if(!sw1_direct_supported(g)){
                        report(tr("Boot direto indisponível","Direct boot unavailable"),
                               tr("O Boot direto 64-bit suporta apenas arquivos .nsp e .xci (ou pastas já extraídas).\n\nArquivos .nsz comprimidos continuam funcionando no modo LayeredFS (extração).",
                                  "Direct 64-bit boot supports .nsp and .xci files (or already-extracted folders) only.\n\nCompressed .nsz files keep working in LayeredFS (extraction) mode."));
                        return {};
                    }
                    if(g.id.empty()){
                        report(tr("Title ID indisponível","Title ID unavailable"),
                               tr("Identifique o jogo primeiro para salvar esta opção.","Identify the game first to save this option."));
                        return {};
                    }
                    opt_sw1_direct=!opt_sw1_direct;
                    auto cfg=game_settings(g);
                    if(opt_sw1_direct)cfg["sw1_direct"]="1";
                    else cfg.erase("sw1_direct");
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    if(opt_sw1_direct){
                        report(tr("Boot direto 64-bit ativado","Direct 64-bit boot enabled"),
                               tr("Este jogo será aberto diretamente do arquivo (.nsp/.xci), sem extração e sem precisar de doador LayeredFS.\n\n• Requer módulos compat (extraídos automaticamente se o N Launcher for aberto sobre um jogo de Switch 1, ou em L → Ajustes).\n• Suporta jogos Switch 1 de 64 bits. Jogos 32-bit ou incompatíveis continuam funcionando no modo LayeredFS (padrão).",
                                  "This game will launch straight from the file (.nsp/.xci), without extraction or a LayeredFS donor.\n\n• Requires compat modules (auto-extracted when N Launcher is opened over a Switch 1 game, or via L → Settings).\n• Supports 64-bit Switch 1 games. 32-bit or incompatible games keep working in LayeredFS (default)."));
                    }
                    return {};
                }
                if(cursor==11&&opt_sw1_direct&&g.format!="nup"&&!g.id.empty()){
                    opt_sw1_overlay=!opt_sw1_overlay;
                    auto cfg=game_settings(g);
                    if(opt_sw1_overlay)cfg["overlay"]="on";
                    else cfg.erase("overlay");
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    if(opt_sw1_overlay){
                        report(tr("Overlay in-game ativado","In-game overlay enabled"),
                               tr("Dentro do jogo, segure + e − ao mesmo tempo por 2 segundos para abrir o menu do overlay (FPS, limite de quadros, taxa de atualização).\n\nSe algum jogo apresentar queda de desempenho ou instabilidade, volte em Y → Opções e desligue o overlay.",
                                  "In-game, hold + and − together for 2 seconds to open the overlay menu (FPS, framerate limit, refresh rate).\n\nIf a game loses performance or becomes unstable, return to Y → Options and turn the overlay off."));
                    }
                    return {};
                }
                if(cursor==12&&opt_sw1_direct&&g.format!="nup"&&!g.id.empty()){
                    opt_sw1_program=(opt_sw1_program+1)%8;
                    auto cfg=game_settings(g);
                    if(opt_sw1_program>0)cfg["sw1_program"]=std::to_string(opt_sw1_program);
                    else cfg.erase("sw1_program");
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    return {};
                }
                screen=Screen::Library;return {};
            }
            if(cursor==0){open_memory();return {};}
            if(cursor==5){
                if(!g.path.empty()){delete_cursor=0;screen=Screen::DeleteConfirm;return {};}
                return {};
            }
            if(cursor==6)return handle_mods();
            if(cursor==7){
                if(!g.id.empty()&&g.format=="nup"){
                    auto cfg=game_settings(g);
                    cfg["force_lfs"]="1";
                    Flow::WriteSettings(g.Folder()+"/game.cfg",cfg);
                    g.is_switch1=true;
                    opt_standin=(cfg["standin"]!="0");
                    opt_sd_saves=opt_standin&&(cfg["sd_saves"]!="0");
                    const unsigned long gm=cfg["gpu_mb"].empty()?0ul:std::strtoul(cfg["gpu_mb"].c_str(),nullptr,10);
                    opt_gpu_mb=(gm>=32&&gm<=512)?static_cast<unsigned>(gm):0u;
                    cursor=0;
                    report(tr("Modo alterado para LayeredFS","Switched to LayeredFS mode"),
                           english
                           ?("When to use: for .nup titles (e.g. Switch 2 Editions) that crash in the direct loader because they use Switch 1 graphics (nvdrv).\n\n"
                             "What happens on launch:\n"
                             "- N Launcher extracts exefs/ and romfs.bin to SD:/switch/n-launcher/"+g.id+"/game/ (requires extra free SD space equal to the game's size).\n"
                             "- The game launches via LayeredFS over a Switch 1 donor title (configurable in Y -> Options -> Donor).\n"
                             "- You can switch back anytime in Y -> Options -> Mode, and reclaim SD space via Delete files / preparation.")
                           :("Quando usar: para jogos .nup (ex.: Switch 2 Editions) que fecham no loader direto por usarem gráficos de Switch 1 (nvdrv).\n\n"
                             "O que acontece ao iniciar:\n"
                             "- O N Launcher extrai exefs/ e romfs.bin para SD:/switch/n-launcher/"+g.id+"/game/ (usa espaço extra no cartão SD equivalente ao tamanho do jogo).\n"
                             "- O jogo abre via LayeredFS sobre um doador de Switch 1 (ajustável em Y -> Opções -> Doador).\n"
                             "- Você pode voltar para o Loader direto quando quiser em Y -> Opções -> Modo, e liberar espaço em Excluir arquivos / preparação."));
                }
                return {};
            }
            if(cursor==8){
                if(g.id.empty()){
                    report(tr("Log detalhado (debug)","Detailed debug log"),tr("Abra ou prepare este jogo uma vez para identificar o Title ID primeiro.","Open or prepare this game once to identify its Title ID first."));
                    return {};
                }
                const auto dp=std::filesystem::u8path(Flow::OnCard(g.Folder()+"/debug"));
                std::error_code dec;
                if(opt_debug_log){
                    std::filesystem::remove(dp,dec);
                    opt_debug_log=std::filesystem::exists(dp,dec);
                }else{
                    std::filesystem::create_directories(dp.parent_path(),dec);
                    {std::ofstream out(dp,std::ios::binary);}
                    opt_debug_log=std::filesystem::exists(dp,dec);
                }
                return {};
            }
            if(cursor==9){open_cover_picker();return {};}
            screen=Screen::Library;return request(cursor==1?Action::Prepare:cursor==2?Action::Inspect:cursor==3?Action::Probe:cursor==4?Action::Logs:Action::None);
        }
        return {};
    }
    if(k.plus)return {Action::Exit,{}};
    if(k.r){update_notice.clear();return {Action::CheckUpdate,{},{}};}
    if(k.l){settings_cursor=0;screen=Screen::Settings;return {};}
    if(k.zr){
        library_filter=(library_filter+1)%3;
        auto cfg=Flow::ReadSettings(Flow::kMenuCfg);
        cfg["library_filter"]=library_filter==1?"folder":library_filter==2?"extracted":"all";
        Flow::WriteSettings(Flow::kMenuCfg,cfg);
        scan();return {};
    }
    if(k.zl){const auto next=View((int(view)+1)%3);if(!set_view(next))view=next;return {};} // (not saved: still switched, for now)
    if(k.minus){picker=Flow::IsFolder(folder)?folder:"/";folders();screen=Screen::Picker;return {};}
    if(k.x){scan();return {};}
    if(games.empty())return {};
    move_selection(k);
    if(k.y){
        screen=Screen::Options;cursor=0;
        const auto& g=games[selected];
        load_game_mods(g);
        if(!g.id.empty()&&g.is_switch1){
            auto gcfg=game_settings(g);
            opt_standin=(gcfg["standin"]!="0");
            opt_sd_saves=opt_standin&&(gcfg["sd_saves"]!="0");
            opt_sw1_direct=sw1_direct_enabled(g);
            opt_sw1_overlay=sw1_overlay_enabled(g);
            opt_sw1_program=sw1_program_index(g);
            const unsigned long gm=gcfg["gpu_mb"].empty()?0ul:std::strtoul(gcfg["gpu_mb"].c_str(),nullptr,10);
            opt_gpu_mb=(gm>=32&&gm<=512)?static_cast<unsigned>(gm):0u;
        }else{opt_standin=true;opt_sd_saves=true;opt_sw1_direct=false;opt_sw1_overlay=false;opt_sw1_program=0;opt_gpu_mb=0;}
        opt_debug_log=!g.id.empty()&&Flow::Exists(g.Folder()+"/debug");
    }
    if(k.a){
        const auto& g=games[selected];
        if(!g.error.empty()){report(tr("Não foi possível abrir","Could not open"),g.error);return {};}
        if(!g.id.empty()){
            auto gcfg=game_settings(g);
            if(gcfg.find("mods_enabled")==gcfg.end()){
                load_game_mods(g);
                if(!mod_entries.empty())save_game_mods(g);
            }
        }
        if(g.is_switch1)return request(sw1_direct_enabled(g)?Action::LaunchSw1Direct:Action::LaunchSw1);
        return request(Action::Launch);
    }
    return {};
}
void Menu::draw_grid(Surface& c){
    constexpr int side=126;const auto [columns,rows]=shape(View::Grid);
    const int first=first_shown();int budget=2; // (covers come in over a few frames, the selected one first, instead of holding the first)
    cover(games[selected],side,budget);
    for(int i=first;i<std::min(first+columns*rows,int(games.size()));++i){
        const auto& g=games[i];const int x=116+(i-first)%columns*(1125-side)/(columns-1),y=162+(i-first)/columns*138;
        if(i==selected){c.FillRoundRect(x-6,y-6,side+12,side+12,17,accent);c.FillRoundRect(x-3,y-3,side+6,side+6,14,bg);}
        c.FillRoundRect(x,y,side,side,12,well);
        if(const auto* art=cover(g,side,budget))image(c,*art,x,y,12);
        else if(g.id.empty()||icons.count(g.id)){ // Without a cover, its name.
            auto lines=wrap(g.title,15,side-20);int ty=y+28;
            if(lines.size()>5)lines[4]+=" "+lines[5];
            for(std::size_t j=0;j<std::min<std::size_t>(5,lines.size());++j){text(c,x+10,ty,fit(lines[j],side-20,15),15,g.error.empty()?white:warn);ty+=20;}
        }
    }
    const auto& g=games[selected];
    const std::string facts=summary(g)+"   "+Flow::HumanSize(g.size);
    const int at=1241-measure(facts,14);
    text(c,116,602,fit(g.title,at-146,22),22);
    text(c,at,601,facts,14,!g.error.empty()?warn:g.is_switch1?sw1_color:accent);
}
void Menu::draw_list(Surface& c){
    const int rows=shape(View::List).rows,first=first_shown();int budget=2;
    cover(games[selected],34,budget);
    for(int i=first;i<std::min(first+rows,int(games.size()));++i){
        const auto& g=games[i];const int y=162+(i-first)*48;const bool focus=i==selected;
        c.FillRoundRect(116,y,1125,42,9,focus?focus_fill:panel);
        c.FillRoundRect(122,y+4,34,34,6,well);
        if(const auto* art=cover(g,34,budget))image(c,*art,122,y+4,6);
        text(c,172,y+28,fit(g.title,600,19),19,focus?accent:white);
        text(c,792,y+27,summary(g),12,!g.error.empty()?warn:g.is_switch1?sw1_color:accent);
        const auto size=Flow::HumanSize(g.size);text(c,1112-measure(size,15),y+27,size,15,muted);
        text(c,1130,y+26,g.id,11,muted);
    }
}
void Menu::draw(Canvas& canvas){
    Surface c(canvas);
    if(const float now=float(canvas.Height())/kPanelH;now!=scale){scale=now;icons.clear();}
    covers_left=false;
    c.Clear(bg);
    c.FillRect(0,0,86,720,MakeColor(16,23,32));
    c.FillRoundRect(19,27,48,48,14,accent);text(c,32,61,"N",32,bg);
    c.FillRoundRect(20,132,47,47,12,MakeColor(36,72,69));
    for(int dx:{0,12})for(int dy:{0,12})c.FillRoundRect(32+dx,144+dy,9,9,2,accent);
    text(c,28,687,"SD",16,muted);
    text(c,116,53,"N Launcher",29);text(c,116,80,tr("Sua biblioteca, direto no console.","Your library, right on the console."),16,muted);
    c.FillRoundRect(1040,31,202,34,17,panel);text(c,1058,54,"SWITCH 2  /  " NX2LINK_VERSION,14,accent);
    c.FillRect(115,101,1128,1,line);
    const char* filter_label=library_filter==1?tr("Pasta atual","Current folder"):library_filter==2?tr("Extraídos","Extracted"):tr("Todos","All");
    text(c,116,139,tr("BIBLIOTECA","LIBRARY"),13,accent);
    text(c,400,139,std::string(tr("ZL  Exibição: ","ZL  View: "))+view_label(),14,muted);
    text(c,620,139,std::string(tr("ZR  Filtro: ","ZR  Filter: "))+filter_label,14,library_filter?accent:muted);
    text(c,875,139,tr("L  Ajustes","L  Settings"),14,muted);
    text(c,1050,139,std::to_string(games.size())+tr(" jogos encontrados"," games found"),14,muted);
    if(games.empty()&&library_filter){
        text(c,155,260,tr("Nenhum jogo neste filtro","No games match this filter"),36);
        text(c,155,305,tr("Aperte ZR para mudar o filtro da biblioteca.","Press ZR to change the library filter."),22,muted);
    }else if(games.empty()){
        text(c,155,260,tr("Sua biblioteca começa aqui","Your library starts here"),36);
        text(c,155,305,tr("Escolha a pasta onde estão seus jogos NUP.","Choose the folder containing your NUP games."),22,muted);
        text(c,155,344,tr("Arquivos completos e pastas com partes 00, 01… são aceitos.","Single files and split folders (00, 01…) are supported."),18,muted);
        c.FillRoundRect(155,387,260,52,12,accent);text(c,174,421,tr("−  Escolher pasta","−  Choose folder"),22,bg);
    }else if(view==View::Grid){draw_grid(c);
    }else if(view==View::List){draw_list(c);
    }else{
        const auto [columns,rows]=shape(View::Cards);const int page=first_shown();int covers=3;
        cover(games[selected],97,covers);
        for(int i=page;i<std::min(page+columns*rows,int(games.size()));++i){
            auto& g=games[i];const int x=116+(i-page)%columns*380,y=162+(i-page)/columns*146;
            const bool focus=i==selected;
            c.FillRoundRect(x-3,y-3,365,137,17,focus?accent:line);
            c.FillRoundRect(x,y,359,131,14,panel);
            c.FillRoundRect(x+14,y+14,103,103,10,well);
            if(const auto* art=cover(g,97,covers))image(c,*art,x+17,y+17);
            else if(g.id.empty()||icons.count(g.id))text(c,x+51,y+79,"N",39,accent);
            const char* card_status=!g.error.empty()?tr("VERIFICAR ARQUIVO","CHECK FILE"):(sw1_direct_enabled(g)?tr("BOOT DIRETO 64-BIT","DIRECT 64-BIT BOOT"):(g.is_switch1&&sw1_extracted(g)?tr("EXTRAÍDO · PRONTO","EXTRACTED · READY"):tr("PRONTO PARA VERIFICAR","READY TO VERIFY")));
            text(c,x+131,y+25,card_status,10,g.error.empty()?accent:warn);
            const auto size=Flow::HumanSize(g.size);text(c,x+345-measure(size,14),y+26,size,14,muted);
            auto lines=wrap(g.title,19,214);int ty=y+50;
            if(lines.size()>3)lines[2]+=" "+lines[3]; // (too wide by now: fit ends it with an ellipsis)
            for(std::size_t j=0;j<std::min<std::size_t>(3,lines.size());++j){text(c,x+131,ty,fit(lines[j],214,19),19);ty+=22;}
            const std::string id=g.id.empty()?tr("ID indisponível","ID unavailable"):g.id;
            const std::string kind=badge(g);text(c,x+131,y+117,fit(kind,214,12),12,g.is_switch1?sw1_color:accent);
            // (what comes with the game matters more than its ID, where both don't fit)
            if(measure(kind,12)+measure(id,11)<=204)text(c,x+345-measure(id,11),y+117,id,11,muted);
        }
    }
    if(const auto [columns,rows]=shape(view);int(games.size())>columns*rows){
        const int total=(int(games.size())+columns-1)/columns,top=first_shown()/columns,h=424;
        const int from=top*h/total,to=std::min(top+rows,total)*h/total;
        c.FillRoundRect(1256,161,4,h,2,panel);c.FillRoundRect(1256,161+from,4,to-from,2,muted);
    }
    if(!update_notice.empty()&&view==View::Cards)text(c,116,607,fit(update_notice,1125,16),16,muted);
    c.FillRoundRect(116,620,1125,37,9,panel);text(c,132,644,fit(view!=View::Cards&&!update_notice.empty()?update_notice:folder,1080,15),15,muted);
    text(c,117,692,tr("A  Jogar","A  Play"),19,accent);text(c,258,692,tr("Y  Opções","Y  Options"),18);text(c,430,692,tr("X  Recarregar","X  Refresh"),18,muted);
    text(c,641,692,tr("−  Pasta","−  Folder"),18,muted);text(c,813,692,tr("R  Atualizações","R  Updates"),18,muted);text(c,1123,692,tr("+  Sair","+  Exit"),18,muted);
    if(screen!=Screen::Library){
        c.FillRect(0,0,1280,720,MakeColor(0,0,0,185));
        c.FillRoundRect(238,126,805,476,22,panel);
        if(screen==Screen::Settings){
            text(c,270,170,tr("Ajustes do aplicativo","App settings"),26);
            const char* s_labels[]={
                tr("Verificar atualizações ao abrir","Check for updates on startup"),
                tr("Idioma do menu / Language","Menu language / Idioma"),
                tr("Canal de atualização","Update channel"),
                tr("Filtro da biblioteca","Library filter"),
                tr("Exibição da biblioteca","Library view"),
                tr("Idioma dos jogos (Switch 2)","Game language (Switch 2)"),
                tr("Doador manual de exploit (SW1)","Manual exploit donor (SW1)"),
                tr("Módulos compat SW1 (Boot direto)","SW1 compat modules (Direct boot)")
            };
            const char* gl_val=english?kGameLangs[game_lang].en:kGameLangs[game_lang].pt;
            const bool compat_ok=compat_modules_ready();
            const char* s_values[]={
                automatic_updates?tr("Ativada","Enabled"):tr("Desativada","Disabled"),
                english?"English":"Português",
                beta_updates?tr("Testes (Beta)","Test (Beta)"):tr("Estável","Stable"),
                filter_label,
                view_label(),
                gl_val,
                allow_exploit_donors?tr("Permitido (risco!)","Allowed (risk!)"):tr("Bloqueado","Blocked"),
                compat_ok?tr("Prontos (re-extrair)","Ready (re-extract)"):tr("Extrair agora…","Extract now…")
            };
            for(int i=0;i<8;++i){
                int y=184+i*36;
                c.FillRoundRect(265,y,750,32,9,settings_cursor==i?focus_fill:bg);
                text(c,283,y+22,s_labels[i],17,settings_cursor==i?accent:white);
                text(c,785,y+22,fit(s_values[i],215,15),15,accent);
            }
            const char* s_help=settings_cursor==0
                ?tr("Ao abrir o N Launcher, consulta se existe uma nova versão. Você confirma antes de baixar e instalar. A opção R continua disponível.",
                    "Checks for a new release when N Launcher starts. You confirm before anything is downloaded or installed. R remains available anytime.")
                :settings_cursor==1
                ?tr("Altera o idioma da interface do N Launcher entre Português e English. A preferência é salva automaticamente.",
                    "Switches the N Launcher interface language between Português and English. Your choice is saved automatically.")
                :settings_cursor==2
                ?tr("Estável instala apenas releases públicas. Testes (Beta) permite baixar builds de teste (beta-latest) direto pelo R sem afetar usuários estáveis.",
                    "Stable installs public releases only. Test (Beta) lets you install rolling test builds (beta-latest) via R without affecting stable users.")
                :settings_cursor==3
                ?tr("Escolhe o que exibir na biblioteca: Todos, apenas os arquivos da Pasta atual, ou apenas jogos Switch 1 Extraídos (atalho: ZR na biblioteca).",
                    "Choose what to show in the library: All, only files in the Current folder, or only Extracted Switch 1 games (shortcut: ZR in library).")
                :settings_cursor==4
                ?tr("Cartões mostra os detalhes de cada jogo, Capas mostra mais jogos de uma vez, e Lista dá mais espaço aos títulos longos (atalho: ZL na biblioteca).",
                    "Cards shows each game's details, Covers fits more games on screen, and List gives long titles more room (shortcut: ZL in library).")
                :settings_cursor==5
                ?tr("Força o idioma informado aos jogos Switch 2 (.nup) mesmo com o console em inglês (ex.: CivSwitch). Sistema mantém o idioma padrão do console.",
                    "Overrides the language reported to Switch 2 (.nup) games even when the console is in English (e.g., CivSwitch). System keeps the console default.")
                :settings_cursor==6
                ?tr("Permite listar jogos de exploit (Civ VII, SmileBASIC 4, Seedsow) na escolha MANUAL de doador. Nunca são usados no automático. Risco de afetar o desbloqueio!",
                    "Allows exploit titles (Civ VII, SmileBASIC 4, Seedsow) in MANUAL donor selection. Never used automatically. Risk of affecting your exploit save!")
                :tr("Extrai compat0..2.nso.zst da memória para SD:/switch/n-launcher/compat/ (necessário uma única vez para Boot direto de Switch 1). Abra o N Launcher sobre qualquer jogo Switch 1.",
                    "Extracts compat0..2.nso.zst from memory to SD:/switch/n-launcher/compat/ (one-time setup for Switch 1 Direct Boot). Open N Launcher over any Switch 1 game.");
            int y=486;for(const auto& row:wrap(s_help,16,720)){text(c,273,y,row,16,muted);y+=23;}
            text(c,273,578,tr("A / Esq / Dir  Alterar   ·   B  Voltar","A / Left / Right  Change   ·   B  Back"),18,accent);
        }else if(screen==Screen::Picker){
            text(c,270,171,tr("Onde estão seus jogos?","Where are your games?"),28);text(c,270,207,fit(picker,730,16),16,accent);
            if(dirs.empty())text(c,273,274,tr("Nenhuma subpasta. Y seleciona esta pasta.","No subfolders. Press Y to use this folder."),19,muted);
            int first=folder_cursor/6*6;
            for(int i=first;i<std::min(first+6,int(dirs.size()));++i){int y=229+(i-first)*47;c.FillRoundRect(265,y,750,42,8,i==folder_cursor?MakeColor(36,72,69):panel);text(c,282,y+28,fit(dirs[i],705,19),19,i==folder_cursor?accent:white);}
            text(c,274,574,tr("A  Abrir   ·   B  Voltar   ·   Y  Usar esta pasta","A  Open   ·   B  Back   ·   Y  Use this folder"),18,accent);
        }else if(screen==Screen::Options){
            const auto& g=games[selected];
            std::string sub=g.title;
            if(!g.id.empty())sub+=" · "+g.id;
            if(g.is_switch1&&sw1_extracted(g)){
                nx2link::Sw1ExtractInfo ex;
                if(nx2link::read_extracted_sw1_info(std::filesystem::u8path(Flow::OnCard(g.Folder()+"/game")),ex)&&!ex.version.empty()){
                    sub+=" · "+std::string(tr("Extraído v","Extracted v"))+ex.version;
                }
            }
            text(c,270,175,tr("Opções do jogo","Game options"),28);text(c,270,210,fit(sub,730,18),18,muted);
            std::string row_str[13];
            const int nrows=(g.is_switch1&&g.format!="nup")?(opt_sw1_direct?13:11):10;
            int active_mods=0;
            for(const auto& m:mod_entries)if(m.enabled)++active_mods;
            const std::string mods_row=!mod_entries.empty()
                ?(active_mods>0
                    ?(std::string("Mods: ")+std::to_string(active_mods)+" / "+std::to_string(mod_entries.size())+tr(" ativos…"," active…"))
                    :(std::string(tr("Mods: Nenhum ativo (","Mods: None active ("))+std::to_string(mod_entries.size())+tr(" disp.)…"," avail.)…")))
                :tr("Mods: Configurar pasta / ver instruções…","Mods: Set up folder / view instructions…");
            const std::string cover_row=!custom_cover_path(g.id).empty()
                ?tr("Capa do jogo: Personalizada (alterar / restaurar)…","Game cover: Custom (change / restore)…")
                :tr("Capa do jogo: Padrão do arquivo (definir personalizada)…","Game cover: Default from file (set custom)…");
            if(g.is_switch1){
                const std::string upd=g.format!="nup"?effective_update(g):std::string{};
                row_str[0]=tr("Doador (LayeredFS)","Donor title (LayeredFS)");
                row_str[1]=!upd.empty()
                    ?(std::string(tr("Aplicar update","Apply update"))+(g.update_version.empty()?"":(" v"+g.update_version))+tr(" / Re-extrair"," / Re-extract"))
                    :tr("Extrair jogo sem iniciar","Extract game without launching");
                const auto dlcs=g.format!="nup"?game_dlcs(g):std::vector<std::string>{};
                row_str[2]=g.format=="nup"
                    ?((g.id.size()>=2&&!(g.id[0]=='0'&&g.id[1]=='1'))
                        ?tr("Modo: LayeredFS (voltar p/ Loader direto)","Mode: LayeredFS (switch to Direct loader)")
                        :tr("Update: Embutido no NUP","Update: Bundled in NUP"))
                    :!upd.empty()
                    ?(std::string(tr("Update: ","Update: "))+basename_of(upd))
                    :(update_is_disabled(g)?std::string(tr("Update: Desativado (alterar)","Update: Disabled (change)"))
                      :std::string(tr("Selecionar update ou DLC manualmente (.nsp/.nsz)","Select update or DLC manually (.nsp/.nsz)")));
                row_str[3]=tr("Excluir arquivos / preparação…","Delete files / preparation…");
                row_str[4]=tr("Ver registros da última operação","View last operation logs");
                row_str[5]=!opt_standin
                    ?tr("Stand-in + Saves no SD: Desativado","Stand-in + SD saves: Off")
                    :opt_sd_saves
                    ?tr("Stand-in + Saves no SD: Ativado","Stand-in + SD saves: On")
                    :tr("Stand-in: Ativado · Saves: Troca doador","Stand-in: On · Saves: Swap donor");
                row_str[6]=opt_gpu_mb
                    ?(std::string(tr("Memória GPU (LayeredFS): ","GPU memory (LayeredFS): "))+std::to_string(opt_gpu_mb)+tr(" MB (Avançado)"," MB (Advanced)"))
                    :tr("Memória GPU (LayeredFS): Automático","GPU memory (LayeredFS): Automatic");
                row_str[7]=mods_row;
                const std::string found=dlcs.empty()?std::string(tr(" (nenhum encontrado)"," (none found)"))
                                                    :(" ("+std::to_string(dlcs.size())+tr(" encontrado"," found")+(dlcs.size()>1?tr("s",""):"")+")");
                row_str[8]=g.format=="nup"?std::string(tr("DLC: Não disponível para NUP","DLC: Not available for NUP"))
                          :dlc_is_off(g)?std::string(tr("DLC: Desligado (jogar sem DLC)","DLC: Off (play without DLC)"))+found
                          :std::string(tr("DLC: Ligado (extrair e usar)","DLC: On (extract and use)"))+found;
                row_str[9]=cover_row;
                if(g.format!="nup"){
                    row_str[10]=!sw1_direct_supported(g)
                        ?tr("Modo de boot: LayeredFS (extração) [.nsz]","Boot mode: LayeredFS (extraction) [.nsz]")
                        :opt_sw1_direct
                        ?tr("Modo de boot: Boot direto 64-bit (sem extrair) [Beta]","Boot mode: Direct 64-bit boot (no extract) [Beta]")
                        :tr("Modo de boot: LayeredFS (extração) [padrão]","Boot mode: LayeredFS (extraction) [default]");
                    if(opt_sw1_direct){
                        row_str[11]=opt_sw1_overlay
                            ?tr("Overlay in-game (+ e − 2s): Ligado","In-game overlay (+ & − 2s): On")
                            :tr("Overlay in-game (+ e − 2s): Desligado [padrão]","In-game overlay (+ & − 2s): Off [default]");
                        row_str[12]=opt_sw1_program==0
                            ?tr("Programa (multi-jogo): 0 (Padrão / Menu)","Program (multi-game): 0 (Default / Menu)")
                            :(std::string(tr("Programa (multi-jogo): #","Program (multi-game): #"))+std::to_string(opt_sw1_program)+tr(" (sub-jogo · ←/→)"," (sub-game · ←/→)"));
                    }
                }
            }else{
                row_str[0]=tr("Memória por jogo","Per-game memory");
                row_str[1]=tr("Preparar e verificar jogo","Prepare and verify game");
                row_str[2]=tr("Conferir integridade do índice","Inspect index integrity");
                row_str[3]=tr("Testar carregador da sessão","Test session loader");
                row_str[4]=tr("Ver registros da última operação","View last operation logs");
                row_str[5]=tr("Excluir arquivo (.nup)…","Delete file (.nup)…");
                row_str[6]=mods_row;
                row_str[7]=tr("Modo: Loader direto (trocar p/ LayeredFS)","Mode: Direct loader (switch to LayeredFS)");
                row_str[8]=opt_debug_log
                    ?tr("Log detalhado (debug): Ligado","Detailed debug log: On")
                    :tr("Log detalhado (debug): Desligado","Detailed debug log: Off");
                row_str[9]=cover_row;
            }
            const int rstep=nrows>12?25:(nrows>11?27:(nrows>10?29:(nrows>9?32:(nrows>8?35:39))));
            const int rh=nrows>12?23:(nrows>11?24:(nrows>10?26:(nrows>9?29:(nrows>8?31:34))));
            const int rty=nrows>12?16:(nrows>11?17:(nrows>10?18:(nrows>9?20:(nrows>8?21:23))));
            const int rtop=nrows>12?214:(nrows>11?214:(nrows>10?216:(nrows>9?218:(nrows>8?222:226))));
            const int rfs=nrows>12?14:(nrows>11?14:(nrows>10?15:(nrows>8?16:17)));
            for(int i=0;i<nrows;++i){int y=rtop+i*rstep;c.FillRoundRect(265,y,750,rh,9,cursor==i?MakeColor(36,72,69):bg);text(c,284,y+rty,fit(row_str[i],710,rfs),rfs,cursor==i?accent:white);}
            text(c,272,564,tr("A  Selecionar   ·   B  Voltar","A  Select   ·   B  Back"),18,muted);
        }else if(screen==Screen::Mods){
            const auto& g=games[selected];
            std::string sub=g.title+(g.id.empty()?"":(" · "+g.id));
            text(c,270,175,tr("Mods do jogo","Game mods"),28);text(c,270,210,fit(sub,730,17),17,muted);
            int first=mods_cursor/6*6;
            for(int i=first;i<std::min(first+6,int(mod_entries.size()));++i){
                int y=232+(i-first)*47;
                const auto& m=mod_entries[i];
                const std::string label=(m.enabled?"[X] ":"[ ] ")+(m.name=="."?std::string(tr("Mods (pasta raiz)","Mods (root folder)")):m.name);
                c.FillRoundRect(265,y,750,41,8,i==mods_cursor?MakeColor(36,72,69):bg);
                text(c,284,y+27,fit(label,710,18),18,i==mods_cursor?accent:(m.enabled?white:muted));
            }
            text(c,272,564,tr("A  Ativar/Desativar   ·   X  Instruções   ·   B  Voltar","A  Toggle   ·   X  Instructions   ·   B  Back"),17,muted);
        }else if(screen==Screen::UpdatePicker){
            text(c,270,171,tr("Selecionar update ou DLC (.nsp / .nsz)","Select update or DLC (.nsp / .nsz)"),26);
            text(c,270,204,fit(upd_picker,730,15),15,accent);
            if(upd_entries.empty())text(c,273,274,tr("Nenhum .nsp/.nsz ou subpasta aqui.","No .nsp/.nsz or subfolders here."),19,muted);
            int first=upd_cursor/6*6;
            for(int i=first;i<std::min(first+6,int(upd_entries.size()));++i){
                int y=229+(i-first)*47;
                c.FillRoundRect(265,y,750,42,8,i==upd_cursor?MakeColor(36,72,69):bg);
                text(c,282,y+28,fit(upd_entries[i],705,18),18,i==upd_cursor?accent:white);
            }
            text(c,273,574,tr("A  Selecionar/Abrir  ·  X  Automático  ·  B  Voltar","A  Select/Open  ·  X  Automatic  ·  B  Back"),17,accent);
        }else if(screen==Screen::CoverPicker){
            if(cover_confirm_restore){
                const auto& g=games[selected];
                const std::string cur=custom_cover_path(g.id);
                text(c,270,175,tr("Restaurar capa original?","Restore original cover?"),28);
                text(c,270,212,fit(g.title,730,18),18,accent);
                const std::string msg=english
                    ?("The custom cover saved at:\nSD:"+cur+"\n\nwill be PERMANENTLY DELETED.\n\nThe game will return to using the original cover embedded in the file.")
                    :("A imagem personalizada salva em:\nSD:"+cur+"\n\nserá APAGADA DEFINITIVAMENTE.\n\nO jogo voltará a usar a capa original embutida no arquivo.");
                int y=258;std::istringstream iss(msg);std::string para;
                while(std::getline(iss,para)){
                    auto lines=wrap(para,19,720);
                    if(lines.empty())y+=16;
                    else for(const auto& l:lines){text(c,272,y,l,19,para.find("DEFINITIVAMENTE")!=std::string::npos||para.find("PERMANENTLY")!=std::string::npos?warn:white);y+=29;}
                }
                text(c,273,574,tr("A  Confirmar e apagar   ·   B  Cancelar","A  Confirm and delete   ·   B  Cancel"),18,warn);
            }else{
                text(c,270,171,tr("Capa personalizada (.jpg / .png)","Custom cover (.jpg / .png)"),26);
                text(c,270,204,fit(cover_picker,730,15),15,accent);
                if(cover_entries.empty())text(c,273,274,tr("Nenhuma imagem (.jpg/.png) ou subpasta aqui.","No images (.jpg/.png) or subfolders here."),19,muted);
                int first=cover_cursor/6*6;
                for(int i=first;i<std::min(first+6,int(cover_entries.size()));++i){
                    int y=229+(i-first)*47;
                    c.FillRoundRect(265,y,750,42,8,i==cover_cursor?MakeColor(36,72,69):bg);
                    text(c,282,y+28,fit(cover_entries[i],705,18),18,i==cover_cursor?accent:white);
                }
                text(c,273,574,tr("A  Aplicar/Abrir  ·  X  Restaurar original  ·  B  Subir/Voltar","A  Apply/Open  ·  X  Restore original  ·  B  Up/Back"),16,accent);
            }
        }else if(screen==Screen::DeleteConfirm){
            const auto& g=games[selected];
            const bool is_nup=g.format=="nup"&&!g.is_switch1;
            const bool has_orig=!g.path.empty(),has_prep=g.is_switch1&&sw1_extracted(g);
            std::vector<std::pair<std::string,std::string>> opts;
            if(has_orig&&has_prep)opts.push_back({tr("Excluir arquivo original (.nsp/.xci/.nsz)","Delete original file (.nsp/.xci/.nsz)"),
                                                  tr("Mantém a preparação extraída pronta para jogar.","Keeps the extracted game ready to play.")});
            if(has_prep)opts.push_back({tr("Excluir preparação (dados extraídos)","Delete preparation (extracted data)"),
                                        has_orig?tr("Libera espaço e mantém o arquivo original.","Frees space and keeps the original file.")
                                                :tr("Remove o jogo da biblioteca.","Removes the game from the library.")});
            if(has_orig)opts.push_back({has_prep?tr("Excluir original + preparação","Delete original + preparation")
                                                :(is_nup?tr("Excluir arquivo (.nup)","Delete file (.nup)")
                                                        :tr("Excluir arquivo original (.nsp/.xci/.nsz)","Delete original file (.nsp/.xci/.nsz)")),
                                        tr("Remove o jogo da biblioteca para liberar espaço.","Removes the game from the library to free space.")});
            text(c,270,175,tr("Excluir arquivos do jogo","Delete game files"),28);
            text(c,270,210,fit(g.title,730,18),18,accent);
            for(int i=0;i<int(opts.size());++i){
                int y=240+i*74;
                c.FillRoundRect(265,y,750,62,10,delete_cursor==i?MakeColor(88,40,40):bg);
                text(c,284,y+28,fit(opts[i].first,710,19),19,delete_cursor==i?MakeColor(255,171,123):white);
                text(c,284,y+50,fit(opts[i].second,710,15),15,muted);
            }
            text(c,273,490,is_nup?tr("Os seus saves (save/) são sempre preservados.","Your saves (save/) are always preserved.")
                                 :tr("Os seus saves (lfs-save) são sempre preservados.","Your saves (lfs-save) are always preserved."),17,muted);
            text(c,273,574,tr("A  Confirmar exclusão   ·   B  Cancelar","A  Confirm delete   ·   B  Cancel"),18,MakeColor(255,171,123));
        }else if(screen==Screen::Donor){
            text(c,270,170,tr("Título doador (Switch 1)","Donor title (Switch 1)"),26);
            text(c,270,198,fit(games[selected].title,730,16),16,muted);
            if(!donor_reqs.empty())text(c,270,222,fit(donor_reqs,730,15),15,accent);
            const int total=int(donors.size())+1;
            const int first=donor_cursor/6*6;
            for(int i=first;i<std::min(first+6,total);++i){
                int y=242+(i-first)*46;
                std::string label=i==0?tr("Automático (recomendado)","Automatic (recommended)"):donors[i-1].name;
                c.FillRoundRect(265,y,750,40,8,i==donor_cursor?MakeColor(36,72,69):bg);
                text(c,284,y+27,fit(label,705,19),19,i==donor_cursor?accent:white);
            }
            text(c,273,574,tr("A  Selecionar doador   ·   B  Voltar","A  Select donor   ·   B  Back"),18,accent);
        }else if(screen==Screen::Memory){
            text(c,270,175,tr("Memória por jogo","Per-game memory"),28);text(c,270,210,fit(games[selected].title,730,18),18,muted);
            const char* labels[]={tr("Memória do jogo","Game memory"),tr("Reserva do carregador","Loader reservation")};
            for(int i=0;i<2;++i){int y=242+i*73;auto value=i==0?memory.game_mb:memory.loader_mb;std::string shown=value?std::to_string(value)+" MiB":tr("Automático","Automatic");
                c.FillRoundRect(265,y,750,61,10,memory_cursor==i?MakeColor(36,72,69):bg);text(c,284,y+39,labels[i],22,memory_cursor==i?accent:white);text(c,782,y+39,shown,20,accent);}
            std::string help=memory_cursor==0
                ?tr("Limite informado ao jogo na abertura. Valores altos demais podem impedir o início. Automático mantém o padrão.","Memory limit reported to the game at launch. Values too high may prevent startup. Automatic keeps the default.")
                :tr("Reserva inicial para módulos e leituras. Reservar demais reduz o espaço disponível ao jogo. Automático inicia com 1536 MiB e devolve o excedente.","Initial reservation for modules and reads. Reserving too much reduces space available to the game. Automatic starts with 1536 MiB and returns unused memory.");
            int y=433;for(const auto& line:wrap(help,18,720)){text(c,273,y,line,18,muted);y+=28;}
            text(c,273,574,tr("Esq/Dir  Ajustar  ·  A  Salvar  ·  X  Auto  ·  B  Cancelar","Left/Right  Adjust  ·  A  Save  ·  X  Auto  ·  B  Cancel"),16,accent);
        }else if(screen==Screen::Update){
            text(c,270,179,tr("Atualizar N Launcher","Update N Launcher"),28);text(c,273,238,std::string(tr("Versão atual: ","Current version: "))+NX2LINK_VERSION,22,muted);text(c,273,278,std::string(tr("Nova versão: ","New version: "))+update_version,24,accent);text(c,273,320,"Download: "+Flow::HumanSize(update_size),20,muted);
            text(c,273,398,tr("O aplicativo será verificado antes da instalação.","The application will be verified before installation."),19);text(c,273,432,tr("Jogos, cache, perfis e saves serão mantidos.","Games, cache, profiles and saves will be preserved."),19,muted);text(c,273,574,tr("A  Baixar e atualizar   ·   B  Cancelar","A  Download and update   ·   B  Cancel"),18,accent);
        }else if(screen==Screen::Restart){
            text(c,270,180,tr("Atualização instalada","Update installed"),28);text(c,273,252,tr("Reabra o N Launcher para usar a nova versão.","Reopen N Launcher to use the new version."),22);text(c,273,300,tr("A versão anterior fica preservada até a confirmação.","The previous version is kept until confirmed."),18,muted);text(c,273,574,tr("A  Reabrir agora   ·   B  Voltar ao hbmenu","A  Reopen now   ·   B  Return to hbmenu"),18,accent);
        }else{
            text(c,270,180,fit(title,730,28),28);
            auto lines=message_lines();int y=228;auto first=working&&lines.size()>9?lines.size()-9:message_scroll;
            for(std::size_t j=first;j<std::min(first+9,lines.size());++j){text(c,272,y,lines[j],19,muted);y+=29;}
            if(working){c.FillRoundRect(272,527,732,8,4,line);
                const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                int x=progress<0?272+int((ms%1500)/1500.0f*530):272;
                int width=progress<0?202:int(732*std::clamp(progress,0.0f,1.0f));
                c.FillRoundRect(x,527,width,8,4,accent);text(c,272,574,cancel?tr("Cancelando na próxima etapa segura…","Canceling at the next safe step…"):tr("B  Cancelar ao concluir a etapa atual","B  Cancel after current step"),17,muted);}
            else text(c,272,574,lines.size()>9?tr("A / B  Voltar   ·   Direcional  Rolar texto","A / B  Back   ·   D-pad  Scroll text"):tr("A / B  Voltar à biblioteca","A / B  Back to library"),18,accent);
        }
    }
}
}
