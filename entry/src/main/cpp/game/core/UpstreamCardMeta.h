#pragma once

// Auto-generated from upstream FVM-Reborn GML sources (read-only, exception-free):
//   scripts/slots_init/slots_init.gml      (86 cards / 219 shapes)
//   scripts/plus_card_init/plus_card_init.gml (10 plus-shape thresholds)
//   scripts/skill_init/skill_init.gml      (86 skill entries)
// Included exclusively by game/core/DataCatalog.cpp.

#include "game/core/GameDataTypes.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <string>

namespace fvm {
namespace upstream {

inline constexpr size_t kCardCount = 86;
inline constexpr size_t kShapeCount = 219;
inline constexpr size_t kPlusShapeCardCount = 10;
inline constexpr size_t kNocturnalWakeCardCount = 7;
inline constexpr size_t kSkillCount = 86;

struct CardMeta {
    const char* cardId;
    const char* plantType;
    int plusShapeThreshold;
    int nocturnalWakeShape;
};

struct ShapeMeta {
    const char* cardId;
    int shape;
    const char* plantType;
    const char* featureType;
    const char* targetCard;
};

struct SkillMeta {
    const char* cardId;
    const char* field;
    std::array<float, 9> values;
};

inline constexpr CardMeta kCards[kCardCount] = {
    {"xiao_long_bao", "normal", 0, 0},
    {"small_fire", "normal", 0, 0},
    {"toast_bread", "normal", 0, 0},
    {"flour_sack", "normal", 0, 0},
    {"double_long_bao", "normal", 0, 0},
    {"mouse_clip", "normal", 0, 0},
    {"coke_bomb", "normal", 0, 0},
    {"wooden_plate", "lilypad", 0, 0},
    {"ice_long_bao", "normal", 0, 0},
    {"goblet_lamp", "normal", 0, 0},
    {"coffee_cup", "normal", 0, 1},
    {"salad_pult", "normal", 0, 0},
    {"coffee_pot", "normal", 0, 1},
    {"chocolate_bread", "normal", 1, 0},
    {"water_tea_cup", "normal", 0, 99},
    {"ice_bucket_bomb", "normal", 0, 2},
    {"stinky_tofu_pult", "normal", 0, 0},
    {"cat_box", "normal", 0, 0},
    {"kettle_bomb", "normal", 0, 2},
    {"triple_wine_rack", "normal", 0, 0},
    {"brazier", "normal", 0, 0},
    {"large_fire", "normal", 2, 0},
    {"iron_fishbone", "normal", 1, 0},
    {"gatlin_long_bao", "normal", 1, 0},
    {"rotating_coffee_pot", "normal", 1, 2},
    {"takoyaki", "normal", 2, 0},
    {"wooden_cork", "coffee", 0, 0},
    {"coffee_grounds", "coffee", 0, 0},
    {"wine_bottle_bomb", "normal", 0, 0},
    {"double_water_pipe", "normal", 0, 0},
    {"melon_shield", "shield_outer", 0, 0},
    {"steel_wool", "normal", 0, 0},
    {"sausage", "normal", 0, 0},
    {"fishbone", "normal", 0, 0},
    {"hamburger", "normal", 0, 0},
    {"oil_lamp", "normal", 0, 0},
    {"ventilation_fan", "normal", 0, 0},
    {"egg_boiler_pult", "normal", 0, 0},
    {"ice_egg_boiler_pult", "normal", 1, 0},
    {"chocolate_pult", "normal", 0, 0},
    {"chocolate_cannon", "normal", 1, 0},
    {"firework_dragon", "normal", 0, 0},
    {"double_ice_long_bao", "normal", 0, 0},
    {"cat_chest", "normal", 0, 0},
    {"cherry_pudding", "normal", 0, 0},
    {"skewer_bomb", "normal", 0, 0},
    {"gatlin_ice_long_bao", "normal", 1, 0},
    {"aquarius_elve", "normal", 0, 0},
    {"tar_sprayer", "normal", 0, 0},
    {"triple_long_bao", "normal", 0, 0},
    {"triple_ice_long_bao", "normal", 0, 0},
    {"hotdog_cannon", "normal", 0, 0},
    {"oden_pot", "normal", 0, 1},
    {"whisky_bomb", "normal", 0, 0},
    {"cotton_candy", "coffee", 0, 0},
    {"durian", "normal", 0, 0},
    {"dragon_fruit", "normal", 0, 0},
    {"pineapple_explosive_bread", "normal", 1, 0},
    {"ice_cream", "coffee", 0, 0},
    {"lightning_baguette", "normal", 0, 0},
    {"bull_firework", "normal", 0, 0},
    {"magic_chicken", "normal", 0, 0},
    {"xinjiang_fried_noodles", "normal", 0, 0},
    {"king_long_bao", "normal", 0, 0},
    {"king_triple_long_bao", "normal", 0, 0},
    {"chili_powder", "normal", 0, 0},
    {"tang_hu_lu", "normal", 0, 0},
    {"beef_hotpot", "normal", 0, 0},
    {"spicy_pot", "normal", 0, 0},
    {"pan_fried_bun", "normal", 0, 0},
    {"soda_bubble", "coffee", 0, 0},
    {"coal_starfish", "normal", 0, 0},
    {"horseshoe_crab_bread", "normal", 0, 0},
    {"curry_lobster_cannon", "normal", 0, 0},
    {"sugar_ball_pult", "normal", 0, 0},
    {"pizza_oven", "normal", 0, 0},
    {"rabbit_lantern", "normal", 0, 0},
    {"delicacy_firework", "normal", 0, 0},
    {"sugar_roxburghii", "normal", 0, 0},
    {"nut_frier", "normal", 0, 0},
    {"parsnip_salad", "normal", 0, 0},
    {"fruit_tart", "normal", 0, 0},
    {"cactus_sashimi", "normal", 0, 0},
    {"roast_lizard_pult", "normal", 0, 0},
    {"sea_salt", "coffee", 0, 0},
    {"ice_cream_pult", "normal", 0, 0},
};

inline constexpr ShapeMeta kShapes[kShapeCount] = {
    {"xiao_long_bao", 0, "normal", "bun", "none"},
    {"small_fire", 0, "normal", "normal", "none"},
    {"small_fire", 1, "normal", "normal", "none"},
    {"small_fire", 2, "normal", "normal", "none"},
    {"toast_bread", 0, "normal", "normal", "none"},
    {"flour_sack", 0, "normal", "normal", "none"},
    {"flour_sack", 1, "normal", "normal", "none"},
    {"flour_sack", 2, "normal", "normal", "none"},
    {"double_long_bao", 0, "normal", "bun", "none"},
    {"mouse_clip", 0, "normal", "dwarf", "none"},
    {"mouse_clip", 1, "normal", "dwarf", "none"},
    {"mouse_clip", 2, "normal", "dwarf", "none"},
    {"coke_bomb", 0, "normal", "normal", "none"},
    {"coke_bomb", 1, "normal", "normal", "none"},
    {"coke_bomb", 2, "normal", "normal", "none"},
    {"wooden_plate", 0, "lilypad", "water", "none"},
    {"wooden_plate", 1, "lilypad", "water", "none"},
    {"wooden_plate", 2, "lilypad", "water", "none"},
    {"ice_long_bao", 0, "normal", "bun", "none"},
    {"goblet_lamp", 0, "normal", "normal", "none"},
    {"goblet_lamp", 1, "normal", "normal", "none"},
    {"goblet_lamp", 2, "normal", "normal", "none"},
    {"coffee_cup", 0, "normal", "low", "none"},
    {"coffee_cup", 1, "normal", "low", "none"},
    {"coffee_cup", 2, "normal", "low", "none"},
    {"salad_pult", 0, "normal", "normal", "none"},
    {"salad_pult", 1, "normal", "normal", "none"},
    {"salad_pult", 2, "normal", "normal", "none"},
    {"coffee_pot", 0, "normal", "normal", "none"},
    {"coffee_pot", 1, "normal", "normal", "none"},
    {"coffee_pot", 2, "normal", "normal", "none"},
    {"chocolate_bread", 0, "normal", "normal", "none"},
    {"chocolate_bread", 1, "normal", "normal", "none"},
    {"water_tea_cup", 0, "normal", "water", "none"},
    {"ice_bucket_bomb", 0, "normal", "normal", "none"},
    {"ice_bucket_bomb", 1, "normal", "normal", "none"},
    {"ice_bucket_bomb", 2, "normal", "normal", "none"},
    {"stinky_tofu_pult", 0, "normal", "normal", "none"},
    {"stinky_tofu_pult", 1, "normal", "normal", "none"},
    {"stinky_tofu_pult", 2, "normal", "normal", "none"},
    {"cat_box", 0, "normal", "normal", "none"},
    {"kettle_bomb", 0, "normal", "normal", "none"},
    {"kettle_bomb", 1, "normal", "normal", "none"},
    {"kettle_bomb", 2, "normal", "normal", "none"},
    {"triple_wine_rack", 0, "normal", "normal", "none"},
    {"triple_wine_rack", 1, "normal", "normal", "none"},
    {"triple_wine_rack", 2, "normal", "normal", "none"},
    {"brazier", 0, "normal", "normal", "none"},
    {"brazier", 1, "normal", "normal", "none"},
    {"brazier", 2, "normal", "normal", "none"},
    {"large_fire", 0, "normal", "upgrade", "small_fire"},
    {"large_fire", 1, "normal", "upgrade", "small_fire"},
    {"large_fire", 2, "normal", "normal", "none"},
    {"iron_fishbone", 0, "normal", "upgrade", "fishbone"},
    {"iron_fishbone", 1, "normal", "dwarf", "none"},
    {"iron_fishbone", 2, "normal", "dwarf", "none"},
    {"gatlin_long_bao", 0, "normal", "upgrade", "double_long_bao"},
    {"gatlin_long_bao", 1, "normal", "upgrade", "double_long_bao"},
    {"gatlin_long_bao", 2, "normal", "normal", "none"},
    {"rotating_coffee_pot", 0, "normal", "upgrade", "coffee_pot"},
    {"rotating_coffee_pot", 1, "normal", "normal", "none"},
    {"rotating_coffee_pot", 2, "normal", "normal", "none"},
    {"takoyaki", 0, "normal", "normal", "wooden_plate"},
    {"takoyaki", 1, "normal", "amphi", "none"},
    {"takoyaki", 2, "normal", "amphi", "none"},
    {"wooden_cork", 0, "coffee", "normal", "none"},
    {"coffee_grounds", 0, "coffee", "normal", "none"},
    {"coffee_grounds", 1, "coffee", "normal", "none"},
    {"coffee_grounds", 2, "coffee", "normal", "none"},
    {"wine_bottle_bomb", 0, "normal", "normal", "none"},
    {"wine_bottle_bomb", 1, "normal", "normal", "none"},
    {"wine_bottle_bomb", 2, "normal", "normal", "none"},
    {"double_water_pipe", 0, "normal", "normal", "none"},
    {"double_water_pipe", 1, "normal", "normal", "none"},
    {"double_water_pipe", 2, "normal", "normal", "none"},
    {"melon_shield", 0, "shield_outer", "normal", "none"},
    {"melon_shield", 1, "shield_outer", "normal", "none"},
    {"melon_shield", 2, "shield_outer", "normal", "none"},
    {"steel_wool", 0, "normal", "water", "none"},
    {"sausage", 0, "normal", "normal", "none"},
    {"fishbone", 0, "normal", "dwarf", "none"},
    {"hamburger", 0, "normal", "normal", "none"},
    {"hamburger", 1, "normal", "normal", "none"},
    {"hamburger", 2, "normal", "normal", "none"},
    {"oil_lamp", 0, "normal", "normal", "none"},
    {"oil_lamp", 1, "normal", "normal", "none"},
    {"ventilation_fan", 0, "normal", "normal", "none"},
    {"ventilation_fan", 1, "normal", "normal", "none"},
    {"ventilation_fan", 2, "normal", "normal", "none"},
    {"egg_boiler_pult", 0, "normal", "normal", "none"},
    {"egg_boiler_pult", 1, "normal", "normal", "none"},
    {"egg_boiler_pult", 2, "normal", "normal", "none"},
    {"ice_egg_boiler_pult", 0, "normal", "upgrade", "egg_boiler_pult"},
    {"ice_egg_boiler_pult", 1, "normal", "upgrade", "egg_boiler_pult"},
    {"ice_egg_boiler_pult", 2, "normal", "normal", "none"},
    {"chocolate_pult", 0, "normal", "normal", "none"},
    {"chocolate_pult", 1, "normal", "normal", "none"},
    {"chocolate_pult", 2, "normal", "normal", "none"},
    {"chocolate_cannon", 0, "normal", "upgrade", "chocolate_pult"},
    {"chocolate_cannon", 1, "normal", "upgrade", "chocolate_pult"},
    {"chocolate_cannon", 2, "normal", "normal", "none"},
    {"firework_dragon", 0, "normal", "normal", "none"},
    {"firework_dragon", 1, "normal", "normal", "none"},
    {"firework_dragon", 2, "normal", "normal", "none"},
    {"double_ice_long_bao", 0, "normal", "bun", "none"},
    {"cat_chest", 0, "normal", "normal", "none"},
    {"cherry_pudding", 0, "normal", "normal", "none"},
    {"cherry_pudding", 1, "normal", "normal", "none"},
    {"cherry_pudding", 2, "normal", "normal", "none"},
    {"skewer_bomb", 0, "normal", "normal", "none"},
    {"gatlin_ice_long_bao", 0, "normal", "upgrade", "double_ice_long_bao"},
    {"aquarius_elve", 0, "normal", "normal", "none"},
    {"aquarius_elve", 1, "normal", "normal", "none"},
    {"aquarius_elve", 2, "normal", "normal", "none"},
    {"tar_sprayer", 0, "normal", "normal", "none"},
    {"tar_sprayer", 1, "normal", "normal", "none"},
    {"tar_sprayer", 2, "normal", "normal", "none"},
    {"triple_long_bao", 0, "normal", "tbun", "none"},
    {"triple_ice_long_bao", 0, "normal", "tbun", "none"},
    {"hotdog_cannon", 0, "normal", "normal", "none"},
    {"hotdog_cannon", 1, "normal", "normal", "none"},
    {"hotdog_cannon", 2, "normal", "normal", "none"},
    {"oden_pot", 0, "normal", "normal", "none"},
    {"oden_pot", 1, "normal", "normal", "none"},
    {"oden_pot", 2, "normal", "normal", "none"},
    {"whisky_bomb", 0, "normal", "normal", "none"},
    {"whisky_bomb", 1, "normal", "normal", "none"},
    {"whisky_bomb", 2, "normal", "normal", "none"},
    {"cotton_candy", 0, "coffee", "normal", "none"},
    {"cotton_candy", 1, "coffee", "normal", "none"},
    {"cotton_candy", 2, "coffee", "normal", "none"},
    {"durian", 0, "normal", "normal", "none"},
    {"durian", 1, "normal", "normal", "none"},
    {"durian", 2, "normal", "normal", "none"},
    {"dragon_fruit", 0, "normal", "normal", "none"},
    {"dragon_fruit", 1, "normal", "normal", "none"},
    {"dragon_fruit", 2, "normal", "normal", "none"},
    {"pineapple_explosive_bread", 0, "normal", "normal", "none"},
    {"pineapple_explosive_bread", 1, "normal", "normal", "none"},
    {"pineapple_explosive_bread", 2, "normal", "normal", "none"},
    {"ice_cream", 0, "coffee", "normal", "none"},
    {"ice_cream", 1, "coffee", "normal", "none"},
    {"ice_cream", 2, "coffee", "normal", "none"},
    {"lightning_baguette", 0, "normal", "normal", "none"},
    {"lightning_baguette", 1, "normal", "normal", "none"},
    {"lightning_baguette", 2, "normal", "normal", "none"},
    {"bull_firework", 0, "normal", "normal", "none"},
    {"bull_firework", 1, "normal", "normal", "none"},
    {"bull_firework", 2, "normal", "normal", "none"},
    {"magic_chicken", 0, "normal", "normal", "none"},
    {"xinjiang_fried_noodles", 0, "normal", "normal", "none"},
    {"xinjiang_fried_noodles", 1, "normal", "normal", "none"},
    {"xinjiang_fried_noodles", 2, "normal", "normal", "none"},
    {"king_long_bao", 0, "normal", "king_bun", "none"},
    {"king_long_bao", 1, "normal", "king_bun", "none"},
    {"king_long_bao", 2, "normal", "king_bun", "none"},
    {"king_triple_long_bao", 0, "normal", "king_tbun", "none"},
    {"king_triple_long_bao", 1, "normal", "king_tbun", "none"},
    {"king_triple_long_bao", 2, "normal", "king_tbun", "none"},
    {"chili_powder", 0, "normal", "normal", "none"},
    {"chili_powder", 1, "normal", "normal", "none"},
    {"chili_powder", 2, "normal", "normal", "none"},
    {"tang_hu_lu", 0, "normal", "normal", "none"},
    {"tang_hu_lu", 1, "normal", "normal", "none"},
    {"tang_hu_lu", 2, "normal", "normal", "none"},
    {"beef_hotpot", 0, "normal", "normal", "none"},
    {"beef_hotpot", 1, "normal", "normal", "none"},
    {"beef_hotpot", 2, "normal", "normal", "none"},
    {"spicy_pot", 0, "normal", "normal", "none"},
    {"spicy_pot", 1, "normal", "normal", "none"},
    {"spicy_pot", 2, "normal", "normal", "none"},
    {"pan_fried_bun", 0, "normal", "normal", "none"},
    {"pan_fried_bun", 1, "normal", "normal", "none"},
    {"pan_fried_bun", 2, "normal", "normal", "none"},
    {"soda_bubble", 0, "coffee", "normal", "none"},
    {"soda_bubble", 1, "coffee", "normal", "none"},
    {"coal_starfish", 0, "normal", "amphi", "none"},
    {"coal_starfish", 1, "normal", "amphi", "none"},
    {"coal_starfish", 2, "normal", "amphi", "none"},
    {"horseshoe_crab_bread", 0, "normal", "amphi", "none"},
    {"horseshoe_crab_bread", 1, "normal", "amphi", "none"},
    {"curry_lobster_cannon", 0, "normal", "amphi", "none"},
    {"curry_lobster_cannon", 1, "normal", "amphi", "none"},
    {"curry_lobster_cannon", 2, "normal", "amphi", "none"},
    {"sugar_ball_pult", 0, "normal", "normal", "none"},
    {"sugar_ball_pult", 1, "normal", "normal", "none"},
    {"sugar_ball_pult", 2, "normal", "normal", "none"},
    {"pizza_oven", 0, "normal", "normal", "none"},
    {"pizza_oven", 1, "normal", "normal", "none"},
    {"pizza_oven", 2, "normal", "normal", "none"},
    {"rabbit_lantern", 0, "normal", "normal", "none"},
    {"rabbit_lantern", 1, "normal", "normal", "none"},
    {"rabbit_lantern", 2, "normal", "normal", "none"},
    {"delicacy_firework", 0, "normal", "normal", "none"},
    {"delicacy_firework", 1, "normal", "normal", "none"},
    {"delicacy_firework", 2, "normal", "normal", "none"},
    {"sugar_roxburghii", 0, "normal", "dwarf", "none"},
    {"sugar_roxburghii", 1, "normal", "dwarf", "none"},
    {"sugar_roxburghii", 2, "normal", "dwarf", "none"},
    {"nut_frier", 0, "normal", "normal", "none"},
    {"nut_frier", 1, "normal", "normal", "none"},
    {"nut_frier", 2, "normal", "normal", "none"},
    {"parsnip_salad", 0, "normal", "normal", "none"},
    {"parsnip_salad", 1, "normal", "normal", "none"},
    {"fruit_tart", 0, "normal", "normal", "none"},
    {"fruit_tart", 1, "normal", "normal", "none"},
    {"fruit_tart", 2, "normal", "normal", "none"},
    {"cactus_sashimi", 0, "normal", "normal", "none"},
    {"cactus_sashimi", 1, "normal", "normal", "none"},
    {"cactus_sashimi", 2, "normal", "normal", "none"},
    {"roast_lizard_pult", 0, "normal", "normal", "none"},
    {"roast_lizard_pult", 1, "normal", "normal", "none"},
    {"roast_lizard_pult", 2, "normal", "normal", "none"},
    {"sea_salt", 0, "coffee", "normal", "none"},
    {"sea_salt", 1, "coffee", "normal", "none"},
    {"sea_salt", 2, "coffee", "normal", "none"},
    {"ice_cream_pult", 0, "normal", "normal", "none"},
    {"ice_cream_pult", 1, "normal", "normal", "none"},
    {"ice_cream_pult", 2, "normal", "normal", "none"},
};

inline constexpr SkillMeta kSkills[kSkillCount] = {
    {"small_fire", "flame_produce", {25.0f, 27.0f, 29.0f, 31.0f, 34.0f, 37.0f, 40.0f, 44.0f, 48.0f}},
    {"xiao_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"toast_bread", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"flour_sack", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"double_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"mouse_clip", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"coke_bomb", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"wooden_plate", "cooldown", {420.0f, 390.0f, 360.0f, 330.0f, 300.0f, 270.0f, 240.0f, 210.0f, 180.0f}},
    {"ice_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"goblet_lamp", "flame_produce", {25.0f, 27.0f, 29.0f, 31.0f, 34.0f, 37.0f, 40.0f, 44.0f, 48.0f}},
    {"coffee_cup", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"salad_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"coffee_pot", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"chocolate_bread", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"water_tea_cup", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"ice_bucket_bomb", "cycle", {240.0f, 270.0f, 300.0f, 330.0f, 360.0f, 390.0f, 420.0f, 450.0f, 480.0f}},
    {"stinky_tofu_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"cat_box", "cooldown", {420.0f, 390.0f, 360.0f, 330.0f, 300.0f, 270.0f, 240.0f, 210.0f, 180.0f}},
    {"kettle_bomb", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"fishbone", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"triple_wine_rack", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 54.0f, 48.0f}},
    {"brazier", "hp", {50.0f, 55.0f, 60.0f, 65.0f, 70.0f, 75.0f, 80.0f, 85.0f, 90.0f}},
    {"large_fire", "flame_produce", {25.0f, 27.0f, 29.0f, 31.0f, 34.0f, 37.0f, 40.0f, 44.0f, 48.0f}},
    {"iron_fishbone", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"gatlin_long_bao", "cooldown", {3000.0f, 2700.0f, 2460.0f, 2220.0f, 1920.0f, 1620.0f, 1320.0f, 1020.0f, 720.0f}},
    {"rotating_coffee_pot", "cooldown", {3000.0f, 2820.0f, 2640.0f, 2460.0f, 2220.0f, 1980.0f, 1740.0f, 1440.0f, 1140.0f}},
    {"takoyaki", "cooldown", {3000.0f, 2820.0f, 2640.0f, 2460.0f, 2220.0f, 1980.0f, 1740.0f, 1440.0f, 1140.0f}},
    {"wine_bottle_bomb", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"egg_boiler_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"double_water_pipe", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 54.0f, 48.0f}},
    {"melon_shield", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"ice_egg_boiler_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"coffee_grounds", "cooldown", {420.0f, 390.0f, 360.0f, 330.0f, 300.0f, 270.0f, 240.0f, 210.0f, 180.0f}},
    {"sea_salt", "cycle", {420.0f, 390.0f, 360.0f, 330.0f, 300.0f, 270.0f, 240.0f, 210.0f, 180.0f}},
    {"hamburger", "hp", {50.0f, 60.0f, 70.0f, 80.0f, 90.0f, 100.0f, 110.0f, 130.0f, 150.0f}},
    {"steel_wool", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"wooden_cork", "cooldown", {420.0f, 390.0f, 360.0f, 330.0f, 300.0f, 270.0f, 240.0f, 210.0f, 180.0f}},
    {"sausage", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"oil_lamp", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"ventilation_fan", "cycle", {1500.0f, 2100.0f, 2700.0f, 3300.0f, 3900.0f, 4500.0f, 5100.0f, 5700.0f, 6300.0f}},
    {"chocolate_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"ice_cream_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"chocolate_cannon", "cooldown", {3000.0f, 2820.0f, 2640.0f, 2460.0f, 2280.0f, 2100.0f, 1920.0f, 1740.0f, 1560.0f}},
    {"firework_dragon", "flame_produce", {25.0f, 27.0f, 29.0f, 31.0f, 34.0f, 37.0f, 40.0f, 44.0f, 48.0f}},
    {"cherry_pudding", "cooldown", {420.0f, 390.0f, 360.0f, 330.0f, 300.0f, 270.0f, 240.0f, 210.0f, 180.0f}},
    {"double_ice_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"cat_chest", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"skewer_bomb", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"gatlin_ice_long_bao", "cooldown", {3000.0f, 2700.0f, 2460.0f, 2220.0f, 1920.0f, 1620.0f, 1320.0f, 1020.0f, 720.0f}},
    {"aquarius_elve", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"tar_sprayer", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"hotdog_cannon", "cycle", {210.0f, 204.0f, 198.0f, 192.0f, 180.0f, 168.0f, 156.0f, 144.0f, 132.0f}},
    {"triple_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"triple_ice_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"whisky_bomb", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"oden_pot", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"cotton_candy", "cooldown", {600.0f, 570.0f, 540.0f, 510.0f, 480.0f, 420.0f, 360.0f, 300.0f, 240.0f}},
    {"dragon_fruit", "cooldown", {3600.0f, 3480.0f, 3360.0f, 3240.0f, 3060.0f, 2880.0f, 2460.0f, 2040.0f, 1620.0f}},
    {"durian", "cycle", {600.0f, 660.0f, 720.0f, 780.0f, 900.0f, 1020.0f, 1320.0f, 1620.0f, 1920.0f}},
    {"pineapple_explosive_bread", "cooldown", {3000.0f, 2880.0f, 2700.0f, 2520.0f, 2280.0f, 2040.0f, 1800.0f, 1500.0f, 1200.0f}},
    {"ice_cream", "hp", {50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f}},
    {"lightning_baguette", "cooldown", {3600.0f, 3420.0f, 3240.0f, 3060.0f, 2820.0f, 2580.0f, 2280.0f, 1980.0f, 1680.0f}},
    {"bull_firework", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"magic_chicken", "atk", {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"xinjiang_fried_noodles", "cycle", {60.0f, 57.0f, 54.0f, 51.0f, 48.0f, 45.0f, 42.0f, 39.0f, 36.0f}},
    {"king_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 54.0f, 48.0f}},
    {"king_triple_long_bao", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"chili_powder", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 960.0f, 840.0f}},
    {"tang_hu_lu", "cycle", {180.0f, 168.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f, 96.0f, 84.0f}},
    {"beef_hotpot", "cycle", {300.0f, 294.0f, 288.0f, 276.0f, 264.0f, 252.0f, 240.0f, 228.0f, 216.0f}},
    {"spicy_pot", "cycle", {300.0f, 288.0f, 276.0f, 264.0f, 252.0f, 240.0f, 228.0f, 216.0f, 204.0f}},
    {"pan_fried_bun", "cycle", {240.0f, 228.0f, 216.0f, 204.0f, 192.0f, 180.0f, 168.0f, 156.0f, 144.0f}},
    {"coal_starfish", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 54.0f, 48.0f}},
    {"curry_lobster_cannon", "cycle", {360.0f, 348.0f, 336.0f, 324.0f, 312.0f, 300.0f, 288.0f, 276.0f, 261.0f}},
    {"soda_bubble", "cooldown", {600.0f, 540.0f, 480.0f, 420.0f, 360.0f, 300.0f, 240.0f, 180.0f, 120.0f}},
    {"horseshoe_crab_bread", "cooldown", {1800.0f, 1680.0f, 1560.0f, 1440.0f, 1320.0f, 1200.0f, 1080.0f, 900.0f, 720.0f}},
    {"sugar_ball_pult", "cycle", {192.0f, 186.0f, 180.0f, 174.0f, 168.0f, 156.0f, 144.0f, 132.0f, 120.0f}},
    {"pizza_oven", "cycle", {228.0f, 222.0f, 216.0f, 210.0f, 198.0f, 186.0f, 174.0f, 162.0f, 150.0f}},
    {"fruit_tart", "hp", {50.0f, 100.0f, 150.0f, 200.0f, 250.0f, 300.0f, 350.0f, 400.0f, 450.0f}},
    {"rabbit_lantern", "atk", {1800.0f, 1900.0f, 2000.0f, 2100.0f, 2200.0f, 2300.0f, 2400.0f, 2500.0f, 2700.0f}},
    {"delicacy_firework", "atk", {900.0f, 950.0f, 1000.0f, 1050.0f, 1100.0f, 1150.0f, 1200.0f, 1250.0f, 1300.0f}},
    {"sugar_roxburghii", "cycle", {78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f, 57.0f, 54.0f}},
    {"nut_frier", "cycle", {96.0f, 93.0f, 90.0f, 87.0f, 84.0f, 81.0f, 78.0f, 75.0f, 72.0f}},
    {"roast_lizard_pult", "cycle", {180.0f, 174.0f, 168.0f, 162.0f, 156.0f, 144.0f, 132.0f, 120.0f, 108.0f}},
    {"cactus_sashimi", "cycle", {84.0f, 81.0f, 78.0f, 75.0f, 72.0f, 69.0f, 66.0f, 63.0f, 60.0f}},
    {"parsnip_salad", "cycle", {180.0f, 165.0f, 150.0f, 135.0f, 120.0f, 105.0f, 90.0f, 75.0f, 60.0f}},
};

// Legacy + upstream compatibility helpers (linear scan over tiny read-only tables).

inline const CardMeta* FindCardMeta(const std::string& cardId) {
    for (const CardMeta& m : kCards) {
        if (std::strcmp(m.cardId, cardId.c_str()) == 0) return &m;
    }
    return nullptr;
}

inline const ShapeMeta* FindShapeMeta(const std::string& cardId, int shape) {
    for (const ShapeMeta& m : kShapes) {
        if (m.shape == shape && std::strcmp(m.cardId, cardId.c_str()) == 0) return &m;
    }
    return nullptr;
}

inline const SkillMeta* FindSkillMeta(const std::string& cardId) {
    for (const SkillMeta& m : kSkills) {
        if (std::strcmp(m.cardId, cardId.c_str()) == 0) return &m;
    }
    return nullptr;
}

inline int GetPlusShapeThreshold(const std::string& cardId) {
    const CardMeta* m = FindCardMeta(cardId);
    return m != nullptr ? m->plusShapeThreshold : 0;
}

inline int GetNocturnalWakeShape(const std::string& cardId) {
    const CardMeta* m = FindCardMeta(cardId);
    return m != nullptr ? m->nocturnalWakeShape : 0;
}

inline CardLayer LayerForPlantType(const char* plantType) {
    if (plantType == nullptr) return CardLayer::Main;
    if (std::strcmp(plantType, "lilypad") == 0) return CardLayer::Base;
    if (std::strcmp(plantType, "shield_outer") == 0) return CardLayer::Overlay;
    if (std::strcmp(plantType, "coffee") == 0) return CardLayer::Floating;
    return CardLayer::Main;
}

inline void ApplyUpstreamCardMeta(CardDef& def) {
    const CardMeta* cardMeta = FindCardMeta(def.id);
    if (cardMeta != nullptr) {
        def.layer = LayerForPlantType(cardMeta->plantType);
        def.plusShapeThreshold = cardMeta->plusShapeThreshold;
        def.nocturnalWakeShape = cardMeta->nocturnalWakeShape;
    } else {
        def.plusShapeThreshold = 0;
        def.nocturnalWakeShape = 0;
    }
    if (const SkillMeta* skillMeta = FindSkillMeta(def.id)) {
        def.skillField = skillMeta->field;
        def.skillValues = skillMeta->values;
    } else {
        def.skillField.clear();
        def.skillValues.fill(0.0f);
    }
    for (CardShapeStats& st : def.shapes) {
        if (const ShapeMeta* shapeMeta = FindShapeMeta(def.id, st.shape)) {
            st.plantType = shapeMeta->plantType;
            st.featureType = shapeMeta->featureType;
            st.targetCard = shapeMeta->targetCard;
        }
    }
}

} // namespace upstream

// Public entry point for DataCatalog: applies upstream layer, shape, plus-shape,
// nocturnal-sleep and skill metadata while preserving existing sprite/attackType.
inline void ApplyUpstreamCardMeta(CardDef& def) {
    upstream::ApplyUpstreamCardMeta(def);
}

} // namespace fvm
