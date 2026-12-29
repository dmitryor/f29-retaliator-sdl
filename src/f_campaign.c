// f_campaign.c: The campaign's pages and their texts: choosing a mission, the
// top secret briefings, promotion, the war update, choosing a base, the pilot's
// log, and the pages that close a campaign. The rules are in c_campaign.c.

#include "c_campaign.h"
#include "c_pilot.h"
#include "retal.h"
#include "m_segments.h"
#include "m_sfx.h"
#include "m_script.h"
#include "f_menu.h"
#include "f_local.h"
#include "f_pilot.h"
#include "i_dos.h"
#include "i_input.h"
#include "resource.h"
#include "v_palette.h"
#include "v_text.h"
#include "v_video.h"
#include "s_sortie.h"

// The two maps of a theatre, the small one of the war update and the large one
// of the base page: where they are in segment 7, and where they go on the page.
enum {
  kWarUpdateMapBackdropOffset = 0x4880,
  kWarUpdateMapWidthGroups = 8,
  kWarUpdateMapRows = 64,
  kWarUpdateMapScreenY = 16,
  kWarUpdateMapScreenX = 16,
  kBaseMapSourceOffset = 0,
  kBaseMapScreenY = 16,
  kBaseMapScreenX = 16,
  kBaseMapWidthGroups = 16,
  kBaseMapRows = 128
};

// The medals, from award bit 0 to bit 5.
static const uint8_t MedalNamesPool[] =
    "PURPLE HEAR\xd4" "AIRMANS MEDA\xcc" "DISTINGUISHED FLYING CROS\xd3"
    "SILVER STA\xd2" "AIRFORCE MEDA\xcc" "MEDAL OF HONOU\xd2";

// The bases of each theatre, with the key that selects each. The byte 0x0f
// after "1:" moves the pen on, because a '1' is narrower than the other digits.
// Each needs its ':', which the caption before a mission looks for
// (SkipGlyphsThroughColon, f_menu.c).
static const uint8_t TheatreBaseNamesArizona[] =
    "1:\x0fPHILSVILL\xc5" "2:GROOM LAK\xc5" "3:MONUMENT VALLE\xd9";

static const uint8_t TheatreBaseNamesPacific[] =
    "1:\x0fUSAF ST. MARTIN\xd3" "2:ZAHAT\xc9";

static const uint8_t TheatreBaseNamesMiddleEast[] =
    "1:\x0fRUSHTI\xc5" "2:TER-HAD-A-DA\xc4" "3:TELE-VON AIR BAS\xc5"
    "4:SIDA\xce";

static const uint8_t TheatreBaseNamesEurope[] =
    "1:\x0fUSAF RAMSTEI\xce" "2:RAF BINDE\xd2" "3:LEIPE\xce" "4:BRESDE\xce"
    "5:TRANEVOR\xc1";

// asm: GetBaseMetaPtr 7129..747b
const uint8_t *const TheatreBaseNamesPool[kCampaignTheatreCount] = {
    TheatreBaseNamesArizona, TheatreBaseNamesPacific,
    TheatreBaseNamesMiddleEast, TheatreBaseNamesEurope};

// The descriptions of the bases, in the same order. The word UNSELECTABLE in
// them is only text. What decides is BaseUnselectableMaskTable (c_campaign.c),
// so change both.
static const uint8_t ArizonaBaseDescPool[] =
    "DISUSED USAF AIRBASE" TEXT_VM_NEWLINE "USED FOR" TEXT_VM_NEWLINE
    "TARGET PRACTICE" "\xee" /* UNSELECTABLE */ "SMALL REGIONAL"
    TEXT_VM_NEWLINE "USAF AIRSTRIP\xae" "MAIN TEST CENTRE FOR" TEXT_VM_NEWLINE
    "NEW FIGHTERS AND " TEXT_VM_THE TEXT_VM_NEWLINE "MAIN NORTH AMERICAN"
    TEXT_VM_NEWLINE "USAF COMMAND CENTRE\xae";

static const uint8_t PacificBaseDescPool[] =
    "SOLOMOS ISLANDS" TEXT_VM_NEWLINE "LARGEST AIRBASE IN " TEXT_VM_THE
    TEXT_VM_NEWLINE "SOUTH PACIFIC\xae" "FORMER WW2 STRIP" TEXT_VM_NEWLINE
    "REBUILT AS" TEXT_VM_NEWLINE "AN ENEMY AIRBASE" "\xee" /* UNSELECTABLE */;

static const uint8_t MiddleEastBaseDescPool[] =
    "REGIONAL AIRFORCE BASE" TEXT_VM_NEWLINE "FOR " TEXT_VM_THE
    "CHEL HA AVIR\xae" "MAJOR INTERNATIONAL" TEXT_VM_NEWLINE
    "AIRPORT USED AS MAIN" TEXT_VM_NEWLINE "ENEMY AIRFORCE" TEXT_VM_NEWLINE
    "COMMAND CENTRE" "\xee" /* UNSELECTABLE */ "LARGEST FRIENDLY BASE."
    TEXT_VM_NEWLINE "VULNERABLE TO" TEXT_VM_NEWLINE "AERIAL ATTACK\xae"
    "CODE NAME CHARLIE." TEXT_VM_NEWLINE "LARGE ENEMY AIRBASE"
    "\xee" /* UNSELECTABLE */;

static const uint8_t EuropeBaseDescPool[] =
    "LARGEST AND MOST" TEXT_VM_NEWLINE "VULNERABLE NATO" TEXT_VM_NEWLINE
    "AIRBASE IN EUROPE\xae" "MAJOR NATO AIRFIELD\xae" "INTERNATIONAL AIRPORT"
    TEXT_VM_NEWLINE "AND ALSO " TEXT_VM_THE "LARGEST" TEXT_VM_NEWLINE
    "ENEMY AIRBASE" "\xee" /* UNSELECTABLE */ "NEWLY CONSTRUCTED"
    TEXT_VM_NEWLINE "ENEMY AIRBASE" "\xee" /* UNSELECTABLE */ "MAJOR ENEMY"
    TEXT_VM_NEWLINE "AIRFORCE BASE" "\xee" /* UNSELECTABLE */;

// asm: GetBaseMetaPtr 7129..747b
static const uint8_t *const TheatreBaseDescPtrTable[kCampaignTheatreCount] = {
    ArizonaBaseDescPool, PacificBaseDescPool, MiddleEastBaseDescPool,
    EuropeBaseDescPool};

