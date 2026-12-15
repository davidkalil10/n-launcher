// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
namespace nx2link {
// The menu's language, for the messages made below the menu (preparation, extraction, updates): Portuguese until it says
// otherwise. Set by the menu, read by its worker thread too.
inline std::atomic<bool> english_messages{false};
inline void set_english(bool on){english_messages.store(on);}
inline const char* say(const char* pt,const char* en){return english_messages.load()?en:pt;}
}
