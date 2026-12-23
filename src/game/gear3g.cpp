// MH3G Exclusive Gear (a mod, mods.h): 47 armor pieces of the Japanese game (MH3G HD) that the Western game still holds -
// stats and models - but hides: no recipe, "DUMMY" for a name, and Leather in their place wherever they show. US and
// EU game (the EU one runs the US code on the same tables); the JP build has them, so it has no such mod.
//
// Three parts:
//   - The patch set "gear3g" (config/patches/gear3g.txt, written by the workspace's build/3g_gear/build_pack.py from
//     the two games' executables; patch_runtime.h switches it):
//       data: the 47 Smithy recipes. Western stub = 1 x item 214, flags 0; Japanese = a ticket + 3 materials, flags
//       0x02000000 (tables at 0x1022C274 by equipment type; a record = u16 0, u16 id, 4 x (u16 item, u16 count), u32).
//       code: checks only the Western game has, for the models pl064, pl200-206 and pl208 or the pieces' ids -
//         FUN_028475F8 (0x028476D4) and FUN_02874398 armorUpdate? (0x0287444C / 0x02874450): a part asked for with
//         such a model gets model 1. armorUpdate also hands the number on in r5 to the loader (0x02848658), so its
//         `li r5, 1` goes as well as its store: without that the piece is right everywhere but on the hunter.
//         FUN_0221EDD8 (0x0221EEDC, by equipment type): the Smithy's preview entry gets id 1. Armor types only; the
//         weapon cases stay here.
//   - Weapons (GS 131 / 132, Hammer 133, LS 113 / 114, DB 123 / 124): their five model files are only in the Japanese
//     game, so they have a patch set of their own, "gear3g_weapons", on only while find_gear3g_weapons has the files:
//     the recipes the West blanked (GS 132 and DB 124 are upgrades of 131 and 123), the id guard's weapon cases, and
//     FUN_028464B0's swap of those models for iron's (it writes id 1 into the hunter's weapon entry). Their sounds are
//     in every version.
//   - Texts: names and descriptions (sID::getText?, text_trace.h) in place of "DUMMY", for the pieces and their
//     tickets. Our own English, in every language of the game.
//   - Tickets: gear3g_quests makes the quests that reward them out of the player's own quest files (never shipped
//     here), for the DLC screen's Official list (dlc_content.cpp). The Western files still hold three of the Japanese
//     quests whole, only named DUMMY, and MonHun Club's as "Flooded Forest Free-for-all" (its ticket is "Captain's
//     IOU" in the West). The other three became Western quests with another reward: a copy of each gets a number of
//     its own and the ticket back as its first and last main reward.
//
// MH3G Weapon Looks (a mod of its own, off by default): 21 more weapon records are the same in both games but for the
// model number (byte 1): the West gave those weapons its own looks (models 100 and up) and names (FUN_0213DB30 sends
// their ids, "DUMMY", to entries at the end of the table). The patch set "gear3g_looks" puts the Japanese numbers back
// and kLookTexts the Japanese names, in our own English. The 16 model files are only in the Japanese game: without all of
// them the mod stays off (set_mod_files_missing). Every player's game looks up the model by weapon id, so others see
// their own version.
#include "gear3g.h"

#if !MH3U_JP

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <system_error>

#include "event_quest_fix.h"
#include "mods.h"
#include "patch_runtime.h"
#include "patch_set.h"
#include "text_trace.h"