// The code names of missions 1 to 97.
const uint8_t MissionCodenamePool[] =
    "MIG CA\xd0" "BOMB CA\xd0" "INTERCEP\xd4" "TOM CA\xd4" "AGGRESSO\xd2"
    "FIREHAN\xc4" "IRONHAN\xc4" "BACKBREAKE\xd2" "LIMELIGH\xd4"
    "LINEBACKER II\xc9" "JAWBREAKE\xd2" "FOUR STA\xd2" "BIG EA\xd2"
    "DEEP THROA\xd4" "STRIKE OU\xd4" "TIN CAN ALLE\xd9" "IRO\xce" "TITA\xce"
    "SNAKE EY\xc5" "GRIN\xc4" "LIGHTS OU\xd4" "FLY B\xd9" "OPERATION WOL\xc6"
    "AVENGE\xd2" "OPERATION TBOL\xd4" "OPERATION BEA\xd2" "EXPRES\xd3"
    "UNTOUCHABLE\xd3" "VENU\xd3" "VENUS \xb2" "COUNTE\xd2" "BACKACH\xc5"
    "TRA\xd8" "FLAM\xc5" "BURS\xd4" "MERCUR\xd9" "MAN HUN\xd4" "ON-LIN\xc5"
    "SATUR\xce" "MAR\xd3" "SAVIOU\xd2" "RETALIATO\xd2" "HOUR GLAS\xd3"
    TEXT_VM_TEST_RANGE "\xb1" TEXT_VM_TEST_RANGE "\xb2" TEXT_VM_TEST_RANGE
    "\xb3" TEXT_VM_TEST_RANGE "\xb4" TEXT_VM_TEST_RANGE "\xb5"
    TEXT_VM_TEST_RANGE "\xb6" TEXT_VM_TEST_RANGE "\xb7" TEXT_VM_TEST_RANGE
    "\xb8" TEXT_VM_TEST_RANGE "\xb9" TEXT_VM_TEST_RANGE "1\xb0" "SCRAMBL\xc5"
    "FIREBOL\xd4" "DROP-I\xce" "PLUNG\xc5" "SPLAS\xc8" "WARMU\xd0"
    "DEEP HEA\xd4" "BETA-\xb1" "REVENG\xc5" "AR\xc3" "STRIKE BAC\xcb"
    "STAMP\xd3" "KNOCK-OU\xd4" "FIGHT-BAC\xcb" "HAND SHAK\xc5" "BRAV\xcf"
    "BOGI\xc5" "ALPH\xc1" "FOXSTRIK\xc5" "LIZAR\xc4" "CHARLI\xc5"
    "MOONSTRUC\xcb" "ROGU\xc5" "PINCE\xd2" "TORC\xc8" "CROSSFIR\xc5"
    "MAYDA\xd9" "LOR\xc4" "TORTUR\xc5" "ROME\xcf" "HEA\xd4" "JUN\xcf"
    "WARRIO\xd2" "GOL\xc4" "AJA\xd8" "DAW\xce" "ZEU\xd3" "RE\xc4"
    "STANDSTIL\xcc" "VIC\xc5" "THUNDE\xd2" "ABYS\xd3" "ABYS\xd3" "ABYS\xd3";

// What each row of the mission list starts with, and the line below the list
// when the war may move on.
static const uint8_t MissionRowPrefixChunk[] =
    TEXT_VM_COLUMN("\x2c") TEXT_VM_MISSION "\xa0";

static const uint8_t OrNextDayFooterChunk[] =
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_COLUMN("\x2c")
    "OR \"N\" FOR NEXT DA\xd9";

// The words that differ between the theatres in a top secret briefing. Each
// TEXT_VM_CALL_BX in a briefing takes the next one, so their order must match
// the briefing's.
static const uint8_t TopSecretStrikeEuropeTerms[] =
    "WESTERN EUROP\xc5" "NATO" TEXT_VM_END_NEWLINE "THE PENTAGO\xce" "8H"
    TEXT_VM_END_NEWLINE;

static const uint8_t TopSecretStrikeMiddleEastTerms[] =
    "OUR NATIO\xce" "OUR\xa0" "COMMAND H.\xd1" "B2" TEXT_VM_NEWLINE
    "THIS IS NOT A DRILL!" TEXT_VM_END_NEWLINE;

static const uint8_t TopSecretMissileEuropeTerms[] =
    "IN SECTOR D7, TOWARDS NUEBEN." TEXT_VM_END_NEWLINE "DEFCON 1"
    TEXT_VM_NEWLINE "IS REACHE\xc4";

static const uint8_t TopSecretMissileMiddleEastTerms[] =
    "TOWARDS TEL-A-VON." TEXT_VM_END_NEWLINE "OUR NATION" TEXT_VM_NEWLINE
    "IS DESTROYE\xc4";

// How the war ended in the Pacific and in the Middle East: lost, a cease-fire,
// and won.
static const uint8_t PacificWarOverChunks[] =
    TEXT_VM_THE "COMMANDER IN CHIEF OF USAF SOLOMOS" TEXT_VM_NEWLINE
    "ADMIRAL RHODES, HAS UNCONDITIONALLY" TEXT_VM_NEWLINE
    "SURRENDERED. U.S, BRITISH AND FRENCH" TEXT_VM_NEWLINE "TERRITORY IN "
    TEXT_VM_THE "SOUTH PACIFIC HAS BEEN" TEXT_VM_NEWLINE "HANDED OVER TO "
    TEXT_VM_THE "\xf1" /* ENEMY */ "PEACE TERMS " TEXT_VM_HAVE "BEEN AGREED. "
    TEXT_VM_THE TEXT_VM_ENEMY TEXT_VM_NEWLINE "FLEET HAS AGREED TO "
    TEXT_VM_THE "CEASE-FIRE AND" TEXT_VM_NEWLINE "WITH " TEXT_VM_THE
    "WITHDRAWAL OF THEIR FLEET FROM" TEXT_VM_NEWLINE "U.S WATERS, HOSTILITIES "
    TEXT_VM_HAVE "ENDE\xc4" TEXT_VM_THE "LAST FEW REMAINING SHIPS OF "
    TEXT_VM_THE TEXT_VM_ENEMY TEXT_VM_NEWLINE "FLEET " TEXT_VM_HAVE
    "SURRENDERED TO ADMIRAL" TEXT_VM_NEWLINE "JACKSON OF " TEXT_VM_THE
    "US 7TH PACIFIC FLEET." TEXT_VM_NEWLINE "IN " TEXT_VM_THE "MEANTIME "
    TEXT_VM_THE "WAR CLOUDS " TEXT_VM_HAVE TEXT_VM_NEWLINE
    "STARTED TO GATHER OVER " TEXT_VM_THE "MIDDLE EAS\xd4";

static const uint8_t MiddleEastWarOverChunks[] =
    "DESPITE " TEXT_VM_THE "BRAVE RESISTANCE AGAINST" TEXT_VM_NEWLINE
    "AN OVERWHELMING ENEMY, OUR " TEXT_VM_FORCES TEXT_VM_NEWLINE TEXT_VM_HAVE
    "LAID DOWN ARMS AND OUR GOVERNMENT" TEXT_VM_NEWLINE "HAS ACCEPTED "
    TEXT_VM_THE "TERMS OF SURRENDE\xd2" "A CEASE-FIRE HAS FINALLY BEEN AGREED"
    TEXT_VM_NEWLINE "BETWEEN " TEXT_VM_THE "THREE WARRING FACTIONS AND"
    TEXT_VM_NEWLINE "AS A CONSEQUENCE, ALL " TEXT_VM_THE "BORDERS WILL"
    TEXT_VM_NEWLINE "BE DE-MILITARISE\xc4" TEXT_VM_THE "COMBINED "
    TEXT_VM_FORCES "OF SYRIAS AND EGYPTA" TEXT_VM_NEWLINE TEXT_VM_HAVE
    "FAILED TO CONQUER OUR NATION." TEXT_VM_NEWLINE
    "THANKS MUST GO TO OUR VALIANT ARMED" TEXT_VM_NEWLINE TEXT_VM_FORCES
    "FOR THIS DECISIVE AND HISTORIC" TEXT_VM_NEWLINE "VICTOR\xd9";

// How the war ended in Europe, in the same order. Each has two captions, and
// the second appears a little later.
static const uint8_t EuropeWarEndingCaptionPool[] =
    TEXT_VM_AT("\x60", "\x37") TEXT_VM_THE "WAR IS OVE\xd2"
    TEXT_VM_AT("\x68", "\x34") "MANKIND HAS LOS\xd4" TEXT_VM_AT("\x28", "\x37")
    TEXT_VM_THE "WAR IS OVE\xd2" TEXT_VM_AT("\x30", "\x1c") "PEACE TERMS "
    TEXT_VM_HAVE "BEEN AGREE\xc4" TEXT_VM_AT("\x90", "\x39") TEXT_VM_THE
    "WAR IS WO\xce" TEXT_VM_AT("\x98", "\x4a") "BUT" TEXT_VM_AT("\xa0", "\x34")
    "MANKIND HAS LOS\xd4";

