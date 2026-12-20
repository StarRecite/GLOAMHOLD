#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Main-thread UI state only. A suggestion carries identifiers and explanations,
// never proposed values or a second tuning store.
namespace PlannerSuggestion {
struct Item {std::string Key,Reason,Group;};
struct Selection {std::string Intent;std::vector<Item> Items;};
struct View {Selection Data;std::uint64_t Revision=0;bool Show=false,OpenRequested=false;};
inline View& Current(){static View view;return view;}
inline void Apply(Selection selection){auto& view=Current();view.Data=std::move(selection);++view.Revision;view.Show=true;view.OpenRequested=true;}
inline const Item* Find(const std::string& key){for(const auto& item:Current().Data.Items)if(item.Key==key)return &item;return nullptr;}
}