namespace mh3u::game {
namespace {

// text groups (the path table at 0x1001FDAC): names and descriptions
constexpr uint32_t kItem = 0x04, kItemDetail = 0x05;
constexpr uint32_t kHead = 0x14, kChest = 0x15, kArms = 0x16, kWaist = 0x17, kLegs = 0x18;
constexpr uint32_t kGearDetail = 0x12;  // an armor or weapon name group + this = its description group

struct Text {
    uint32_t group, id;
    const char *name, *detail;
};
constexpr Text kTexts[] = {
    // tickets
    {kItem, 1097, "Pirate J Ticket", "Proof of clearing a JUMP quest.\r\nA skull and a curious recipe\r\nare engraved on it..."},
    {kItem, 1098, "Armed Invitation", "Sent only to hunters allowed\r\ninto the Armed Front. An armor\r\nrecipe is engraved on it."},
    {kItem, 1435, "Legend J Ticket", "Proof of mastering JUMP quests.\r\nBears the captain of the pirates\r\nwho conquered the seven seas."},
    {kItem, 1438, "Studio G Pass", "A yearly pass to the studios.\r\nDoubles as a permit to forge a\r\nspecial set of armor."},
    {kItem, 1441, "Training Corps Pass", "Admits its owner to the Training\r\nCorps. Given to those with the\r\ncourage to face the Titans."},
    {kItem, 1442, "Keronian's Soul", "A black belt said to be a red\r\ninvader's. In the buckle, there\r\nis a photo of a certain girl..."},
    // Captain J (Legend J Ticket)
    {kHead, 356, "Captain J Hat", "Headgear of a pirate who ruled\r\nthe seven seas. Peerless courage,\r\nsworn to the skull's honor."},
    {kHead, 357, "Captain J Roger", "Headgear of a pirate who ruled\r\nthe seven seas. It led the way\r\nthrough storms to a new world."},
    {kChest, 356, "Captain J Suit", "Mail of a pirate who ruled the\r\nseven seas. Trust in friends\r\ngave its owner strength."},
    {kChest, 357, "Captain J Vest", "Mail of a pirate who ruled the\r\nseven seas. It carries others'\r\nhopes and the will to win."},
    {kArms, 347, "Captain J Gloves", "Armguards of a pirate who ruled\r\nthe seven seas. They seized the\r\nworld and sowed hope."},
    {kArms, 348, "Captain J Cuffs", "Armguards of a pirate who ruled\r\nthe seven seas. No evil thrives\r\nwithin their reach."},
    {kWaist, 351, "Captain J Coil", "Waist armor of a pirate who ruled\r\nthe seven seas and rose to the\r\ntop in a clash of titans."},
    {kWaist, 352, "Captain J Skirt", "Waist armor of a pirate who ruled\r\nthe seven seas. A proud soul that\r\nstands by friends lives on in it."},
    {kLegs, 355, "Captain J Boots", "Leg armor of a pirate who ruled\r\nthe seven seas. Their trail in\r\nunknown lands became history."},
    {kLegs, 356, "Captain J Pants", "Leg armor of a pirate who ruled\r\nthe seven seas. One free step\r\nbegins an untold adventure."},
    // Blue Star (Studio G Pass)
    {kHead, 360, "Blue Star Lobos", "Headgear worn by a studio star.\r\nA charming hat that invites\r\neveryone into a world of dreams."},
    {kHead, 361, "Blue Star Hat", "Headgear worn by a studio star.\r\nIt sparkles as if plucked right\r\nout of the galaxy."},
    {kChest, 360, "Blue Star Suit", "Mail worn by a studio star. It\r\ngives you the nerve to stand up\r\nto even a giant shark."},
    {kChest, 361, "Blue Star Vest", "Mail worn by a studio star. With\r\nwisdom, courage and a heart that\r\nwon't quit, the future is yours."},
    {kArms, 351, "Blue Star Arms", "Armguards worn by a studio star.\r\nThey ward off any threat and lend\r\nyou the strength to save friends."},
    {kArms, 352, "Blue Star Cuffs", "Armguards worn by a studio star.\r\nThey lend you the strength to\r\nhelp others and do good."},
    {kWaist, 355, "Blue Star Coil", "Waist armor worn by a studio\r\nstar. Its conviction holds even\r\nwith flames on every side."},
    {kWaist, 356, "Blue Star Coat", "Waist armor worn by a studio\r\nstar. Its will does not falter\r\nbefore the king of a lost age."},
    {kLegs, 359, "Blue Star Boots", "Leg armor worn by a studio star.\r\nBoots that let you move as\r\nswiftly as a panther."},
    {kLegs, 360, "Blue Star Feet", "Leg armor worn by a studio star.\r\nEach step brings the glow of\r\ndreams to the dark of night."},
    // Buccaneer J (Pirate J Ticket)
    {kHead, 364, "Buccaneer J Hat", "Headgear of a legendary pirate.\r\nWhoever wears this hat is said\r\nto unite the seven seas."},
    {kHead, 365, "Buccaneer J Roger", "Headgear of a legendary pirate.\r\nA new age swells like a wave and\r\ndraws in the whole world."},
    {kChest, 364, "Buccaneer J Suit", "Mail of a legendary pirate. The\r\ngold skull on its left shoulder\r\npoints to a vast treasure."},
    {kChest, 365, "Buccaneer J Jacket", "Mail of a legendary pirate. Only\r\nthose strong enough to bear that\r\nname may put it on."},
    {kArms, 355, "Buccaneer J Gloves", "Armguards of a legendary pirate.\r\nHands that seize glory, riches\r\nand the trust of friends."},
    {kArms, 356, "Buccaneer J Cuffs", "Armguards of a legendary pirate.\r\nEven with all else lost, friends\r\nwere still within reach."},
    {kWaist, 359, "Buccaneer J Coil", "Waist armor of a legendary\r\npirate, scarred by a fierce duel\r\nwith a respected rival."},
    {kWaist, 360, "Buccaneer J Skirt", "Waist armor of a legendary\r\npirate. Its pride stays whole in\r\nthe roughest of seas."},
    {kLegs, 363, "Buccaneer J Boots", "Leg armor of a legendary pirate.\r\nYou can feel the spirit that\r\ncrossed all seven seas."},
    {kLegs, 364, "Buccaneer J Pants", "Leg armor of a legendary pirate.\r\nOnly for those who set out after\r\na dream without end."},
    // Booyah, Armed Front (Armed Invitation)
    {kChest, 368, "Booyah Jacket", "A legendary jacket with a burning\r\nsoul. Its strength makes others\r\ntrust you with their back."},
    {kChest, 369, "Booyah Jumper", "A legendary jumper with a burning\r\nsoul. Its free strength bows to\r\nnothing and no one."},
    {kWaist, 363, "Booyah Belt", "A belt with the legendary buckle\r\nhanded down among the strongest\r\nand the best."},
    {kWaist, 364, "Booyah Buckle", "The legendary buckle handed down\r\namong the strongest and the best.\r\nIts shine never fades."},
    {kLegs, 367, "Booyah Jeans", "Legendary jeans marked by many a\r\nbrawl, and tough enough to last\r\nthrough many more."},
    {kLegs, 368, "Booyah Denim", "Legendary denim marked by many a\r\nbrawl. You move as lightly as if\r\nyou had wings."},
    {kChest, 372, "Armed Front Jacket", "The crow with a skull on its back\r\ngoes to the hunt with a blade in\r\nits heart. For the Armed Front..."},
    {kChest, 373, "Armed Front Riders", "The crow with a skull on its back\r\ngoes to the hunt with a will like\r\na bullet. For the Armed Front..."},
    // MonHun Club (Captain's IOU)
    {kChest, 370, "MonHun Club Jacket", "The jacket of a club for those\r\nwho love to hunt. Proof that you\r\nare one of its members."},
    {kChest, 371, "MonHun Club Jersey", "The jersey of a club for those\r\nwho love to hunt. Proof that you\r\nare one of its members."},
    // Training Corps (Training Corps Pass)
    {kChest, 378, "Training Corps Suit", "Mail issued to the Training\r\nCorps. It shows that its wearer's\r\nheart is given to the cause."},
    {kChest, 379, "Training Corps Coat", "Mail issued to the Training\r\nCorps. Those who bear the crest\r\nstake their life on their duty."},
    {kWaist, 369, "Maneuver Gear Belt", "A device with a special mechanism\r\nthat lets its user move in three\r\ndimensions. Worn at the waist."},
    {kWaist, 370, "Maneuver Gear Band", "Made for moving in three\r\ndimensions, and so as light as\r\ncan be. Worn at the waist."},
    {kLegs, 375, "Training Corps Boots", "Leg armor issued to the Training\r\nCorps. Tough enough to take the\r\nstrain of maneuver gear."},
    {kLegs, 376, "Training Corps Pants", "Leg armor issued to the Training\r\nCorps. Supple, for good balance\r\nwhile using maneuver gear."},
    // Giroro (4 x Keronian's Soul)
    {kHead, 368, "Giroro Mask", "Hard-boiled headgear that makes\r\nyou the image of Cpl. Giroro.\r\nNow you're a real soldier too!"},
};
constexpr uint32_t kGs = 0x08, kHammer = 0x0A, kLs = 0x0B, kDb = 0x11;
constexpr Text kWeaponTexts[] = {
    {kItem, 1428, "Sword Saint's Scroll", "Secrets of the greatest swordsman\r\nof all. Describes a holy sword\r\nand a cursed one, with drawings."},
    {kItem, 1432, "Proof of the Mightiest", "A cloth burnt with a demon's\r\nface. Proof of strength left by\r\nthe mightiest man on Earth."},
    {kItem, 1437, "Studio Pass", "A one-day pass to the studios.\r\nDoubles as a permit to forge a\r\nspecial long sword."},
    {kGs, 131, "Houma no Tsurugi", "A sword that seals vast magic.\r\nSwung with all your might, its\r\npower rises off it like a haze."},
    {kGs, 132, "Tenma no Tsurugi", "A battle maiden's sword, full of\r\na hero's magic. Two hearts that\r\ncare give it boundless power."},
    {kHammer, 133, "Demon's Visage", "A freak with the genes of Earth's\r\nmightiest being. With its red\r\nhair on end, is it a weapon?"},
    {kLs, 113, "Overlord Sword", "The holy sword of legend that\r\nsealed Orochi. It shows its true\r\nform at its user's fiercest."},
    {kLs, 114, "Starlight Gate", "A blade that opens the story you\r\ndreamed of. Its blue arc is told\r\nof across the endless galaxy."},
    {kDb, 123, "Pirate J Edge", "Twin blades of the pirate who\r\nunited the seven seas. The gold\r\nskull's glare steals the soul."},
    {kDb, 124, "Buccaneer J Edge", "Twin blades of the pirate who\r\nunited the seven seas. The gold\r\nskull's glare steals the soul."},
};

// MH3G Weapon Looks: the Japanese names (GS, SnS, Hammer, LS, Switch Axe, Lance, Gunlance, DB, Hunting Horn). Gunlances 110
// and 112 are unused records in both games: they get the model like the rest, but have no name in either.
constexpr uint32_t kSns = 0x09, kAxe = 0x0C, kLance = 0x0D, kGl = 0x10, kHorn = 0x13;
constexpr Text kLookTexts[] = {
    {kGs, 133, "True Roaring Cleaver", "The ultimate sword. It rends the\r\nsky, splits the earth and cuts\r\nroars short. All dragons bow."},
    {kGs, 134, "Captain J Blade", "A sword that seals the power of\r\na legendary pirate. Ambition is\r\nset free as its left eye glows."},
    {kGs, 135, "Outlaw's Last Stand", "Carved with the life of a man who\r\nkept his honor even in death. Its\r\nscars are a mark of pride."},
    {kSns, 140, "Thunder Corodrite", "Seals the power of a dragon. Its\r\nshining gold whiskers are said to\r\ncall sky-splitting thunder."},
    {kHammer, 134, "Crazy D", "Power: A        Speed: A\r\nRange: D        Stamina: B\r\nPrecision: B    Potential: C"},
    {kLance, 144, "Brain Fox", "Prototype of a new weapon being\r\nmade in a distant land. It is not\r\nfinished, so it is a Lance."},
    {kLance, 145, "Hundred Foxes", "A special unit's prototype from a\r\ndistant land. It is not finished,\r\nso it is used as a Lance."},
    {kLs, 110, "Tessaiga", "A mystic great blade said to fell\r\na hundred monsters in one swing.\r\nA strange crest marks its edge."},
    {kLs, 111, "Tessaiga D", "A mystic great blade said to fell\r\na hundred monsters in one swing.\r\nA strange crest marks its edge."},
    {kLs, 112, "Lightning Works", "An amber blade from a workshop\r\nabroad. It binds a thousand bolts\r\nand makes lightning its edge."},
    {kAxe, 112, "Pirate J Axe", "Flag of the pirate who united the\r\nseven seas. A soul sleeps in the\r\nleft eye of this proud axe."},
    {kAxe, 113, "Slash Fox", "A magazine's special order. Turns\r\nfreely from sword to axe, with a\r\nnoble golden fox in relief."},
    {kGl, 109, "Silver Crown", "A magazine's special order. Its\r\nshining silver blade is cold and\r\nsharp, and closes in on a story."},
    {kGl, 111, "Gold Crown", "A magazine's special order. Its\r\nshining gold blade brings the\r\nlatest news like a lightning bolt."},
    {kGl, 113, "Platinum Crown", "A magazine's special order. Its\r\nwhite blade twinkles like a star\r\nand looks to the future."},
    {kGl, 114, "Voltic Works", "A forked Gunlance from a workshop\r\nabroad. Each swing is a thousand\r\nbolts, a rain of lightning."},
    {kDb, 125, "Ultrahard Blades", "Keen and tough twin blades forged\r\nfrom ultrahard steel. Perfect for\r\ncutting down giant creatures."},
    {kHorn, 100, "Blitz Works", "A most unusual horn from a\r\nworkshop abroad. Its eerie tones\r\nstrike the heart like lightning."},
    {kHorn, 101, "Giga Blitz Works", "A most unusual horn from a\r\nworkshop abroad. Its eerie tones\r\nstrike the heart like lightning."},
};

PatchRuntime g_runtime, g_weapons, g_looks;
std::atomic<uint32_t> g_looks_switched{0};
bool g_weapon_files = false;

template <size_t N>
void set_texts(const Text (&texts)[N], bool on) {
    for (const Text& t : texts) {
        const uint32_t detail = t.group == kItem ? kItemDetail : t.group + kGearDetail;
        if (on) {
            set_text(t.group, t.id, t.name);
            set_text(detail, t.id, t.detail);
        } else {
            clear_text(t.group, t.id);
            clear_text(detail, t.id);
        }
    }
}

// ---- the ticket quests ---------------------------------------------------------------------------------------------
struct QuestSource {
    uint32_t from, id;     // the game's own quest file; its number here
    uint16_t ticket;       // 0 = the file rewards it already
    QuestText text;        // all null = event_quest_fix.cpp's text for the number, or else the file's own
    bool weapon = false;   // for a weapon: only with the weapons' files
};
constexpr const char* kFailure = "Reward hits 0, or time\r\nexpires.";
constexpr QuestSource kQuests[] = {
    {20204, 20204, 0, {}},  // Pirate J Ticket
    {20208, 20208, 0, {}},  // Armed Invitation
    {20209, 20209, 0, {}},  // Captain's IOU
    {20305, 20305, 0, {}},  // Studio G Pass
    {20206, 20206, 0, {}, true},  // Sword Saint's Scroll
    {20207, 20207, 0, {}, true},  // Proof of the Mightiest
    {20304, 20304, 0, {}, true},  // Studio Pass
    {20302, 20330, 1435,
     {"JUMP: Hellgate's Keeper", "Hunt a Stygian Zinogre", "", kFailure, "One-Eyed Blackbeard",
      "Now and then nature makes a\r\nbeast beyond the limits of its\r\nkind, like that dark Zinogre\r\nthey found at the volcano. It's\r\noff the charts in every way...\r\nCare to take it on?"}},
    {20309, 20331, 1441,
     {"Attack on Titan: Day Off", "Hunt a Rust Duramboros", "", kFailure, "Girl with a Big Appetite",
      "My first time in the desert, and\r\nit's so full of life! The liver\r\nof that sand-swimming fish was\r\ndivine. Next, I'd like a taste\r\nof the mountain-sized one. I\r\nhear its hump is a delicacy."}},
    {20310, 20332, 1442,
     {"Sgt. Frog: Invasion Plan", "Hunt 2 Green Plesioth", "", kFailure, "Keronians in Hiding",
      "We must clear out any beast that\r\ncould hinder our invasion! Get\r\nthem while small, and they're\r\nnothing to fear. No need for my\r\nplatoon to march out: I leave\r\nthis one to you hunters!"}},
};

uint32_t le(const std::vector<uint8_t>& d, size_t o, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint32_t{d[o + static_cast<size_t>(i)]} << 8 * i;
    return v;
}
void put(std::vector<uint8_t>& d, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) d.push_back(static_cast<uint8_t>(v >> 8 * i));
}

// A Western record (rQuestData::vf10's order, see dlc_content.cpp read_quest) with other texts, number and ticket;
// empty if `d` isn't one
std::vector<uint8_t> remake(const std::vector<uint8_t>& d, const QuestSource& q, const QuestText* text) {
    constexpr size_t kLangs = 5, kGap[6] = {2, 2, 2, 6, 0, 0};  // the bytes after each group of five strings
    constexpr size_t kToRewards = 2 + 8 + 5 * 11 + 6, kSlots = 32;
    if (d.size() < 8 || std::memcmp(d.data(), "QTDS", 4) != 0 || le(d, 4, 4) != kLangs) return {};
    std::vector<uint8_t> out(d.begin(), d.begin() + 8);
    size_t o = 8;
    for (size_t f = 0; f < 6; ++f) {
        for (size_t lang = 0; lang < kLangs; ++lang) {
            if (o + 4 > d.size()) return {};
            const size_t n = le(d, o, 4);
            if (n > 0x1000 || o + 4 + n > d.size()) return {};
            if (text) {
                const std::string s = (*text)[f];
                put(out, static_cast<uint32_t>(s.size()), 4);
                out.insert(out.end(), s.begin(), s.end());
            } else {
                out.insert(out.end(), d.begin() + static_cast<ptrdiff_t>(o), d.begin() + static_cast<ptrdiff_t>(o + 4 + n));
            }
            o += 4 + n;
        }
        if (o + kGap[f] > d.size()) return {};
        if (f == 0) put(out, q.id, 2);  // the quest number
        else out.insert(out.end(), d.begin() + static_cast<ptrdiff_t>(o), d.begin() + static_cast<ptrdiff_t>(o + kGap[f]));
        o += kGap[f];
    }
    if (o + kToRewards + kSlots * 8 > d.size()) return {};
    const size_t rewards = out.size() + kToRewards;
    out.insert(out.end(), d.begin() + static_cast<ptrdiff_t>(o), d.end());
    if (q.ticket) {
        // the main table = every other 4-byte slot (u16 item, u8 count, u8 chance; chance 0 = always, the rest add up to
        // 100): the ticket always as the first reward and once more by chance as the last, as in the Japanese quest
        size_t last = 0;
        while (last + 1 < kSlots && le(out, rewards + 8 * (last + 1), 2)) ++last;
        const auto slot = [&](size_t i, uint8_t chance) {
            uint8_t* p = out.data() + rewards + 8 * i;
            p[0] = static_cast<uint8_t>(q.ticket), p[1] = static_cast<uint8_t>(q.ticket >> 8), p[2] = 1, p[3] = chance;
        };
        if (!last) return {};
        const uint8_t freed = out[rewards + 3];  // the first slot's chance, when it was not a sure reward
        slot(last, static_cast<uint8_t>(out[rewards + 8 * last + 3] + freed));
        slot(0, 0);
    }
    return out;
}

}  // namespace