// The date of each phase of a war. Arizona has no war and no dates.
static const uint8_t PacificWarUpdateDates[] =
    TEXT_VM_THURSDAY "22ND FEBRUARY 200\xb1" "TUESDAY 27TH FEBRUARY 200\xb1"
    "WEDNESDAY 7TH MARCH 200\xb1" "FRIDAY 9TH MARCH 200\xb1"
    "SUNDAY 18TH MARCH 200\xb1";

static const uint8_t MiddleEastWarUpdateDates[] =
    "TUESDAY 9" "\xf6" /* TH_JULY_2002 */ "SUNDAY 14" "\xf6" /* TH_JULY_2002 */
    "TUESDAY 16" "\xf6" /* TH_JULY_2002 */ TEXT_VM_THURSDAY "25"
    "\xf6" /* TH_JULY_2002 */ "MONDAY 29" "\xf6" /* TH_JULY_2002 */
    "SATURDAY 3RD AUGUST 200\xb2" TEXT_VM_THURSDAY "15TH AUGUST 200\xb2";

static const uint8_t EuropeWarUpdateDates[] =
    "FRIDAY 13TH SEPTEM" "\xf4" /* BER_2002 */ "SATURDAY 21ST SEPTEM"
    "\xf4" /* BER_2002 */ TEXT_VM_THURSDAY "26TH SEPTEM" "\xf4" /* BER_2002 */
    "WEDNESDAY 2ND OCTO" "\xf4" /* BER_2002 */ "SATURDAY 5TH OCTO"
    "\xf4" /* BER_2002 */ "FRIDAY 11TH OCTO" "\xf4" /* BER_2002 */
    TEXT_VM_THURSDAY "17TH OCTO" "\xf4" /* BER_2002 */;

static const uint8_t *const WarUpdateDatesByTheatre[kCampaignTheatreCount] = {
    0, PacificWarUpdateDates, MiddleEastWarUpdateDates, EuropeWarUpdateDates};

// The news of the war updates. The first text opens the war. After it, the
// Middle East and Europe have eight texts for a front that fell back, eight for
// one that held and eight for one that advanced. There must be exactly eight of
// each (CampaignUpdateWarUpdateVariant, c_campaign.c). The Pacific has one text
// per phase.
static const uint8_t MiddleEastWarUpdateBody[] =
    TEXT_VM_THE "TWO ARAB NATIONS OF SYRIAS AND EYGPTA" TEXT_VM_NEWLINE
    TEXT_VM_HAVE "LAUNCHED A SURPRISE ATTACK ON OUR" TEXT_VM_NEWLINE
    "COUNTRY WITH FIERCE TANK BATTLES IN " TEXT_VM_THE TEXT_VM_NEWLINE
    "SOUTHWEST AND SOUTHEAST. THERE ARE" TEXT_VM_NEWLINE "ALSO THOUSANDS OF "
    TEXT_VM_ENEMY "TROOPS UTILISING" TEXT_VM_NEWLINE "HEAVY AERIAL SUPPORT\xae"
    "OVERWHELMING NUMBERS OF " TEXT_VM_ENEMY "TANKS" TEXT_VM_NEWLINE
    TEXT_VM_HAVE "PUSHED OUR " TEXT_VM_FORCES "BACK" TEXT_VM_NEWLINE
    "SEVERAL MILES\xae" "SYRIAN MOBILE DIVISIONS " TEXT_VM_HAVE "BROKEN"
    TEXT_VM_NEWLINE "THROUGH OUR DEFENCES AND ARE" TEXT_VM_NEWLINE "GAINING"
    TEXT_VM_GROUND " RAPIDLY\xae" "OUR" TEXT_VM_GROUND " " TEXT_VM_FORCES
    TEXT_VM_HAVE "RETREATED\xae" TEXT_VM_THE "ARAB " TEXT_VM_FORCES
    TEXT_VM_HAVE "LAUNCHED AN" TEXT_VM_NEWLINE
    "IMMENSE ATTACK ON KEY FRONT LINE" TEXT_VM_NEWLINE "DEFENCES AND JEWISH "
    TEXT_VM_FORCES TEXT_VM_HAVE TEXT_VM_NEWLINE "BEGUN A FULL RETREAT\xae"
    "FRONT LINE DEFENCES " TEXT_VM_HAVE "BEEN BATTERED" TEXT_VM_NEWLINE
    "BY A SURGE OF " TEXT_VM_ENEMY "FIREPOWER AND " TEXT_VM_HAVE
    TEXT_VM_NEWLINE "BEEN FORCED TO RETREAT\xae" "OUR FRONT LINE DEFENCES "
    TEXT_VM_HAVE "BEEN" TEXT_VM_NEWLINE "SMASHED AS " TEXT_VM_THE TEXT_VM_ENEMY
    "HAS OVERRAN OUR" TEXT_VM_NEWLINE "FORWARD LINE POSITIONS\xae" "IMMENSE "
    TEXT_VM_ENEMY "FIREPOWER HAS OBLITERATED" TEXT_VM_NEWLINE
    "FRONT LINE POSITIONS\xae" "OUR FRONT LINES " TEXT_VM_HAVE
    "BEEN DECIMATED BY" TEXT_VM_NEWLINE TEXT_VM_THE
    "OVERWHELMING SUPERIORITY IN NUMBERS" TEXT_VM_NEWLINE "OF " TEXT_VM_THE
    TEXT_VM_ENEMY "TANKS\xae" "MASSIVE " TEXT_VM_ENEMY "ASSAULTS " TEXT_VM_HAVE
    "BEEN" TEXT_VM_NEWLINE "REPELLED AS JEWISH " TEXT_VM_FORCES TEXT_VM_HAVE
    "HELD" TEXT_VM_NEWLINE "THEIR" TEXT_VM_GROUND "\xae"
    "POWERFUL THRUSTS ON ARAB POSITIONS " TEXT_VM_HAVE TEXT_VM_NEWLINE
    "BEEN REPELLED AND NO" TEXT_VM_GROUND TEXT_VM_NEWLINE
    "HAS BEEN TAKEN\xae" "ARABIC " TEXT_VM_FORCES TEXT_VM_HAVE "HELD THEIR"
    TEXT_VM_GROUND "\xae" "JEWISH " TEXT_VM_FORCES TEXT_VM_HAVE "HELD THEIR"
    TEXT_VM_GROUND "\xae" "DESPITE FURIOUS BOMBARDMENTS ON KEY "
    TEXT_VM_NEWLINE TEXT_VM_ENEMY "POSITIONS, NO ADVANCE HAS" TEXT_VM_NEWLINE
    "BEEN MADE\xae" "DESPITE HEAVY INITIAL LOSSES ON " TEXT_VM_THE
    TEXT_VM_NEWLINE "ARABIAN FORCES, NO" TEXT_VM_GROUND " HAS"
    TEXT_VM_NEWLINE "BEEN TAKEN\xae" "DUE TO BITTER FIGHTING AND FIERCE "
    TEXT_VM_ENEMY TEXT_VM_NEWLINE "RESISTANCE, NO ADVANCE HAS BEEN MADE\xae"
    "ARABIC " TEXT_VM_FORCES TEXT_VM_HAVE "FAILED TO PUSH OUR" TEXT_VM_NEWLINE
    "TANK DIVISIONS BACK\xae" TEXT_VM_ENEMY "FRONTLINE " TEXT_VM_FORCES
    TEXT_VM_HAVE "RETREATED" TEXT_VM_NEWLINE
    "AFTER CONSTANT JEWISH ASSAULTS\xae" "ARABIC" TEXT_VM_GROUND " "
    TEXT_VM_FORCES TEXT_VM_HAVE "BEEN" TEXT_VM_NEWLINE "PUSHED BACK\xae"
    TEXT_VM_ENEMY "MOBILE DIVISIONS " TEXT_VM_HAVE "BEGUN A" TEXT_VM_NEWLINE
    "FULL SCALE RETREAT\xae" "OUR TANK " TEXT_VM_FORCES TEXT_VM_HAVE "SMASHED "
    TEXT_VM_THE TEXT_VM_NEWLINE "ARABIAN ARMY AND " TEXT_VM_HAVE
    "BROKEN THROUGH" TEXT_VM_NEWLINE "THEIR LINES\xae"
    "A FRESH OFFENSIVE HAS DRIVEN " TEXT_VM_THE TEXT_VM_NEWLINE TEXT_VM_ENEMY
    "BACKWARDS\xae" "AN " TEXT_VM_ENEMY "ONSLAUGHT HAS BEEN REPELLED"
    TEXT_VM_NEWLINE "AND IS NOW RETREATING UNDER A" TEXT_VM_NEWLINE
    "FIERCE BOMBARDMENT\xae" "EFFECTIVE AERIAL FIREPOWER HAS HELPED"
    TEXT_VM_NEWLINE TEXT_VM_THE "ADVANCE AGAINST " TEXT_VM_THE TEXT_VM_ENEMY
    "\xae" TEXT_VM_THE TEXT_VM_ENEMY "TODAY " TEXT_VM_HAVE "BEEN FORCED TO"
    TEXT_VM_NEWLINE "RETREAT DEEP INTO THEIR OWN TERRITORY\xae";

