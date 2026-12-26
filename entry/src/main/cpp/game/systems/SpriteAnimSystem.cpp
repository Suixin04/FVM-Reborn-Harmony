#include "game/systems/SpriteAnimSystem.h"

#include "game/core/BattleWorld.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

// Auto-extracted & hand-audited 1:1 animation frame ranges from upstream FVM-Reborn v3.2.0 GML & .yy sprites.
// Strictly -std=c++17 -fno-exceptions -Wall -Wextra clean.

namespace fvm {
namespace {

struct CardSpriteSpec {
    const char* spriteName;
    uint8_t mode;   // 0=IdleAttack 1=HpBands3 2=OneShot 3=MouseClip 4=FlourSack 5=GobletLamp 6=SleepSheet 7=HamburgerEat
    uint16_t p1;
    uint16_t p2;
    uint8_t p3;     // mode 0: 1=dual-attack-band, >=2=attack flashSpeed override
    uint8_t flashSpeed;
    uint16_t totalFrames;
};

struct EnemySpriteSpec {
    const char* spriteName;
    uint8_t mode;   // 0=Standard2x 1=Shield4x 2=DualBandLoop 3=DualBandOnce 4=SingleBandLoop 5=SingleBandOnce 6=AppearHoldLoop 7=QuadBand4x 8=TwoStateBand 9=DualAppearThenLoop 10=NinjaSummonSheet
    uint16_t p1;
    uint16_t p2;
    uint16_t p3;
    uint8_t p4;     // mode 0/2/3/6: 1=helmet/hurt flag; mode 8: >0 secondary bandB flashSpeed override
    uint8_t flashSpeed;
    uint16_t totalFrames;
};

struct BulletSpriteSpec {
    const char* spriteName;
    uint8_t mode;   // 0=Loop 1=OneShot 2=AppearThenLoop 3=AppearFast3ThenLoop
    uint8_t p1;
    uint8_t p2;
    uint8_t flashSpeed;
    uint16_t totalFrames;
};

constexpr CardSpriteSpec kCardSpecs[370] = {
    {"spr_aquarius_elve", 2, 7, 0, 0, 5, 7},
    {"spr_aquarius_elve_1", 2, 7, 0, 0, 5, 7},
    {"spr_aquarius_elve_2", 2, 7, 0, 0, 5, 7},
    {"spr_beef_hotpot", 0, 12, 43, 0, 5, 55},
    {"spr_beef_hotpot_1", 0, 12, 43, 0, 5, 55},
    {"spr_beef_hotpot_2", 0, 12, 43, 0, 5, 55},
    {"spr_brazier", 0, 11, 0, 0, 5, 11},
    {"spr_brazier_1", 0, 11, 0, 0, 5, 11},
    {"spr_brazier_2", 0, 11, 0, 0, 5, 11},
    {"spr_brazier_taurus", 0, 11, 0, 0, 5, 11},
    {"spr_brazier_taurus_1", 0, 11, 0, 0, 5, 11},
    {"spr_brazier_taurus_2", 0, 11, 0, 0, 5, 11},
    {"spr_bubble_maltose_0_0", 0, 12, 0, 0, 5, 12},
    {"spr_bubble_maltose_0_1", 0, 12, 0, 0, 5, 12},
    {"spr_bubble_maltose_1_0", 0, 12, 0, 0, 5, 12},
    {"spr_bubble_maltose_1_1", 0, 12, 0, 0, 5, 12},
    {"spr_bubble_maltose_icon", 0, 1, 0, 0, 5, 1},
    {"spr_bubble_maltose_icon_1", 0, 1, 0, 0, 5, 1},
    {"spr_bull_firework", 2, 10, 0, 0, 5, 10},
    {"spr_bull_firework_1", 2, 10, 0, 0, 5, 10},
    {"spr_bull_firework_2", 2, 10, 0, 0, 5, 10},
    {"spr_cactus_sashimi", 0, 12, 9, 0, 5, 21},
    {"spr_cactus_sashimi_1", 0, 12, 9, 0, 5, 21},
    {"spr_cactus_sashimi_2", 0, 12, 9, 0, 5, 21},
    {"spr_cat_box_1", 0, 10, 26, 0, 5, 36},
    {"spr_cat_box_2", 0, 10, 26, 0, 5, 36},
    {"spr_cat_box_3", 0, 10, 26, 0, 5, 36},
    {"spr_cat_chest_1", 0, 10, 26, 0, 5, 36},
    {"spr_cat_chest_2", 0, 10, 26, 0, 5, 36},
    {"spr_cat_chest_3", 0, 10, 26, 0, 5, 36},
    {"spr_cherry_pudding", 2, 9, 0, 0, 6, 9},
    {"spr_cherry_pudding_1", 2, 9, 0, 0, 6, 9},
    {"spr_cherry_pudding_2", 2, 9, 0, 0, 6, 9},
    {"spr_chili_powder", 0, 11, 8, 0, 5, 19},
    {"spr_chili_powder_1", 0, 11, 8, 0, 5, 19},
    {"spr_chili_powder_2", 0, 11, 8, 0, 5, 19},
    {"spr_chocolate_bread", 1, 12, 0, 0, 6, 36},
    {"spr_chocolate_bread_1", 1, 12, 0, 0, 6, 36},
    {"spr_chocolate_cannon", 0, 10, 10, 0, 5, 20},
    {"spr_chocolate_cannon_1", 0, 10, 10, 0, 5, 20},
    {"spr_chocolate_cannon_2", 0, 10, 10, 0, 5, 20},
    {"spr_chocolate_pult", 0, 12, 7, 1, 5, 26},
    {"spr_chocolate_pult_1", 0, 12, 7, 1, 5, 26},
    {"spr_chocolate_pult_2", 0, 12, 7, 1, 5, 26},
    {"spr_coal_starfish", 0, 10, 21, 0, 5, 31},
    {"spr_coal_starfish_1", 0, 10, 21, 0, 5, 31},
    {"spr_coal_starfish_2", 0, 10, 16, 0, 5, 26},
    {"spr_coffee_cup", 0, 11, 7, 0, 5, 18},
    {"spr_coffee_cup_1", 0, 11, 7, 0, 5, 18},
    {"spr_coffee_cup_2", 0, 11, 7, 0, 5, 18},
    {"spr_coffee_grounds", 2, 13, 0, 0, 5, 13},
    {"spr_coffee_grounds_1", 2, 13, 0, 0, 5, 13},
    {"spr_coffee_grounds_2", 2, 13, 0, 0, 5, 13},
    {"spr_coffee_pot", 0, 11, 12, 0, 5, 23},
    {"spr_coffee_pot_1", 0, 11, 12, 0, 5, 23},
    {"spr_coffee_pot_2", 0, 11, 12, 0, 5, 23},
    {"spr_coffee_pot_sleep", 6, 10, 5, 0, 5, 15},
    {"spr_coke_bomb", 2, 11, 0, 0, 5, 11},
    {"spr_coke_bomb_1", 2, 11, 0, 0, 5, 11},
    {"spr_coke_bomb_2", 2, 11, 0, 0, 5, 11},
    {"spr_cotton_candy_0_0", 0, 8, 0, 0, 8, 8},
    {"spr_cotton_candy_0_1", 0, 9, 0, 0, 8, 9},
    {"spr_cotton_candy_0_2", 0, 9, 0, 0, 8, 9},
    {"spr_cotton_candy_1_0", 0, 8, 0, 0, 8, 8},
    {"spr_cotton_candy_1_1", 0, 9, 0, 0, 8, 9},
    {"spr_cotton_candy_1_2", 0, 9, 0, 0, 8, 9},
    {"spr_cotton_candy_2_0", 0, 8, 0, 0, 8, 8},
    {"spr_cotton_candy_2_1", 0, 8, 0, 0, 8, 8},
    {"spr_cotton_candy_2_2", 0, 8, 0, 0, 8, 8},
    {"spr_curry_lobster_cannon", 0, 11, 21, 0, 5, 32},
    {"spr_curry_lobster_cannon_1", 0, 11, 21, 0, 5, 32},
    {"spr_curry_lobster_cannon_2", 0, 11, 21, 0, 5, 32},
    {"spr_delicacy_firework", 2, 10, 0, 0, 5, 10},
    {"spr_delicacy_firework_1", 2, 10, 0, 0, 5, 10},
    {"spr_delicacy_firework_2", 2, 10, 0, 0, 5, 10},
    {"spr_double_ice_long_bao", 0, 11, 11, 0, 5, 22},
    {"spr_double_long_bao", 0, 11, 11, 0, 5, 22},
    {"spr_double_water_pipe", 0, 12, 11, 0, 5, 23},
    {"spr_double_water_pipe_1", 0, 12, 11, 0, 5, 23},
    {"spr_double_water_pipe_2", 0, 12, 11, 0, 5, 23},
    {"spr_dragon_fruit", 0, 8, 17, 0, 5, 25},
    {"spr_dragon_fruit_1", 0, 8, 17, 0, 5, 25},
    {"spr_dragon_fruit_2", 0, 8, 17, 0, 5, 25},
    {"spr_durian", 0, 8, 11, 0, 5, 20},
    {"spr_durian_1", 0, 8, 11, 0, 5, 20},
    {"spr_durian_2", 0, 8, 11, 0, 5, 20},
    {"spr_egg_boiler_pult", 0, 13, 13, 0, 5, 26},
    {"spr_egg_boiler_pult_1", 0, 13, 13, 0, 5, 26},
    {"spr_egg_boiler_pult_2", 0, 13, 13, 0, 5, 26},
    {"spr_firework_dragon", 0, 10, 23, 0, 6, 33},
    {"spr_firework_dragon_1", 0, 10, 23, 0, 6, 33},
    {"spr_firework_dragon_2", 0, 10, 23, 0, 6, 33},
    {"spr_fishbone", 0, 12, 7, 0, 5, 19},
    {"spr_flour_sack", 4, 9, 19, 0, 6, 48},
    {"spr_flour_sack_1", 4, 9, 32, 0, 6, 41},
    {"spr_flour_sack_2", 4, 9, 32, 0, 6, 41},
    {"spr_fruit_tart", 0, 14, 0, 0, 5, 14},
    {"spr_fruit_tart_1", 0, 14, 0, 0, 5, 14},
    {"spr_fruit_tart_2", 0, 14, 0, 0, 5, 14},
    {"spr_fruit_tart_pig", 0, 20, 0, 0, 5, 20},
    {"spr_fruit_tart_pig_1", 0, 20, 0, 0, 5, 20},
    {"spr_fruit_tart_pig_2", 0, 20, 0, 0, 5, 20},
    {"spr_gatlin_ice_long_bao", 0, 11, 12, 0, 5, 23},
    {"spr_gatlin_long_bao", 0, 11, 12, 0, 5, 23},
    {"spr_gatlin_long_bao_1", 0, 11, 12, 0, 5, 23},
    {"spr_gatlin_long_bao_2", 0, 11, 12, 0, 5, 23},
    {"spr_gatling_popcorn", 0, 11, 12, 0, 5, 23},
    {"spr_gatling_popcorn_1", 0, 11, 12, 0, 5, 23},
    {"spr_gatling_popcorn_2", 0, 12, 12, 0, 5, 24},
    {"spr_goblet_lamp", 5, 12, 18, 6, 6, 66},
    {"spr_goblet_lamp_1", 5, 12, 18, 6, 6, 66},
    {"spr_goblet_lamp_2", 5, 12, 18, 6, 6, 66},
    {"spr_hamburger", 0, 12, 16, 0, 5, 28},
    {"spr_hamburger_1", 0, 12, 10, 0, 5, 22},
    {"spr_hamburger_2", 0, 12, 10, 0, 5, 22},
    {"spr_hamburger_eat", 7, 12, 10, 0, 5, 22},
    {"spr_hamburger_eat_1", 7, 10, 10, 0, 5, 20},
    {"spr_hamburger_eat_2", 7, 10, 10, 0, 5, 20},
    {"spr_horseshoe_crab_bread_0_0", 0, 12, 0, 0, 5, 12},
    {"spr_horseshoe_crab_bread_0_1", 0, 12, 0, 0, 5, 12},
    {"spr_horseshoe_crab_bread_0_2", 0, 12, 0, 0, 5, 12},
    {"spr_horseshoe_crab_bread_1_0", 0, 12, 0, 0, 5, 12},
    {"spr_horseshoe_crab_bread_1_1", 0, 12, 0, 0, 5, 12},
    {"spr_horseshoe_crab_bread_1_2", 0, 12, 0, 0, 5, 12},
    {"spr_hotdog_cannon", 0, 12, 7, 0, 5, 19},
    {"spr_hotdog_cannon_1", 0, 12, 7, 0, 5, 19},
    {"spr_hotdog_cannon_2", 0, 12, 7, 0, 5, 19},
    {"spr_ice_bucket_bomb", 2, 9, 0, 0, 6, 9},
    {"spr_ice_bucket_bomb_1", 2, 9, 0, 0, 6, 9},
    {"spr_ice_bucket_bomb_2", 2, 9, 0, 0, 6, 9},
    {"spr_ice_bucket_bomb_sleep", 6, 11, 4, 0, 6, 15},
    {"spr_ice_bucket_bomb_sleep_1", 6, 11, 4, 0, 6, 16},
    {"spr_ice_bucket_bomb_sleep_2", 6, 11, 4, 0, 6, 16},
    {"spr_ice_cream", 0, 16, 0, 0, 5, 16},
    {"spr_ice_cream_1", 0, 16, 0, 0, 5, 16},
    {"spr_ice_cream_2", 0, 25, 0, 0, 5, 25},
    {"spr_ice_cream_pult", 0, 12, 7, 1, 5, 26},
    {"spr_ice_cream_pult_1", 0, 12, 7, 1, 5, 26},
    {"spr_ice_cream_pult_2", 0, 12, 7, 1, 5, 26},
    {"spr_ice_egg_boiler_pult", 0, 13, 13, 0, 5, 26},
    {"spr_ice_egg_boiler_pult_1", 0, 13, 13, 0, 5, 26},
    {"spr_ice_egg_boiler_pult_2", 0, 13, 13, 0, 5, 26},
    {"spr_ice_egg_pisces", 0, 13, 13, 0, 5, 26},
    {"spr_ice_egg_pisces_1", 0, 13, 13, 0, 5, 26},
    {"spr_ice_egg_pisces_2", 0, 13, 13, 0, 5, 26},
    {"spr_ice_long_bao", 0, 11, 7, 0, 5, 18},
    {"spr_iron_fishbone", 0, 12, 7, 0, 5, 19},
    {"spr_iron_fishbone_1", 0, 12, 7, 0, 5, 19},
    {"spr_iron_fishbone_2", 0, 12, 7, 0, 5, 19},
    {"spr_kettle_bomb", 2, 8, 0, 0, 5, 8},
    {"spr_kettle_bomb_1", 2, 8, 0, 0, 5, 8},
    {"spr_kettle_bomb_2", 2, 8, 0, 0, 5, 8},
    {"spr_kettle_bomb_sleep", 6, 11, 3, 0, 5, 14},
    {"spr_kettle_bomb_sleep_1", 6, 11, 3, 0, 5, 14},
    {"spr_kettle_bomb_sleep_2", 6, 11, 3, 0, 5, 14},
    {"spr_king_long_bao_0_0", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_0_1", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_0_2", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_0_upgrade_1", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_0_upgrade_2", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_1_0", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_1_1", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_1_2", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_1_3", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_1_upgrade_1", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_1_upgrade_2", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_1_upgrade_3", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_2_0", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_2_1", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_2_2", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_2_3", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_2_4", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_2_5", 0, 11, 7, 0, 5, 18},
    {"spr_king_long_bao_2_upgrade_1", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_2_upgrade_2", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_2_upgrade_3", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_2_upgrade_4", 2, 10, 0, 0, 5, 10},
    {"spr_king_long_bao_2_upgrade_5", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_0_0", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_0_1", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_0_2", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_0_upgrade_1", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_0_upgrade_2", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_1_0", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_1_1", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_1_2", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_1_3", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_1_upgrade_1", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_1_upgrade_2", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_1_upgrade_3", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_2_0", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_2_1", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_2_2", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_2_3", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_2_4", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_2_5", 0, 11, 7, 0, 5, 18},
    {"spr_king_triple_long_bao_2_upgrade_1", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_2_upgrade_2", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_2_upgrade_3", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_2_upgrade_4", 2, 10, 0, 0, 5, 10},
    {"spr_king_triple_long_bao_2_upgrade_5", 2, 10, 0, 0, 5, 10},
    {"spr_large_fire", 0, 11, 18, 0, 6, 29},
    {"spr_large_fire_1", 0, 11, 18, 0, 6, 29},
    {"spr_large_fire_2", 0, 11, 18, 0, 6, 29},
    {"spr_large_fire_gemini", 0, 7, 19, 0, 6, 26},
    {"spr_large_fire_gemini_1", 0, 7, 33, 0, 6, 40},
    {"spr_large_fire_gemini_2", 0, 7, 33, 0, 6, 40},
    {"spr_lightning_baguette", 0, 9, 6, 0, 5, 15},
    {"spr_lightning_baguette_1", 0, 9, 6, 0, 5, 15},
    {"spr_lightning_baguette_2", 0, 9, 6, 0, 5, 15},
    {"spr_lobster_athena", 0, 11, 31, 0, 5, 42},
    {"spr_lobster_athena_1", 0, 11, 31, 0, 5, 42},
    {"spr_lobster_athena_2", 0, 11, 31, 0, 5, 42},
    {"spr_magic_chicken", 2, 29, 0, 0, 5, 29},
    {"spr_melon_shield_1_outer_1", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_1_outer_2", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_1_outer_3", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_2_outer_1", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_2_outer_2", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_2_outer_3", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_inner_1", 0, 3, 0, 0, 5, 3},
    {"spr_melon_shield_inner_2", 0, 3, 0, 0, 5, 3},
    {"spr_melon_shield_inner_3", 0, 3, 0, 0, 5, 3},
    {"spr_melon_shield_outer_1", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_outer_2", 0, 10, 0, 0, 5, 10},
    {"spr_melon_shield_outer_3", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_1_outer_1", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_1_outer_2", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_1_outer_3", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_2_outer_1", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_2_outer_2", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_2_outer_3", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_inner_1", 0, 3, 0, 0, 5, 3},
    {"spr_melon_virgo_inner_2", 0, 3, 0, 0, 5, 3},
    {"spr_melon_virgo_inner_3", 0, 3, 0, 0, 5, 3},
    {"spr_melon_virgo_outer_1", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_outer_2", 0, 10, 0, 0, 5, 10},
    {"spr_melon_virgo_outer_3", 0, 10, 0, 0, 5, 10},
    {"spr_mouse_clip", 3, 9, 8, 7, 5, 26},
    {"spr_mouse_clip_1", 3, 9, 8, 7, 5, 26},
    {"spr_mouse_clip_2", 3, 9, 8, 7, 5, 26},
    {"spr_mouse_ice_death", 2, 15, 0, 0, 6, 15},
    {"spr_nut_frier", 0, 12, 8, 0, 5, 20},
    {"spr_nut_frier_1", 0, 12, 8, 0, 5, 20},
    {"spr_nut_frier_2", 0, 12, 8, 0, 5, 20},
    {"spr_oden_pot", 0, 10, 12, 0, 5, 22},
    {"spr_oden_pot_1", 0, 10, 12, 0, 5, 22},
    {"spr_oden_pot_2", 0, 10, 12, 0, 5, 22},
    {"spr_oden_pot_sleep", 6, 10, 4, 0, 5, 14},
    {"spr_oil_lamp", 0, 12, 0, 0, 6, 12},
    {"spr_oil_lamp_1", 0, 12, 0, 0, 6, 12},
    {"spr_pan_fried_bun", 0, 12, 15, 0, 5, 27},
    {"spr_pan_fried_bun_1", 0, 12, 15, 0, 5, 27},
    {"spr_pan_fried_bun_2", 0, 12, 15, 0, 5, 27},
    {"spr_parsnip_salad", 0, 12, 13, 0, 5, 25},
    {"spr_parsnip_salad_1", 0, 12, 13, 0, 5, 25},
    {"spr_pineapple_explosive_bread_0_0", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_0_1", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_0_2", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_1_0", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_1_1", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_1_2", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_2_0", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_2_1", 0, 12, 0, 0, 5, 12},
    {"spr_pineapple_explosive_bread_2_2", 0, 12, 0, 0, 5, 12},
    {"spr_pizza_oven", 0, 12, 10, 0, 5, 22},
    {"spr_pizza_oven_1", 0, 12, 10, 0, 5, 22},
    {"spr_pizza_oven_2", 0, 12, 10, 0, 5, 22},
    {"spr_player_attire_1", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_10", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_11", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_12", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_13", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_14", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_2", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_3", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_4", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_5", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_6", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_7", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_8", 0, 8, 6, 0, 6, 14},
    {"spr_player_attire_9", 0, 8, 6, 0, 6, 14},
    {"spr_player_character", 0, 8, 6, 0, 6, 14},
    {"spr_rabbit_lantern", 0, 11, 2, 0, 5, 13},
    {"spr_rabbit_lantern_1", 0, 11, 2, 0, 5, 13},
    {"spr_rabbit_lantern_2", 0, 11, 2, 0, 5, 13},
    {"spr_roast_lizard_pult", 0, 10, 9, 0, 5, 19},
    {"spr_roast_lizard_pult_1", 0, 10, 9, 0, 5, 19},
    {"spr_roast_lizard_pult_2", 0, 10, 9, 0, 5, 19},
    {"spr_rotate_leo", 0, 11, 13, 4, 5, 24},
    {"spr_rotate_leo_1", 0, 11, 13, 4, 5, 24},
    {"spr_rotate_leo_2", 0, 11, 13, 4, 5, 24},
    {"spr_rotating_coffee_pot", 0, 19, 13, 4, 5, 34},
    {"spr_rotating_coffee_pot_1", 0, 11, 13, 4, 5, 26},
    {"spr_rotating_coffee_pot_2", 0, 11, 13, 4, 5, 26},
    {"spr_rotating_coffee_pot_sleep", 6, 19, 6, 0, 5, 25},
    {"spr_rotating_coffee_pot_sleep_1", 6, 11, 6, 0, 5, 17},
    {"spr_rotating_coffee_pot_sleep_2", 6, 11, 6, 0, 5, 17},
    {"spr_salad_pult", 0, 11, 11, 0, 5, 22},
    {"spr_salad_pult_1", 0, 11, 11, 0, 5, 22},
    {"spr_salad_pult_2", 0, 11, 11, 0, 5, 22},
    {"spr_sausage_land", 0, 12, 7, 0, 5, 19},
    {"spr_sea_salt", 2, 9, 0, 0, 5, 9},
    {"spr_sea_salt_1", 2, 9, 0, 0, 5, 9},
    {"spr_sea_salt_2", 2, 10, 0, 0, 5, 10},
    {"spr_skewer_bomb", 2, 8, 0, 0, 6, 8},
    {"spr_small_fire", 0, 11, 18, 0, 6, 29},
    {"spr_small_fire_1", 0, 11, 18, 0, 6, 29},
    {"spr_small_fire_2", 0, 11, 18, 0, 6, 29},
    {"spr_soda_bubble_0_0", 0, 9, 0, 0, 5, 16},
    {"spr_soda_bubble_0_1", 0, 9, 0, 0, 5, 16},
    {"spr_soda_bubble_0_2", 0, 9, 0, 0, 5, 16},
    {"spr_soda_bubble_1_0", 0, 9, 0, 0, 5, 16},
    {"spr_soda_bubble_1_1", 0, 9, 0, 0, 5, 16},
    {"spr_soda_bubble_1_2", 0, 9, 0, 0, 5, 16},
    {"spr_spicy_pot", 0, 12, 25, 0, 5, 37},
    {"spr_spicy_pot_1", 0, 12, 25, 0, 5, 37},
    {"spr_spicy_pot_2", 0, 12, 25, 0, 5, 37},
    {"spr_steel_wool", 2, 6, 0, 0, 10, 6},
    {"spr_stinky_tofu_pult", 0, 12, 7, 1, 5, 26},
    {"spr_stinky_tofu_pult_1", 0, 12, 7, 1, 5, 26},
    {"spr_stinky_tofu_pult_2", 0, 12, 7, 1, 5, 26},
    {"spr_sugar_ball_pult", 0, 13, 9, 0, 5, 48},
    {"spr_sugar_ball_pult_1", 0, 13, 9, 0, 5, 48},
    {"spr_sugar_ball_pult_2", 0, 13, 9, 0, 5, 48},
    {"spr_sugar_roxburghii", 0, 12, 6, 0, 5, 18},
    {"spr_sugar_roxburghii_1", 0, 12, 6, 0, 5, 18},
    {"spr_sugar_roxburghii_2", 0, 12, 6, 0, 5, 18},
    {"spr_takoyaki", 0, 7, 14, 0, 5, 21},
    {"spr_takoyaki_1", 0, 7, 14, 0, 5, 21},
    {"spr_takoyaki_2", 0, 7, 14, 0, 5, 21},
    {"spr_takoyaki_cancer", 0, 8, 9, 0, 5, 17},
    {"spr_takoyaki_cancer_1", 0, 8, 9, 0, 5, 17},
    {"spr_takoyaki_cancer_2", 0, 8, 9, 0, 5, 17},
    {"spr_tang_hu_lu", 0, 15, 15, 0, 5, 30},
    {"spr_tang_hu_lu_1", 0, 15, 15, 0, 5, 30},
    {"spr_tang_hu_lu_2", 0, 15, 15, 0, 5, 30},
    {"spr_tar_sprayer", 0, 12, 9, 0, 5, 21},
    {"spr_tar_sprayer_1", 0, 12, 9, 0, 5, 21},
    {"spr_tar_sprayer_2", 0, 12, 9, 0, 5, 21},
    {"spr_toast_bread", 1, 12, 0, 0, 6, 36},
    {"spr_triple_ice_long_bao", 0, 12, 9, 0, 5, 21},
    {"spr_triple_long_bao", 0, 12, 9, 0, 5, 21},
    {"spr_triple_wine_rack", 0, 11, 9, 0, 5, 20},
    {"spr_triple_wine_rack_1", 0, 11, 9, 0, 5, 20},
    {"spr_triple_wine_rack_2", 0, 11, 9, 0, 5, 20},
    {"spr_ventilation_fan", 0, 12, 0, 0, 5, 12},
    {"spr_ventilation_fan_1", 0, 12, 0, 0, 5, 12},
    {"spr_ventilation_fan_2", 0, 12, 0, 0, 5, 12},
    {"spr_water_pipe_libra", 0, 12, 11, 0, 5, 23},
    {"spr_water_pipe_libra_1", 0, 12, 11, 0, 5, 23},
    {"spr_water_pipe_libra_2", 0, 12, 11, 0, 5, 23},
    {"spr_water_tea_cup", 0, 8, 7, 0, 6, 15},
    {"spr_whisky_bomb", 2, 7, 0, 0, 5, 7},
    {"spr_whisky_bomb_1", 2, 7, 0, 0, 5, 7},
    {"spr_whisky_bomb_2", 2, 7, 0, 0, 5, 7},
    {"spr_wine_bottle_bomb", 2, 9, 0, 0, 5, 9},
    {"spr_wine_bottle_bomb_1", 2, 9, 0, 0, 5, 9},
    {"spr_wine_bottle_bomb_2", 2, 9, 0, 0, 5, 9},
    {"spr_wine_rack_sagittarius", 0, 15, 13, 0, 5, 28},
    {"spr_wine_rack_sagittarius_1", 0, 15, 13, 0, 5, 28},
    {"spr_wine_rack_sagittarius_2", 0, 15, 13, 0, 5, 28},
    {"spr_wooden_cork", 2, 40, 0, 0, 5, 40},
    {"spr_wooden_plate", 0, 8, 0, 0, 8, 8},
    {"spr_wooden_plate_1", 0, 8, 0, 0, 8, 8},
    {"spr_wooden_plate_2", 0, 8, 0, 0, 8, 8},
    {"spr_xiao_long_bao", 0, 11, 7, 0, 5, 18},
    {"spr_xinjiang_fried_noodles", 0, 24, 10, 3, 5, 34},
    {"spr_xinjiang_fried_noodles_1", 0, 24, 10, 3, 5, 34},
    {"spr_xinjiang_fried_noodles_2", 0, 24, 10, 3, 5, 34},
};

constexpr EnemySpriteSpec kEnemySpecs[970] = {
    {"spr_abyss_pharaoh_appear", 5, 58, 0, 0, 0, 5, 58},
    {"spr_abyss_pharaoh_death", 5, 19, 0, 0, 0, 5, 19},
    {"spr_abyss_pharaoh_idle", 2, 14, 0, 0, 0, 5, 28},
    {"spr_abyss_pharaoh_skill_1", 2, 12, 0, 0, 0, 5, 24},
    {"spr_abyss_pharaoh_skill_2", 2, 12, 0, 0, 0, 5, 24},
    {"spr_abyss_pharaoh_skill_3", 2, 17, 0, 0, 0, 5, 34},
    {"spr_airbrone_explosive_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_airbrone_explosive_mouse_drop", 5, 6, 0, 0, 0, 6, 6},
    {"spr_airbrone_explosive_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_aircraft_carrier", 0, 4, 1, 27, 0, 6, 37},
    {"spr_aircraft_carrier_release_1", 3, 53, 53, 0, 0, 5, 106},
    {"spr_aircraft_carrier_release_2", 3, 53, 53, 0, 0, 5, 106},
    {"spr_aircraft_carrier_release_3", 3, 53, 53, 0, 0, 5, 106},
    {"spr_aloe_dune_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_aloe_dune_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_angelababy_appear", 5, 8, 0, 0, 0, 5, 8},
    {"spr_angelababy_death", 5, 41, 0, 0, 0, 5, 41},
    {"spr_angelababy_diamond", 6, 12, 12, 1, 0, 5, 23},
    {"spr_angelababy_idle", 2, 11, 0, 0, 0, 5, 22},
    {"spr_angelababy_move_backward", 2, 12, 0, 0, 0, 5, 24},
    {"spr_angelababy_move_forward", 2, 11, 0, 0, 0, 5, 22},
    {"spr_angelababy_skill_1", 2, 12, 0, 0, 0, 5, 24},
    {"spr_angelababy_skill_2", 2, 46, 0, 0, 0, 5, 92},
    {"spr_angelababy_skill_3", 2, 24, 0, 0, 0, 5, 48},
    {"spr_angelababy_skill_3_ready", 3, 14, 0, 0, 0, 5, 28},
    {"spr_angelababy_star", 4, 28, 0, 0, 0, 5, 28},
    {"spr_angelababy_summon", 4, 22, 0, 0, 0, 5, 22},
    {"spr_angelababy_target", 5, 10, 0, 0, 0, 3, 10},
    {"spr_anubis_mouse_death", 5, 20, 0, 0, 0, 5, 20},
    {"spr_anubis_mouse_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_anubis_mouse_move", 2, 8, 0, 0, 0, 5, 16},
    {"spr_anubis_mouse_skill_1", 2, 31, 0, 0, 0, 5, 62},
    {"spr_anubis_mouse_skill_1_effect", 4, 22, 0, 0, 0, 5, 22},
    {"spr_anubis_mouse_skill_2", 2, 15, 0, 0, 0, 5, 30},
    {"spr_anubis_mouse_skill_2_effect", 4, 11, 0, 0, 0, 5, 11},
    {"spr_anubis_mouse_skill_3", 2, 26, 0, 0, 0, 5, 52},
    {"spr_apple_duck_mouse", 0, 8, 4, 8, 0, 6, 32},
    {"spr_apple_duck_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_apple_duck_mouse_enter_helmet", 3, 8, 8, 0, 1, 6, 16},
    {"spr_apple_duck_mouse_helmet", 0, 8, 4, 8, 1, 6, 32},
    {"spr_apple_duck_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_apple_duck_mouse_land_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_apple_football_fan_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_apple_football_fan_mouse_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_arctic_bay_turbulence", 4, 1, 0, 0, 0, 6, 1},
    {"spr_arno_appear", 3, 10, 0, 0, 0, 5, 20},
    {"spr_arno_bullet", 4, 4, 0, 0, 0, 5, 4},
    {"spr_arno_bullet_effect", 4, 10, 0, 0, 0, 5, 10},
    {"spr_arno_death", 5, 21, 0, 0, 0, 5, 21},
    {"spr_arno_disappear", 3, 11, 0, 0, 0, 5, 22},
    {"spr_arno_idle", 4, 12, 0, 0, 0, 5, 12},
    {"spr_arno_skill_1", 2, 20, 0, 0, 0, 5, 40},
    {"spr_arno_skill_2", 2, 11, 0, 0, 0, 5, 22},
    {"spr_arno_skill_2_ready", 3, 13, 0, 0, 0, 5, 26},
    {"spr_arson_mouse", 0, 6, 4, 15, 0, 6, 35},
    {"spr_arson_mouse_bomb", 0, 6, 4, 15, 0, 6, 35},
    {"spr_arson_mouse_bullet_effect", 4, 7, 0, 0, 0, 5, 7},
    {"spr_arson_mouse_ready", 2, 10, 10, 0, 0, 5, 20},
    {"spr_arson_mouse_throw", 3, 9, 9, 0, 0, 5, 18},
    {"spr_assault_mouse", 0, 8, 4, 8, 0, 6, 32},
    {"spr_assault_mouse_appear", 5, 7, 0, 0, 0, 6, 7},
    {"spr_assault_mouse_helmet", 0, 8, 4, 8, 1, 6, 32},
    {"spr_assault_mouse_land", 0, 8, 4, 8, 0, 6, 32},
    {"spr_assault_mouse_land_helmet", 0, 8, 4, 8, 1, 6, 32},
    {"spr_awaken_medusa_bullet", 4, 4, 0, 0, 0, 5, 4},
    {"spr_awaken_medusa_death", 5, 12, 0, 0, 0, 5, 12},
    {"spr_awaken_medusa_idle", 2, 12, 0, 0, 0, 5, 24},
    {"spr_awaken_medusa_move", 2, 12, 0, 0, 0, 5, 24},
    {"spr_awaken_medusa_skill_1", 2, 18, 0, 0, 0, 5, 36},
    {"spr_awaken_medusa_skill_2", 2, 18, 0, 0, 0, 5, 36},
    {"spr_awaken_medusa_skill_3", 2, 23, 0, 0, 0, 5, 46},
    {"spr_awaken_medusa_skill_3_ready", 3, 10, 0, 0, 0, 5, 20},
    {"spr_awaken_medusa_skill_3_return", 3, 5, 0, 0, 0, 5, 10},
    {"spr_baron_bats", 8, 6, 6, 0, 0, 5, 12},
    {"spr_baron_blade", 4, 7, 0, 0, 0, 5, 7},
    {"spr_baron_needle", 4, 21, 0, 0, 0, 5, 21},
    {"spr_barrel_mouse", 0, 12, 4, 13, 0, 6, 45},
    {"spr_barrel_mouse_act", 9, 10, 14, 24, 0, 5, 48},
    {"spr_barrel_mouse_return", 3, 10, 0, 0, 0, 5, 20},
    {"spr_bat_mouse", 8, 8, 9, 0, 0, 6, 17},
    {"spr_bat_mouse_cord", 4, 1, 0, 0, 0, 6, 1},
    {"spr_bat_mouse_target", 4, 6, 0, 0, 0, 5, 6},
    {"spr_beverage_machine_appear", 5, 46, 0, 0, 0, 5, 46},
    {"spr_beverage_machine_death", 5, 25, 0, 0, 0, 5, 25},
    {"spr_beverage_machine_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_beverage_machine_skill_1", 2, 41, 0, 0, 0, 5, 82},
    {"spr_beverage_machine_skill_1_bullet", 6, 9, 9, 7, 0, 5, 16},
    {"spr_beverage_machine_skill_2", 2, 41, 0, 0, 0, 5, 82},
    {"spr_beverage_machine_skill_2_bullet", 4, 12, 0, 0, 0, 5, 12},
    {"spr_beverage_machine_skill_3", 2, 51, 0, 0, 0, 5, 102},
    {"spr_beverage_machine_skill_3_bullet", 6, 7, 7, 10, 0, 5, 24},
    {"spr_beverage_machine_skill_3_bullet_explode", 5, 14, 0, 0, 0, 5, 14},
    {"spr_blonde_mary_appear", 3, 17, 0, 0, 0, 5, 34},
    {"spr_blonde_mary_boomerang", 4, 1, 0, 0, 0, 6, 1},
    {"spr_blonde_mary_death", 5, 18, 0, 0, 0, 5, 18},
    {"spr_blonde_mary_disappear", 3, 18, 0, 0, 0, 5, 36},
    {"spr_blonde_mary_idle", 2, 6, 0, 0, 0, 5, 12},
    {"spr_blonde_mary_skill_1_backward", 2, 8, 0, 0, 0, 5, 16},
    {"spr_blonde_mary_skill_1_forward", 2, 8, 0, 0, 0, 5, 16},
    {"spr_blonde_mary_skill_2", 2, 6, 0, 0, 0, 5, 12},
    {"spr_blonde_mary_skill_2_ready", 3, 5, 0, 0, 0, 5, 10},
    {"spr_blonde_mary_skill_3", 2, 19, 0, 0, 0, 5, 38},
    {"spr_butterfly_mouse", 0, 8, 4, 10, 0, 6, 34},
    {"spr_butterfly_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_butterfly_mouse_enter_shield", 7, 8, 1, 0, 0, 6, 32},
    {"spr_butterfly_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_butterfly_mouse_land_shield", 1, 8, 6, 12, 0, 6, 68},
    {"spr_butterfly_mouse_shield", 1, 8, 6, 10, 0, 6, 74},
    {"spr_buzz_bullet_effect", 4, 12, 0, 0, 0, 5, 12},
    {"spr_buzz_wind", 4, 7, 0, 0, 0, 5, 7},
    {"spr_cactus_basin_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_cactus_basin_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_cactus_mouse", 0, 8, 6, 15, 0, 6, 43},
    {"spr_cactus_mouse_act", 3, 13, 13, 0, 0, 4, 26},
    {"spr_cactus_mouse_bullet", 4, 12, 0, 0, 0, 5, 12},
    {"spr_cactus_mouse_bullet_drop", 5, 4, 0, 0, 0, 5, 4},
    {"spr_cactus_mouse_drop", 0, 8, 6, 15, 0, 6, 43},
    {"spr_cactus_mouse_ready", 3, 10, 10, 0, 0, 5, 20},
    {"spr_cactus_sashimi_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_cactus_sashimi_bullet_1", 4, 1, 0, 0, 0, 6, 1},
    {"spr_cactus_sashimi_bullet_2", 4, 1, 0, 0, 0, 6, 1},
    {"spr_cactus_sashimi_bullet_effect", 4, 4, 0, 0, 0, 5, 4},
    {"spr_camp_port_bg", 4, 1, 0, 0, 0, 6, 1},
    {"spr_camp_port_close_btn", 4, 3, 0, 0, 0, 5, 3},
    {"spr_camp_port_desert_btn", 4, 2, 0, 0, 0, 5, 2},
    {"spr_camp_port_lock", 4, 1, 0, 0, 0, 6, 1},
    {"spr_camp_port_snowymountain_btn", 4, 2, 0, 0, 0, 5, 2},
    {"spr_camp_port_thundercity_btn", 4, 2, 0, 0, 0, 5, 2},
    {"spr_camp_port_wonderland_btn", 4, 2, 0, 0, 0, 5, 2},
    {"spr_can_mouse", 0, 12, 6, 10, 0, 6, 46},
    {"spr_can_mouse_drop", 8, 9, 10, 0, 6, 3, 19},
    {"spr_can_mouse_with_can", 0, 12, 6, 10, 0, 6, 46},
    {"spr_captain_america_mouse_appear1", 3, 11, 0, 0, 0, 5, 22},
    {"spr_captain_america_mouse_appear2", 3, 11, 0, 0, 0, 5, 22},
    {"spr_captain_america_mouse_death", 5, 28, 0, 0, 0, 5, 28},
    {"spr_captain_america_mouse_disappear1", 3, 11, 0, 0, 0, 5, 22},
    {"spr_captain_america_mouse_disappear2", 2, 11, 0, 0, 0, 5, 22},
    {"spr_captain_america_mouse_effect", 4, 4, 0, 0, 0, 5, 4},
    {"spr_captain_america_mouse_idle", 2, 11, 0, 0, 0, 5, 22},
    {"spr_captain_america_mouse_rainbow", 6, 11, 11, 37, 0, 5, 60},
    {"spr_captain_america_mouse_shield", 4, 18, 0, 0, 0, 5, 18},
    {"spr_captain_america_mouse_skill_1_idle", 2, 11, 0, 0, 0, 5, 22},
    {"spr_captain_america_mouse_skill_1_ready", 3, 28, 0, 0, 0, 5, 56},
    {"spr_captain_america_mouse_skill_1_return", 3, 6, 0, 0, 0, 5, 12},
    {"spr_captain_america_mouse_skill_2", 2, 54, 0, 0, 0, 5, 108},
    {"spr_captain_america_mouse_skill_3", 2, 21, 0, 0, 0, 5, 42},
    {"spr_card_heal_effect", 4, 10, 0, 0, 0, 5, 10},
    {"spr_caribbean_mouse", 0, 8, 6, 12, 0, 6, 40},
    {"spr_carpet_mouse", 0, 12, 6, 20, 0, 6, 56},
    {"spr_carpet_mouse_air", 4, 16, 0, 0, 0, 6, 16},
    {"spr_carpet_mouse_drop", 5, 7, 0, 0, 0, 6, 7},
    {"spr_carpet_mouse_shield", 4, 6, 0, 0, 0, 5, 6},
    {"spr_charge_spring_mouse", 0, 8, 7, 10, 0, 6, 40},
    {"spr_charge_spring_mouse_place", 7, 13, 1, 0, 0, 6, 52},
    {"spr_charge_spring_mouse_shield", 1, 8, 7, 10, 0, 6, 70},
    {"spr_chiffon_camp_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_chiffon_camp_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_clownfish_mouse", 0, 14, 4, 14, 0, 6, 50},
    {"spr_clownfish_mouse_skate", 0, 7, 12, 14, 0, 6, 52},
    {"spr_coalstarfish_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_coalstarfish_bullet_1", 4, 1, 0, 0, 0, 6, 1},
    {"spr_coalstarfish_bullet_2", 4, 1, 0, 0, 0, 6, 1},
    {"spr_coke_bomb_explode", 5, 7, 0, 0, 0, 5, 7},
    {"spr_coke_bomb_explode_1", 5, 7, 0, 0, 0, 5, 7},
    {"spr_conch_mouse", 0, 21, 6, 22, 0, 6, 76},
    {"spr_conch_mouse_act", 3, 15, 15, 0, 0, 4, 30},
    {"spr_conch_mouse_bullet", 4, 12, 0, 0, 0, 5, 12},
    {"spr_conch_mouse_bullet_effect", 4, 3, 0, 0, 0, 5, 3},
    {"spr_conch_mouse_ready", 3, 16, 16, 0, 0, 4, 32},
    {"spr_coral_current_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_coral_current_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_cucumber_normal_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_cucumber_paper_boat_mouse", 0, 8, 4, 9, 0, 6, 33},
    {"spr_cucumber_paper_boat_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_cucumber_paper_boat_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_cucur_pyramid", 4, 1, 0, 0, 0, 6, 1},
    {"spr_curry_lobster_cannon_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_curry_lobster_cannon_bullet_1", 4, 1, 0, 0, 0, 6, 1},
    {"spr_curry_lobster_cannon_bullet_2", 4, 1, 0, 0, 0, 6, 1},
    {"spr_curry_lobster_cannon_bullet_effect", 4, 7, 0, 0, 0, 5, 7},
    {"spr_curry_lobster_cannon_bullet_effect_1", 4, 7, 0, 0, 0, 5, 7},
    {"spr_curry_lobster_cannon_bullet_effect_2", 4, 7, 0, 0, 0, 5, 7},
    {"spr_dentist_mouse", 0, 8, 7, 10, 0, 6, 40},
    {"spr_dentist_mouse_appear", 5, 14, 0, 0, 0, 6, 24},
    {"spr_dentist_mouse_dig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_dentist_mouse_stun", 4, 4, 0, 0, 0, 6, 4},
    {"spr_desert_mole", 0, 8, 7, 10, 0, 6, 40},
    {"spr_desert_mole_appear", 5, 14, 0, 0, 0, 6, 24},
    {"spr_desert_mole_dig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_desert_mole_stun", 4, 4, 0, 0, 0, 6, 4},
    {"spr_desert_sandstorm", 4, 30, 0, 0, 0, 5, 30},
    {"spr_desert_tornado", 4, 12, 0, 0, 0, 5, 12},
    {"spr_desert_trip", 4, 1, 0, 0, 0, 6, 1},
    {"spr_desert_witch_mouse", 0, 8, 6, 16, 0, 6, 44},
    {"spr_desert_witch_mouse_perform", 3, 23, 23, 0, 0, 5, 46},
    {"spr_diver_mouse", 0, 4, 4, 10, 0, 6, 26},
    {"spr_diver_mouse_enter", 2, 9, 0, 0, 0, 6, 18},
    {"spr_diver_mouse_land", 0, 8, 4, 13, 0, 6, 37},
    {"spr_diver_mouse_up", 3, 4, 4, 0, 0, 6, 8},
    {"spr_dragon_boat_mouse", 0, 13, 1, 14, 0, 6, 42},
    {"spr_dragon_boat_mouse_appear", 5, 16, 0, 0, 0, 5, 16},
    {"spr_duck_mouse", 0, 8, 4, 10, 0, 6, 34},
    {"spr_duck_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_duck_mouse_enter_helmet", 3, 8, 8, 0, 1, 6, 16},
    {"spr_duck_mouse_helmet", 0, 8, 4, 10, 1, 6, 34},
    {"spr_duck_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_duck_mouse_land_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_eel_mouse", 0, 12, 12, 11, 0, 6, 59},
    {"spr_eel_mouse_bomb", 0, 12, 12, 11, 0, 6, 59},
    {"spr_eel_mouse_bullet", 4, 10, 0, 0, 0, 5, 10},
    {"spr_egg_iron_pan_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_egg_iron_pan_mouse_helmet", 0, 8, 4, 13, 1, 6, 37},
    {"spr_egg_tropical_fish_mouse", 0, 8, 4, 9, 0, 6, 33},
    {"spr_egg_tropical_fish_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_egg_tropical_fish_mouse_enter_helmet", 3, 8, 8, 0, 1, 6, 16},
    {"spr_egg_tropical_fish_mouse_helmet", 0, 8, 4, 9, 1, 6, 33},
    {"spr_egg_tropical_fish_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_egg_tropical_fish_mouse_land_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_electric_jellyfish_bullet", 6, 4, 4, 3, 0, 5, 10},
    {"spr_electric_jellyfish_death", 5, 28, 0, 0, 0, 5, 28},
    {"spr_electric_jellyfish_idle", 2, 16, 0, 0, 0, 5, 32},
    {"spr_electric_jellyfish_move", 2, 8, 0, 0, 0, 5, 16},
    {"spr_electric_jellyfish_move_fast", 2, 5, 0, 0, 0, 5, 10},
    {"spr_electric_jellyfish_skill_1", 2, 48, 0, 0, 0, 5, 96},
    {"spr_electric_jellyfish_skill_2", 2, 42, 0, 0, 0, 5, 84},
    {"spr_electric_jellyfish_skill_3", 2, 31, 0, 0, 0, 5, 62},
    {"spr_elsa_frappuccino", 4, 1, 0, 0, 0, 6, 1},
    {"spr_elsa_mouse_appear", 3, 11, 0, 0, 0, 5, 22},
    {"spr_elsa_mouse_death", 5, 15, 0, 0, 0, 5, 15},
    {"spr_elsa_mouse_idle", 2, 14, 0, 0, 0, 5, 28},
    {"spr_elsa_mouse_move", 2, 10, 0, 0, 0, 5, 20},
    {"spr_elsa_mouse_skill_1", 2, 28, 0, 0, 0, 5, 56},
    {"spr_elsa_mouse_skill_1_bullet", 5, 10, 0, 0, 0, 5, 10},
    {"spr_elsa_mouse_skill_2", 2, 23, 0, 0, 0, 5, 46},
    {"spr_elsa_mouse_skill_2_bullet", 6, 3, 3, 14, 0, 3, 17},
    {"spr_elsa_mouse_skill_3", 2, 24, 0, 0, 0, 5, 48},
    {"spr_elsa_mouse_skill_3_bullet", 4, 6, 0, 0, 0, 5, 6},
    {"spr_engineer_bullet_effect", 4, 6, 0, 0, 0, 5, 6},
    {"spr_engineering_vehicle_mouse", 0, 6, 12, 14, 0, 6, 50},
    {"spr_engineering_vehicle_mouse_move", 4, 6, 0, 0, 0, 6, 6},
    {"spr_enter_water_effect", 4, 4, 0, 0, 0, 5, 4},
    {"spr_explore_camp", 4, 1, 0, 0, 0, 6, 1},
    {"spr_explore_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_explore_mouse_armor", 4, 1, 0, 0, 0, 6, 1},
    {"spr_explore_mouse_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_face_cookie_daytime", 4, 67, 0, 0, 0, 5, 67},
    {"spr_face_cookie_night", 4, 67, 0, 0, 0, 5, 67},
    {"spr_fire_residue_appear", 3, 9, 0, 0, 0, 5, 18},
    {"spr_fire_residue_ball", 2, 80, 0, 0, 0, 5, 160},
    {"spr_fire_residue_death", 5, 40, 0, 0, 0, 5, 40},
    {"spr_fire_residue_disappear", 3, 9, 0, 0, 0, 5, 18},
    {"spr_fire_residue_skill_1", 2, 16, 0, 0, 0, 5, 32},
    {"spr_fire_residue_skill_1_ready", 3, 8, 0, 0, 0, 5, 16},
    {"spr_fire_residue_skill_2", 2, 17, 0, 0, 0, 5, 34},
    {"spr_fishbone_desert_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_fishbone_desert_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_flagship_mouse", 0, 13, 1, 14, 0, 6, 42},
    {"spr_flagship_mouse_appear", 5, 16, 0, 0, 0, 5, 16},
    {"spr_flight_barrier_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_flight_barrier_mouse_air_without_pig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_flight_barrier_mouse_drop", 5, 6, 0, 0, 0, 6, 6},
    {"spr_flight_barrier_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_flight_barrier_mouse_pig", 4, 1, 0, 0, 0, 6, 1},
    {"spr_flute_mouse", 0, 8, 6, 15, 0, 6, 43},
    {"spr_flute_mouse_effect", 4, 22, 0, 0, 0, 5, 22},
    {"spr_flute_mouse_perform", 5, 31, 0, 0, 0, 6, 31},
    {"spr_fog_julie_death", 5, 12, 0, 0, 0, 5, 12},
    {"spr_fog_julie_idle", 2, 12, 12, 0, 0, 5, 24},
    {"spr_fog_julie_skill_1", 2, 12, 12, 0, 0, 5, 24},
    {"spr_fog_julie_skill_2", 3, 38, 38, 0, 0, 5, 76},
    {"spr_fog_julie_skill_2_idle", 2, 10, 10, 0, 0, 5, 20},
    {"spr_fog_julie_skill_2_ready", 3, 17, 17, 0, 0, 5, 34},
    {"spr_fog_julie_skill_2_return", 3, 18, 18, 0, 0, 5, 36},
    {"spr_fog_julie_skill_3", 2, 19, 19, 0, 0, 5, 38},
    {"spr_fog_julie_skill_4", 3, 12, 12, 0, 0, 5, 24},
    {"spr_football_fan_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_football_fan_mouse_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_football_helmet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_freeze_gem_effect", 4, 20, 0, 0, 0, 5, 20},
    {"spr_frog_prince_mouse", 0, 10, 6, 12, 0, 6, 44},
    {"spr_frog_prince_mouse_enter", 2, 10, 0, 0, 0, 6, 20},
    {"spr_frog_prince_mouse_frog", 0, 4, 10, 12, 0, 6, 40},
    {"spr_frog_prince_mouse_land", 0, 10, 6, 12, 0, 6, 44},
    {"spr_garbage_track_mouse", 0, 8, 1, 14, 0, 6, 32},
    {"spr_ghost_mouse", 0, 9, 1, 9, 0, 6, 29},
    {"spr_giant_mouse", 0, 19, 18, 22, 0, 6, 96},
    {"spr_giant_sorbet_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_giant_sorbet_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_glider_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_glider_mouse_drop", 5, 6, 0, 0, 0, 6, 6},
    {"spr_glider_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_hazelnut_cannon_mouse", 0, 6, 12, 14, 0, 6, 50},
    {"spr_hazelnut_cannon_mouse_move", 4, 6, 0, 0, 0, 6, 6},
    {"spr_hells_messenger_appear", 3, 6, 0, 0, 0, 5, 12},
    {"spr_hells_messenger_death", 5, 16, 0, 0, 0, 5, 16},
    {"spr_hells_messenger_disappear", 3, 5, 0, 0, 0, 5, 10},
    {"spr_hells_messenger_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_hells_messenger_skill_1", 2, 25, 0, 0, 0, 5, 50},
    {"spr_hells_messenger_skill_2_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_hells_messenger_skill_2_ready", 3, 10, 0, 0, 0, 5, 20},
    {"spr_hells_messenger_skill_3", 2, 9, 0, 0, 0, 5, 18},
    {"spr_hells_messenger_skill_3_ready", 3, 16, 0, 0, 0, 5, 32},
    {"spr_hells_messenger_skill_4", 2, 7, 0, 0, 0, 5, 14},
    {"spr_hells_messenger_skill_4_ready", 3, 16, 0, 0, 0, 5, 32},
    {"spr_hercules_death", 5, 19, 0, 0, 0, 5, 19},
    {"spr_hercules_idle", 2, 4, 0, 0, 0, 5, 8},
    {"spr_hercules_laser_down", 4, 15, 0, 0, 0, 5, 15},
    {"spr_hercules_laser_left", 4, 15, 0, 0, 0, 5, 15},
    {"spr_hercules_laser_right", 4, 15, 0, 0, 0, 5, 15},
    {"spr_hercules_laser_up", 4, 15, 0, 0, 0, 5, 15},
    {"spr_hercules_missle", 2, 4, 0, 0, 0, 5, 8},
    {"spr_hercules_skill_1", 2, 20, 0, 0, 0, 5, 40},
    {"spr_hercules_skill_2", 2, 5, 0, 0, 0, 5, 10},
    {"spr_hercules_skill_3", 2, 5, 0, 0, 0, 5, 10},
    {"spr_hermit_crab_mouse_appear", 3, 25, 0, 0, 0, 5, 50},
    {"spr_hermit_crab_mouse_bullet", 4, 9, 0, 0, 0, 5, 9},
    {"spr_hermit_crab_mouse_death", 5, 20, 0, 0, 0, 5, 20},
    {"spr_hermit_crab_mouse_disappear", 3, 17, 0, 0, 0, 5, 34},
    {"spr_hermit_crab_mouse_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_hermit_crab_mouse_move", 2, 9, 0, 0, 0, 5, 18},
    {"spr_hermit_crab_mouse_skill_1", 2, 27, 0, 0, 0, 5, 54},
    {"spr_hermit_crab_mouse_skill_2", 2, 30, 0, 0, 0, 5, 60},
    {"spr_hippophae_oasis", 4, 1, 0, 0, 0, 6, 1},
    {"spr_hot_ballon_mouse_act", 3, 9, 9, 0, 1, 6, 18},
    {"spr_hot_ballon_mouse_air", 2, 8, 8, 0, 1, 6, 16},
    {"spr_hot_ballon_mouse_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_hot_ballon_mouse_bullet_effect", 4, 6, 0, 0, 0, 5, 6},
    {"spr_hot_ballon_mouse_drop", 5, 8, 0, 0, 0, 6, 8},
    {"spr_hot_ballon_mouse_land", 0, 8, 6, 15, 0, 6, 43},
    {"spr_hot_vajra_appear", 3, 12, 0, 0, 0, 5, 24},
    {"spr_hot_vajra_death", 5, 26, 0, 0, 0, 5, 26},
    {"spr_hot_vajra_disappear", 3, 12, 0, 0, 0, 5, 24},
    {"spr_hot_vajra_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_hot_vajra_skill_1", 2, 14, 0, 0, 0, 5, 28},
    {"spr_hot_vajra_skill_2", 2, 9, 0, 0, 0, 5, 18},
    {"spr_hot_vajra_skill_3", 2, 10, 0, 0, 0, 5, 20},
    {"spr_hot_vajra_skill_3_ready", 3, 12, 0, 0, 0, 5, 24},
    {"spr_hot_vajra_skill_4", 2, 26, 0, 0, 0, 5, 52},
    {"spr_hot_vajra_skill_4_return", 3, 45, 0, 0, 0, 5, 90},
    {"spr_huang_xiaoming_appear", 5, 4, 0, 0, 0, 6, 4},
    {"spr_huang_xiaoming_death", 5, 25, 0, 0, 0, 5, 25},
    {"spr_huang_xiaoming_disappear", 5, 2, 0, 0, 0, 6, 2},
    {"spr_huang_xiaoming_idle", 2, 9, 9, 0, 0, 6, 18},
    {"spr_huang_xiaoming_skill_1", 2, 23, 0, 0, 0, 5, 46},
    {"spr_huang_xiaoming_skill_2", 2, 21, 0, 0, 0, 5, 42},
    {"spr_huang_xiaoming_skill_2_ready", 3, 28, 0, 0, 0, 5, 56},
    {"spr_huang_xiaoming_skill_3", 4, 5, 0, 0, 0, 5, 5},
    {"spr_hulk_mouse_appear", 3, 80, 0, 0, 0, 5, 160},
    {"spr_hulk_mouse_death", 5, 37, 0, 0, 0, 5, 37},
    {"spr_hulk_mouse_idle", 2, 9, 0, 0, 0, 5, 18},
    {"spr_hulk_mouse_move_fast", 2, 12, 0, 0, 0, 5, 24},
    {"spr_hulk_mouse_move_slow", 2, 15, 0, 0, 0, 5, 30},
    {"spr_hulk_mouse_skill_1", 4, 7, 0, 0, 0, 3, 7},
    {"spr_hulk_mouse_skill_1_ready", 3, 8, 0, 0, 0, 5, 16},
    {"spr_hulk_mouse_skill_2", 2, 23, 0, 0, 0, 5, 46},
    {"spr_hulk_mouse_skill_3", 2, 49, 0, 0, 0, 5, 98},
    {"spr_hulk_mouse_skill_effect_1", 4, 1, 0, 0, 0, 6, 1},
    {"spr_hulk_mouse_skill_effect_2", 4, 14, 0, 0, 0, 5, 14},
    {"spr_hulk_mouse_skill_effect_3", 4, 22, 0, 0, 0, 5, 22},
    {"spr_ice_beer_bar_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_ice_beer_bar_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_ice_cart_mouse", 0, 8, 12, 14, 0, 6, 54},
    {"spr_ice_cart_mouse_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_ice_cart_mouse_move", 4, 8, 0, 0, 0, 6, 8},
    {"spr_ice_cream_pult_bullet", 4, 8, 0, 0, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_1", 4, 8, 0, 0, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_2", 4, 8, 0, 0, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_large", 4, 8, 0, 0, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_large_1", 4, 8, 0, 0, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_large_2", 4, 8, 0, 0, 0, 5, 8},
    {"spr_ice_egg_pisces_bullet_effect", 4, 10, 0, 0, 0, 5, 10},
    {"spr_ice_giant_mouse_death", 5, 8, 0, 0, 0, 5, 8},
    {"spr_ice_giant_mouse_ice_barrier", 4, 1, 0, 0, 0, 6, 1},
    {"spr_ice_giant_mouse_ice_spike", 6, 6, 6, 5, 0, 5, 18},
    {"spr_ice_giant_mouse_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_ice_giant_mouse_move", 2, 13, 0, 0, 0, 5, 26},
    {"spr_ice_giant_mouse_skill_1", 2, 21, 0, 0, 0, 5, 42},
    {"spr_ice_giant_mouse_skill_2", 2, 18, 0, 0, 0, 5, 36},
    {"spr_ice_giant_mouse_skill_3", 2, 18, 0, 0, 0, 5, 36},
    {"spr_ice_giant_mouse_snow_devil", 4, 12, 0, 0, 0, 5, 12},
    {"spr_ice_residue_appear", 3, 9, 0, 0, 0, 5, 18},
    {"spr_ice_residue_ball", 2, 80, 0, 0, 0, 5, 160},
    {"spr_ice_residue_bullet", 4, 3, 0, 0, 0, 5, 3},
    {"spr_ice_residue_bullet_effect", 4, 5, 0, 0, 0, 5, 5},
    {"spr_ice_residue_death", 5, 40, 0, 0, 0, 5, 40},
    {"spr_ice_residue_disappear", 3, 9, 0, 0, 0, 5, 18},
    {"spr_ice_residue_skill_1", 2, 16, 0, 0, 0, 5, 32},
    {"spr_ice_residue_skill_1_ready", 3, 8, 0, 0, 0, 5, 16},
    {"spr_ice_residue_skill_2", 2, 17, 0, 0, 0, 5, 34},
    {"spr_iron_diver_helmet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_iron_diver_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_iron_diver_mouse_helmet", 0, 8, 4, 13, 1, 6, 37},
    {"spr_iron_man_mouse_bullet", 8, 4, 4, 0, 0, 5, 8},
    {"spr_iron_man_mouse_bullet_effect", 4, 9, 0, 0, 0, 5, 9},
    {"spr_iron_man_mouse_death", 5, 14, 0, 0, 0, 5, 14},
    {"spr_iron_man_mouse_death2", 5, 14, 0, 0, 0, 5, 14},
    {"spr_iron_man_mouse_drop", 3, 15, 0, 0, 0, 5, 30},
    {"spr_iron_man_mouse_effect", 4, 6, 0, 0, 0, 5, 6},
    {"spr_iron_man_mouse_idle", 2, 16, 0, 0, 0, 5, 32},
    {"spr_iron_man_mouse_laser", 4, 13, 0, 0, 0, 5, 13},
    {"spr_iron_man_mouse_launch", 3, 10, 0, 0, 0, 5, 20},
    {"spr_iron_man_mouse_move", 2, 8, 0, 0, 0, 5, 16},
    {"spr_iron_man_mouse_skill_1", 2, 6, 0, 0, 0, 5, 12},
    {"spr_iron_man_mouse_skill_1_ready", 3, 20, 0, 0, 0, 5, 40},
    {"spr_iron_man_mouse_skill_2_human", 2, 10, 0, 0, 0, 5, 20},
    {"spr_iron_man_mouse_skill_2_iron", 2, 184, 0, 0, 0, 5, 368},
    {"spr_iron_man_mouse_skill_2_ready", 3, 47, 0, 0, 0, 5, 94},
    {"spr_iron_man_mouse_skill_2_return", 3, 30, 0, 0, 0, 5, 60},
    {"spr_iron_man_mouse_skill_3", 2, 5, 0, 0, 0, 5, 10},
    {"spr_iron_man_mouse_skill_3_ready", 3, 23, 0, 0, 0, 5, 46},
    {"spr_iron_man_mouse_skill_3_return", 3, 9, 0, 0, 0, 5, 18},
    {"spr_iron_pan_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_iron_pan_mouse_helmet", 0, 8, 4, 13, 1, 6, 37},
    {"spr_irritable_jack_appear", 3, 11, 0, 0, 0, 5, 22},
    {"spr_irritable_jack_body_skill_3", 4, 17, 0, 0, 0, 5, 17},
    {"spr_irritable_jack_body_skill_4", 4, 10, 0, 0, 0, 5, 10},
    {"spr_irritable_jack_death", 5, 23, 0, 0, 0, 5, 23},
    {"spr_irritable_jack_fire_mouse", 4, 9, 0, 0, 0, 5, 9},
    {"spr_irritable_jack_fire_mouse_appear", 5, 9, 0, 0, 0, 5, 9},
    {"spr_irritable_jack_head_skill_3", 4, 17, 0, 0, 0, 5, 17},
    {"spr_irritable_jack_head_skill_4", 4, 10, 0, 0, 0, 5, 10},
    {"spr_irritable_jack_idle", 2, 8, 0, 0, 0, 5, 16},
    {"spr_irritable_jack_skill_1", 2, 19, 0, 0, 0, 5, 38},
    {"spr_irritable_jack_skill_1_ready", 3, 16, 0, 0, 0, 5, 32},
    {"spr_irritable_jack_skill_2", 2, 7, 0, 0, 0, 5, 14},
    {"spr_irritable_jack_skill_2_ready", 3, 6, 0, 0, 0, 5, 12},
    {"spr_irritable_jack_skill_3", 2, 17, 0, 0, 0, 5, 34},
    {"spr_irritable_jack_skill_4", 2, 10, 0, 0, 0, 5, 20},
    {"spr_irritable_jack_skill_4_return", 3, 15, 0, 0, 0, 5, 30},
    {"spr_javelin_giant_mouse", 0, 20, 16, 22, 0, 6, 94},
    {"spr_javelin_giant_mouse_act", 3, 18, 18, 0, 0, 6, 36},
    {"spr_javelin_giant_mouse_bullet", 4, 16, 0, 0, 0, 5, 16},
    {"spr_jet_mouse", 0, 8, 1, 16, 0, 6, 34},
    {"spr_jet_mouse_drop", 5, 22, 0, 0, 0, 5, 22},
    {"spr_jet_mouse_dropped", 4, 40, 0, 0, 0, 5, 40},
    {"spr_julie_incendiary_bomb", 4, 1, 0, 0, 0, 6, 1},
    {"spr_julie_incendiary_bomb_effect", 4, 9, 0, 0, 0, 5, 9},
    {"spr_kamikaze_glider_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_kamikaze_glider_mouse_drop", 5, 8, 0, 0, 0, 6, 8},
    {"spr_kamikaze_glider_mouse_effect", 4, 9, 0, 0, 0, 5, 9},
    {"spr_kamikaze_glider_mouse_land", 5, 33, 0, 0, 0, 6, 33},
    {"spr_kangaroo", 0, 8, 1, 16, 0, 6, 34},
    {"spr_kangaroo_drop", 5, 22, 0, 0, 0, 5, 22},
    {"spr_kangaroo_dropped", 4, 40, 0, 0, 0, 5, 40},
    {"spr_kof_submarine_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_kof_submarine_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_kof_submarine_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_lambo_mouse", 0, 8, 6, 14, 0, 6, 42},
    {"spr_landlady_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_landlady_mouse_shield", 1, 8, 6, 12, 0, 6, 68},
    {"spr_landmine_vehicle_mouse", 0, 6, 12, 14, 0, 6, 50},
    {"spr_landmine_vehicle_mouse_move", 4, 6, 0, 0, 0, 6, 6},
    {"spr_levelselect_button_camp", 4, 8, 0, 0, 0, 5, 8},
    {"spr_levelselect_button_desert", 4, 9, 0, 0, 0, 5, 9},
    {"spr_levelselect_button_undersea", 4, 9, 0, 0, 0, 5, 9},
    {"spr_lieutenant_buzz_death", 5, 25, 0, 0, 0, 5, 25},
    {"spr_lieutenant_buzz_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_lieutenant_buzz_skill_1", 2, 9, 0, 0, 0, 5, 18},
    {"spr_lieutenant_buzz_skill_2", 2, 10, 0, 0, 0, 5, 20},
    {"spr_lieutenant_buzz_skill_2_catch", 2, 10, 0, 0, 0, 5, 20},
    {"spr_lieutenant_buzz_skill_2_ready", 3, 10, 0, 0, 0, 5, 20},
    {"spr_lieutenant_buzz_skill_2_return", 3, 10, 0, 0, 0, 5, 20},
    {"spr_lieutenant_buzz_skill_3", 2, 10, 0, 0, 0, 5, 20},
    {"spr_little_armour_mouse", 0, 12, 6, 11, 0, 6, 47},
    {"spr_little_armour_mouse_throw", 8, 9, 3, 0, 6, 3, 12},
    {"spr_little_magician", 0, 12, 6, 12, 0, 6, 48},
    {"spr_little_magician_throw", 8, 9, 3, 0, 6, 3, 12},
    {"spr_little_monster_mouse", 0, 8, 8, 9, 0, 6, 41},
    {"spr_little_monster_mouse_dance_1", 2, 23, 23, 0, 0, 6, 46},
    {"spr_little_monster_mouse_dance_2", 2, 12, 12, 0, 0, 6, 24},
    {"spr_little_monster_mouse_dance_3", 2, 12, 12, 0, 0, 6, 24},
    {"spr_little_panda", 0, 12, 6, 11, 0, 6, 47},
    {"spr_little_panda_throw", 8, 9, 3, 0, 6, 3, 12},
    {"spr_little_undersea_panda_mouse", 0, 11, 6, 11, 0, 6, 45},
    {"spr_little_undersea_panda_mouse_throw", 8, 9, 4, 0, 6, 3, 13},
    {"spr_little_wrestler", 0, 12, 6, 11, 0, 6, 47},
    {"spr_little_wrestler_throw", 8, 9, 3, 0, 6, 3, 12},
    {"spr_lizard_gobi", 4, 1, 0, 0, 0, 6, 1},
    {"spr_lobster_knight_bubble_destroy", 5, 8, 0, 0, 0, 5, 8},
    {"spr_lobster_knight_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_lobster_knight_bullet_effect", 4, 11, 0, 0, 0, 5, 11},
    {"spr_lobster_knight_bullet_extend", 5, 14, 0, 0, 0, 5, 14},
    {"spr_lobster_knight_death", 5, 30, 0, 0, 0, 5, 30},
    {"spr_lobster_knight_destroy_effect", 5, 30, 0, 0, 0, 5, 30},
    {"spr_lobster_knight_idle", 2, 19, 0, 0, 0, 5, 38},
    {"spr_lobster_knight_move", 2, 27, 0, 0, 0, 5, 54},
    {"spr_lobster_knight_move_fast", 2, 8, 0, 0, 0, 5, 16},
    {"spr_lobster_knight_skill_1", 2, 44, 0, 0, 0, 5, 88},
    {"spr_lobster_knight_skill_2", 2, 43, 0, 0, 0, 5, 86},
    {"spr_lobster_knight_skill_3", 2, 28, 0, 0, 0, 5, 56},
    {"spr_machine_bee", 0, 13, 7, 10, 0, 6, 50},
    {"spr_machine_beehive_mouse", 0, 16, 6, 17, 0, 6, 61},
    {"spr_machine_beehive_release_1", 3, 46, 46, 0, 0, 5, 92},
    {"spr_machine_beehive_release_2", 3, 46, 46, 0, 0, 5, 92},
    {"spr_machine_beehive_release_3", 3, 46, 46, 0, 0, 5, 92},
    {"spr_machine_bomb_mouse_air", 4, 8, 0, 0, 0, 6, 8},
    {"spr_machine_bomb_mouse_air_nobomb", 4, 8, 0, 0, 0, 6, 8},
    {"spr_machine_bomb_mouse_bomb", 4, 1, 0, 0, 0, 6, 1},
    {"spr_machine_bomb_mouse_bomb_effect", 4, 15, 0, 0, 0, 5, 15},
    {"spr_machine_bomb_mouse_drop", 5, 8, 0, 0, 0, 6, 8},
    {"spr_machine_bomb_mouse_land", 0, 9, 5, 18, 0, 6, 46},
    {"spr_machine_flag_mouse_air", 4, 8, 0, 0, 0, 6, 8},
    {"spr_machine_flag_mouse_drop", 5, 8, 0, 0, 0, 6, 8},
    {"spr_machine_flag_mouse_land", 0, 9, 5, 18, 0, 6, 46},
    {"spr_machine_football_fan_mouse", 0, 18, 7, 21, 0, 6, 71},
    {"spr_machine_football_fan_mouse_helmet", 0, 18, 7, 21, 1, 6, 71},
    {"spr_machine_iron_pan_mouse", 0, 8, 4, 19, 0, 6, 43},
    {"spr_machine_iron_pan_mouse_helmet", 0, 8, 4, 19, 1, 6, 43},
    {"spr_machine_mouse", 0, 4, 4, 10, 0, 6, 26},
    {"spr_machine_mouse_drop", 5, 42, 0, 0, 0, 5, 42},
    {"spr_machine_mouse_explode", 5, 7, 0, 0, 0, 5, 7},
    {"spr_machine_normal_mouse", 0, 25, 7, 21, 0, 6, 85},
    {"spr_machine_shark_1_appear", 3, 6, 0, 0, 0, 5, 12},
    {"spr_machine_shark_1_bullet", 4, 4, 0, 0, 0, 5, 4},
    {"spr_machine_shark_1_bullet_effect", 4, 9, 0, 0, 0, 5, 9},
    {"spr_machine_shark_1_death", 5, 15, 0, 0, 0, 5, 15},
    {"spr_machine_shark_1_disappear", 3, 6, 0, 0, 0, 5, 12},
    {"spr_machine_shark_1_idle", 2, 14, 0, 0, 0, 5, 28},
    {"spr_machine_shark_1_idle_fast", 2, 12, 0, 0, 0, 5, 24},
    {"spr_machine_shark_1_skill_1", 2, 30, 0, 0, 0, 5, 60},
    {"spr_machine_shark_1_skill_2", 2, 37, 0, 0, 0, 5, 74},
    {"spr_machine_shark_1_skill_3", 2, 8, 0, 0, 0, 5, 16},
    {"spr_machine_shark_1_skill_3_ready", 3, 18, 0, 0, 0, 5, 36},
    {"spr_machine_shark_1_skill_3_return", 3, 12, 0, 0, 0, 5, 24},
    {"spr_machine_shark_2_skill_1", 2, 30, 0, 0, 0, 5, 60},
    {"spr_machine_shark_2_skill_2", 3, 17, 17, 0, 0, 5, 34},
    {"spr_machine_shark_2_wind", 4, 17, 0, 0, 0, 5, 17},
    {"spr_machine_skateboard_mouse", 0, 8, 6, 15, 0, 6, 43},
    {"spr_machine_skateboard_mouse_skate", 0, 12, 14, 15, 0, 6, 67},
    {"spr_magician_mouse", 0, 6, 23, 14, 0, 6, 72},
    {"spr_mario_cave_land", 4, 16, 0, 0, 0, 5, 16},
    {"spr_mario_cave_water", 4, 16, 0, 0, 0, 5, 16},
    {"spr_mario_mouse_appear", 3, 13, 0, 0, 0, 5, 26},
    {"spr_mario_mouse_death", 5, 16, 0, 0, 0, 5, 16},
    {"spr_mario_mouse_dig_down", 3, 18, 0, 0, 0, 5, 36},
    {"spr_mario_mouse_idle", 2, 8, 0, 0, 0, 5, 16},
    {"spr_mario_mouse_skill_1", 2, 8, 0, 0, 0, 5, 16},
    {"spr_mario_mouse_skill_2", 2, 14, 0, 0, 0, 5, 28},
    {"spr_mario_pipeline_land", 6, 16, 16, 1, 1, 5, 18},
    {"spr_mario_pipeline_water", 6, 15, 15, 1, 1, 5, 17},
    {"spr_medusa_death", 5, 12, 0, 0, 0, 5, 12},
    {"spr_medusa_idle", 2, 12, 0, 0, 0, 5, 24},
    {"spr_medusa_move", 2, 12, 0, 0, 0, 5, 24},
    {"spr_medusa_skill_1", 2, 17, 0, 0, 0, 5, 34},
    {"spr_medusa_skill_2", 2, 20, 0, 0, 0, 5, 40},
    {"spr_medusa_skill_3", 2, 54, 0, 0, 0, 5, 108},
    {"spr_mermaid_mary_bullet", 4, 5, 0, 0, 0, 5, 5},
    {"spr_mermaid_mary_bullet_effect", 4, 11, 0, 0, 0, 5, 11},
    {"spr_mermaid_mary_dash", 2, 6, 0, 0, 0, 5, 12},
    {"spr_mermaid_mary_death", 5, 16, 0, 0, 0, 5, 16},
    {"spr_mermaid_mary_idle", 2, 14, 0, 0, 0, 5, 28},
    {"spr_mermaid_mary_move", 2, 12, 0, 0, 0, 5, 24},
    {"spr_mermaid_mary_music", 4, 21, 0, 0, 0, 5, 21},
    {"spr_mermaid_mary_skill_1", 2, 30, 0, 0, 0, 5, 60},
    {"spr_mermaid_mary_skill_2", 2, 30, 0, 0, 0, 5, 60},
    {"spr_mermaid_mary_skill_3", 2, 30, 0, 0, 0, 5, 60},
    {"spr_mermaid_mary_wave", 4, 19, 0, 0, 0, 5, 19},
    {"spr_messenger_fog", 4, 27, 0, 0, 0, 5, 27},
    {"spr_messenger_ignis_fatuus", 4, 25, 0, 0, 0, 5, 25},
    {"spr_messenger_mace", 4, 20, 0, 0, 0, 5, 20},
    {"spr_messenger_poop", 4, 6, 0, 0, 0, 5, 6},
    {"spr_minion_mouse", 0, 12, 29, 13, 0, 6, 95},
    {"spr_minion_mouse_summon", 5, 10, 0, 0, 0, 5, 10},
    {"spr_mirror_mouse", 0, 6, 7, 17, 0, 6, 43},
    {"spr_mirror_mouse_acting", 3, 32, 34, 0, 0, 6, 66},
    {"spr_mole", 0, 8, 7, 10, 0, 6, 40},
    {"spr_mole_appear", 5, 14, 0, 0, 0, 6, 24},
    {"spr_mole_dig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_mole_stun", 4, 4, 0, 0, 0, 6, 4},
    {"spr_mouse_heal_effect", 4, 15, 0, 0, 0, 5, 15},
    {"spr_mouse_hole", 4, 9, 0, 0, 0, 5, 9},
    {"spr_mouse_spring_1", 4, 9, 0, 0, 0, 5, 9},
    {"spr_mouse_spring_2", 4, 9, 0, 0, 0, 5, 9},
    {"spr_mouse_train_1_body_death", 5, 17, 0, 0, 0, 5, 17},
    {"spr_mouse_train_1_body_idle", 2, 3, 0, 0, 0, 5, 6},
    {"spr_mouse_train_1_body_skill_1", 2, 42, 0, 0, 0, 5, 84},
    {"spr_mouse_train_1_body_skill_2", 2, 27, 0, 0, 0, 5, 54},
    {"spr_mouse_train_1_body_skill_3", 4, 54, 0, 0, 0, 5, 54},
    {"spr_mouse_train_1_body_skill_4", 2, 27, 0, 0, 0, 5, 54},
    {"spr_mouse_train_1_bullet", 4, 4, 0, 0, 0, 5, 4},
    {"spr_mouse_train_1_bullet_effect", 4, 14, 0, 0, 0, 5, 14},
    {"spr_mouse_train_1_head_death", 5, 18, 0, 0, 0, 5, 18},
    {"spr_mouse_train_1_head_idle", 2, 2, 0, 0, 0, 5, 4},
    {"spr_mouse_train_1_head_launch", 5, 12, 0, 0, 0, 5, 12},
    {"spr_mouse_train_1_head_ready", 5, 8, 0, 0, 0, 5, 8},
    {"spr_mouse_train_2_body_appear1", 3, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_appear2", 3, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_appear3", 2, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_appear4", 2, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_death", 5, 17, 0, 0, 0, 5, 17},
    {"spr_mouse_train_2_body_disappear1", 3, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_disappear2", 2, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_disappear3", 2, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_disappear4", 2, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_body_idle1", 2, 4, 0, 0, 0, 5, 8},
    {"spr_mouse_train_2_body_idle2", 2, 4, 0, 0, 0, 5, 8},
    {"spr_mouse_train_2_body_skill_1_1", 3, 40, 40, 0, 0, 5, 80},
    {"spr_mouse_train_2_body_skill_1_2", 3, 40, 40, 0, 0, 5, 80},
    {"spr_mouse_train_2_body_skill_2_1", 2, 63, 0, 0, 0, 5, 126},
    {"spr_mouse_train_2_body_skill_2_2", 2, 63, 0, 0, 0, 5, 126},
    {"spr_mouse_train_2_body_skill_2_3", 2, 63, 0, 0, 0, 5, 126},
    {"spr_mouse_train_2_body_skill_3", 3, 63, 63, 0, 0, 5, 128},
    {"spr_mouse_train_2_body_stop1", 4, 12, 0, 0, 0, 5, 12},
    {"spr_mouse_train_2_body_stop2", 4, 12, 0, 0, 0, 5, 12},
    {"spr_mouse_train_2_bullet", 4, 3, 0, 0, 0, 5, 3},
    {"spr_mouse_train_2_head_appear1", 3, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_head_appear2", 3, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_head_death", 5, 17, 0, 0, 0, 5, 17},
    {"spr_mouse_train_2_head_disappear1", 3, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_head_disappear2", 2, 9, 0, 0, 0, 5, 18},
    {"spr_mouse_train_2_head_idle", 2, 2, 0, 0, 0, 5, 4},
    {"spr_mouse_train_2_head_move", 4, 12, 0, 0, 0, 5, 12},
    {"spr_mouse_train_2_head_stop", 4, 8, 0, 0, 0, 5, 8},
    {"spr_mouse_train_2_laser", 4, 34, 0, 0, 0, 5, 34},
    {"spr_mouse_train_2_laser_target", 4, 7, 0, 0, 0, 5, 7},
    {"spr_mouse_train_3_body_skill_2_1", 2, 27, 0, 0, 0, 5, 54},
    {"spr_mouse_train_3_body_skill_2_2", 2, 27, 0, 0, 0, 5, 54},
    {"spr_mouse_train_3_body_skill_2_3", 2, 27, 0, 0, 0, 5, 54},
    {"spr_mouse_train_3_body_skill_3", 4, 68, 0, 0, 0, 5, 68},
    {"spr_mouse_train_3_body_skill_3_death", 5, 18, 0, 0, 0, 5, 18},
    {"spr_mouse_train_3_body_skill_3_effect", 4, 10, 0, 0, 0, 5, 10},
    {"spr_mouse_train_3_butter", 4, 1, 0, 0, 0, 6, 1},
    {"spr_mouse_train_3_head_skill_1", 4, 8, 0, 0, 0, 5, 8},
    {"spr_mummy_mouse", 0, 16, 11, 16, 0, 6, 71},
    {"spr_naruto_minion_mouse", 0, 12, 29, 13, 0, 6, 95},
    {"spr_naruto_minion_mouse_summon", 5, 10, 0, 0, 0, 5, 10},
    {"spr_naruto_mouse", 0, 12, 29, 12, 0, 6, 94},
    {"spr_naruto_mouse_summon", 10, 6, 16, 0, 0, 6, 44},
    {"spr_needle_baron_appear", 5, 14, 0, 0, 0, 5, 14},
    {"spr_needle_baron_death", 5, 18, 0, 0, 0, 5, 18},
    {"spr_needle_baron_idle", 2, 8, 8, 0, 0, 5, 16},
    {"spr_needle_baron_skill_1", 2, 8, 8, 0, 0, 5, 16},
    {"spr_needle_baron_skill_2", 3, 10, 10, 0, 0, 5, 20},
    {"spr_needle_baron_skill_3", 2, 3, 3, 0, 0, 5, 6},
    {"spr_needle_baron_skill_3_ready", 3, 5, 5, 0, 0, 5, 10},
    {"spr_ninja_mouse", 0, 12, 29, 12, 0, 6, 94},
    {"spr_ninja_mouse_summon", 10, 6, 16, 0, 0, 6, 44},
    {"spr_non_mainstream_mouse", 0, 8, 6, 14, 0, 6, 42},
    {"spr_non_mainstream_mouse_dance_1", 5, 20, 0, 0, 0, 6, 20},
    {"spr_non_mainstream_mouse_dance_2", 5, 20, 0, 0, 0, 6, 20},
    {"spr_non_mainstream_mouse_dance_3", 5, 20, 0, 0, 0, 6, 20},
    {"spr_normal_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_nut_frier_bullet", 4, 4, 0, 0, 0, 5, 4},
    {"spr_nut_frier_bullet_1", 4, 3, 0, 0, 0, 5, 3},
    {"spr_nut_frier_bullet_2", 4, 3, 0, 0, 0, 5, 3},
    {"spr_nut_frier_bullet_effect", 4, 4, 0, 0, 0, 5, 4},
    {"spr_nut_frier_bullet_effect_1", 4, 4, 0, 0, 0, 5, 4},
    {"spr_nut_frier_bullet_effect_2", 4, 4, 0, 0, 0, 5, 4},
    {"spr_nut_platform_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_nut_platform_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_olaf_ice_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_olaf_ice_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_olaf_mouse_appear", 3, 10, 0, 0, 0, 5, 20},
    {"spr_olaf_mouse_death", 5, 14, 0, 0, 0, 5, 14},
    {"spr_olaf_mouse_disappear", 3, 14, 0, 0, 0, 5, 28},
    {"spr_olaf_mouse_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_olaf_mouse_move", 2, 6, 0, 0, 0, 5, 12},
    {"spr_olaf_mouse_skill_1", 2, 21, 0, 0, 0, 5, 42},
    {"spr_olaf_mouse_skill_2", 2, 16, 0, 0, 0, 5, 32},
    {"spr_olaf_mouse_skill_3", 2, 19, 0, 0, 0, 5, 38},
    {"spr_orange_prince_mouse", 0, 10, 6, 10, 0, 6, 42},
    {"spr_orange_prince_mouse_enter", 2, 10, 10, 0, 0, 6, 20},
    {"spr_orange_prince_mouse_frog", 0, 4, 10, 10, 0, 6, 38},
    {"spr_orange_prince_mouse_land", 0, 10, 6, 10, 0, 6, 42},
    {"spr_oyster_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_panda_mouse", 0, 21, 18, 22, 0, 6, 100},
    {"spr_panda_mouse_has_small", 0, 21, 18, 22, 0, 6, 100},
    {"spr_panda_mouse_throw", 3, 14, 14, 0, 0, 6, 28},
    {"spr_paper_boat_mouse", 0, 8, 4, 10, 0, 6, 34},
    {"spr_paper_boat_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_paper_boat_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_paratrooper_mouse", 0, 12, 6, 16, 0, 6, 52},
    {"spr_paratrooper_mouse_air", 8, 16, 6, 0, 0, 6, 22},
    {"spr_paratrooper_mouse_shield", 4, 8, 0, 0, 0, 5, 8},
    {"spr_parsnip_salad_effect", 4, 9, 0, 0, 0, 5, 9},
    {"spr_penguin_mouse", 0, 6, 4, 10, 0, 6, 30},
    {"spr_penguin_mouse_bomb", 0, 8, 4, 18, 0, 6, 42},
    {"spr_penguin_mouse_throw", 3, 9, 9, 0, 0, 5, 18},
    {"spr_pete_appear", 3, 13, 0, 0, 0, 5, 26},
    {"spr_pete_bullet", 4, 2, 0, 0, 0, 5, 2},
    {"spr_pete_bullet_effect", 4, 10, 0, 0, 0, 5, 10},
    {"spr_pete_claw", 4, 1, 0, 0, 0, 6, 1},
    {"spr_pete_claw_effect", 4, 2, 0, 0, 0, 5, 2},
    {"spr_pete_death", 5, 12, 0, 0, 0, 5, 12},
    {"spr_pete_disappear", 3, 13, 0, 0, 0, 5, 26},
    {"spr_pete_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_pete_skill_1", 2, 14, 0, 0, 0, 5, 28},
    {"spr_pete_skill_2", 2, 19, 0, 0, 0, 5, 38},
    {"spr_pete_skill_3", 2, 17, 0, 0, 0, 5, 34},
    {"spr_pete_skill_4", 2, 10, 0, 0, 0, 5, 20},
    {"spr_pete_skill_4_ready", 3, 11, 0, 0, 0, 5, 22},
    {"spr_pete_spike", 6, 7, 7, 1, 0, 5, 8},
    {"spr_pharaoh_bandage", 5, 20, 0, 0, 0, 5, 20},
    {"spr_pharaoh_coffin", 6, 24, 24, 1, 1, 5, 34},
    {"spr_pink_paul_appear", 3, 14, 0, 0, 0, 5, 28},
    {"spr_pink_paul_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_pink_paul_bullet_effect", 4, 11, 0, 0, 0, 5, 11},
    {"spr_pink_paul_death", 5, 18, 0, 0, 0, 5, 18},
    {"spr_pink_paul_disappear", 3, 9, 0, 0, 0, 5, 18},
    {"spr_pink_paul_idle", 2, 6, 0, 0, 0, 5, 12},
    {"spr_pink_paul_skill_1", 2, 9, 0, 0, 0, 5, 18},
    {"spr_pink_paul_skill_2", 2, 13, 0, 0, 0, 5, 26},
    {"spr_pink_paul_tentacle", 4, 41, 0, 0, 0, 5, 41},
    {"spr_pink_paul_tentacle_drop", 5, 6, 0, 0, 0, 5, 6},
    {"spr_pope_mouse", 0, 8, 6, 15, 0, 6, 43},
    {"spr_pope_mouse_perform", 3, 15, 16, 0, 0, 6, 31},
    {"spr_priest_mouse", 0, 8, 6, 15, 0, 6, 43},
    {"spr_priest_mouse_perform", 3, 15, 16, 0, 0, 6, 31},
    {"spr_primordial_giant_mouse", 0, 20, 16, 22, 0, 6, 94},
    {"spr_repairman_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_repairman_mouse_place", 7, 6, 1, 0, 0, 6, 24},
    {"spr_repairman_mouse_shield", 1, 8, 5, 12, 0, 6, 64},
    {"spr_roast_lizard_pult_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_roast_lizard_pult_bullet_1", 4, 1, 0, 0, 0, 6, 1},
    {"spr_roast_lizard_pult_bullet_2", 4, 1, 0, 0, 0, 6, 1},
    {"spr_roast_lizard_pult_bullet_effect", 4, 5, 0, 0, 0, 5, 5},
    {"spr_roller_skating_mouse", 0, 10, 4, 13, 0, 6, 41},
    {"spr_roller_skating_mouse_helmet", 0, 10, 4, 13, 1, 6, 41},
    {"spr_rowboat_mouse", 0, 13, 1, 14, 0, 6, 42},
    {"spr_rowboat_mouse_appear", 5, 16, 0, 0, 0, 5, 16},
    {"spr_rumble_appear", 5, 11, 0, 0, 0, 5, 11},
    {"spr_rumble_death", 5, 18, 0, 0, 0, 5, 18},
    {"spr_rumble_drop", 3, 21, 0, 0, 0, 5, 42},
    {"spr_rumble_idle", 2, 1, 1, 0, 0, 5, 2},
    {"spr_rumble_laser", 4, 6, 0, 0, 0, 5, 6},
    {"spr_rumble_launch", 3, 27, 0, 0, 0, 5, 54},
    {"spr_rumble_missile", 8, 4, 4, 0, 0, 5, 8},
    {"spr_rumble_missile_effect", 4, 10, 0, 0, 0, 5, 10},
    {"spr_rumble_move_backword", 2, 6, 0, 0, 0, 5, 12},
    {"spr_rumble_move_forward", 2, 6, 0, 0, 0, 5, 12},
    {"spr_rumble_skill_1", 3, 16, 15, 0, 0, 5, 31},
    {"spr_rumble_skill_2", 2, 17, 0, 0, 0, 5, 34},
    {"spr_rumble_skill_3", 2, 24, 0, 0, 0, 5, 48},
    {"spr_sandboarding_mouse", 0, 14, 4, 14, 0, 6, 50},
    {"spr_sandboarding_mouse_skate", 0, 7, 12, 14, 0, 6, 52},
    {"spr_sardine_mouse", 0, 8, 7, 10, 0, 6, 40},
    {"spr_sardine_mouse_appear", 5, 14, 0, 0, 0, 6, 24},
    {"spr_sardine_mouse_dig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_sardine_mouse_stun", 4, 4, 0, 0, 0, 6, 4},
    {"spr_sawblade_mouse", 0, 8, 7, 10, 0, 6, 40},
    {"spr_sawblade_mouse_appear", 5, 14, 0, 0, 0, 6, 24},
    {"spr_sawblade_mouse_dig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_sawblade_mouse_stun", 4, 4, 0, 0, 0, 6, 4},
    {"spr_scarab", 0, 5, 5, 4, 0, 6, 24},
    {"spr_sea_anemone_current_daytime", 4, 1, 0, 0, 0, 6, 1},
    {"spr_sea_anemone_current_night", 4, 1, 0, 0, 0, 6, 1},
    {"spr_sea_salt_explode", 5, 6, 0, 0, 0, 5, 6},
    {"spr_sea_salt_explode_1", 5, 6, 0, 0, 0, 5, 6},
    {"spr_sea_salt_explode_2", 5, 6, 0, 0, 0, 5, 6},
    {"spr_seahorse_mouse", 0, 12, 7, 23, 0, 6, 61},
    {"spr_seahorse_mouse_jump", 3, 28, 28, 0, 0, 6, 56},
    {"spr_seal_mouse", 0, 8, 7, 10, 0, 6, 40},
    {"spr_seal_mouse_appear", 5, 14, 0, 0, 0, 6, 24},
    {"spr_seal_mouse_dig", 4, 6, 0, 0, 0, 6, 6},
    {"spr_seal_mouse_stun", 4, 4, 0, 0, 0, 6, 4},
    {"spr_shy_landlady_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_shy_landlady_mouse_shield", 1, 8, 6, 12, 0, 6, 68},
    {"spr_skateboard_mouse", 0, 14, 4, 14, 0, 6, 50},
    {"spr_skateboard_mouse_skate", 0, 8, 11, 14, 0, 6, 52},
    {"spr_skeleton_helmet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_skeleton_normal_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_skeleton_normal_mouse_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_skiing_mouse", 0, 10, 4, 12, 0, 6, 40},
    {"spr_skiing_mouse_skate", 0, 9, 10, 12, 0, 6, 50},
    {"spr_snail_mouse", 0, 8, 8, 9, 0, 6, 41},
    {"spr_snail_mouse_mucus", 4, 6, 0, 0, 0, 5, 6},
    {"spr_snow_balloon_mouse_act", 4, 6, 0, 0, 0, 6, 6},
    {"spr_snow_balloon_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_snow_balloon_mouse_bullet", 4, 1, 0, 0, 0, 6, 1},
    {"spr_snow_balloon_mouse_bullet_effect", 4, 5, 0, 0, 0, 5, 5},
    {"spr_snow_balloon_mouse_drop", 5, 9, 0, 0, 0, 6, 9},
    {"spr_snow_balloon_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_snow_balloon_mouse_throw", 5, 8, 0, 0, 0, 6, 8},
    {"spr_snow_football_fan_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_snow_football_fan_mouse_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_snow_giant_mouse", 0, 20, 19, 16, 0, 6, 94},
    {"spr_snow_giant_mouse_grave", 6, 6, 6, 12, 0, 5, 18},
    {"spr_snow_normal_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_snow_thunder", 4, 1, 0, 0, 0, 6, 1},
    {"spr_snowball_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_snowball_mouse_act", 5, 7, 0, 0, 0, 6, 7},
    {"spr_snowball_mouse_ball", 6, 7, 7, 12, 0, 5, 41},
    {"spr_snowstorm", 4, 30, 0, 0, 0, 5, 30},
    {"spr_snowstorm_warn", 4, 1, 0, 0, 0, 6, 1},
    {"spr_soar_mouse", 0, 8, 1, 16, 0, 6, 34},
    {"spr_soar_mouse_drop", 5, 22, 0, 0, 0, 5, 22},
    {"spr_soar_mouse_dropped", 4, 40, 0, 0, 0, 5, 40},
    {"spr_soldier_mouse", 0, 21, 18, 22, 0, 6, 100},
    {"spr_special_armour_mouse", 0, 21, 18, 22, 0, 6, 100},
    {"spr_special_armour_mouse_has_small", 0, 21, 18, 22, 0, 6, 100},
    {"spr_special_armour_mouse_throw", 3, 14, 14, 0, 0, 6, 28},
    {"spr_spider_man_mouse_death", 5, 35, 0, 0, 0, 5, 35},
    {"spr_spider_man_mouse_effect", 4, 8, 0, 0, 0, 5, 8},
    {"spr_spider_man_mouse_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_spider_man_mouse_skill_1", 2, 50, 0, 0, 0, 5, 100},
    {"spr_spider_man_mouse_skill_2", 2, 1, 1, 0, 0, 5, 2},
    {"spr_spider_man_mouse_skill_2_ready", 3, 3, 0, 0, 0, 5, 6},
    {"spr_spider_man_mouse_skill_3", 2, 24, 0, 0, 0, 5, 48},
    {"spr_spider_man_mouse_web", 4, 1, 0, 0, 0, 6, 1},
    {"spr_spider_man_mouse_web_effect", 4, 17, 0, 0, 0, 5, 17},
    {"spr_submarine_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_submarine_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_submarine_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_suv_mouse", 0, 8, 1, 12, 0, 6, 30},
    {"spr_suv_mouse_act", 3, 28, 28, 0, 0, 5, 56},
    {"spr_suv_mouse_death", 5, 15, 0, 0, 0, 5, 15},
    {"spr_swordfish_mouse", 0, 10, 6, 22, 0, 6, 54},
    {"spr_swordfish_mouse_dash", 2, 12, 12, 0, 0, 5, 24},
    {"spr_swordfish_mouse_ready", 3, 29, 29, 0, 0, 5, 58},
    {"spr_swordfish_mouse_stun", 3, 30, 30, 0, 0, 5, 60},
    {"spr_tangerine_skateboard_mouse", 0, 14, 4, 14, 0, 6, 50},
    {"spr_tangerine_skateboard_mouse_skate", 0, 8, 11, 14, 0, 6, 52},
    {"spr_taro_toho_mouse", 0, 14, 7, 14, 0, 6, 56},
    {"spr_temple_pharaoh_appear", 3, 41, 0, 0, 0, 5, 82},
    {"spr_temple_pharaoh_death", 5, 37, 0, 0, 0, 5, 37},
    {"spr_temple_pharaoh_disappear", 3, 44, 0, 0, 0, 5, 88},
    {"spr_temple_pharaoh_idle", 2, 6, 0, 0, 0, 5, 12},
    {"spr_temple_pharaoh_skill_1", 2, 11, 0, 0, 0, 5, 22},
    {"spr_temple_pharaoh_skill_1_ready", 3, 10, 0, 0, 0, 5, 20},
    {"spr_temple_pharaoh_skill_2", 2, 44, 0, 0, 0, 5, 88},
    {"spr_tempura_vortex", 4, 1, 0, 0, 0, 6, 1},
    {"spr_thor_body_death", 5, 20, 0, 0, 0, 5, 20},
    {"spr_thor_body_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_thor_body_skill_1", 2, 14, 0, 0, 0, 5, 28},
    {"spr_thor_body_skill_2", 2, 30, 0, 0, 0, 5, 60},
    {"spr_thor_body_skill_3", 2, 23, 0, 0, 0, 5, 46},
    {"spr_thor_head_death", 5, 19, 0, 0, 0, 5, 19},
    {"spr_thor_head_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_thor_head_skill_1", 2, 14, 0, 0, 0, 5, 28},
    {"spr_thor_head_skill_2", 2, 13, 0, 0, 0, 5, 26},
    {"spr_thor_head_skill_3", 2, 22, 0, 0, 0, 5, 44},
    {"spr_thor_laser_down", 4, 9, 0, 0, 0, 5, 9},
    {"spr_thor_laser_left", 4, 9, 0, 0, 0, 5, 9},
    {"spr_thor_laser_up", 4, 8, 0, 0, 0, 5, 8},
    {"spr_thug_submarine_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_thug_submarine_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_thug_submarine_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_tire_mouse", 0, 8, 1, 15, 0, 6, 33},
    {"spr_tire_mouse_act", 3, 10, 10, 0, 0, 5, 20},
    {"spr_tire_mouse_drop", 3, 16, 16, 0, 0, 5, 32},
    {"spr_tire_mouse_land", 0, 8, 6, 15, 0, 6, 43},
    {"spr_tire_mouse_tire", 4, 8, 0, 0, 0, 5, 8},
    {"spr_totem_shield", 4, 1, 0, 0, 0, 6, 1},
    {"spr_totem_shield_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_totem_shield_mouse_shield", 1, 8, 6, 12, 0, 6, 68},
    {"spr_travel_recoed_line", 2, 17, 0, 0, 0, 5, 34},
    {"spr_travel_record_appear", 5, 40, 0, 0, 0, 5, 40},
    {"spr_travel_record_death_1", 5, 20, 0, 0, 0, 5, 20},
    {"spr_travel_record_death_2", 5, 18, 0, 0, 0, 5, 18},
    {"spr_travel_record_drop", 3, 10, 0, 0, 0, 5, 20},
    {"spr_travel_record_idle_1", 2, 10, 0, 0, 0, 5, 20},
    {"spr_travel_record_idle_2", 2, 11, 0, 0, 0, 5, 22},
    {"spr_travel_record_launch", 3, 11, 0, 0, 0, 5, 22},
    {"spr_travel_record_moon", 4, 9, 0, 0, 0, 5, 9},
    {"spr_travel_record_moon_explode", 5, 24, 0, 0, 0, 5, 24},
    {"spr_travel_record_move", 2, 8, 0, 0, 0, 5, 16},
    {"spr_travel_record_skill_1", 2, 53, 0, 0, 0, 5, 106},
    {"spr_travel_record_skill_2", 2, 46, 0, 0, 0, 5, 92},
    {"spr_travel_record_skill_3", 2, 31, 0, 0, 0, 5, 62},
    {"spr_tribal_chief_mouse_death", 5, 20, 0, 0, 0, 5, 20},
    {"spr_tribal_chief_mouse_idle", 2, 10, 0, 0, 0, 5, 20},
    {"spr_tribal_chief_mouse_move", 2, 10, 0, 0, 0, 5, 20},
    {"spr_tribal_chief_mouse_skill_1", 2, 9, 0, 0, 0, 5, 18},
    {"spr_tribal_chief_mouse_skill_1_ready", 3, 12, 0, 0, 0, 5, 24},
    {"spr_tribal_chief_mouse_skill_1_return", 3, 12, 0, 0, 0, 5, 24},
    {"spr_tribal_chief_mouse_skill_2_down", 2, 27, 0, 0, 0, 5, 54},
    {"spr_tribal_chief_mouse_skill_2_up", 2, 27, 0, 0, 0, 5, 54},
    {"spr_tribal_chief_mouse_skill_3", 2, 19, 0, 0, 0, 5, 38},
    {"spr_tribal_shaman_mouse", 0, 8, 6, 15, 0, 6, 43},
    {"spr_tribal_shaman_mouse_perform", 3, 15, 16, 0, 0, 6, 31},
    {"spr_tribe_normal_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_trojan_horse", 0, 8, 1, 11, 0, 6, 29},
    {"spr_tropical_fish_mouse", 0, 8, 4, 10, 0, 6, 34},
    {"spr_tropical_fish_mouse_enter", 2, 8, 0, 0, 0, 6, 16},
    {"spr_tropical_fish_mouse_enter_helmet", 3, 8, 8, 0, 1, 6, 16},
    {"spr_tropical_fish_mouse_helmet", 0, 8, 4, 10, 1, 6, 34},
    {"spr_tropical_fish_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_tropical_fish_mouse_land_helmet", 0, 8, 4, 12, 1, 6, 36},
    {"spr_trumpeter_mouse", 0, 14, 8, 15, 0, 6, 59},
    {"spr_trumpeter_mouse_perform", 3, 19, 19, 0, 0, 6, 38},
    {"spr_tuna_current", 4, 1, 0, 0, 0, 6, 1},
    {"spr_ufo_mouse_appear", 5, 5, 0, 0, 0, 5, 5},
    {"spr_ufo_mouse_burn_effect", 4, 7, 0, 0, 0, 5, 7},
    {"spr_ufo_mouse_death", 5, 13, 0, 0, 0, 5, 13},
    {"spr_ufo_mouse_idle", 2, 8, 0, 0, 0, 5, 16},
    {"spr_ufo_mouse_skill_1", 2, 32, 0, 0, 0, 5, 64},
    {"spr_ufo_mouse_skill_2", 2, 32, 0, 0, 0, 5, 64},
    {"spr_ufo_mouse_skill_3", 2, 12, 0, 0, 0, 5, 24},
    {"spr_undersea_can", 4, 1, 0, 0, 0, 6, 1},
    {"spr_undersea_can_mouse", 0, 12, 6, 10, 0, 6, 46},
    {"spr_undersea_can_mouse_drop", 8, 9, 10, 0, 6, 3, 19},
    {"spr_undersea_can_mouse_with_can", 0, 12, 6, 10, 0, 6, 46},
    {"spr_undersea_captain_mouse", 0, 8, 6, 12, 0, 6, 40},
    {"spr_undersea_diver_mouse", 0, 8, 4, 13, 0, 6, 37},
    {"spr_undersea_panda_mouse", 0, 21, 18, 22, 0, 6, 100},
    {"spr_undersea_panda_mouse_has_small", 0, 21, 18, 22, 0, 6, 100},
    {"spr_undersea_panda_mouse_throw", 3, 14, 14, 0, 0, 6, 28},
    {"spr_undersea_penguin_mouse", 0, 6, 4, 10, 0, 6, 30},
    {"spr_undersea_penguin_mouse_bomb", 0, 6, 4, 10, 0, 6, 30},
    {"spr_undersea_penguin_mouse_ready", 3, 10, 10, 0, 0, 5, 20},
    {"spr_undersea_penguin_mouse_throw", 3, 9, 9, 0, 0, 5, 18},
    {"spr_undersea_repairman_ladder", 4, 1, 0, 0, 0, 6, 1},
    {"spr_undersea_repairman_ladder_1", 4, 1, 0, 0, 0, 6, 1},
    {"spr_undersea_repairman_mouse", 0, 8, 4, 12, 0, 6, 36},
    {"spr_undersea_repairman_mouse_place", 7, 6, 1, 0, 0, 6, 24},
    {"spr_undersea_repairman_mouse_shield", 1, 8, 5, 12, 0, 6, 64},
    {"spr_undersea_submarine", 0, 4, 1, 27, 0, 6, 37},
    {"spr_undersea_submarine_release_1", 3, 36, 36, 0, 0, 5, 72},
    {"spr_undersea_submarine_release_2", 3, 36, 36, 0, 0, 5, 72},
    {"spr_undersea_vortex", 4, 1, 0, 0, 0, 6, 1},
    {"spr_vajra_lava", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_lava_effect", 4, 1, 0, 0, 0, 6, 1},
    {"spr_vajra_lightning_horizontal", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_lightning_incline_1", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_lightning_incline_1_short", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_lightning_incline_2", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_lightning_incline_2_short", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_lightning_vertical", 4, 2, 0, 0, 0, 5, 2},
    {"spr_vajra_spike", 6, 8, 8, 5, 0, 5, 13},
    {"spr_war_god_death", 5, 12, 0, 0, 0, 5, 12},
    {"spr_war_god_duck", 0, 12, 1, 8, 0, 6, 34},
    {"spr_war_god_gear", 4, 17, 0, 0, 0, 5, 17},
    {"spr_war_god_idle", 2, 4, 0, 0, 0, 5, 8},
    {"spr_war_god_rope_down", 4, 1, 0, 0, 0, 6, 1},
    {"spr_war_god_rope_up", 4, 1, 0, 0, 0, 6, 1},
    {"spr_war_god_skill_1", 3, 19, 18, 0, 0, 5, 37},
    {"spr_war_god_soldier", 4, 43, 0, 0, 0, 5, 43},
    {"spr_war_god_summon", 4, 19, 0, 0, 0, 5, 19},
    {"spr_war_god_wood", 6, 9, 9, 8, 0, 5, 22},
    {"spr_warrior_minion_mouse", 0, 12, 29, 13, 0, 6, 95},
    {"spr_warrior_minion_mouse_summon", 5, 10, 0, 0, 0, 5, 10},
    {"spr_warrior_mouse", 0, 12, 29, 12, 0, 6, 94},
    {"spr_warrior_mouse_summon", 10, 6, 16, 0, 0, 6, 44},
    {"spr_waste_flying_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_waste_flying_mouse_drop", 5, 6, 0, 0, 0, 6, 6},
    {"spr_waste_flying_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_water_penguin_mouse", 0, 6, 6, 12, 0, 6, 36},
    {"spr_water_penguin_mouse_enter", 2, 13, 0, 0, 0, 6, 26},
    {"spr_water_penguin_mouse_land", 0, 6, 6, 10, 0, 6, 34},
    {"spr_water_penguin_mouse_throw", 3, 12, 12, 0, 0, 5, 24},
    {"spr_water_taro_toho_mouse", 0, 14, 7, 13, 0, 6, 55},
    {"spr_water_taro_toho_mouse_enter", 2, 9, 0, 0, 0, 6, 18},
    {"spr_water_taro_toho_mouse_land", 0, 14, 7, 13, 0, 6, 55},
    {"spr_windmill_fish_mouse_air", 4, 6, 0, 0, 0, 6, 6},
    {"spr_windmill_fish_mouse_drop", 5, 6, 0, 0, 0, 6, 6},
    {"spr_windmill_fish_mouse_land", 0, 8, 4, 12, 0, 6, 36},
    {"spr_windmill_fish_mouse_urchin", 4, 1, 0, 0, 0, 6, 1},
    {"spr_witch_shaman_blood_effect", 4, 15, 0, 0, 0, 5, 15},
    {"spr_witch_shaman_mouse_appear", 5, 6, 0, 0, 0, 5, 6},
    {"spr_witch_shaman_mouse_appear1", 3, 6, 0, 0, 0, 5, 12},
    {"spr_witch_shaman_mouse_death", 5, 20, 0, 0, 0, 5, 20},
    {"spr_witch_shaman_mouse_disappear", 3, 8, 0, 0, 0, 5, 16},
    {"spr_witch_shaman_mouse_idle", 2, 12, 0, 0, 0, 5, 24},
    {"spr_witch_shaman_mouse_skill_1", 2, 22, 0, 0, 0, 5, 44},
    {"spr_witch_shaman_mouse_skill_2", 2, 24, 0, 0, 0, 5, 48},
    {"spr_witch_shaman_mouse_skill_3", 2, 10, 0, 0, 0, 5, 20},
    {"spr_witch_shaman_sheep", 4, 8, 0, 0, 0, 5, 8},
    {"spr_wrestler_mouse", 0, 21, 18, 22, 0, 6, 100},
    {"spr_wrestler_mouse_has_small", 0, 21, 18, 22, 0, 6, 100},
    {"spr_wrestler_mouse_throw", 3, 14, 14, 0, 0, 6, 28},
    {"spr_xiaoming_ice", 4, 54, 0, 0, 0, 5, 54},
    {"spr_xiaoming_text_1", 4, 8, 0, 0, 0, 5, 8},
    {"spr_xiaoming_text_2", 2, 4, 0, 0, 0, 5, 8},
    {"spr_xiaoming_text_3", 2, 4, 0, 0, 0, 5, 8},
    {"spr_zombie_with_flower_pot", 0, 8, 4, 14, 0, 6, 38},
    {"spr_zombie_with_flower_pot_drop", 3, 10, 10, 0, 0, 6, 20},
    {"spr_zombie_with_flower_pot_shield", 1, 12, 6, 14, 0, 6, 86},
    {"spr_zombie_with_wallnut", 0, 8, 4, 14, 0, 6, 38},
    {"spr_zombie_with_wallnut_drop", 3, 10, 10, 0, 0, 6, 20},
    {"spr_zombie_with_wallnut_shield", 1, 12, 6, 14, 0, 6, 86},
};

constexpr BulletSpriteSpec kBulletSpecs[167] = {
    {"scribble_fallback_bulletpoint", 0, 1, 0, 2, 1},
    {"spr_arno_bullet", 0, 4, 0, 5, 4},
    {"spr_arno_bullet_effect", 1, 10, 0, 5, 10},
    {"spr_arson_mouse_bullet", 0, 1, 0, 2, 1},
    {"spr_arson_mouse_bullet_effect", 1, 7, 0, 4, 7},
    {"spr_awaken_medusa_bullet", 0, 4, 0, 5, 4},
    {"spr_beverage_machine_skill_1_bullet", 2, 9, 7, 5, 16},
    {"spr_beverage_machine_skill_2_bullet", 0, 12, 0, 5, 12},
    {"spr_beverage_machine_skill_3_bullet", 2, 7, 10, 5, 24},
    {"spr_beverage_machine_skill_3_bullet_explode", 1, 14, 0, 4, 14},
    {"spr_bull_firework_bullet", 0, 8, 0, 5, 8},
    {"spr_bull_firework_bullet_1", 0, 8, 0, 5, 8},
    {"spr_bull_firework_bullet_2", 0, 8, 0, 5, 8},
    {"spr_burn_effect", 1, 14, 0, 5, 14},
    {"spr_buzz_bullet_effect", 1, 12, 0, 5, 12},
    {"spr_cactus_mouse_bullet", 0, 12, 0, 5, 12},
    {"spr_cactus_mouse_bullet_drop", 0, 4, 0, 5, 4},
    {"spr_cactus_sashimi_bullet", 0, 1, 0, 5, 1},
    {"spr_cactus_sashimi_bullet_1", 0, 1, 0, 5, 1},
    {"spr_cactus_sashimi_bullet_2", 0, 1, 0, 5, 1},
    {"spr_cactus_sashimi_bullet_effect", 1, 4, 0, 4, 4},
    {"spr_catgun_bullet", 0, 4, 0, 3, 4},
    {"spr_chocolatecannon_bullet", 0, 1, 0, 2, 1},
    {"spr_chocolatecannon_bullet_effect", 1, 11, 0, 3, 11},
    {"spr_chocolatepult_bullet_effect", 1, 6, 0, 2, 6},
    {"spr_chocolatepult_bullet_large", 0, 1, 0, 2, 1},
    {"spr_chocolatepult_bullet_normal", 0, 1, 0, 2, 1},
    {"spr_coalstarfish_bullet", 0, 1, 0, 2, 1},
    {"spr_coalstarfish_bullet_1", 0, 1, 0, 2, 1},
    {"spr_coalstarfish_bullet_2", 0, 1, 0, 2, 1},
    {"spr_coffeecup_bullet", 2, 4, 3, 5, 7},
    {"spr_coffeecup_bullet_effect", 1, 6, 0, 3, 6},
    {"spr_coffeepot_bullet", 1, 10, 0, 3, 10},
    {"spr_coffeepot_bullet_2", 1, 16, 0, 3, 16},
    {"spr_conch_mouse_bullet", 0, 12, 0, 5, 12},
    {"spr_conch_mouse_bullet_effect", 1, 3, 0, 5, 3},
    {"spr_curry_lobster_cannon_bullet", 0, 1, 0, 5, 1},
    {"spr_curry_lobster_cannon_bullet_1", 0, 1, 0, 5, 1},
    {"spr_curry_lobster_cannon_bullet_2", 0, 1, 0, 5, 1},
    {"spr_curry_lobster_cannon_bullet_effect", 1, 7, 0, 4, 7},
    {"spr_curry_lobster_cannon_bullet_effect_1", 1, 7, 0, 4, 7},
    {"spr_curry_lobster_cannon_bullet_effect_2", 1, 7, 0, 4, 7},
    {"spr_dart_bullet", 0, 1, 0, 2, 1},
    {"spr_durian_effect", 1, 18, 0, 5, 18},
    {"spr_eel_mouse_bullet", 0, 10, 0, 5, 10},
    {"spr_eggboilerpult_bullet", 0, 1, 0, 2, 1},
    {"spr_eggboilerpult_bullet_2", 0, 1, 0, 2, 1},
    {"spr_eggboilerpult_bullet_effect", 1, 6, 0, 3, 6},
    {"spr_electric_jellyfish_bullet", 2, 4, 3, 5, 10},
    {"spr_elsa_mouse_skill_1_bullet", 1, 10, 0, 5, 10},
    {"spr_elsa_mouse_skill_2_bullet", 2, 3, 14, 3, 17},
    {"spr_elsa_mouse_skill_3_bullet", 0, 6, 0, 5, 6},
    {"spr_engineer_bullet", 0, 1, 0, 2, 1},
    {"spr_engineer_bullet_effect", 1, 6, 0, 3, 6},
    {"spr_fire_bullet", 0, 4, 0, 3, 4},
    {"spr_fire_bullet_effect", 1, 5, 0, 3, 5},
    {"spr_fire_tarsprayer_bullet", 0, 5, 0, 5, 7},
    {"spr_gatling_popcorn_bullet", 0, 1, 0, 2, 1},
    {"spr_gatling_popcorn_bullet_1", 0, 1, 0, 2, 1},
    {"spr_gatling_popcorn_bullet_2", 0, 1, 0, 2, 1},
    {"spr_gatling_popcorn_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_gatling_popcorn_bullet_effect_1", 1, 4, 0, 3, 4},
    {"spr_gatling_popcorn_bullet_effect_2", 1, 4, 0, 3, 4},
    {"spr_hazelnut_bullet", 0, 1, 0, 2, 1},
    {"spr_hermit_crab_mouse_bullet", 0, 9, 0, 4, 9},
    {"spr_hot_ballon_mouse_bullet", 0, 1, 0, 5, 1},
    {"spr_hot_ballon_mouse_bullet_effect", 1, 6, 0, 4, 6},
    {"spr_hotdogcannon_bullet", 0, 2, 0, 3, 2},
    {"spr_hotdogcannon_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_ice_cart_mouse_bullet", 0, 1, 0, 5, 1},
    {"spr_ice_cream_pult_bullet", 0, 8, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_1", 0, 8, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_2", 0, 8, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_large", 0, 8, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_large_1", 0, 8, 0, 5, 8},
    {"spr_ice_cream_pult_bullet_large_2", 0, 8, 0, 5, 8},
    {"spr_ice_egg_pisces_bullet", 0, 1, 0, 2, 1},
    {"spr_ice_egg_pisces_bullet_effect", 1, 10, 0, 3, 10},
    {"spr_ice_residue_bullet", 0, 3, 0, 5, 3},
    {"spr_ice_residue_bullet_effect", 1, 5, 0, 5, 5},
    {"spr_iceeggboilerpult_bullet", 0, 1, 0, 2, 1},
    {"spr_iceeggboilerpult_bullet_effect", 1, 8, 0, 3, 8},
    {"spr_icegun_bullet", 0, 3, 0, 5, 3},
    {"spr_icegun_bullet_effect", 1, 4, 0, 5, 4},
    {"spr_icelongbao_bullet", 0, 4, 0, 5, 4},
    {"spr_icelongbao_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_iron_man_mouse_bullet", 0, 4, 0, 5, 8},
    {"spr_iron_man_mouse_bullet_effect", 1, 9, 0, 4, 9},
    {"spr_javelin_giant_mouse_bullet", 0, 16, 0, 5, 16},
    {"spr_landmine_bullet", 0, 1, 0, 2, 1},
    {"spr_landmine_bullet_effect", 1, 5, 0, 3, 5},
    {"spr_lightning_baguette_thunder", 0, 3, 0, 5, 3},
    {"spr_lobster_athena_bullet", 0, 15, 0, 5, 15},
    {"spr_lobster_knight_bullet", 0, 1, 0, 5, 1},
    {"spr_lobster_knight_bullet_effect", 1, 11, 0, 5, 11},
    {"spr_lobster_knight_bullet_extend", 1, 14, 0, 5, 14},
    {"spr_machine_shark_1_bullet", 0, 4, 0, 5, 4},
    {"spr_machine_shark_1_bullet_effect", 1, 9, 0, 5, 9},
    {"spr_mermaid_mary_bullet", 0, 4, 0, 5, 5},
    {"spr_mermaid_mary_bullet_effect", 1, 11, 0, 5, 11},
    {"spr_mightygun_bullet", 0, 4, 0, 5, 4},
    {"spr_mouse_train_1_bullet", 0, 4, 0, 5, 4},
    {"spr_mouse_train_1_bullet_effect", 1, 14, 0, 4, 14},
    {"spr_mouse_train_2_bullet", 0, 3, 0, 5, 3},
    {"spr_nut_frier_bullet", 0, 4, 0, 5, 4},
    {"spr_nut_frier_bullet_1", 0, 3, 0, 5, 3},
    {"spr_nut_frier_bullet_2", 0, 3, 0, 5, 3},
    {"spr_nut_frier_bullet_effect", 1, 4, 0, 4, 4},
    {"spr_nut_frier_bullet_effect_1", 1, 4, 0, 4, 4},
    {"spr_nut_frier_bullet_effect_2", 1, 4, 0, 4, 4},
    {"spr_odenpot_bullet", 1, 10, 0, 3, 10},
    {"spr_odenpot_bullet_1", 1, 10, 0, 3, 10},
    {"spr_odenpot_bullet_2", 1, 10, 0, 3, 10},
    {"spr_panfriedbun_bullet", 0, 1, 0, 2, 1},
    {"spr_panfriedbun_bullet_1", 0, 1, 0, 2, 1},
    {"spr_panfriedbun_bullet_2", 0, 1, 0, 2, 1},
    {"spr_panfriedbun_bullet_effect", 1, 17, 0, 5, 17},
    {"spr_panfriedbun_bullet_effect_2", 1, 17, 0, 5, 17},
    {"spr_penguin_mouse_bullet", 0, 1, 0, 2, 1},
    {"spr_pete_bullet", 0, 2, 0, 2, 2},
    {"spr_pete_bullet_effect", 1, 10, 0, 5, 10},
    {"spr_pink_paul_bullet", 0, 1, 0, 2, 1},
    {"spr_pink_paul_bullet_effect", 1, 11, 0, 5, 11},
    {"spr_pizza_oven_bullet", 0, 8, 0, 5, 8},
    {"spr_pizza_oven_bullet_1", 0, 8, 0, 5, 8},
    {"spr_pizza_oven_bullet_2", 0, 8, 0, 5, 8},
    {"spr_roast_lizard_pult_bullet", 0, 1, 0, 5, 1},
    {"spr_roast_lizard_pult_bullet_1", 0, 1, 0, 5, 1},
    {"spr_roast_lizard_pult_bullet_2", 0, 1, 0, 5, 1},
    {"spr_roast_lizard_pult_bullet_effect", 1, 5, 0, 4, 5},
    {"spr_rotating_water_gun_bullet", 0, 11, 0, 4, 11},
    {"spr_saladpult_bullet", 0, 1, 0, 2, 1},
    {"spr_saladpult_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_sausage_bullet", 0, 1, 0, 2, 1},
    {"spr_sausage_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_snow_balloon_mouse_bullet", 0, 1, 0, 5, 1},
    {"spr_snow_balloon_mouse_bullet_effect", 1, 5, 0, 5, 5},
    {"spr_spicypot_bullet", 3, 4, 10, 5, 16},
    {"spr_stargun_bullet", 0, 6, 0, 3, 6},
    {"spr_stinkytofupult_bullet_effect", 1, 15, 0, 3, 15},
    {"spr_stinkytofupult_bullet_normal", 0, 1, 0, 2, 1},
    {"spr_stinkytofupult_bullet_poison", 0, 1, 0, 2, 1},
    {"spr_sugar_ball_pult_bullet", 0, 1, 0, 5, 1},
    {"spr_sugar_ball_pult_bullet_1", 0, 1, 0, 5, 1},
    {"spr_sugar_ball_pult_bullet_2", 0, 1, 0, 5, 1},
    {"spr_sugar_ball_pult_bullet_effect", 1, 6, 0, 4, 6},
    {"spr_takoyaki_bullet", 0, 6, 0, 2, 6},
    {"spr_takoyaki_bullet_effect", 1, 3, 0, 2, 3},
    {"spr_takoyaki_cancer_bullet", 0, 1, 0, 2, 1},
    {"spr_takoyaki_cancer_bullet_1", 0, 1, 0, 2, 1},
    {"spr_tanghulu_bullet", 0, 1, 0, 2, 1},
    {"spr_tanghulu_bullet_1", 0, 1, 0, 2, 1},
    {"spr_tanghulu_bullet_2", 0, 1, 0, 2, 1},
    {"spr_tanghulu_bullet_effect", 1, 7, 0, 4, 7},
    {"spr_tarsprayer_bullet", 3, 4, 5, 5, 11},
    {"spr_triplewinerack_bullet", 0, 4, 0, 3, 4},
    {"spr_triplewinerack_bullet_effect", 1, 6, 0, 5, 6},
    {"spr_water_pipe_libra_bullet", 0, 1, 0, 2, 1},
    {"spr_waterpipe_bullet", 0, 1, 0, 5, 1},
    {"spr_waterpipe_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_wine_rack_sagittarius_bullet", 0, 1, 0, 2, 1},
    {"spr_wine_rack_sagittarius_bullet_1", 0, 4, 0, 4, 4},
    {"spr_wine_rack_sagittarius_bullet_effect", 1, 6, 0, 3, 6},
    {"spr_wine_rack_sagittarius_bullet_effect_1", 1, 6, 0, 3, 6},
    {"spr_xiaolongbao_bullet", 0, 1, 0, 2, 1},
    {"spr_xiaolongbao_bullet_effect", 1, 4, 0, 3, 4},
    {"spr_xiaoming_ice", 0, 54, 0, 5, 54},
};

const CardSpriteSpec* LookupCardSpec(const std::string& spr) {
    const size_t n = sizeof(kCardSpecs) / sizeof(kCardSpecs[0]);
    size_t lo = 0, hi = n;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const int cmp = std::strcmp(kCardSpecs[mid].spriteName, spr.c_str());
        if (cmp == 0) return &kCardSpecs[mid];
        if (cmp < 0) lo = mid + 1;
        else hi = mid;
    }
    return nullptr;
}

const EnemySpriteSpec* LookupEnemySpec(const std::string& spr) {
    const size_t n = sizeof(kEnemySpecs) / sizeof(kEnemySpecs[0]);
    size_t lo = 0, hi = n;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const int cmp = std::strcmp(kEnemySpecs[mid].spriteName, spr.c_str());
        if (cmp == 0) return &kEnemySpecs[mid];
        if (cmp < 0) lo = mid + 1;
        else hi = mid;
    }
    return nullptr;
}

const BulletSpriteSpec* LookupBulletSpec(const std::string& spr) {
    const size_t n = sizeof(kBulletSpecs) / sizeof(kBulletSpecs[0]);
    size_t lo = 0, hi = n;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const int cmp = std::strcmp(kBulletSpecs[mid].spriteName, spr.c_str());
        if (cmp == 0) return &kBulletSpecs[mid];
        if (cmp < 0) lo = mid + 1;
        else hi = mid;
    }
    return nullptr;
}

struct CardAnimRuntime {
    std::string lastSprite;
    CardState lastState = CardState::Idle;
    int subTick = 0;
    int frameStep = 0;
    int ageTicks = 0;
    int relaxTicks = 0;
    bool playingAttack = false;
    int attackVariant = 0;
    int attackStep = 0;
    int attackSubTick = 0;
    bool mouseClipReadyDone = false;
    float spawnX = 0.0f;
    bool spawnXSet = false;
};

struct EnemyAnimRuntime {
    std::string lastSprite;
    EnemyState lastState = EnemyState::Normal;
    BossState lastBossState = BossState::Idle;
    int subTick = 0;
    int frameStep = 0;
};

struct BulletAnimRuntime {
    std::string lastSprite;
    int ticks = 0;
};

std::unordered_map<EntityId, CardAnimRuntime> g_cardAnims;
std::unordered_map<EntityId, EnemyAnimRuntime> g_enemyAnims;
std::unordered_map<EntityId, BulletAnimRuntime> g_bulletAnims;
std::unordered_map<EntityId, BulletVisualTransform> g_bulletTransforms;
std::unordered_set<EntityId> g_ashKilledEnemies;
std::unordered_set<EntityId> g_emittedDeathEnemies;
std::vector<DyingEnemyVisual> g_pendingDyingEnemies;
std::vector<ArmorDropVisual> g_pendingArmorDrops;

const CardSpriteSpec* ResolveCardSpriteSpec(const CardBase& c) {
    std::string spr = c.spriteName;
    if (spr.empty()) {
        spr = (c.cardId == "player") ? "spr_player_character" : ("spr_" + c.cardId);
    }
    const CardSpriteSpec* spec = LookupCardSpec(spr);
    if (!spec && c.shape > 0 && !c.cardId.empty()) {
        spec = LookupCardSpec("spr_" + c.cardId);
    }
    return spec;
}

int ComputeCardFrame(CardBase& c, CardAnimRuntime& rt) {
    std::string spr = c.spriteName;
    if (spr.empty()) {
        spr = (c.cardId == "player") ? "spr_player_character" : ("spr_" + c.cardId);
    }
    const CardSpriteSpec* spec = LookupCardSpec(spr);
    if (!spec && c.shape > 0) {
        spec = LookupCardSpec("spr_" + c.cardId);
    }
    if (!spec || spec->totalFrames <= 1) {
        return 0;
    }

    if (rt.lastSprite != spr) {
        rt.lastSprite = spr;
        rt.lastState = c.state;
        rt.subTick = 0;
        rt.frameStep = 0;
        rt.relaxTicks = 0;
        if (spec->mode == 6 || spec->mode == 7 || spec->mode == 2) {
            rt.playingAttack = false;
            rt.attackStep = 0;
        }
    }
    if (!rt.spawnXSet) {
        rt.spawnX = c.x;
        rt.spawnXSet = true;
    }

    if (c.isFrozen || c.isMedusaStatue) {
        return std::clamp(static_cast<int>(c.animIndex), 0, static_cast<int>(spec->totalFrames) - 1);
    }

    const int slowMul = c.isSlowdown ? 2 : 1;
    const int effFlash = std::max(1, static_cast<int>(spec->flashSpeed) * slowMul);

    // Sleep handling: dedicated *_sleep sheets loop their sleep band; regular sprites stay still at frame 0.
    if (c.state == CardState::Sleep && spec->mode != 6) {
        rt.playingAttack = false;
        rt.attackStep = 0;
        return 0;
    }

    ++rt.ageTicks;

    switch (spec->mode) {
        case 1: { // HpBands3 (toast_bread, chocolate_bread)
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            const int bandLen = std::max(1, static_cast<int>(spec->p1));
            const float ratio = (c.maxHp > 0.0f) ? (c.hp / c.maxHp) : 1.0f;
            const int bandIdx = (ratio <= 0.33f) ? 2 : ((ratio <= 0.67f) ? 1 : 0);
            const int frame = bandIdx * bandLen + (rt.frameStep % bandLen);
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 2: { // OneShot (bombs, instant cards, king_long_bao *_upgrade_*)
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                if (rt.frameStep + 1 < static_cast<int>(spec->p1)) {
                    ++rt.frameStep;
                }
            }
            return std::clamp(rt.frameStep, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 3: { // MouseClip (0..8 unarmed @ fs=5, 9..16 pop-up ready @ fs=5, 17..23 armed @ fs=6)
            const int idleCnt = std::max(1, static_cast<int>(spec->p1));
            const int readyCnt = std::max(1, static_cast<int>(spec->p2));
            const int armedCnt = std::max(1, static_cast<int>(spec->p3));
            if (c.state == CardState::Idle) {
                rt.mouseClipReadyDone = false;
                rt.lastState = c.state;
                ++rt.subTick;
                if (rt.subTick >= effFlash) {
                    rt.subTick = 0;
                    ++rt.frameStep;
                }
                return rt.frameStep % idleCnt;
            }
            if (rt.lastState == CardState::Idle) {
                rt.frameStep = 0;
                rt.subTick = 0;
                rt.mouseClipReadyDone = false;
            }
            rt.lastState = c.state;
            if (!rt.mouseClipReadyDone) {
                ++rt.subTick;
                if (rt.subTick >= effFlash) {
                    rt.subTick = 0;
                    ++rt.frameStep;
                }
                if (rt.frameStep < readyCnt) {
                    return std::clamp(idleCnt + rt.frameStep, 0, static_cast<int>(spec->totalFrames) - 1);
                }
                rt.mouseClipReadyDone = true;
                rt.frameStep = 0;
                rt.subTick = 0;
            }
            // Upstream obj_mouse_clip/Step_0.gml:34: armed state uses flash_speed = 6.
            const int armedFlash = 6 * slowMul;
            ++rt.subTick;
            if (rt.subTick >= armedFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            return std::clamp(idleCnt + readyCnt + (rt.frameStep % armedCnt),
                              0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 4: { // FlourSack (0..8 swaying idle @ fs=6, 9..9+p2-1 jump/squash one-shot @ fs=4)
            if (c.state == CardState::Attack || c.state == CardState::Ready ||
                std::fabs(c.x - rt.spawnX) > 1.0f) {
                rt.playingAttack = true;
            }
            const int idleCnt = std::max(1, static_cast<int>(spec->p1));
            const int atkCnt = std::max(1, static_cast<int>(spec->p2));
            if (rt.playingAttack) {
                // Upstream obj_flour_sack/Step_0.gml:65: attack/jump uses flash_speed = 4.
                const int atkFlash = 4 * slowMul;
                const int step = std::min(rt.attackStep, atkCnt - 1);
                ++rt.attackSubTick;
                if (rt.attackSubTick >= atkFlash) {
                    rt.attackSubTick = 0;
                    if (rt.attackStep + 1 < atkCnt) {
                        ++rt.attackStep;
                    }
                }
                return std::clamp(idleCnt + step, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            return rt.frameStep % idleCnt;
        }

        case 5: { // GobletLamp (small 0..11 / 12..29, grow 30..35, grown 36..47 / 48..65)
            const int idleCnt = std::max(1, static_cast<int>(spec->p1)); // 12
            const int atkCnt = std::max(1, static_cast<int>(spec->p2));  // 18
            const int growCnt = std::max(1, static_cast<int>(spec->p3)); // 6
            const int growStart = (c.range >= 600.0f && c.range < 5400.0f)
                                      ? static_cast<int>(std::lround(c.range))
                                      : (90 * 60);
            const int growDuration = growCnt * effFlash;
            if (rt.ageTicks >= growStart && rt.ageTicks < growStart + growDuration) {
                const int gs = (rt.ageTicks - growStart) / effFlash;
                return std::clamp(idleCnt + atkCnt + std::min(gs, growCnt - 1),
                                  0, static_cast<int>(spec->totalFrames) - 1);
            }
            const int baseOffset = (rt.ageTicks >= growStart + growDuration) ? 36 : 0;
            if (rt.lastState != CardState::Attack && c.state == CardState::Attack) {
                rt.attackStep = 0;
                rt.attackSubTick = 0;
            } else if (rt.lastState == CardState::Attack && c.state != CardState::Attack) {
                rt.playingAttack = false;
                rt.attackStep = 0;
                rt.attackSubTick = 0;
                rt.attackVariant = 0;
            }
            rt.lastState = c.state;
            if (rt.playingAttack || c.state == CardState::Attack) {
                const int frame = baseOffset + idleCnt + std::min(rt.attackStep, atkCnt - 1);
                ++rt.attackSubTick;
                if (rt.attackSubTick >= effFlash) {
                    rt.attackSubTick = 0;
                    ++rt.attackStep;
                    if (rt.attackStep >= atkCnt) {
                        if (c.state == CardState::Attack) {
                            rt.attackStep = 0;
                        } else {
                            rt.playingAttack = false;
                            rt.attackStep = 0;
                            rt.frameStep = 0;
                        }
                    }
                }
                return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            return std::clamp(baseOffset + (rt.frameStep % idleCnt),
                              0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 6: { // SleepSheet (*_sleep: 0..p1-1 sleep loop, p1..p1+p2-1 CARD_STATE.AWAKE transition)
            if (rt.lastState != c.state) {
                rt.lastState = c.state;
                rt.subTick = 0;
                rt.frameStep = 0;
            }
            const int sleepCnt = std::max(1, static_cast<int>(spec->p1));
            const int awakeCnt = std::max(1, static_cast<int>(spec->p2));
            if (c.state == CardState::Awake && spec->p2 > 0) {
                const int frame = sleepCnt + std::min(rt.frameStep, awakeCnt - 1);
                ++rt.subTick;
                if (rt.subTick >= effFlash) {
                    rt.subTick = 0;
                    ++rt.frameStep;
                }
                return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            return std::clamp(rt.frameStep % sleepCnt, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 7: { // HamburgerEat (0..p1-1 chewing loop, p1..p1+p2-1 swallow transition at end of cycle)
            ++rt.relaxTicks;
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            const int chewCnt = std::max(1, static_cast<int>(spec->p1));
            const int swallowCnt = static_cast<int>(spec->p2);
            const int effCycle = (c.cycle > 0) ? c.cycle : (c.originCycle * slowMul);
            const int swallowWindow = swallowCnt * effFlash;
            if (swallowCnt > 0 && effCycle > swallowWindow &&
                rt.relaxTicks >= effCycle - swallowWindow) {
                const int swStep = (rt.relaxTicks - (effCycle - swallowWindow)) / effFlash;
                return std::clamp(chewCnt + std::min(swStep, swallowCnt - 1),
                                  0, static_cast<int>(spec->totalFrames) - 1);
            }
            return std::clamp(rt.frameStep % chewCnt, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        default: { // Mode 0: IdleAttack
            const int idleCnt = std::max(1, static_cast<int>(spec->p1));
            const int atkCnt = static_cast<int>(spec->p2);
            if (rt.lastState != CardState::Attack && c.state == CardState::Attack) {
                rt.attackStep = 0;
                rt.attackSubTick = 0;
            } else if (rt.lastState == CardState::Attack && c.state != CardState::Attack) {
                rt.playingAttack = false;
                rt.attackStep = 0;
                rt.attackSubTick = 0;
                rt.attackVariant = 0;
            }
            rt.lastState = c.state;
            if (atkCnt > 0 && (rt.playingAttack || c.state == CardState::Attack)) {
                const int atkBaseFlash =
                    (spec->p3 >= 2) ? static_cast<int>(spec->p3) : static_cast<int>(spec->flashSpeed);
                const int atkEffFlash = std::max(1, atkBaseFlash * slowMul);
                const int variantIdx = (spec->p3 == 1 && rt.attackVariant > 0) ? 1 : 0;
                const int atkBase = idleCnt + variantIdx * atkCnt;
                const int frame = atkBase + std::min(rt.attackStep, atkCnt - 1);
                ++rt.attackSubTick;
                if (rt.attackSubTick >= atkEffFlash) {
                    rt.attackSubTick = 0;
                    ++rt.attackStep;
                    if (rt.attackStep >= atkCnt) {
                        if (c.state == CardState::Attack) {
                            rt.attackStep = 0;
                        } else {
                            rt.playingAttack = false;
                            rt.attackStep = 0;
                            rt.frameStep = 0;
                            rt.subTick = 0;
                        }
                    }
                }
                return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            ++rt.subTick;
            if (rt.subTick >= effFlash) {
                rt.subTick = 0;
                ++rt.frameStep;
            }
            return std::clamp(rt.frameStep % idleCnt, 0, static_cast<int>(spec->totalFrames) - 1);
        }
    }
}

int ComputeEnemyFrame(EnemyBase& e, EnemyAnimRuntime& rt) {
    if (e.spriteName.empty()) {
        return 0;
    }
    const EnemySpriteSpec* spec = LookupEnemySpec(e.spriteName);
    if (!spec || spec->totalFrames <= 1) {
        return 0;
    }

    if (rt.lastSprite != e.spriteName || rt.lastState != e.state ||
        (e.isBoss && rt.lastBossState != e.bossState)) {
        rt.lastSprite = e.spriteName;
        rt.lastState = e.state;
        rt.lastBossState = e.bossState;
        rt.subTick = 0;
        rt.frameStep = 0;
    }

    if (e.isFrozen || e.isStun || e.isScare) {
        return std::clamp(static_cast<int>(e.animIndex), 0, static_cast<int>(spec->totalFrames) - 1);
    }

    int baseFlash = static_cast<int>(spec->flashSpeed);
    if (spec->mode == 8 && spec->p4 > 0 &&
        (e.state == EnemyState::Acting || e.state == EnemyState::Attack ||
         e.state == EnemyState::Idle)) {
        baseFlash = static_cast<int>(spec->p4);
    }
    const int effFlash = std::max(1, baseFlash * (e.isSlowdown ? 2 : 1));
    ++rt.subTick;
    if (rt.subTick >= effFlash) {
        rt.subTick = 0;
        ++rt.frameStep;
    }

    const float hurtThreshold = std::clamp(e.hurtRate, 0.05f, 0.95f);
    auto computeBodyOrHelmetHurt = [&]() -> bool {
        if (spec->p4 != 0 && e.helmetMaxHp > 0.0f && e.helmetHp > 0.0f) {
            if (e.enemyId == "snow_football_fan_mouse") {
                const float bodyPortion = std::max(0.0f, e.maxHp - e.helmetMaxHp);
                if (e.hp > bodyPortion) {
                    return (e.hp - bodyPortion) <= hurtThreshold * e.helmetMaxHp;
                }
                return e.hp <= hurtThreshold * std::max(1.0f, bodyPortion);
            }
            return e.helmetHp <= hurtThreshold * e.helmetMaxHp;
        }
        return e.hp <= hurtThreshold * std::max(1.0f, e.maxHp);
    };

    switch (spec->mode) {
        case 0: { // Standard2x: 2*(move + attack) + death
            const int mv = std::max(1, static_cast<int>(spec->p1));
            const int at = std::max(1, static_cast<int>(spec->p2));
            const bool isHurt = computeBodyOrHelmetHurt();
            // EnemyState::Attack always plays the 2*mv band; EnemyState::Acting also plays
            // the 2*mv action/jump/smash/windup band whenever at > 1 (preserving at == 1
            // placeholder sheets like kangaroo / soar_mouse / jet_mouse / rowboat / flagship).
            if (e.state == EnemyState::Attack || (e.state == EnemyState::Acting && at > 1)) {
                const int frame = 2 * mv + (isHurt ? at : 0) + (rt.frameStep % at);
                return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            const int frame = (isHurt ? mv : 0) + (rt.frameStep % mv);
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 1: { // Shield4x: 4*(move + attack) + death
            const int mv = std::max(1, static_cast<int>(spec->p1));
            const int at = std::max(1, static_cast<int>(spec->p2));
            const bool shieldHurt = (e.shieldMaxHp > 0.0f) && (e.shieldHp <= hurtThreshold * e.shieldMaxHp);
            const bool bodyHurt = (e.hp <= hurtThreshold * std::max(1.0f, e.maxHp));
            const int variant = (bodyHurt ? 2 : 0) + (shieldHurt ? 1 : 0);
            if (e.state == EnemyState::Attack || (e.state == EnemyState::Acting && at > 1)) {
                const int frame = 4 * mv + variant * at + (rt.frameStep % at);
                return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            const int frame = variant * mv + (rt.frameStep % mv);
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 2: { // DualBandLoop (supports symmetric p2==0 and asymmetric p2>0)
            const int healthyCnt = std::max(1, static_cast<int>(spec->p1));
            const int hurtCnt = (spec->p2 > 0) ? static_cast<int>(spec->p2) : healthyCnt;
            const bool isHurt = computeBodyOrHelmetHurt();
            const int frame = isHurt ? (healthyCnt + (rt.frameStep % hurtCnt))
                                     : (rt.frameStep % healthyCnt);
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 3: { // DualBandOnce (supports symmetric p2==0 and asymmetric p2>0)
            const int healthyCnt = std::max(1, static_cast<int>(spec->p1));
            const int hurtCnt = (spec->p2 > 0) ? static_cast<int>(spec->p2) : healthyCnt;
            const bool isHurt = computeBodyOrHelmetHurt();
            const int frame = isHurt ? (healthyCnt + std::min(rt.frameStep, hurtCnt - 1))
                                     : std::min(rt.frameStep, healthyCnt - 1);
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 4: { // SingleBandLoop
            const int cnt = std::max(1, static_cast<int>(spec->p1));
            return std::clamp(rt.frameStep % cnt, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 5: { // SingleBandOnce
            const int cnt = std::max(1, static_cast<int>(spec->p1));
            return std::clamp(std::min(rt.frameStep, cnt - 1), 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 6: { // AppearHoldLoop (pipes, coffins, tombstones, ice spikes, diamonds, rainbow, war_god_wood, etc.)
            const int appearCnt = static_cast<int>(spec->p1);
            const int loopStart = static_cast<int>(spec->p2);
            const int loopCnt = std::max(1, static_cast<int>(spec->p3));
            if (rt.frameStep < appearCnt) {
                return std::clamp(rt.frameStep, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            if (loopCnt <= 1) {
                const bool isHurt = (spec->p4 != 0) && (e.hp <= hurtThreshold * std::max(1.0f, e.maxHp));
                return std::clamp(loopStart + (isHurt ? 1 : 0), 0, static_cast<int>(spec->totalFrames) - 1);
            }
            const int loopIdx = (rt.frameStep - appearCnt) % loopCnt;
            return std::clamp(loopStart + loopIdx, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 7: { // QuadBand4x (repairman_mouse_place, charge_spring_mouse_place, butterfly_mouse_enter_shield)
            const int band = std::max(1, static_cast<int>(spec->p1));
            const bool shieldHurt = (e.shieldMaxHp > 0.0f) && (e.shieldHp <= hurtThreshold * e.shieldMaxHp);
            const bool bodyHurt = (e.hp <= hurtThreshold * std::max(1.0f, e.maxHp));
            const int variant = (bodyHurt ? 2 : 0) + (shieldHurt ? 1 : 0);
            const int step = (spec->p2 != 0) ? std::min(rt.frameStep, band - 1) : (rt.frameStep % band);
            return std::clamp(variant * band + step, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 8: { // TwoStateBand (bat_mouse 8+9, paratrooper_mouse_air 16+6, baron_bats 6+6, thrown imps & can drops)
            const int bandA = std::max(1, static_cast<int>(spec->p1));
            const int bandB = std::max(1, static_cast<int>(spec->p2));
            if (e.state == EnemyState::Acting || e.state == EnemyState::Attack ||
                e.state == EnemyState::Idle) {
                const int step = (bandA == bandB && spec->p4 == 0)
                                     ? (rt.frameStep % bandB)
                                     : std::min(rt.frameStep, bandB - 1);
                return std::clamp(bandA + step, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            return std::clamp(rt.frameStep % bandA, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 9: { // DualAppearThenLoop (barrel_mouse_act: 10 enter + 14 loop, healthy base 0 / hurt base 24)
            const int enterCnt = std::max(1, static_cast<int>(spec->p1));
            const int loopCnt = std::max(1, static_cast<int>(spec->p2));
            const int hurtBase = static_cast<int>(spec->p3);
            const bool isHurt = (e.hp <= hurtThreshold * std::max(1.0f, e.maxHp));
            const int base = isHurt ? hurtBase : 0;
            const int frame = (rt.frameStep < enterCnt)
                                  ? (base + rt.frameStep)
                                  : (base + enterCnt + ((rt.frameStep - enterCnt) % loopCnt));
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        case 10: { // NinjaSummonSheet (ninja/naruto/warrior_mouse_summon: dash 6x2 + summon 16x2)
            const int dashCnt = std::max(1, static_cast<int>(spec->p1));
            const int sumCnt = std::max(1, static_cast<int>(spec->p2));
            const bool isHurt = (e.hp <= hurtThreshold * std::max(1.0f, e.maxHp));
            if (e.state == EnemyState::Acting) {
                const int frame = 2 * dashCnt + (isHurt ? sumCnt : 0) + std::min(rt.frameStep, sumCnt - 1);
                return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
            }
            const int frame = (isHurt ? dashCnt : 0) + (rt.frameStep % dashCnt);
            return std::clamp(frame, 0, static_cast<int>(spec->totalFrames) - 1);
        }

        default:
            return 0;
    }
}

int ComputeBulletFrame(const BulletSpriteSpec* spec, int ticks) {
    if (!spec || spec->totalFrames <= 1) {
        return 0;
    }
    const int tot = static_cast<int>(spec->totalFrames);
    const int fs = std::max(1, static_cast<int>(spec->flashSpeed));
    const int cnt = std::max(1, static_cast<int>(spec->p1 > 0 ? spec->p1 : spec->totalFrames));
    const int t = std::max(0, ticks);
    int frame = 0;
    switch (spec->mode) {
        case 1: // OneShot (fume sprays, bullet effects, elsa_skill_1, lobster_extend)
            frame = std::min(cnt - 1, t / fs);
            break;
        case 2: { // AppearThenLoop at uniform flashSpeed (coffeecup, elsa_skill_2, beverage, jellyfish)
            const int appearTicks = cnt * fs;
            const int loopCnt = std::max(1, static_cast<int>(spec->p2));
            if (t < appearTicks) {
                frame = t / fs;
            } else {
                frame = cnt + (((t - appearTicks) / fs) % loopCnt);
            }
            break;
        }
        case 3: { // AppearFast3ThenLoop (spicypot, tarsprayer: p1 frames @ 3 ticks, then loop p2 @ fs)
            const int appearTicks = cnt * 3;
            const int loopCnt = std::max(1, static_cast<int>(spec->p2));
            if (t < appearTicks) {
                frame = t / 3;
            } else {
                frame = cnt + ((t / fs) % loopCnt);
            }
            break;
        }
        default: // Mode 0: Loop
            frame = (t / fs) % cnt;
            break;
    }
    return std::clamp(frame, 0, tot - 1);
}

void MaybeCaptureDyingEnemy(const EnemyBase& e) {
    if (e.isBoss || e.spriteName.empty()) {
        return;
    }
    if (g_ashKilledEnemies.count(e.id) > 0 || g_emittedDeathEnemies.count(e.id) > 0) {
        return;
    }
    // RowGuard instant knockback sets alive=false directly while emitting knockback VFX;
    // normal combat lethal damage sets hp<=0 while alive is still true until CleanupDeadEntities.
    if (!e.alive) {
        return;
    }
    std::string deathSpriteName = e.spriteName;
    // Upstream obj_skip_mouse_parent/Step_0.gml:7-12 switches sprite_index = jump_skip_sprite
    // ("spr_<mouse>") whenever hp <= 0, even if killed by a projectile before its next OnStep.
    if (deathSpriteName.size() > 6 &&
        deathSpriteName.compare(deathSpriteName.size() - 6, 6, "_skate") == 0) {
        const std::string skipSpr = deathSpriteName.substr(0, deathSpriteName.size() - 6);
        if (LookupEnemySpec(skipSpr) != nullptr) {
            deathSpriteName = skipSpr;
        }
    }
    const EnemySpriteSpec* spec = LookupEnemySpec(deathSpriteName);
    // Upstream multi-stage enemies switch sprite_index back to their base / *_land sheet on
    // hp <= 0 before playing ENEMY_STATE.DEAD. Because BulletBase::OnStep can deal lethal
    // damage after EnemyBase::OnStep within the same tick, resolve the base/land death sheet
    // here whenever e.spriteName is currently an action/air/enter/throw/dig sheet.
    if ((!spec || (spec->mode != 0 && spec->mode != 1)) && !e.enemyId.empty()) {
        std::string baseId = e.enemyId;
        if (baseId.size() > 2 && baseId[baseId.size() - 2] == '_' &&
            (baseId.back() == '1' || baseId.back() == '2')) {
            baseId.resize(baseId.size() - 2);
        }
        const std::string cand1 = "spr_" + baseId;
        const EnemySpriteSpec* s1 = LookupEnemySpec(cand1);
        if (s1 && (s1->mode == 0 || s1->mode == 1)) {
            deathSpriteName = cand1;
            spec = s1;
        } else {
            const std::string cand2 = "spr_" + baseId + "_land";
            const EnemySpriteSpec* s2 = LookupEnemySpec(cand2);
            if (s2 && (s2->mode == 0 || s2->mode == 1)) {
                deathSpriteName = cand2;
                spec = s2;
            }
        }
    }
    if (!spec || (spec->mode != 0 && spec->mode != 1)) {
        return;
    }
    const int mv = static_cast<int>(spec->p1);
    const int at = static_cast<int>(spec->p2);
    const int dt = static_cast<int>(spec->p3);
    if (dt <= 0) {
        return;
    }
    const int startFrame = (spec->mode == 1) ? (4 * (mv + at)) : (2 * (mv + at));
    if (startFrame >= static_cast<int>(spec->totalFrames)) {
        return;
    }
    g_emittedDeathEnemies.insert(e.id);
    DyingEnemyVisual vis{};
    vis.sourceId = e.id;
    vis.spriteName = deathSpriteName;
    vis.x = e.x;
    vis.y = e.y;
    vis.gridRow = e.gridRow;
    const float signedScale = (e.drawScaleX < 0.0f) ? std::min(-0.01f, e.drawScaleX)
                                                    : std::max(0.01f, e.drawScaleX);
    vis.scaleY = 1.8f;
    vis.scaleX = vis.scaleY * signedScale;
    vis.startFrame = startFrame;
    vis.frameCount = std::min(dt, static_cast<int>(spec->totalFrames) - startFrame);
    vis.flashSpeed = std::max(1, static_cast<int>(spec->flashSpeed));
    vis.ageTicks = 0;
    vis.alpha = std::clamp(e.drawAlpha, 0.2f, 1.0f);
    if (g_pendingDyingEnemies.size() < 64) {
        g_pendingDyingEnemies.push_back(std::move(vis));
    }
}

} // namespace

void SpawnRowGuardKnockbackVisual(const std::string& spriteName, int frame,
                                  float x, float y, int gridRow, float vx, float vy) {
    if (spriteName.empty() || g_pendingArmorDrops.size() >= 128) {
        return;
    }
    ArmorDropVisual vis{};
    vis.spriteName = spriteName;
    vis.frame = std::max(0, frame);
    vis.x = x;
    vis.y = y;
    vis.vx = vx;
    vis.vy = vy;
    vis.gravity = 0.45f;
    vis.groundY = y + 260.0f;
    vis.angleDeg = 0.0f;
    vis.angularVelDeg = -10.0f;
    vis.alpha = 1.0f;
    vis.scale = 1.8f;
    vis.gridRow = gridRow;
    vis.isShield = false;
    vis.inWater = false;
    vis.landed = false;
    g_pendingArmorDrops.push_back(std::move(vis));
}

namespace SpriteAnimSystem {

namespace {
std::vector<TransientProjectileVisual> g_transientProjectiles;
uint32_t g_nextTransientProjKey = 1;
} // namespace

void ResetBattleState() {
    g_cardAnims.clear();
    g_enemyAnims.clear();
    g_bulletAnims.clear();
    g_bulletTransforms.clear();
    g_ashKilledEnemies.clear();
    g_emittedDeathEnemies.clear();
    g_pendingDyingEnemies.clear();
    g_pendingArmorDrops.clear();
    g_transientProjectiles.clear();
    g_nextTransientProjKey = 1;
}

void NotifyCardAttack(EntityId cardEntityId, int variant) {
    if (cardEntityId == kInvalidEntityId) {
        return;
    }
    CardAnimRuntime& rt = g_cardAnims[cardEntityId];
    rt.playingAttack = true;
    rt.attackVariant = variant;
    rt.attackStep = 0;
    rt.attackSubTick = 0;
}

int GetCardAttackWindupTicks(const CardBase& c) {
    const CardSpriteSpec* spec = ResolveCardSpriteSpec(c);
    if (!spec) {
        return 0;
    }
    if (spec->mode != 0 && spec->mode != 5) {
        return 0;
    }
    const int atkCnt = static_cast<int>(spec->p2);
    if (atkCnt <= 0) {
        return 0;
    }
    const int slowMul = c.isSlowdown ? 2 : 1;
    const int baseFlash =
        (spec->mode == 0 && spec->p3 >= 2) ? static_cast<int>(spec->p3)
                                           : static_cast<int>(spec->flashSpeed);
    return atkCnt * std::max(1, baseFlash * slowMul);
}

bool HasBuiltInWakeAnim(const CardBase& c) {
    if (c.spriteName.find("_sleep") != std::string::npos) {
        return true;
    }
    if (const CardSpriteSpec* spec = LookupCardSpec(c.spriteName)) {
        if (spec->mode == 6) {
            return true;
        }
    }
    return c.cardId == "coffee_pot" ||
           c.cardId == "oden_pot" ||
           c.cardId == "rotating_coffee_pot" ||
           c.cardId == "ice_bucket_bomb" ||
           c.cardId == "kettle_bomb";
}

void NotifyEnemyAshKilled(EntityId enemyEntityId) {
    if (enemyEntityId != kInvalidEntityId) {
        g_ashKilledEnemies.insert(enemyEntityId);
    }
}

void StepBattleAnimations(BattleWorld& world) {
    if (world.IsPaused()) {
        return;
    }

    // 1. Step live cards (and prune stale card entries periodically)
    std::unordered_set<EntityId> liveCardIds;
    liveCardIds.reserve(world.GetCards().size());
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) {
            continue;
        }
        liveCardIds.insert(c->id);
        CardAnimRuntime& rt = g_cardAnims[c->id];
        c->animIndex = static_cast<float>(ComputeCardFrame(*c, rt));
    }
    for (auto it = g_cardAnims.begin(); it != g_cardAnims.end();) {
        if (liveCardIds.count(it->first) == 0) {
            it = g_cardAnims.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Step live enemies & capture dying enemies right before CleanupDeadEntities
    std::unordered_set<EntityId> liveEnemyIds;
    liveEnemyIds.reserve(world.GetEnemies().size());
    for (const auto& up : world.GetEnemies()) {
        EnemyBase* e = up.get();
        if (!e) {
            continue;
        }
        if (!e->alive || e->hp <= 0.0f) {
            if (e->hp <= 0.0f) {
                MaybeCaptureDyingEnemy(*e);
            }
            continue;
        }
        liveEnemyIds.insert(e->id);
        EnemyAnimRuntime& rt = g_enemyAnims[e->id];
        e->animIndex = static_cast<float>(ComputeEnemyFrame(*e, rt));
    }
    for (auto it = g_enemyAnims.begin(); it != g_enemyAnims.end();) {
        if (liveEnemyIds.count(it->first) == 0) {
            it = g_enemyAnims.erase(it);
        } else {
            ++it;
        }
    }
    if (g_ashKilledEnemies.size() > 256) {
        g_ashKilledEnemies.clear();
    }
    if (g_emittedDeathEnemies.size() > 256) {
        g_emittedDeathEnemies.clear();
    }

    // 3. Step live bullets
    std::unordered_set<EntityId> liveBulletIds;
    liveBulletIds.reserve(world.GetBullets().size());
    for (const auto& up : world.GetBullets()) {
        BulletBase* b = up.get();
        if (!b || !b->alive) {
            continue;
        }
        liveBulletIds.insert(b->id);
        BulletAnimRuntime& rt = g_bulletAnims[b->id];
        if (rt.lastSprite != b->spriteName) {
            rt.lastSprite = b->spriteName;
            rt.ticks = 0;
        } else {
            ++rt.ticks;
        }
        const BulletSpriteSpec* spec = LookupBulletSpec(b->spriteName);
        b->animIndex = static_cast<float>(ComputeBulletFrame(spec, rt.ticks));
    }
    for (auto it = g_bulletAnims.begin(); it != g_bulletAnims.end();) {
        if (liveBulletIds.count(it->first) == 0) {
            it = g_bulletAnims.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = g_bulletTransforms.begin(); it != g_bulletTransforms.end();) {
        if (liveBulletIds.count(it->first) == 0) {
            it = g_bulletTransforms.erase(it);
        } else {
            ++it;
        }
    }
}

void DrainNewDyingEnemies(std::vector<DyingEnemyVisual>& out) {
    if (g_pendingDyingEnemies.empty()) {
        return;
    }
    for (auto& d : g_pendingDyingEnemies) {
        out.push_back(std::move(d));
    }
    g_pendingDyingEnemies.clear();
}

void SetBulletVisualTransform(EntityId bulletId, float rotationRad,
                              float scaleX, float scaleY) {
    if (bulletId == kInvalidEntityId) {
        return;
    }
    BulletVisualTransform& xf = g_bulletTransforms[bulletId];
    xf.rotationRad = rotationRad;
    xf.scaleX = scaleX;
    xf.scaleY = scaleY;
}

BulletVisualTransform GetBulletVisualTransform(EntityId bulletId) {
    auto it = g_bulletTransforms.find(bulletId);
    if (it != g_bulletTransforms.end()) {
        return it->second;
    }
    return BulletVisualTransform{};
}

void SpawnArmorDropVisual(const std::string& spriteName, int frame,
                          float x, float y, float groundY, int gridRow,
                          bool isShield, bool inWater,
                          float vx, float vy, float gravity) {
    if (spriteName.empty() || g_pendingArmorDrops.size() >= 128) {
        return;
    }
    ArmorDropVisual vis{};
    vis.spriteName = spriteName;
    vis.frame = std::max(0, frame);
    vis.x = x;
    vis.y = y;
    vis.vx = vx;
    vis.vy = vy;
    vis.gravity = gravity;
    vis.groundY = groundY;
    vis.angleDeg = 0.0f;
    vis.angularVelDeg = isShield ? 5.0f : -5.0f;
    vis.alpha = 1.0f;
    vis.scale = 1.8f;
    vis.gridRow = gridRow;
    vis.isShield = isShield;
    vis.inWater = inWater;
    vis.landed = false;
    g_pendingArmorDrops.push_back(std::move(vis));
}

void DrainNewArmorDrops(std::vector<ArmorDropVisual>& outList) {
    if (g_pendingArmorDrops.empty()) {
        return;
    }
    for (auto& d : g_pendingArmorDrops) {
        outList.push_back(std::move(d));
    }
    g_pendingArmorDrops.clear();
}

uint32_t AllocTransientProjectileKey() {
    const uint32_t k = g_nextTransientProjKey++;
    if (g_nextTransientProjKey == 0) {
        g_nextTransientProjKey = 1;
    }
    return k;
}

void ClearTransientProjectiles() {
    g_transientProjectiles.clear();
}

void SubmitTransientProjectile(const TransientProjectileVisual& vis) {
    if (vis.spriteName.empty() || vis.alpha <= 0.004f || g_transientProjectiles.size() >= 256) {
        return;
    }
    g_transientProjectiles.push_back(vis);
}

const std::vector<TransientProjectileVisual>& GetTransientProjectiles() {
    return g_transientProjectiles;
}

int ComputeRowGuardFrame(const std::string& spriteName, bool isCrab, int stateInt,
                         int timer, int totalFrames) {
    if (totalFrames <= 1) {
        return 0;
    }
    // Bull firework extra row guards have single-band 8-frame charge sprites.
    if (spriteName.find("bull_firework") != std::string::npos || totalFrames <= 10) {
        return std::clamp((std::max(0, timer) / 4) % totalFrames, 0, totalFrames - 1);
    }
    // Upstream obj_cat (10 + 4 + 8 = 22) and spr_crab (8 + 6 + 9 = 23):
    const int idleCnt = isCrab ? 8 : 10;
    const int awakeCnt = isCrab ? 6 : 4;
    const int attackCnt = isCrab ? 9 : 8;
    const int t = std::max(0, timer);
    int frame = 0;
    if (stateInt == 0) { // Idle
        frame = (t / 6) % idleCnt;
    } else if (stateInt == 1) { // Awake
        frame = idleCnt + ((t / 6) % awakeCnt);
    } else { // Attack (flash_speed = 4 in upstream obj_cat/Step_0.gml:40)
        frame = idleCnt + awakeCnt + ((t / 4) % attackCnt);
    }
    return std::clamp(frame, 0, totalFrames - 1);
}

} // namespace SpriteAnimSystem
} // namespace fvm