std::vector<Gear3gQuest> gear3g_quests(const std::function<std::vector<uint8_t>(const std::string& path)>& read) {
    std::vector<Gear3gQuest> out;
    for (const QuestSource& q : kQuests) {
        if (q.weapon && !gear3g_weapons()) continue;
        const std::vector<uint8_t> d = read("/vol/content/nativeCafe/quest/us/q_" + std::to_string(q.from) + ".quest");
        const QuestText* text = q.text[0] ? &q.text : jp_quest_text(q.id);
        Gear3gQuest g{q.id, remake(d, q, text)};
        if (g.data.empty()) std::printf("gear3g: no quest %u (from q_%u.quest, %zu bytes)\n", q.id, q.from, d.size());
        else out.push_back(std::move(g));
    }
    return out;
}

void set_gear3g_active(bool on) {
    if (!g_runtime.initialized() || g_runtime.active() == on) return;
    g_runtime.set_active(on);
    set_texts(kTexts, on);
    const bool weapons = g_weapon_files && g_weapons.initialized();
    if (weapons) {
        g_weapons.set_active(on);
        set_texts(kWeaponTexts, on);
    }
    std::printf("gear3g: %s%s\n", on ? "on" : "off", weapons ? ", with the weapons" : "");
}

bool gear3g_weapons() { return g_weapons.initialized() && g_weapons.active(); }