static const uint8_t EuropeWarUpdateBody[] =
    "NATO " TEXT_VM_FORCES TEXT_VM_HAVE "BEEN FULLY MOBILISED" TEXT_VM_NEWLINE
    "THROUGHOUT EUROPE AS INTELLIGENCE" TEXT_VM_NEWLINE
    "REPORTS INDICATE AN IMMENSE" TEXT_VM_NEWLINE TEXT_VM_RED_ARMY "BUILD-UP."
    TEXT_VM_NEWLINE TEXT_VM_NEWLINE "SOME 7000 TANKS " TEXT_VM_HAVE
    "MASSED NEAR " TEXT_VM_THE TEXT_VM_NEWLINE
    "BORDER AS EUROPE PLUNGES INTO A" TEXT_VM_NEWLINE "THIRD WORLD WAR\xae"
    TEXT_VM_THE TEXT_VM_ENEMY "HAS ADVANCED DESPITE FIERCE" TEXT_VM_NEWLINE
    "NATO RESISTANCE\xae" "NATO " TEXT_VM_FORCES TEXT_VM_HAVE
    "BEEN PUSHED BACK\xae" "MOUNTING " TEXT_VM_ENEMY "ASSAULTS " TEXT_VM_HAVE
    "PUSHED" TEXT_VM_NEWLINE "NATO BACK\xae" TEXT_VM_RED_ARMY
    "MOBILE DIVISIONS " TEXT_VM_HAVE "BROKEN" TEXT_VM_NEWLINE "THROUGH AND "
    TEXT_VM_HAVE "ADVANCED RAPIDLY\xae" "FRONTLINE NATO " TEXT_VM_FORCES
    TEXT_VM_HAVE "RETREATED" TEXT_VM_NEWLINE "UNDER MASSIVE " TEXT_VM_ENEMY
    "PRESSURE\xae" "NATO FRONTLINE " TEXT_VM_FORCES TEXT_VM_HAVE "BEEN"
    TEXT_VM_NEWLINE "OVERWHELMED BY A MASSIVE" TEXT_VM_NEWLINE TEXT_VM_RED_ARMY
    "ONSLAUGHT\xae" TEXT_VM_THE "FORWARD NATO DIVISIONS " TEXT_VM_HAVE
    "BEGUN A" TEXT_VM_NEWLINE "FULL SCALE RETREAT\xae" TEXT_VM_THE
    TEXT_VM_RED_ARMY "HAS USED SUPERIOR TACTICS" TEXT_VM_NEWLINE
    "AND AS A CONSEQUENCE " TEXT_VM_THE "NATO " TEXT_VM_FORCES TEXT_VM_NEWLINE
    TEXT_VM_HAVE "BEEN FORCED TO RETREAT\xae" "MASSIVE ASSAULTS " TEXT_VM_HAVE
    "BEEN REPELLED AS" TEXT_VM_NEWLINE "NATO " TEXT_VM_FORCES "HOLD THEIR"
    TEXT_VM_GROUND "\xae" "POWERFUL ASSAULTS ON " TEXT_VM_RED_ARMY
    "POSITIONS" TEXT_VM_NEWLINE TEXT_VM_HAVE "BEEN REPELLED AND NO"
    TEXT_VM_GROUND " HAS" TEXT_VM_NEWLINE "BEEN TAKEN\xae" "NATO "
    TEXT_VM_FORCES TEXT_VM_HAVE "HELD THEIR" TEXT_VM_GROUND "\xae"
    TEXT_VM_RED_ARMY TEXT_VM_FORCES TEXT_VM_HAVE "HELD THEIR" TEXT_VM_GROUND
    "\xae" "DESPITE HEAVY BOMBARDMENT ON " TEXT_VM_ENEMY TEXT_VM_NEWLINE
    "POSITIONS, NO ADVANCE HAS BEEN MADE\xae" TEXT_VM_THE TEXT_VM_RED_ARMY
    "HAS BEEN UNABLE TO MAKE ANY" TEXT_VM_NEWLINE "SIGNIFICANT HEADWAY\xae"
    "NATO" TEXT_VM_GROUND " " TEXT_VM_FORCES TEXT_VM_HAVE "RESISTED "
    TEXT_VM_THE TEXT_VM_NEWLINE TEXT_VM_RED_ARMY "PUSH\xae" "AFTER LOSING"
    TEXT_VM_GROUND " TO " TEXT_VM_THE TEXT_VM_RED_ARMY TEXT_VM_NEWLINE
    "MOBILE DIVISIONS, " TEXT_VM_THE "NATO " TEXT_VM_FORCES TEXT_VM_HAVE
    TEXT_VM_NEWLINE "REGAINED " TEXT_VM_THE "LOST" TEXT_VM_GROUND "\xae"
    TEXT_VM_RED_ARMY TEXT_VM_FORCES TEXT_VM_HAVE "RETREATED AFTER"
    TEXT_VM_NEWLINE "SUBSTANTIAL NATO ASSAULT\xae" "NATO TANK DIVISIONS "
    TEXT_VM_HAVE "SMASHED " TEXT_VM_THE TEXT_VM_NEWLINE TEXT_VM_RED_ARMY
    "DEFENCES AND ARE" TEXT_VM_NEWLINE "ADVANCING RAPIDLY\xae" "A "
    TEXT_VM_RED_ARMY "ONSLAUGHT HAS BEEN REPELLED" TEXT_VM_NEWLINE
    "AND THEY ARE RETREATING UNDER A FIERCE" TEXT_VM_NEWLINE
    "NATO BOMBARDMENT\xae" "MOUNTING NATO AGGRESSION HAS PUSHED BACK"
    TEXT_VM_NEWLINE TEXT_VM_THE TEXT_VM_RED_ARMY "TANK DIVISIONS\xae"
    TEXT_VM_THE "FRESH NATO OFFENSIVE HAS DRIVEN" TEXT_VM_NEWLINE TEXT_VM_THE
    TEXT_VM_RED_ARMY "BACKWARDS\xae" TEXT_VM_THE TEXT_VM_ENEMY TEXT_VM_FORCES
    TEXT_VM_HAVE "BEEN FORCED BACK\xae" TEXT_VM_THE TEXT_VM_RED_ARMY
    "HAS BEGUN A FULL RETREAT\xae" TEXT_VM_THE "NATO TASK " TEXT_VM_FORCES
    TEXT_VM_HAVE "SMASHED " TEXT_VM_THE TEXT_VM_NEWLINE TEXT_VM_RED_ARMY "AND "
    TEXT_VM_HAVE "BROKEN THEIR" TEXT_VM_NEWLINE "FRONT LINES\xae";

