// SPDX-License-Identifier: GPL-2.0-or-later
#include "gui.hpp"
#include "nx2link/language.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
int main(int argc,char** argv){
    assert(argc==2);Flow::SetCardRoot(argv[1]);
    auto games=Flow::ScanGames(Flow::kDefaultGames);assert(games.size()==6);unsigned split=0;bool accented=false;
    for(const auto& game:games){assert(game.error.empty());assert(!game.id.empty());split+=game.parts==2;accented|=game.title=="Café Nebula";}
    assert(split==2&&accented);
    Flow::WriteSettings(games[0].Folder()+"/game.cfg",{{"save","slot 2"},{"mods","night"}});
    nlauncher::Menu menu;menu.start();nlauncher::Keys keys;keys.y=true;menu.update(keys);keys={};keys.a=true;menu.update(keys);
    keys={};keys.right=true;menu.update(keys);keys={};keys.down=true;menu.update(keys);keys={};keys.right=true;menu.update(keys);keys={};keys.a=true;menu.update(keys);
    auto cfg=Flow::ReadSettings(games[0].Folder()+"/game.cfg");assert(cfg["memory"]=="2048"&&cfg["room"]=="128"&&cfg["save"]=="slot 2"&&cfg["mods"]=="night");
    keys={};keys.b=true;menu.update(keys);keys={};keys.a=true;auto launch=menu.update(keys);assert(launch.action==nlauncher::Action::Launch&&launch.memory.game_mb==2048&&launch.memory.loader_mb==128);
    keys={};keys.y=true;menu.update(keys);keys={};keys.a=true;menu.update(keys);keys={};keys.x=true;menu.update(keys);keys={};keys.a=true;menu.update(keys);keys={};keys.b=true;menu.update(keys);
    keys={};keys.y=true;menu.update(keys);keys={};keys.down=true;menu.update(keys);keys={};keys.a=true;assert(menu.update(keys).action==nlauncher::Action::Prepare);
    menu.report("Teste","Progresso",true,.5f);assert(menu.update(keys).action==nlauncher::Action::None);
    keys={};keys.b=true;assert(menu.update(keys).action==nlauncher::Action::None);assert(menu.wants_cancel());
    menu.finish_job("OK","Concluído");menu.update(keys);keys={};keys.minus=true;menu.update(keys);keys={};keys.y=true;menu.update(keys);
    auto settings=Flow::ReadSettings(Flow::kMenuCfg);assert(settings["games"]==Flow::kDefaultGames);
    nlauncher::Menu again;again.start();keys={};keys.a=true;assert(again.update(keys).action==nlauncher::Action::Launch);
    keys={};keys.r=true;assert(again.update(keys).action==nlauncher::Action::CheckUpdate);again.offer_update("0.0.7",20000000);keys={};keys.a=true;assert(again.update(keys).action==nlauncher::Action::InstallUpdate);again.offer_restart();keys={};keys.b=true;assert(again.update(keys).action==nlauncher::Action::Exit);
    nlauncher::Menu startup;startup.start();assert(startup.startup_updates_enabled());
    assert(startup.begin_startup_check(nlauncher::Action::None,false));assert(!startup.begin_startup_check(nlauncher::Action::None,false));
    nlauncher::Menu delayed;delayed.start();assert(!delayed.begin_startup_check(nlauncher::Action::None,true));assert(delayed.begin_startup_check(nlauncher::Action::None,false));
    nlauncher::Menu manual;manual.start();assert(!manual.begin_startup_check(nlauncher::Action::CheckUpdate,false));assert(!manual.begin_startup_check(nlauncher::Action::None,false));
    auto startupCfg=Flow::ReadSettings(Flow::kMenuCfg);startupCfg["other_setting"]="keep";Flow::WriteSettings(Flow::kMenuCfg,startupCfg);
    keys={};keys.l=true;startup.update(keys);assert(!startup.in_library());keys={};keys.a=true;startup.update(keys);assert(!startup.startup_updates_enabled());keys={};keys.b=true;startup.update(keys);
    nlauncher::Menu disabled;disabled.start();assert(!disabled.startup_updates_enabled());assert(!disabled.begin_startup_check(nlauncher::Action::None,false));
    keys={};keys.minus=true;disabled.update(keys);keys={};keys.y=true;disabled.update(keys);auto persisted=Flow::ReadSettings(Flow::kMenuCfg);assert(persisted["check_updates"]=="0"&&persisted["other_setting"]=="keep");
    keys={};keys.r=true;assert(disabled.update(keys).action==nlauncher::Action::CheckUpdate);disabled.report("Auto","",true);disabled.finish_auto_check(true);assert(disabled.in_library()&&!disabled.busy());
    keys={};keys.l=true;disabled.update(keys);keys={};keys.a=true;disabled.update(keys);keys={};keys.b=true;disabled.update(keys);nlauncher::Menu enabled;enabled.start();assert(enabled.startup_updates_enabled());
    assert(!enabled.is_english());
    keys={};keys.l=true;enabled.update(keys);keys={};keys.down=true;enabled.update(keys);keys={};keys.a=true;enabled.update(keys);assert(enabled.is_english());keys={};keys.b=true;enabled.update(keys);
    auto langCfg=Flow::ReadSettings(Flow::kMenuCfg);assert(langCfg["language"]=="en"&&langCfg["check_updates"]=="1"&&langCfg["other_setting"]=="keep");
    nlauncher::Menu englishMenu;englishMenu.start();assert(englishMenu.is_english());
    keys={};keys.l=true;englishMenu.update(keys);keys={};keys.down=true;englishMenu.update(keys);keys={};keys.right=true;englishMenu.update(keys);assert(!englishMenu.is_english());keys={};keys.b=true;englishMenu.update(keys);
    assert(Flow::ReadSettings(Flow::kMenuCfg)["language"]=="pt");
    assert(!englishMenu.beta_channel());
    keys={};keys.l=true;englishMenu.update(keys);keys={};keys.down=true;englishMenu.update(keys);keys={};keys.down=true;englishMenu.update(keys);keys={};keys.a=true;englishMenu.update(keys);assert(englishMenu.beta_channel());keys={};keys.b=true;englishMenu.update(keys);
    assert(Flow::ReadSettings(Flow::kMenuCfg)["update_channel"]=="beta");
    nlauncher::Menu betaMenu;betaMenu.start();assert(betaMenu.beta_channel());
    keys={};keys.l=true;betaMenu.update(keys);keys={};keys.down=true;betaMenu.update(keys);keys={};keys.down=true;betaMenu.update(keys);keys={};keys.left=true;betaMenu.update(keys);assert(!betaMenu.beta_channel());keys={};keys.b=true;betaMenu.update(keys);
    assert(Flow::ReadSettings(Flow::kMenuCfg)["update_channel"]=="stable");
    keys={};keys.zr=true;betaMenu.update(keys);assert(Flow::ReadSettings(Flow::kMenuCfg)["library_filter"]=="folder");
    keys={};keys.zr=true;betaMenu.update(keys);assert(Flow::ReadSettings(Flow::kMenuCfg)["library_filter"]=="extracted");
    keys={};keys.zr=true;betaMenu.update(keys);assert(Flow::ReadSettings(Flow::kMenuCfg)["library_filter"]=="all");
    keys={};keys.l=true;betaMenu.update(keys);keys={};keys.up=true;betaMenu.update(keys);keys={};keys.up=true;betaMenu.update(keys);keys={};keys.up=true;betaMenu.update(keys);keys={};keys.right=true;betaMenu.update(keys);keys={};keys.right=true;betaMenu.update(keys);assert(betaMenu.game_language_code()=="es-419");keys={};keys.b=true;betaMenu.update(keys);
    assert(Flow::ReadSettings(Flow::kMenuCfg)["game_language"]=="es-419");
    nlauncher::Menu langReload;langReload.start();assert(langReload.game_language_code()=="es-419");assert(!langReload.allow_exploit_manual());
    keys={};keys.l=true;langReload.update(keys);keys={};keys.up=true;langReload.update(keys);keys={};keys.up=true;langReload.update(keys);keys={};keys.a=true;langReload.update(keys);assert(langReload.allow_exploit_manual());assert(Flow::ReadSettings(Flow::kMenuCfg)["allow_exploit_donors"]=="1");keys={};keys.b=true;langReload.update(keys);
    keys={};keys.l=true;langReload.update(keys);keys={};keys.up=true;langReload.update(keys);keys={};keys.up=true;langReload.update(keys);keys={};keys.a=true;langReload.update(keys);assert(!langReload.allow_exploit_manual());assert(Flow::ReadSettings(Flow::kMenuCfg)["allow_exploit_donors"]=="0");keys={};keys.b=true;langReload.update(keys);
    keys={};keys.l=true;langReload.update(keys);keys={};keys.up=true;langReload.update(keys);keys={};keys.a=true;assert(langReload.update(keys).action==nlauncher::Action::ExtractCompat);
    enabled.report("Auto","",true);enabled.finish_auto_check(false);assert(enabled.in_library()&&!enabled.busy());
    assert(!Flow::Exists(games[0].Folder()+"/debug"));
    keys={};keys.y=true;enabled.update(keys);for(int i=0;i<8;++i){keys={};keys.down=true;enabled.update(keys);}keys={};keys.a=true;enabled.update(keys);assert(Flow::Exists(games[0].Folder()+"/debug"));
    keys={};keys.a=true;enabled.update(keys);assert(!Flow::Exists(games[0].Folder()+"/debug"));keys={};keys.b=true;enabled.update(keys);
    // Messages from below the menu follow its language, a file's kept error too: an .nsp on a card without prod.keys.
    const std::string lang_dir="/switch/n-launcher/input-language";std::filesystem::create_directories(Flow::OnCard(lang_dir));{std::ofstream(Flow::OnCard(lang_dir+"/No Keys.nsp"),std::ios::binary)<<"PFS0";}
    auto say_cfg=Flow::ReadSettings(Flow::kMenuCfg);const auto kept_cfg=say_cfg;say_cfg["games"]=lang_dir;say_cfg["language"]="pt";Flow::WriteSettings(Flow::kMenuCfg,say_cfg);
    auto file_error=[&]{const auto list=Flow::ScanGames(lang_dir);assert(list.size()==1);return list[0].error;};
    nlauncher::Menu speaker;speaker.start();assert(file_error()=="Coloque prod.keys em /switch/prod.keys");
    keys={};keys.l=true;speaker.update(keys);keys={};keys.down=true;speaker.update(keys);keys={};keys.a=true;speaker.update(keys);assert(speaker.is_english());assert(file_error()=="Place prod.keys at /switch/prod.keys");
    nlauncher::Menu speaks_again;nx2link::set_english(false);speaks_again.start();assert(file_error()=="Place prod.keys at /switch/prod.keys");
    Flow::WriteSettings(Flow::kMenuCfg,kept_cfg);nx2link::set_english(false);std::filesystem::remove_all(Flow::OnCard(lang_dir));
    // Library views, over the larger synthetic folder (40 titles: 14 rows of cards, 5 of covers).
    auto viewCfg=Flow::ReadSettings(Flow::kMenuCfg);const auto keptCfg=viewCfg;viewCfg["games"]="/switch/n-launcher/input-large";viewCfg.erase("library_view");Flow::WriteSettings(Flow::kMenuCfg,viewCfg);
    const auto many=Flow::ScanGames("/switch/n-launcher/input-large");assert(many.size()==40);
    nlauncher::Menu views;views.start();SwitchFrontend::Ui::Canvas canvas;
    auto press=[&](bool nlauncher::Keys::*key,int times=1){for(int i=0;i<times;++i){nlauncher::Keys one;one.*key=true;views.update(one);views.draw(canvas);}};
    // The selected game, by the title its options would act on.
    auto at=[&]{nlauncher::Keys one;one.y=true;views.update(one);one={};one.down=true;views.update(one);one={};one.a=true;const auto title=views.update(one).title;for(int i=0;i<int(many.size());++i)if(many[i].title==title)return i;return -1;};
    using K=nlauncher::Keys;
    assert(at()==0);press(&K::right,2);press(&K::up);assert(at()==2); // up on the first row stays
    press(&K::down);assert(at()==5);press(&K::down,20);assert(at()==39);press(&K::right);assert(at()==39);press(&K::up);assert(at()==36);
    press(&K::zl);assert(Flow::ReadSettings(Flow::kMenuCfg)["library_view"]=="grid"&&at()==36); // same game in every view
    press(&K::up);assert(at()==28);press(&K::down,2);assert(at()==36);press(&K::up,9);assert(at()==4);press(&K::left,9);assert(at()==0);
    press(&K::zl);assert(Flow::ReadSettings(Flow::kMenuCfg)["library_view"]=="list");
    press(&K::down);assert(at()==1);press(&K::right);assert(at()==10);press(&K::right,9);assert(at()==39);press(&K::left);assert(at()==30);
    {nlauncher::Menu reopened;reopened.start();reopened.draw(canvas);}
    assert(Flow::ReadSettings(Flow::kMenuCfg)["library_view"]=="list");
    // Refreshing keeps the game selected when the list before it changes.
    const auto hidden=std::filesystem::u8path(Flow::OnCard(many[0].path)),aside=std::filesystem::u8path(Flow::OnCard("/aside"));
    std::filesystem::rename(hidden,aside);press(&K::x);assert(at()==30);std::filesystem::rename(aside,hidden);press(&K::x);assert(at()==30);
    press(&K::zr,2);assert(at()==-1);press(&K::zr);assert(at()==0); // (no extracted games: an empty list, drawn)
    press(&K::l);press(&K::down,4);press(&K::right);press(&K::b);assert(Flow::ReadSettings(Flow::kMenuCfg)["library_view"]=="cards");
    // Every view and a window over it, at each resolution the console may have; covers come in over several frames.
    for(int height:{720,1080,1440,2160}){
        SwitchFrontend::Ui::Canvas sized;sized.Resize(height*16/9,height);
        for(int view=0;view<3;++view){
            views.draw(sized);assert(view==0||height==720||views.loading());for(int i=0;i<20;++i)views.draw(sized);assert(!views.loading());
            press(&K::down,14);views.draw(sized);press(&K::y);views.draw(sized);press(&K::b);press(&K::zl);
        }
    }
    Flow::WriteSettings(Flow::kMenuCfg,keptCfg);
    // Custom cover picker: reject corrupt image, apply valid image to covers/<id>.jpg, preserve cache/<id>.jpg, and restore original.
    {
        nlauncher::Menu cm;cm.start();
        const std::string cid=games[0].id;
        const auto orig_cache=std::filesystem::u8path(Flow::OnCard(std::string(Flow::kCache)+"/"+cid+".jpg"));
        const auto custom_dest=std::filesystem::u8path(Flow::OnCard(std::string(Flow::kCovers)+"/"+cid+".jpg"));
        const auto sample_ok=std::filesystem::u8path(Flow::OnCard(std::string(Flow::kCovers)+"/a_good.jpg"));
        const auto sample_bad=std::filesystem::u8path(Flow::OnCard(std::string(Flow::kCovers)+"/b_bad.jpg"));
        std::filesystem::create_directories(sample_ok.parent_path());
        assert(std::filesystem::exists(orig_cache));
        std::filesystem::copy_file(orig_cache,sample_ok,std::filesystem::copy_options::overwrite_existing);
        {std::ofstream(sample_bad,std::ios::binary)<<"not-a-jpeg";}
        auto hit=[&](bool nlauncher::Keys::*key,int times=1){for(int i=0;i<times;++i){nlauncher::Keys one;one.*key=true;cm.update(one);cm.draw(canvas);}};
        hit(&K::y);hit(&K::down,9);hit(&K::a); // Open CoverPicker (starts in /switch/n-launcher/covers since images exist)
        hit(&K::down);hit(&K::a);hit(&K::a);   // Pick b_bad.jpg -> rejected -> dismiss message
        assert(!std::filesystem::exists(custom_dest));
        hit(&K::y);hit(&K::down,9);hit(&K::a); // Reopen CoverPicker
        hit(&K::a);hit(&K::a);                 // Pick a_good.jpg -> applied -> dismiss message
        assert(std::filesystem::exists(custom_dest)&&std::filesystem::exists(orig_cache));
        cm.draw(canvas);
        hit(&K::y);hit(&K::down,9);hit(&K::a); // Reopen CoverPicker -> first entry is [ORIG] Restore original
        hit(&K::a);hit(&K::b);                 // Open restore confirmation -> cancel with B -> custom cover kept
        assert(std::filesystem::exists(custom_dest));
        hit(&K::a);hit(&K::a);hit(&K::a);      // Open restore confirmation -> confirm with A -> dismiss message
        assert(!std::filesystem::exists(custom_dest)&&std::filesystem::exists(orig_cache));
        std::filesystem::remove(sample_ok);std::filesystem::remove(sample_bad);
    }
    // Switch 1 opt-in direct boot: defaults to LayeredFS (LaunchSw1), toggles to LaunchSw1Direct via Y -> row 10, persists in game.cfg.
    {
        const std::string sw1_id="0100deadbeef0000";
        const auto gdir=std::filesystem::u8path(Flow::OnCard(std::string(Flow::kHome)+"/"+sw1_id+"/game"));
        std::filesystem::create_directories(gdir/"exefs");
        {std::ofstream(gdir/"info.txt")<<"title_id=0100deadbeef0000\ntitle=Synthetic SW1\nversion=1.0.0\nkind=1\naspace=3\n";}
        {std::ofstream(gdir/"exefs/main",std::ios::binary)<<"NSO0";}
        {std::ofstream(gdir/"romfs.bin",std::ios::binary)<<"IVFC";}
        auto sw_cfg=Flow::ReadSettings(Flow::kMenuCfg);const auto kept_sw=sw_cfg;
        sw_cfg["library_filter"]="extracted";Flow::WriteSettings(Flow::kMenuCfg,sw_cfg);
        nlauncher::Menu sm;sm.start();
        nlauncher::Keys one;one.a=true;
        assert(sm.update(one).action==nlauncher::Action::LaunchSw1);
        one={};one.y=true;sm.update(one);
        for(int i=0;i<10;++i){one={};one.down=true;sm.update(one);}
        one={};one.a=true;sm.update(one); // enable sw1_direct -> shows info message
        sm.draw(canvas);
        one={};one.a=true;sm.update(one); // dismiss info message
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["sw1_direct"]=="1");
        one={};one.a=true;
        assert(sm.update(one).action==nlauncher::Action::LaunchSw1Direct);
        // Toggle in-game overlay (row 11, only shown when sw1_direct is enabled)
        one={};one.y=true;sm.update(one);
        for(int i=0;i<11;++i){one={};one.down=true;sm.update(one);}
        one={};one.a=true;sm.update(one); // enable overlay -> shows info message
        sm.draw(canvas);
        one={};one.a=true;sm.update(one); // dismiss info message
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["overlay"]=="on");
        one={};one.y=true;sm.update(one);
        for(int i=0;i<11;++i){one={};one.down=true;sm.update(one);}
        one={};one.a=true;sm.update(one); // disable overlay
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["overlay"].empty());
        // Multi-program selector (row 12, only shown when sw1_direct is enabled)
        one={};one.down=true;sm.update(one);
        one={};one.a=true;sm.update(one); // 0 -> 1
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["sw1_program"]=="1");
        one={};one.right=true;sm.update(one); // 1 -> 2
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["sw1_program"]=="2");
        one={};one.left=true;sm.update(one); // 2 -> 1
        one={};one.left=true;sm.update(one); // 1 -> 0 (erased)
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["sw1_program"].empty());
        one={};one.up=true;sm.update(one);
        one={};one.up=true;sm.update(one);
        one={};one.a=true;sm.update(one); // disable sw1_direct
        one={};one.b=true;sm.update(one);
        assert(Flow::ReadSettings(std::string(Flow::kHome)+"/"+sw1_id+"/game.cfg")["sw1_direct"].empty());
        one={};one.a=true;
        assert(sm.update(one).action==nlauncher::Action::LaunchSw1);
        Flow::WriteSettings(Flow::kMenuCfg,kept_sw);
        std::filesystem::remove_all(gdir.parent_path());
    }
    nlauncher::Repeat held;assert(held.step(true,true,1000)&&!held.step(false,true,1349)&&held.step(false,true,1350)&&!held.step(false,true,1400)&&held.step(false,true,1430));
    assert(!held.step(false,false,1500)&&!held.step(false,true,9000));
    std::cout<<"PASS: six synthetic titles, split metadata, accents, actions, busy cancellation, profile persistence, startup-check policy, language toggle, preferences, update confirmation, message language, library views, custom cover picker/restore, held directions and 720p to 4K\n";
}