namespace {
// The first of the two folders for them that has all of `files` (under nativeCafe/arc/weapon/mod), or none
std::filesystem::path find_models(const std::filesystem::path& mods_dir, std::initializer_list<const char*> files, const char* what) {
    for (const std::filesystem::path& dir : {mods_dir / "MH3U_ExclusiveGear" / "content", mods_dir / "content"}) {
        size_t found = 0;
        for (const char* f : files) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(dir / "nativeCafe" / "arc" / "weapon" / "mod" / f, ec)) ++found;
        }
        if (found == files.size()) return dir;
        if (found) std::printf("gear3g: only %zu of the %zu %s files in %s: not used\n", found, files.size(), what, dir.string().c_str());
    }
    return {};
}
}  // namespace

std::filesystem::path find_gear3g_weapons(const std::filesystem::path& mods_dir) {
    return find_models(mods_dir, {"w00/w00_55.arc", "w02/w02_51.arc", "w07/w07_46.arc", "w07/w07_47.arc", "w11/w11_51.arc"}, "weapon");
}

std::filesystem::path find_gear3g_looks(const std::filesystem::path& mods_dir) {
    return find_models(mods_dir, {"w00/w00_56.arc", "w00/w00_57.arc", "w00/w00_58.arc", "w01/w01_53.arc", "w02/w02_52.arc",
                                  "w03/w03_23.arc", "w07/w07_08.arc", "w07/w07_09.arc", "w08/w08_11.arc", "w08/w08_41.arc",
                                  "w09/w09_43.arc", "w09/w09_44.arc", "w09/w09_45.arc", "w09/w09_46.arc", "w11/w11_52.arc",
                                  "w12/w12_38.arc"}, "weapon look");
}