static const uint8_t PacificWarUpdateBody[] =
    "A MILITARY BLOCKADE BY " TEXT_VM_THE TEXT_VM_ENEMY "FLEET" TEXT_VM_NEWLINE
    "HAS CUT OFF ALL SUPPORT TO " TEXT_VM_THE "ISLANDS," TEXT_VM_NEWLINE
    "BLOCKING VITAL OIL SUPPLIES. A TASK FORCE" TEXT_VM_NEWLINE
    "FROM GUAM IS STEAMING TOWARDS " TEXT_VM_THE "WAR" TEXT_VM_NEWLINE
    "ZONE. HOLD OUT AGAINST MOUNTING " TEXT_VM_ENEMY TEXT_VM_NEWLINE
    "ACTIVITY UNTIL REINFORCEMENTS ARRIVE\xae" TEXT_VM_THE
    "U.S TASK FORCE IS CLOSING RAPIDLY ON" TEXT_VM_NEWLINE TEXT_VM_THE
    "WAR ZONE WHILST " TEXT_VM_THE TEXT_VM_ENEMY "IS ABOUT TO" TEXT_VM_NEWLINE
    "LAUNCH AN AMPHIBIOUS ASSAULT ON " TEXT_VM_THE TEXT_VM_NEWLINE
    "NORTHERN SOLOMOS ISLANDS\xae" TEXT_VM_THE
    "MASSIVE U.S FLEET IS ALREADY ENGAGING" TEXT_VM_NEWLINE TEXT_VM_THE
    TEXT_VM_ENEMY "SOUTH-WEST OF " TEXT_VM_THE "SOLOMOS" TEXT_VM_NEWLINE
    "ISLANDS. " TEXT_VM_THE TEXT_VM_ENEMY "IS BARRAGING " TEXT_VM_THE
    TEXT_VM_NEWLINE "SOUTH OF SOLOMOS. A MASSIVE U.S COUNTER" TEXT_VM_NEWLINE
    "STRIKE IS IMMINENT\xae" "FEROCIOUS " TEXT_VM_ENEMY
    "RESISTANCE IS HOLDING " TEXT_VM_THE TEXT_VM_NEWLINE "U.S FLEET BACK FROM "
    TEXT_VM_THE "BESIEGED ISLANDS" TEXT_VM_NEWLINE "AS " TEXT_VM_THE "TIDE OF "
    TEXT_VM_THE "WAR STARTS TO" TEXT_VM_NEWLINE "TURN " TEXT_VM_THE
    "ENEMIES WAY\xae" TEXT_VM_THE "REMNANTS OF " TEXT_VM_THE TEXT_VM_ENEMY
    "FLEET " TEXT_VM_HAVE TEXT_VM_NEWLINE
    "WITHDRAWN INTO INTERNATIONAL WATERS AWAY" TEXT_VM_NEWLINE
    "FROM SOLOMOS. A CEASE FIRE HAS BEEN" TEXT_VM_NEWLINE "AGREED WHILE "
    TEXT_VM_THE "LEADERS DISCUSS" TEXT_VM_NEWLINE "PEACE TERMS\xae";

static const uint8_t *const WarUpdateBodiesByTheatre[kCampaignTheatreCount] = {
    0, PacificWarUpdateBody, MiddleEastWarUpdateBody, EuropeWarUpdateBody};

// asm: DrawAwardNames 6fd7..7051
void DrawAwardNames(uint8_t mask, uint16_t x, uint16_t y) {
  uint16_t index;

  g_text.margin_x = x;
  g_text.cursor_x = x;
  g_text.cursor_y = y;
  mask &= g_pilot_selection.active.awards;
  for (index = 0; mask != 0; ++index) {
    uint16_t selected = mask & 1;

    mask >>= 1;
    // There are only six medals. Nothing sets the two bits above them.
    if (selected != 0 && index < 6) {
      (void)TextVmRunNthChunk(MedalNamesPool, (uint8_t)index);
      TextVmDoNewline();
    }
  }
}

// asm: ApplyCampaignPaletteAndWait 8fbd..9312 ->
//   WaitKbOrJoystickPressedOr2min
// Shows the page just drawn in the campaign's colours, and waits for a key, two
// minutes at most.
static void ApplyCampaignPaletteAndWait(void) {
  SetCampaignPaletteAndFlip();
  (void)WaitKbOrJoystickPressedOr2min();
}

// The top secret page: its heading, and the three briefings.
static const uint8_t kTopSecretScript[] =
    "\x24\x31" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_LINE_HEIGHT("\x0a")
    "TOP SECRET " TEXT_VM_MISSION TEXT_VM_AT("\x38", "\x08") TEXT_VM_MISSION
    "\xa0";

static const uint8_t kPreEmptiveStrikeScript[] =
    "\x42\x08" TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_THE TEXT_VM_ENEMY
    "HAS OVER-RUN LARGE AREAS OF" TEXT_VM_NEWLINE TEXT_VM_CALL_BX
    " AND HAS SMASHED " TEXT_VM_CALL_BX "FORCES." TEXT_VM_NEWLINE
    "TOP LEVEL ORDERS FROM " TEXT_VM_CALL_BX ". . . ." TEXT_VM_NEWLINE
    TEXT_VM_NEWLINE "LAUNCH A PRE-EMPTIVE STRIKE AGAINST " TEXT_VM_THE
    TEXT_VM_NEWLINE TEXT_VM_ENEMY "COMMAND CENTRE IN SECTOR " TEXT_VM_CALL_BX
    TEXT_VM_NEWLINE "STOP. . . \xae";

static const uint8_t kCruiseMissileScript[] =
    "\x42\x08" TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_THE
    "ENEMY'S SITUATION IS CRITICAL, WITH THEIR" TEXT_VM_NEWLINE
    "LAND AND AERIAL " TEXT_VM_FORCES "SMASHED. THREE" TEXT_VM_NEWLINE
    TEXT_VM_ENEMY "FIGHTERS ARE ESCORTING A NUCLEAR" TEXT_VM_NEWLINE "CRUISE "
    TEXT_VM_MISSILE " CLOSING AT LOW LEVEL OVER" TEXT_VM_NEWLINE TEXT_VM_THE
    "BORDER " TEXT_VM_CALL_BX "DESTROY " TEXT_VM_THE TEXT_VM_MISSILE " BEFORE "
    TEXT_VM_END_CALL_BX;

static const uint8_t kAttritionScript[] =
    "\x42\x08" TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_THE
    "WAR HAS BECOME A WAR OF \"ATTRITION\"." TEXT_VM_NEWLINE TEXT_VM_THE
    TEXT_VM_ENEMY "HAS AMASSED " TEXT_VM_THE "GREATEST" TEXT_VM_NEWLINE
    "NUMBER OF FIGHTERS YET SEEN IN A LAST" TEXT_VM_NEWLINE
    "DESPERATE ATTEMPT TO GAIN VICTORY." TEXT_VM_NEWLINE
    "THREE SQUADRONS OF MIG 29'S ARE CLOSING" TEXT_VM_NEWLINE
    "RAPIDLY ON YOUR HOME BASE. ENGAGE AND" TEXT_VM_NEWLINE
    "DESTROY AS MANY AS POSSIBLE." TEXT_VM_NEWLINE "GOOD LUCK COMMANDER\xa1";

// (FlipPageAndWaitForInput, 8745.)
uint16_t FlipPageAndWaitForInput(void) {
  FlipPageAndUpdatePalette();
  return WaitKbOrJoystickPressedOr2min();
}

