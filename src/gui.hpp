// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "library.h"
#include "nx2link/profile.hpp"
#include "ui_views.h"
#include <map>

namespace nlauncher {
class Surface;
struct Keys {bool a{},b{},x{},y{},plus{},minus{},l{},r{},zl{},zr{},up{},down{},left{},right{};};
// A held direction: once when pressed, then again and again after a short wait. By the clock, not by frames drawn.
struct Repeat {
    std::uint64_t next{};
    bool step(bool pressed,bool held,std::uint64_t now_ms){
        if(pressed){next=now_ms+350;return true;}
        if(!held||!next){next=0;return false;}
        if(now_ms<next)return false;
        next=now_ms+80;return true;
    }
};
enum class Action {None, Launch, LaunchSw1, LaunchSw1Direct, ExtractCompat, ListDonors, Inspect, Prepare, Probe, Logs, CheckUpdate, InstallUpdate, Restart, Exit};
struct DonorEntry {std::uint64_t id{};std::string name;};
struct ModEntry {std::string name;bool enabled{};};
enum class View {Cards, Grid, List};
// A game's cover: as read from the card, and as last drawn (scaled once, not on every frame).
struct Cover {SwitchFrontend::Ui::Image full,shown;};
struct Request {Action action{};std::string path;std::string id;std::string title;nx2link::MemoryProfile memory{};std::string update_path{};std::vector<std::string> dlc_paths{};bool dlc_off{};};
class Menu {
public:
    void start();
    Request update(Keys keys);
    // On a canvas of any 16:9 size: the menu is laid out in 1280x720 units and drawn at the canvas's own resolution.
    void draw(SwitchFrontend::Ui::Canvas& canvas);
    // Covers were left to read when the menu was last drawn: draw it again.
    bool loading()const{return covers_left;}
    void report(std::string title,std::string detail,bool busy=false,float fraction=-1);
    void offer_update(const std::string& version,uint64_t size);
    void offer_restart();
    void open_donors(std::vector<DonorEntry> list);
    void finish_auto_check(bool failed,bool canceled=false);
    bool startup_updates_enabled()const{return automatic_updates;}
    bool is_english()const{return english;}
    bool beta_channel()const{return beta_updates;}
    bool allow_exploit_manual()const{return allow_exploit_donors;}
    std::string game_language_code()const;
    const char* tr(const char* pt,const char* en)const{return english?en:pt;}
    bool begin_startup_check(Action requested,bool operation_active);
    bool in_library()const{return screen==Screen::Library;}
    void finish_job(std::string title,std::string detail);
    bool busy() const{return working;}
    bool wants_cancel() const{return cancel;}
private:
    Request request(Action);
    void open_memory();
    void open_update_picker();
    void load_update_entries();
    void open_cover_picker();
    void load_cover_entries();
    void load_game_mods(const Flow::Game& g);
    void save_game_mods(const Flow::Game& g);
    void show_mods_help(const Flow::Game& g);
    void scan();void folders();void save();
    bool set_view(View);
    const char* view_label()const;
    int first_shown()const;
    void move_selection(const Keys&);
    const SwitchFrontend::Ui::Image* cover(const Flow::Game&,int side,int& budget);
    std::string badge(const Flow::Game&)const;
    std::string summary(const Flow::Game&)const;
    void draw_grid(Surface&);
    void draw_list(Surface&);
    int px(int units)const;
    int measure(std::string_view,int size);
    std::vector<std::string> wrap(std::string_view,int size,int width);
    void text(Surface&,int,int,std::string_view,int=20,SwitchFrontend::Ui::u32=0);
    std::string fit(std::string,int,int);
    std::vector<std::string> message_lines();
    std::vector<Flow::Game> games;
    std::map<std::string,Cover> icons;
    View view{View::Cards};
    SwitchFrontend::Ui::Font font;
    std::string folder{Flow::kDefaultGames},picker{ "/" },title,detail;
    std::vector<std::string> dirs;
    enum class Screen {Library,Picker,Options,Message,Memory,Donor,Mods,DeleteConfirm,UpdatePicker,CoverPicker,Update,Restart,Settings} screen{Screen::Library};
    int selected{},cursor{},folder_cursor{},memory_cursor{},settings_cursor{},donor_cursor{},mods_cursor{},upd_cursor{},cover_cursor{},delete_cursor{},library_filter{},game_lang{};
    std::string upd_picker{"/"},cover_picker{"/"};
    std::vector<std::string> upd_entries,cover_entries;
    std::vector<DonorEntry> donors;
    std::vector<ModEntry> mod_entries;
    std::string donor_reqs;
    std::uint64_t selected_donor{};
    nx2link::MemoryProfile memory{};std::string update_version;uint64_t update_size{};
    bool working{},cancel{},automatic_updates{true},startup_check_pending{true},english{},beta_updates{},opt_sd_saves{true},opt_standin{true},opt_sw1_direct{},opt_sw1_overlay{},opt_debug_log{},allow_exploit_donors{},cover_confirm_restore{};int opt_sw1_program{};unsigned opt_gpu_mb{};float progress{-1};
    std::string update_notice;
    std::size_t message_scroll{};float scale{1};bool covers_left{};
};
}