bool gear3g_look_weapon(uint8_t type, uint16_t id) {
    switch (type) {  // the ids of config/patches/gear3g_looks.txt
        case 7: return id >= 133 && id <= 135;
        case 8: return id == 140;
        case 9: return id == 134;
        case 10: return id == 144 || id == 145;
        case 14: return id >= 110 && id <= 112;
        case 15: return id == 112 || id == 113;
        case 16: return id >= 109 && id <= 114;
        case 18: return id == 125;
        case 19: return id == 100 || id == 101;
        default: return false;
    }
}

uint32_t gear3g_looks_switched() { return g_looks_switched.load(); }

void set_gear3g_looks_active(bool on) {
    if (!g_looks.initialized() || g_looks.active() == on) return;
    g_looks.set_active(on);
    set_texts(kLookTexts, on);
    g_looks_switched.fetch_add(1);
    std::printf("gear3g: weapon looks %s\n", on ? "on" : "off");
}

void register_gear3g(core::GuestMemory& mem, bool weapon_files) {
    g_weapon_files = weapon_files && g_weapons.init(ppc::find_patch_set("gear3g_weapons"), mem);
    if (!g_runtime.init(ppc::find_patch_set("gear3g"), mem)) return;
    set_gear3g_active(mod_enabled(Mod::ExclusiveGear));
    if (g_looks.init(ppc::find_patch_set("gear3g_looks"), mem)) set_gear3g_looks_active(mod_enabled(Mod::WeaponLooks));
}

}  // namespace mh3u::game

#endif  // !MH3U_JP