// asm: FlipPageAndWaitForInput 8745..874b -> WaitKbOrJoystickPressedOr2min
// asm: ShowMissionSelectPage 874e..8f01
// Shows the briefing of the top secret mission, and chooses that mission. The
// player has no other choice in the last phase of the war.
static inline void ShowTopSecretBriefing(void) {
  PilotRecord *record = &g_pilot_selection.active;
  uint8_t theatre = g_menu_session.CurrentTheatreIndex;
  uint16_t mission_id =
      TopSecretMissionId(theatre, record->war_outcome[theatre]);
  enum TopSecretBriefingKind briefing =
      TopSecretBriefingForWarOutcome(record->war_outcome[theatre]);
  const uint8_t *script;

  (void)TextVmRunScriptInProportionalFont(kTopSecretScript);
  g_menu_session.Smc_CurrentMissionId = mission_id;
  (void)TextVmRunNthChunk(MissionCodenamePool, (uint8_t)(mission_id - 1));
  // The theatre is Europe if it is odd, and otherwise the Middle East.
  if (briefing == kTopSecretAttrition) {
    script = kAttritionScript;
  } else if (briefing == kTopSecretPreEmptiveStrike) {
    g_text.call_bx = (theatre & 1) != 0 ? TopSecretStrikeEuropeTerms
                                        : TopSecretStrikeMiddleEastTerms;
    script = kPreEmptiveStrikeScript;
  } else {
    g_text.call_bx = (theatre & 1) != 0 ? TopSecretMissileEuropeTerms
                                        : TopSecretMissileMiddleEastTerms;
    script = kCruiseMissileScript;
  }
  (void)TextVmRunScriptInCurrentFont(script);
  (void)FlipPageAndWaitForInput();
}

// asm: PickWarEndingIndex 936f..93f0
// How the current theatre's war ended: 0 lost, 1 neither, 2 won.
static uint8_t PickWarEndingIndex(void) {
  return g_pilot_selection.active
             .war_outcome[g_menu_session.CurrentTheatreIndex] /
         5;
}

static const uint8_t kArizonaCompleteScript[] =
    "\x40\x3f" TEXT_VM_COLORS("\x05", "\x0d") "WELL DONE"
    TEXT_VM_AT("\x58", "\x20") "YOU " TEXT_VM_HAVE "COMPLETED ALL " TEXT_VM_THE
    TEXT_VM_NEWLINE TEXT_VM_AT("\x64", "\x2e") TEXT_VM_TEST_RANGE
    TEXT_VM_MISSION "S" TEXT_VM_AT("\x70", "\x26")
    "YOUR TRAINING IS NOW OVE\xd2";

// asm: ShowArizonaCompletePage 8f44..8f94 -> ApplyCampaignPaletteAndWait
// Closes Arizona's campaign: the training is over.
static inline void ShowArizonaCompletePage(void) {
  DrawPageFrameAndScript(kArizonaCompleteScript);
  ApplyCampaignPaletteAndWait();
}

static const uint8_t kWarIsOverScript[] =
    "\x24\x3d" TEXT_VM_COLORS("\x05", "\x0d") "WAR IS OVER"
    TEXT_VM_END_AT("\x4e", "\x08");

// asm: ShowPacificWarOverPage 8f94..8fbd -> ApplyCampaignPaletteAndWait
// Closes the war in the Pacific or, with the other texts, in the Middle East.
// `war_over_chunks` has the three endings.
static void ShowPacificWarOverPage(const uint8_t *war_over_chunks) {
  DrawPageFrameAndScript(kWarIsOverScript);
  (void)TextVmRunNthChunk(war_over_chunks, PickWarEndingIndex());
  ApplyCampaignPaletteAndWait();
}

// asm: PaletteTableBase 6a7a..6f0b
// The palettes of the pictures that close the war in Europe, by its ending.
// (Presets 14 to 16.)
static const PalettePreset kEuropeWarEndingPalettes[] = {
    {  // 0, the war lost
        {{{0x00, 0x00, 0x00}, {0x23, 0x00, 0x00}, {0x33, 0x0b, 0x07},
          {0x2f, 0x00, 0x1b}, {0x3b, 0x00, 0x27}, {0x47, 0x07, 0x07},
          {0x5b, 0x13, 0x13}, {0x4b, 0x00, 0x33}, {0x73, 0x17, 0x1b},
          {0x5f, 0x00, 0x43}, {0x93, 0x3b, 0x27}, {0xb3, 0x53, 0x33},
          {0xd3, 0x73, 0x43}, {0xe3, 0x93, 0x53}, {0xf3, 0xb3, 0x73},
          {0xef, 0xef, 0xef}}},
        {{0x00, 0x00, 0x00, 0x00, 0x08, 0x08, 0x08, 0x01,
          0x04, 0x05, 0x04, 0x0c, 0x0c, 0x0e, 0x0f, 0x0f}},
    },
    {  // 1, neither side won
        {{{0x00, 0x00, 0x00}, {0x3f, 0x13, 0x13}, {0x2b, 0x2b, 0x2b},
          {0x5b, 0x27, 0x27}, {0x33, 0x33, 0x33}, {0x47, 0x00, 0x0b},
          {0x7b, 0x37, 0x37}, {0x53, 0x00, 0x0f}, {0xab, 0x57, 0x47},
          {0x63, 0x00, 0x17}, {0xc7, 0x77, 0x67}, {0x73, 0x00, 0x1b},
          {0xd3, 0x93, 0x77}, {0xb3, 0xb3, 0xb3}, {0xef, 0xb3, 0x8b},
          {0xf3, 0xf3, 0xf3}}},
        {{0x00, 0x00, 0x08, 0x08, 0x08, 0x04, 0x04, 0x04,
          0x0c, 0x05, 0x0e, 0x05, 0x0f, 0x07, 0x0f, 0x0f}},
    },
    {  // 2, the war won
        {{{0x00, 0x00, 0x00}, {0x37, 0x0f, 0x07}, {0x43, 0x13, 0x07},
          {0x4f, 0x17, 0x0b}, {0x5f, 0x17, 0x07}, {0x23, 0x3f, 0x23},
          {0x7f, 0x37, 0x27}, {0x47, 0x57, 0x67}, {0x1f, 0x4f, 0x3f},
          {0x93, 0x5b, 0x43}, {0x53, 0x83, 0x93}, {0x9b, 0x77, 0x53},
          {0xb3, 0x93, 0x73}, {0xcf, 0xb7, 0x83}, {0xf3, 0xd7, 0x9b},
          {0xf3, 0xf3, 0xf3}}},
        {{0x00, 0x00, 0x00, 0x00, 0x08, 0x08, 0x01, 0x03,
          0x01, 0x09, 0x0b, 0x0d, 0x0e, 0x0f, 0x0f, 0x0f}},
    },
};

// asm: ShowEuropeWarEndingPage 9312..936f ->
//   WaitKbOrJoystickPressedOr2min
// Closes the war in Europe: a picture alone for two seconds, then the first
// caption, and a second and a half later the other one.
static inline void ShowEuropeWarEndingPage(void) {
  uint16_t ending = PickWarEndingIndex();
  uint16_t picture_end;
  const uint8_t *second_line;

  // Segment 3 is free: a flight fills it anew.
  ReadResourceFromRetalFile(kEuropeWarEndingResourceBase + ending, Seg3At(0), 0,
                            &picture_end);
  FloppyMotorOff();
  Sfx(kSfxPlayScore | kSfxScoreWarEnding);
  ClearDrawPage();
  // The whole width of the screen, from row 32 to row 167.
  Blit(Seg3At(0), 0, 32, 0, 40, 136);
  SelectPaletteAndFlipPage(kEuropeWarEndingPalettes, ending);
  (void)WaitKbOrJoystickNonSticky(SECONDS(2));
  SwapDrawPageWithSavedPage();  // draw straight onto the screen
  WaitForVBlank();
  g_text.glyph_colors = 0x0f08;
  g_text.glyph = TextVmBlitGlyphProportional;
  second_line =
      TextVmRunNthChunk(EuropeWarEndingCaptionPool, (uint8_t)(ending << 1));
  (void)WaitKbOrJoystickNonSticky(150);  // a second and a half
  WaitForVBlank();
  (void)TextVmRunChunk(second_line);
  SwapDrawPageWithSavedPage();
  (void)WaitKbOrJoystickPressedOr2min();
}

// asm: TryShowTheatreMilestonePage 8f01..8f44
uint8_t TryShowTheatreMilestonePage(
    const uint8_t mission_state[kCampaignMissionCount]) {
  switch (CampaignMilestoneFor(&g_pilot_selection.active, mission_state)) {
    case kCampaignMilestoneArizonaComplete:
      ShowArizonaCompletePage();
      break;
    case kCampaignMilestonePacificWarOver:
      ShowPacificWarOverPage(PacificWarOverChunks);
      break;
    case kCampaignMilestoneMiddleEastWarOver:
      ShowPacificWarOverPage(MiddleEastWarOverChunks);
      break;
    case kCampaignMilestoneEuropeWarEnding:
      ShowEuropeWarEndingPage();
      break;
    default:
      return 0;
  }
  return 1;
}

static const uint8_t kPromotedScript[] =
    "\x48\x27" TEXT_VM_COLORS("\x05", "\x0d") "YOU HAVE BEEN PROMOTED"
    TEXT_VM_AT("\x54", "\x33") "CONGRATULATIONS!"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_AT("\x80", "\x3b") "NEW RANK:"
    TEXT_VM_AT("\x78", "\x2a") "PREVIOUS RANK\xba";

// asm: PromotePilotOneRank 86c5..8745
// asm: FlipPageAndWaitForInput 8745..874b -> WaitKbOrJoystickPressedOr2min
// Promotes the pilot by one rank and shows it on the page already drawn. A
// colonel is not promoted any further, and no page is shown.
static inline void PromotePilotOneRank(void) {
  PilotRecord *record = &g_pilot_selection.active;

  if (record->rank >= 4) {
    return;
  }
  Sfx(kSfxPlayScore | kSfxScorePromotion);
  (void)TextVmRunScriptInProportionalFont(kPromotedScript);
  g_text.cursor_x = 192;
  DrawFullPilotRank();
  ++record->rank;
  g_text.cursor_y += 8;
  g_text.cursor_x = 192;
  DrawFullPilotRank();
  SaveActivePilotRecord();
  (void)FlipPageAndWaitForInput();
  Sfx(kSfxPlayScore | kSfxScoreMissionControl);
}

static const uint8_t kChooseYourMissionScript[] =
    "\x24\x2f" TEXT_VM_COLORS("\x05", "\x0d") "CHOOSE YOUR "
    "\xea" /* MISSION */;

// asm: PromoteAndRetryMissionSelect 874b..874e -> ShowMissionSelectPage
// asm: ShowMissionSelectPage 874e..8f01
// The page to choose a mission. A number chooses one that is not completed yet,
// and N, when it is offered, moves the war on to the next phase.
//
// If the campaign is over, its closing page is shown instead. In the last phase
// of the wars in the Middle East and Europe there is no list, only the top
// secret mission. And if the pilot's rank leaves too few missions to go on
// with, the pilot is promoted, as often as it takes. That is all a promotion
// is for.
void ShowMissionSelectPage(void) {
  PilotRecord *record = &g_pilot_selection.active;
  uint8_t theatre = g_menu_session.CurrentTheatreIndex;
  SelectableMissionList missions;
  uint8_t state[kCampaignMissionCount];
  uint16_t index;

  for (;;) {
    uint8_t may_advance;

    LoadCurrentMissionState(state);
    if (TryShowTheatreMilestonePage(state)) {
      Sfx(kSfxPlayScore | kSfxScoreMissionControl);
      return;
    }
    DrawPageFrameWithPilotId();
    if (record->campaign_phase[theatre] == 6 && theatre >= 2) {
      ShowTopSecretBriefing();
      return;
    }
    BuildSelectableMissionList(record, state, &missions);
    // Promote if the pilot has completed all the missions on the list and the
    // phase has more, or if the list is shorter than the number to complete.
    if ((missions.flown_count == missions.count &&
         missions.count < missions.phase_mission_count) ||
        (int8_t)missions.missions_until_advance > (int8_t)missions.count) {
      PromotePilotOneRank();
      continue;
    }
    may_advance = missions.missions_until_advance != kCampaignNoNextPhase &&
                  missions.flown_count >= missions.missions_until_advance;
    // The cheat offers the next day from the start.
    if (g_cheat_mode_flag != 0 &&
        record->campaign_phase[theatre] != CampaignFinalPhase(theatre)) {
      may_advance = 1;
    }
    (void)TextVmRunScriptInProportionalFont(kChooseYourMissionScript);
    g_text.cursor_y -= 12;
    DrawCurrentTheatreName(0);
    // A row for each mission: its key and its code name, darker if it is
    // already completed.
    g_text.cursor_y = 58;
    for (index = 0; index < missions.count; ++index) {
      uint8_t mission_id = missions.mission_ids[index];

      g_text.glyph_colors =
          (state[mission_id - 1] & kMissionStateCompleted) != 0 ? 0x0600
                                                                : 0x0e06;
      g_text.glyph = TextVmBlitGlyphProportional;
      (void)TextVmRunChunk(MissionRowPrefixChunk);
      if (index >= 9) {
        TextVmRunByte('1');
        TextVmRunByte('0');
      } else {
        TextVmRunByte(('1' + index));
      }
      TextVmRunByte(':');
      g_text.cursor_x = 160;
      (void)TextVmRunNthChunk(MissionCodenamePool, (uint8_t)(mission_id - 1));
      g_text.cursor_y += 10;
    }
    if (may_advance) {
      g_text.glyph = TextVmBlitGlyphProportional;
      (void)TextVmRunChunk(OrNextDayFooterChunk);
    }
    FlipPageAndUpdatePalette();
    for (;;) {
      uint16_t key = ReadMenuKey();
      uint8_t option;
      enum MenuInputStatus input =
          SelectMenuOption(key, missions.count, &option);

      if (input == kMenuInputEscape) {
        return;
      }
      if (input == kMenuInputOption) {
        uint16_t mission_id = missions.mission_ids[option];

        if ((state[mission_id - 1] & kMissionStateCompleted) == 0) {
          g_menu_session.Smc_CurrentMissionId = mission_id;
          return;
        }
      } else if ((key & 0xdf) == 'N' && may_advance) {
        CampaignAdvanceTheatrePhase(record, theatre,
                                    CampaignPhaseCompletionFraction(&missions));
        g_menu_session.WarUpdatePendingFlag = 0;
        g_menu_session.Smc_CurrentMissionId = 0;
        DisplayWarUpdate();
        return;
      }
    }
  }
}

static const uint8_t kWarUpdateScript[] =
    "\x10\x2c" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_LINE_HEIGHT("\x08")
    "WAR UPDATE\xa0";

static const uint8_t kWarUpdateBodyScript[] =
    "\x58\x08" TEXT_VM_END_COLORS("\x06", "\x0e");

static const uint8_t kTankBattleScript[] =
    "\x33\x2c" "` TANK BATTLE IN SECTOR\xa0";

// asm: DisplayWarUpdate 74e0..75fc -> caller MissionControlPage
// The war update: the date, the news, where the tank battle is, if there is
// one, and a map with the front line. Arizona has no war, so nothing is shown.
void DisplayWarUpdate(void) {
  PilotRecord *record = &g_pilot_selection.active;
  uint8_t theatre = g_menu_session.CurrentTheatreIndex;
  uint8_t campaign_phase;
  const TankBattleSite *row;
  CampaignWarUpdateMapLayer map_layer;

  if (theatre == 0) {
    return;
  }
  DrawPageFrameAndScript(kWarUpdateScript);
  campaign_phase = record->campaign_phase[theatre];
  g_text.glyph((uint8_t)('1' + campaign_phase));
  TextVmDoNewline();
  DrawCurrentTheatreName(2);
  g_text.cursor_x = 88;
  g_text.cursor_y = 37;
  (void)TextVmRunNthChunk(WarUpdateDatesByTheatre[theatre], campaign_phase);
  (void)TextVmRunScriptInCurrentFont(kWarUpdateBodyScript);
  CampaignUpdateWarUpdateVariant(record, theatre);
  g_text.cursor_x = 16;
  (void)TextVmRunNthChunk(WarUpdateBodiesByTheatre[theatre],
                          record->war_update_variant[theatre]);
  row = LookupTankBattleSite(theatre, campaign_phase,
                             record->war_outcome[theatre]);
  if (row != 0) {
    (void)TextVmRunScriptInProportionalFont(kTankBattleScript);
    (void)TextVmRunChunk(row->sector);
  }
  CampaignWarUpdateMapLayerFor(theatre, record->war_outcome[theatre],
                               &map_layer);
  MenuBindBlit(Seg7At(0));
  MenuBlitVia(Blit, kWarUpdateMapBackdropOffset, kWarUpdateMapScreenY,
              kWarUpdateMapScreenX, kWarUpdateMapWidthGroups,
              kWarUpdateMapRows);
  MenuBlitStencil(map_layer.source_offset, kWarUpdateMapScreenY,
                  kWarUpdateMapScreenX, kWarUpdateMapWidthGroups,
                  kWarUpdateMapRows, map_layer.color0, map_layer.color1,
                  map_layer.color2);
  ApplyCampaignPaletteAndWait();
}

static const uint8_t kSelectBaseScript[] =
    "\x94\x08" "SELECTED:" TEXT_VM_AT("\x9b", "\x08") "`"
    TEXT_VM_AT("\x10", "\x4c") TEXT_VM_COLORS("\x05", "\x0d") "SELECT A BASE:"
    TEXT_VM_END_AT("\x17", "\x4c");

static const uint8_t kBaseDescriptionScript[] =
    "\x6f\x4c" TEXT_VM_END_LINE_HEIGHT("\x07");

// asm: SelectBase 7051..711b -> caller MissionControlPage
// The page to choose the base to take off from, with a map and the bases of the
// theatre. A number describes a base and selects it. An enemy base is described
// too, in other colours, but not selected. Enter keeps the selection, and Esc
// drops it.
void SelectBase(void) {
  uint16_t theatre = g_menu_session.CurrentTheatreIndex;
  uint16_t selected_base_index = g_menu_session.Smc_CurrentBaseIndex;
  uint16_t cursor_base_index = selected_base_index;
  uint16_t base_count = CampaignBaseCount(theatre);

  for (;;) {
    const uint8_t *names = TheatreBaseNamesPool[theatre];
    uint16_t index;

    DrawPageFrameAndScript(kSelectBaseScript);
    DrawCurrentTheatreName(2);
    MenuBindBlit(Seg7At(0));
    MenuBlitVia(Blit, kBaseMapSourceOffset, kBaseMapScreenY, kBaseMapScreenX,
                kBaseMapWidthGroups, kBaseMapRows);
    g_text.glyph_colors = 0x0e06;
    g_text.glyph = TextVmBlitGlyphProportional;
    g_text.cursor_y = 37;
    for (index = 0; index < base_count; ++index) {
      g_text.cursor_x = 152;
      names = TextVmRunChunk(names);
      g_text.cursor_y += 7;
    }
    g_text.cursor_x = 26;
    g_text.cursor_y = 155;
    (void)TextVmRunNthChunk(TheatreBaseNamesPool[theatre], selected_base_index);
    // Arizona's base 0 is closed but not the enemy's.
    if (IsBaseUnselectableAtIndex((uint8_t)theatre,
                                  (uint8_t)cursor_base_index) &&
        (theatre | cursor_base_index) != 0) {
      g_text.glyph_colors = 0x0d05;
    }
    g_text.cursor_x = 152;
    g_text.cursor_y = 97;
    (void)TextVmRunNthChunk(TheatreBaseNamesPool[theatre], cursor_base_index);
    (void)TextVmRunScriptInCurrentFont(kBaseDescriptionScript);
    (void)TextVmRunNthChunk(TheatreBaseDescPtrTable[theatre],
                            cursor_base_index);
    FlipPageAndUpdatePalette();
    for (;;) {
      uint8_t key = ReadMenuKey();
      uint8_t option;
      enum MenuInputStatus input;

      if (key == kKeyEnter) {
        g_menu_session.Smc_CurrentBaseIndex = selected_base_index;
        return;
      }
      input = SelectMenuOption(key, base_count, &option);
      if (input == kMenuInputEscape) {
        return;
      }
      if (input == kMenuInputOption) {
        cursor_base_index = option;
        if (!IsBaseUnselectableAtIndex((uint8_t)theatre, option)) {
          selected_base_index = option;
        }
        break;
      }
    }
  }
}

static const uint8_t kPilotsLogScript[] =
    "\x18\x3f" TEXT_VM_LINE_HEIGHT("\x09") TEXT_VM_COLORS("\x05", "\x0d")
    "PILOT'S LOG" TEXT_VM_AT("\x60", "\x44") "AWARDS"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_AT("\x3c", "\x0a") TEXT_VM_MISSION
    "S COMPLETED:" TEXT_VM_AT("\x45", "\x17") "MIGS DESTROYED:"
    TEXT_VM_AT("\x4e", "\x36") "SCORE:" TEXT_VM_AT("\x2a", "\x21")
    "PILOT'S NAME:" TEXT_VM_NEWLINE "PILOT'S RANK:"
    TEXT_VM_END_AT("\x2a", "\x52");

// asm: ViewPilotsLog 6f0b..6fd7 -> caller MissionControlPage
// The page with the pilot's rank, completed missions, kills, score and medals.
// The Purple Heart is left out, because only a dead pilot has one.
void ViewPilotsLog(void) {
  const PilotRecord *record = &g_pilot_selection.active;
  uint8_t state[kCampaignMissionCount];
  uint16_t mission_count = 0;
  uint16_t index;

  LoadCurrentMissionState(state);
  DrawPageFrameAndScript(kPilotsLogScript);
  (void)TextVmRunChunk(record->pilot_name);
  TextVmDoNewline();
  DrawFullPilotRank();
  g_text.cursor_y = 78;
  g_text.cursor_x = 164;
  TextVmDrawNumberNoLeadingZeros(PilotRecordScore(record));
  for (index = 0; index < kCampaignMissionCount; ++index) {
    mission_count = (uint8_t)(mission_count + (state[index] >> 7));
  }
  g_text.cursor_y = 60;
  g_text.cursor_x = 164;
  TextVmDrawNumberNoLeadingZeros(mission_count);
  g_text.cursor_y = 69;
  g_text.cursor_x = 164;
  TextVmDrawNumberNoLeadingZeros(record->aircraft_kills);
  DrawAwardNames(0xfe, 108, 114);
  FlipPageAndUpdatePalette();
  (void)WaitKbOrJoystickPressedOr2min();
}

// asm: MissionControl 74ca..74e0
enum MenuStatus MissionControl(void) {
  Sfx(kSfxPlayScore | kSfxScoreMissionControl);
  SyncPilotTheatre();
  FloppyMotorOff();
  if (g_menu_session.WarUpdatePendingFlag != 0) {
    g_menu_session.WarUpdatePendingFlag >>= 1;
    DisplayWarUpdate();
  }
  return MissionControlPage();
}
