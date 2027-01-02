#include "pch.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Athena/Mutators/FortAthenaMutator_Ashton.h"
#include "AIController.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Building/BuildingContainer.h"
#include "Athena/AthenaBigBaseWall.h"
#include "Athena/AthenaCapturePoint.h"
#include "Athena/FortAthenaAircraft.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/FortAthenaExitCraft.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Athena/Mutators/FortAthenaMutator_Barrier.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Athena/Mutators/FortAthenaMutator_Payback.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Daybreak.h"
#endif
#include "Configuration.h"
#include "Engine/Level.h"
#include "Engine/NetDriver.h"
#include "BackendRequest.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Packed.h"
#include "FortTeamInfo.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameMode.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "HAL/PlatformTime.h"
#include "HAL/ThreadHeartBeat.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "GameThread.h"
#include "Log.h"
#include "Natives.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Serialization/JsonWriter.h"
#include "FortKismetLibrary.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Weapons/FortGameplayEffectDeliveryActor.h"
#include "Weapons/FortWeapon.h"
#include "Containers/Set.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Algo/NoneOf.h"
#include "Algo/StableSort.h"

#include <Psapi.h>

#include <cfloat>
#include <cmath>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

static TUniquePtr<FCoreAthenaBotManager> Instance;
// Core's native the latent action manager resumes a finished background load with (AddAsyncLoadHandler).
static UFunction* AsyncLoadCompleteFunction = nullptr;
// How long the next bot waits for its look to finish loading before it comes in anyway (what's missing then loads in
// its spawn), and how many bots' looks load ahead.
static constexpr float LoadoutLoadTimeout = 6.0f;
static constexpr int32_t LoadoutsAhead = 3;

// The bots each player eliminated (their match results add them), and the bot pawns the game itself sent kill quest
// events for, with each event's type.
static TArray<TPair<TWeakObjectPtr<AFortPlayerStateAthena>, int32_t>> BotKills;
static TArray<TPair<TWeakObjectPtr<UObject>, uint8_t>> NativeKillTargets;

// Core's bot names: player-like tags (8.30 names a bot from its customization loadout, else "Bot": AFortAthenaAIBotController's
// 0xD49760; 21.40 picks from a name list, AssignDisplayName). Each match deals them out shuffled, none twice.
static const wchar_t* const BotNames[] = {
    L"Entirely_Eva", L"Leo_x", L"VelvetNinja_GG", L"Christopher_2008", L"vRogue_99", L"xThalassa_x", L"Tate_2009", L"zLegacy",
    L"SolarSurfer_77", L"zTether_GG", L"Christopher_12", L"qStatic_99", L"VelvetGale_X", L"Christopher_08", L"YoIts_Jonathan", L"zSol_99",
    L"xSentry_GG", L"zVibe_x0", L"iiOsprey_04", L"dZealot_", L"Kinsley_23", L"Ronan_2007", L"CosmicHeron_21", L"EchoingChaser_99",
    L"LunarHornet_", L"oStalker_x0", L"kZenith_GG", L"r Fervor", L"qInfinity_99", L"zFable_x", L"kSentry_GG", L"EmeraldRunner_42",
    L"Rowan_YT", L"dZion", L"DarkTitan_GG", L"TwistedChaser_07", L"qEden_x0", L"vBane_", L"HeyIts_Ezekiel", L"Nico_23",
    L"WildCheetah_21", L"Eliana_06", L"Cameron_14", L"DefNot_Kinsley", L"SwiftBandit", L"Ruby_03", L"Benjamin_14", L"LurkingRelic_42",
    L"Atticus_05", L"dSiphon_x", L"rReverie_07", L"vAsgard_07", L"rVortexx_x", L"zWarden_", L"HeyIts_Beckett", L"Jason_10",
    L"LuckyFinch", L"TheReal_Claire", L"DefNot_Preston", L"Highly_Harrison", L"Nova_2007", L"iiHarbinger_07", L"Declan_2003", L"Theodore_2001",
    L"YoIts_Eli", L"Quinn_05", L"kFringe_x", L"LurkingMarten_X", L"Wesley_FN", L"rPyro_99", L"Grayson_02", L"Callum_14",
    L"Blake_14", L"Eleanor_02", L"Olivia_04", L"DefNot_Christian", L"Violet_14", L"Kayden_12", L"xThalassa_04", L"SmokyVortex_99",
    L"Not_Isabella", L"dChasm", L"Isaac_15", L"SubtlePirate_99", L"Calmly_Camden", L"rTether_99", L"LazySamurai_X", L"GildedSentry_",
    L"Not_Tessa", L"kVertex_x", L"Rhett_23", L"ShiftyQuiver_42", L"Jaxon_02", L"q Nexus", L"Real_Penelope", L"SolarVoyager_99",
    L"zSanctuary_x0", L"Evelyn_99", L"Shane_08", L"GoldenSamurai_X", L"Clearly_Callum", L"VibrantBison_X", L"kPinnacle_GG", L"iiTorrent_GG",
    L"qTether_04", L"Evenly_Emily", L"oZenith_x0", L"John_12", L"Olivia_2007", L"RapidCheeto_X", L"Aria_06", L"CopperRunner_42",
    L"iiParadox_99", L"HeyIts_Eden", L"dChronos_x0", L"FuzzyPanda", L"iiSpecter_GG", L"Mila_15", L"sKairo_x", L"rCrest_99",
    L"Joseph_77", L"Roman_2001", L"Colton_11", L"zVandal_x", L"Isabella_Plays", L"zVortex_x0", L"ItsMe_Josiah", L"FuzzySparrow_42",
    L"ItsJustEverett", L"kSable_07", L"r Avalon", L"vStatic_GG", L"oGale", L"sOmen_", L"xMatrix_99", L"CobaltBeetle_42",
    L"kSentry_x", L"Naomi_2001", L"Zane_01", L"Solely_Silas", L"rBane", L"PolarCanyon_21", L"Brock_09", L"vSurge_04",
    L"Zoey_06", L"Solely_Sawyer", L"QuickNomad_21", L"sRelic_x", L"kZenon_99", L"rStrobe_x", L"zStalker_x0", L"DefNot_Gunner",
    L"rCinder_x", L"zVigil_07", L"Ruby_23", L"Dalton_2003", L"SilverRebel_77", L"Jayden_2009", L"iiEmber_99", L"FrostyFox_77",
    L"vHemera_GG", L"Santiago_FN", L"Ashton_77", L"Entirely_Elias", L"SilverNinja_77", L"LuckyReef_07", L"sEternity_GG", L"ChillCanyon_X",
    L"Merely_Michael", L"iiHaze_GG", L"rAether_x", L"Declan_2006", L"Jaxon_2006", L"BrazenScout_X", L"kUtopia", L"MightyWalker_07",
    L"Deftly_Dawson", L"iiTz_Trace", L"Nora_2006", L"CosmicBeacon_X", L"MysticBandit", L"zVandal_x0", L"ItsJustNova", L"WildGale_GG",
    L"Pierce_2009", L"oCosmo_99", L"Justly_Joshua", L"Nathaniel_15", L"DustyWaffle_07", L"Jacob_2002", L"Harrison_2004", L"SaltyDrifter_42",
    L"oChaos_99", L"Theodore_15", L"Clara_TTV", L"NobleGale_X", L"Atticus_08", L"kNyx_GG", L"Aubrey_02", L"SturdyHornet_21",
    L"Brooke_2002", L"VibrantMango_", L"vLegacy_x0", L"Isaiah_x", L"oNebula_04", L"sAstral_x", L"xCobalt_GG", L"vValhalla_x0",
    L"rMiracle_07", L"Aubrey_77", L"AmberHawk_77", L"Greatly_Gael", L"kAether_", L"sSentry_GG", L"Kingston_2001", L"xVector_99",
    L"Sophia_2002", L"qPhantom_04", L"kVertex_", L"ArcticBiscuit_42", L"ItsJustEleanor", L"Vance_2006", L"dOsprey_GG", L"SleekChaser_",
    L"Vincent_2004", L"Matthew_06", L"kStyx_GG", L"Eden_2002", L"sParadise_07", L"oEuphoria", L"Waylon_15", L"LiquidBeacon",
    L"DarkSurfer_", L"zArcadia_x0", L"Cole_07", L"qPinnacle_GG", L"Just_Abigail", L"Teagan_12", L"Evenly_Eliana", L"Cyrus_21",
    L"SturdySpark_42", L"DefNot_Kaiden", L"xInfinity_07", L"Aurora_TTV", L"Avery_14", L"oRune_07", L"Brooks_03", L"DefNot_Kyler",
    L"rAura_x0", L"iiTz_Kellan", L"SleekBeast_42", L"dAsgard_", L"Heath_TTV", L"Reid_2002", L"iiHelix_", L"Leo_10",
    L"vValkyrie_04", L"Reagan_04", L"CrankyCheetah_", L"TimberWarden_GG", L"dLethe_07", L"Not_Pierce", L"dSiphon_04", L"BrazenWarden_GG",
    L"Merely_Mia", L"vWraith_x", L"Ridge_2006", L"Jason_2006", L"Ezra_TTV", L"s Haze", L"vStyx_x0", L"Deeply_Dylan",
    L"dRavage_x0", L"IronAnvil_07", L"SleekRobin_21", L"rKrono_99", L"rTartarus_x0", L"ItsJustOwen", L"Real_Stella", L"BrazenSentry_77",
    L"kDawn_GG", L"IronGuardian", L"oMiracle_99", L"RapidWarden_99", L"Waylon_FN", L"Ezekiel_2001", L"Isabella_02", L"Jackson_x0",
    L"FierceVault_99", L"Entirely_Emery", L"Fiona_88", L"Jason_YT", L"VelvetRider_21", L"Grant_23", L"zFrost_99", L"sVerve_04",
    L"xPhase_x0", L"iiSanctuary_GG", L"Rarely_Rowan", L"iiAbyss_07", L"rReverie_", L"Serenity_2001", L"Ella_15", L"Ivy_2005",
    L"Hazel_23", L"vClaw_99", L"Delilah_99", L"Sadie_GG", L"Not_Rowan", L"Jaxon_12", L"dPhanes_04", L"GildedGunner_77",
    L"Gabriel_2010", L"dStrobe_04", L"Ryder_14", L"zRaptor_x0", L"xErebus_GG", L"kNova", L"qShard_x", L"QuietPanther",
    L"Jameson_10", L"xOrigin_99", L"Jaxon_15", L"NobleCheeto", L"Entirely_Ellie", L"xAvalon_GG", L"kZephyr_07", L"Kip_12",
    L"ScarletOtter", L"Joshua_22", L"qFable_GG", L"xRelic_07", L"x Prism", L"Vance_2005", L"oRaptor_99", L"FierceCookie_99",
    L"Camden_FN", L"iiKrono_x", L"kEcho_GG", L"qInfinity_GG", L"BrazenEcho_99", L"Ronan_Plays", L"NeonSamurai_07", L"SubtleSparrow_77",
    L"iiSnipez_07", L"Abigail_2007", L"Dylan_22", L"dOmen_07", L"Anthony_88", L"Garrett_Plays", L"FierceViper_X", L"ShiftyBiscuit_GG",
    L"Lily_YT", L"Eleanor_12", L"Madison_07", L"FadedRover_X", L"xKrono_99", L"Nolan_FN", L"PrimalRider_77", L"RowdyMoose",
    L"Hunter_05", L"ToxicCanyon_", L"Isabella_10", L"Ryan_Plays", L"EmeraldHawk", L"qHalo", L"dCortex_x", L"ItsJustSummer",
    L"rCortex_", L"dSable_x", L"Not_Ozzie", L"SneakyRhino_07", L"kAstral_", L"BleakMonk_42", L"dChronos_GG", L"Wildly_William",
    L"Only_Eleanor", L"Bennett_2007", L"Ryder_22", L"Brody_FN", L"dClaw", L"Julia_07", L"oTorrent_GG", L"kStalker_x",
    L"Trace_11", L"iiTz_Jackson", L"iiTartarus_99", L"Liam_2002", L"qRadiance_04", L"Flynn_x", L"LuckyOsprey_", L"xAether_GG",
    L"Autumn_2009", L"rOnyx_", L"Garrett_02", L"ii Zephyr", L"sHalcyon_99", L"CopperSpark_GG", L"zTether", L"TimberWarden_99",
    L"Elliott_2005", L"Daisy_11", L"kPhase_07", L"Christopher_GG", L"YoIts_Rhys", L"StormyMoose_77", L"sNirvana_04", L"Santiago_02",
    L"Hunter_06", L"Briggs_04", L"rAstral_99", L"iiVigil_04", L"dTether_99", L"kSol_x", L"s Sol", L"Bentley_09",
    L"QuickSentry_42", L"Hunter_2002", L"vTempest_x", L"iiStasis_07", L"rRadiance_x0", L"Only_Caleb", L"Atticus_YT", L"DriftingValley_X",
    L"CalmWaffle_99", L"rPulse", L"Micah_2004", L"Mostly_Madelyn", L"iiVandal_x0", L"xBlaze_GG", L"HeyIts_Jack", L"BleakColossus_42",
    L"rZephyr_07", L"Zachary_2009", L"Ava_05", L"LurkingVault_GG", L"Luna_2005", L"sPinnacle_x", L"vOurea", L"TimberPanther_21",
    L"Ryder_2006", L"Hudson_2009", L"vTriton_GG", L"Sadie_03", L"rAbyss_x0", L"CrankyRover_42", L"Brody_02", L"oDrift_x0",
    L"WildArrow_07", L"Evan_21", L"QuietCondor_42", L"Honestly_Holden", L"BriskPilot_21", L"Ellis_04", L"xHemera_x", L"GildedSparrow_99",
    L"kMystic_07", L"Real_Kaiden", L"xNexus_07", L"ii Ignite", L"CalmCobra_21", L"Logan_x0", L"ArcticSpark_07", L"ItsJustEzra",
    L"ItsJustGage", L"PaleHeron_07", L"Callie_2010", L"WildHornet_X", L"sSovereign_", L"xKestrel_", L"Evenly_Emilia", L"ArcticMammoth_21",
    L"TwistedMoth_21", L"Emmett_2002", L"Atticus_2003", L"SmokyVoyager_07", L"dOurea_99", L"Jack_2009", L"Vincent_2003", L"PolarGale_21",
    L"Purely_Paisley", L"Everly_x0", L"Wyatt_11", L"SolarBlizzard_21", L"August_11", L"Christian_04", L"qSurge_x", L"SleekRider_77",
    L"Gabriel_01", L"ItsJustElena", L"qSiphon_99", L"Aurora_07", L"xArcadia_99", L"dSolstice_", L"iiAero_04", L"Ian_09",
    L"LuckyPirate_GG", L"rChaos_07", L"sAvalon_x", L"Braxton_2002", L"rThalassa_GG", L"xExile_07", L"iiSpectre_99", L"Entirely_Elijah",
    L"dAvalon_", L"dBane", L"Jason_11", L"PrimalWalker_21", L"iiLoom_GG", L"VelvetHeron_21", L"Only_Cameron", L"VelvetWeasel_07",
    L"zCobalt", L"sKrono_x0", L"sAegis_x0", L"Kyler_15", L"rKrono_07", L"ArcticEmber_X", L"iiZest_07", L"Honestly_Hudson",
    L"qSol_04", L"xHarbinger_07", L"rGoliath_", L"qNomad_99", L"Wholly_Wesley", L"VividSniper_", L"kCosmos_04", L"Just_Isaiah",
    L"zStalker", L"PaleFlare_77", L"ObsidianAnvil", L"BrightBeacon_X", L"BrightRelic_", L"Lane_14", L"rEternity_07", L"sPhantom",
    L"rVigor_", L"Sienna_x", L"Wildly_Wyatt", L"GrizzlyMango_77", L"HeyIts_Zachary", L"Clearly_Colt", L"Cole_YT", L"rVanguard_07",
    L"Brock_TTV", L"BrazenDrifter_", L"Harrison_09", L"SubtleMonk_77", L"SubtleGolem", L"GildedMoose_GG", L"IronPirate_77", L"sCatalyst_x0",
    L"qErebus_x", L"CrankyRider_99", L"SleepyCrag_99", L"sPulse_99", L"qHavoc_04", L"xStalker_99", L"zCatalyst_99", L"Avery_GG",
    L"Leo_09", L"WickedCougar_", L"GrizzlyCactus", L"StaticWeasel_GG", L"iiSanctuary_99", L"sGlade_", L"xSol", L"xRenegade_",
    L"kOmen_", L"x Strafe", L"iiTz_Kip", L"Gael_05", L"Not_Ryder", L"Jasper_15", L"Clara_05", L"ObsidianRobin_",
    L"xCatalyst_x", L"ItsMe_Ashton", L"Brock_2003", L"Evan_2003", L"iiVortexx_x0", L"vSerenity_", L"Benjamin_x0", L"Not_Faith",
    L"dNyx", L"Rapidly_Roman", L"Hadley_2007", L"kRift_GG", L"iiGlade_99", L"NeonPilot", L"rMiracle_99", L"Silas_Plays",
    L"Not_Nova", L"ToxicSurfer_42", L"LunarGunner_", L"rVapor_x0", L"Reagan_2002", L"Mia_2010", L"ArcticSeeker_X", L"Swiftly_Santiago",
    L"sLoom", L"FadedMoth_X", L"Enzo_GG", L"GrizzlySentry_21", L"Crisply_Chase", L"dArcadia_x", L"Purely_Parker", L"SubtleRunner_77",
    L"SmokyHunter", L"iiSlate_x0", L"Wholly_Weston", L"YoIts_Hunter", L"oChronos_", L"Miles_2002", L"ItsMe_Wesley", L"SleepyBandit_21",
    L"David_01", L"xRelic", L"Milo_22", L"Emily_2001", L"xEden_x0", L"Gage_12", L"IronPirate_X", L"Maverick_11",
    L"x Dawn", L"Faith_06", L"Abigail_2004", L"Softly_Serenity", L"George_88", L"PrimalAnvil_77", L"oOurea_04", L"TimberMammoth_GG",
    L"dOutlaw_", L"zBane_GG", L"Mackenzie_2003", L"sTempest_x", L"rSerenity_04", L"Everly_06", L"dZealot_99", L"QuietBiscuit_07",
    L"iiTz_Leo", L"Knox_2001", L"WhoIsCamden", L"kZenith", L"rLyric_", L"LunarBiscuit", L"Cooper_YT", L"CrimsonRidge_21",
    L"rCipher_", L"Kellan_21", L"Vance_04", L"ShiftyCrag_99", L"rDawn_07", L"WildRunner_X", L"Lincoln_77", L"ItsJustOzzie",
    L"oTalon_x0", L"Not_Willow", L"Bentley_2008", L"BleakBiscuit_99", L"IronRebel_", L"sInfinity_99", L"Merely_Miles", L"Dante_GG",
    L"ItsJustBeckett", L"rProwl_x", L"FadedRider_77", L"ShiftyBandit_21", L"rJinx_x0", L"xLyric_07", L"Matteo_2003", L"dDawn_x0",
    L"NobleCobra_42", L"sScythe_x", L"George_15", L"BriskBeacon_21", L"Real_Melanie", L"oJinx_07", L"SolarValley_X", L"RapidRobin_GG",
    L"v Lyric", L"Holden_2009", L"Aurora_15", L"oApex_99", L"Calmly_Clara", L"iiTz_Max", L"Santiago_14", L"ShadowWarden_GG",
    L"rStatic_99", L"vSolstice_99", L"VividSurfer_GG", L"Dax_12", L"Greatly_Gavin", L"ObsidianSpark_", L"iiAnanke_GG", L"zNexus_x",
    L"Sebastian_2004", L"TwistedBadger_", L"kGoliath_", L"Aiden_TTV", L"LunarQuiver_X", L"Chloe_2001", L"Miles_77", L"Josiah_09",
    L"WickedMoth_77", L"Gladly_Garrett", L"xClaw_GG", L"Mostly_Mackenzie", L"Enzo_21", L"Mateo_23", L"iiLethe_04", L"YoIts_Sawyer",
    L"NobleMango_77", L"Maverick_08", L"BleakCobra_99", L"HollowHornet_21", L"Callie_TTV", L"oVapor_x", L"oDraco_07", L"Colby_06",
    L"Ryan_2002", L"YoIts_Lincoln", L"Ozzie_15", L"Kaden_x", L"rFrost_04", L"David_2006", L"Delilah_09", L"Noah_2001",
    L"x Drift", L"kEclipse_04", L"Just_Nico", L"Santiago_03", L"Just_Matthew", L"Brooks_2006", L"Hudson_2007", L"ShadowMonk_99",
    L"QuietMonk_GG", L"Fiona_Plays", L"Hayes_2002", L"QuietGuardian_42", L"Not_Tate", L"GildedHarbor_", L"xDestiny", L"WickedOsprey_21",
    L"Just_Zoey", L"Warmly_William", L"DustyCougar_07", L"ShiftyPickle_GG", L"zTranquil_07", L"oEcho_04", L"Jasper_07", L"vTitan_GG",
    L"iiTz_Lincoln", L"Kaden_22", L"Christian_21", L"dStatic_04", L"Tanner_2003", L"rNirvana_GG", L"Luke_04", L"GoldenCookie_",
    L"FrostyNomad_42", L"HeyIts_Thomas", L"Briskly_Beau", L"Gage_15", L"xPontus_", L"Luna_22", L"Spencer_2004", L"DarkVoyager_07",
    L"sTalon_04", L"Lydia_2005", L"zTorque_07", L"zDraco_99", L"Sadie_2002", L"Oliver_03", L"dSentry_07", L"CobaltWaffle_07",
    L"qVibe_x0", L"DefNot_Xavier", L"RowdyRhino_", L"oOdyssey_04", L"oOsprey_07", L"Rarely_Ronan", L"zCinder_GG", L"GrizzlyRebel_77",
    L"Softly_Sofia", L"sNyx_x", L"rTitan_04", L"iiVandal_x", L"GhostRanger_99", L"sTitan_GG", L"qBane", L"YoIts_Cameron",
    L"o Phase", L"MellowRidge_77", L"dGlade", L"Just_Roman", L"WhoIsNolan", L"dFringe_x0", L"Faith_2006", L"Trace_22",
    L"oSable_04", L"sAstro_07", L"Pierce_2003", L"Matthew_15", L"dDraco_04", L"YoIts_Delilah", L"FuzzyOsprey_07", L"Jett_08",
    L"vValkyrie_", L"iiCrest_x", L"Micah_04", L"Micah_22", L"vVertex_99", L"Vividly_Vivian", L"vStrobe_GG", L"Reagan_2007",
    L"Landon_04", L"r Vandal", L"dTorque_04", L"vRavage_x0", L"LazyDrifter_42", L"iiShard", L"vLoom_", L"TimberOtter_77",
    L"SmokyNinja_42", L"Kip_FN", L"BrightSniper", L"LiquidCanyon_77", L"Luna_2003", L"Santiago_07", L"zSentry_07", L"dDestiny_",
    L"zStrobe_x", L"IronSparrow_GG", L"z Siphon", L"TwistedRover_GG", L"iiTz_Tate", L"dAstro_x0", L"Faith_88", L"Autumn_05",
    L"qTempest_x0", L"ToxicRelic_42", L"QuickRover_", L"iiArcane", L"Jonathan_01", L"dGlade_x0", L"Ian_GG", L"Joshua_77",
    L"Brock_88", L"Hudson_99", L"dValhalla_x0", L"Micah_02", L"Just_Ellis", L"Callum_2009", L"SubtleHeron_GG", L"vStrafe_GG",
    L"Matteo_GG", L"Matteo_99", L"MightyPilot_GG", L"Sullivan_14", L"iiOrigin_04", L"David_2002", L"vSiphon_04", L"SubtleBeast_21",
    L"kSerenity_07", L"GoldenGolem", L"WildChaser_99", L"Angel_2004", L"vSol", L"Rowan_2003", L"Julian_05", L"DriftingNomad_77",
    L"qGlade_GG", L"Vividly_Violet", L"v Aether", L"Kingston_12", L"rSnipez_99", L"Christopher_99", L"sChasm_07", L"Only_Jackson",
    L"Parker_08", L"ItsJustSophia", L"oRelic_", L"BrightBlizzard_", L"SleepyHawk", L"xDynasty_07", L"Alice_2004", L"xSerenity",
    L"Spencer_Plays", L"d Vandal", L"HollowBadger", L"dHalo_99", L"kAegis_x", L"NobleWasp_", L"Aiden_YT", L"oQuake_04",
    L"YoIts_Robert", L"Only_Kinsley", L"sStyx_07", L"iiHemera_", L"vStasis_x0", L"iiHemera_99", L"r Pulse", L"GildedTyphoon_99",
    L"MellowRaven_GG", L"Jayden_GG", L"Waylon_05", L"PrimalRobin_21", L"kTempest", L"zPyro_", L"sTorque_04", L"Delilah_07",
    L"Evan_22", L"sClaw_", L"qThalassa_", L"Finley_GG", L"rWarden_99", L"zSpectral_GG", L"vOurea_x0", L"Landon_2010",
    L"iiNova", L"xHorizon_04", L"qZealot_", L"SmokyReef_07", L"vEchoes_04", L"Kip_14", L"Bentley_03", L"Easton_2003",
    L"rParadise_x", L"rVector_04", L"MightyPanda_GG", L"Elliott_15", L"rRune", L"dPyro_07", L"iiClinch_99", L"BrazenBiscuit_X",
    L"rHarmony_", L"Barely_Brooke", L"sVex_x0", L"Ruby_x", L"rTempest", L"dSnipez_", L"qShard_99", L"Kaiden_04",
    L"sSilhouette_GG", L"qClaw_04", L"rHaven_07", L"qOutlaw_", L"Deeply_Dante", L"dNexus_07", L"kAero_x0", L"EmeraldRanger_42",
    L"zPontus_07", L"IronBandit_99", L"Only_Aurora", L"Lane_2010", L"Kyler_07", L"rStatic_x", L"Nolan_09", L"SolarAnvil_",
    L"qPhanes_07", L"Santiago_22", L"s Eden", L"iiCortex", L"ShiftyTitan_42", L"Easton_14", L"Bennett_2002", L"Evenly_Elizabeth",
    L"Milo_21", L"dExile_x", L"TheReal_David", L"VividNinja_99", L"Layla_FN", L"kOlympus_x", L"HeyIts_Emily", L"xTranquil_",
    L"StormyNinja_21", L"Santiago_2005", L"s Snipez", L"DustyPanther_99", L"Drake_99", L"DriftingFox_07", L"Paisley_2008", L"CopperTrooper_42",
    L"Hadley_YT", L"TheReal_Joseph", L"qSurge_", L"z Drift", L"Michael_77", L"xHavoc_99", L"Colt_10", L"zPontus_GG",
    L"Orion_TTV", L"Madelyn_x0", L"xOnyx", L"RustyScout_99", L"dZest_", L"zSovereign_07", L"Elijah_14", L"rEclipse_x0",
    L"StaticRhino_77", L"Hadley_FN", L"Sullivan_07", L"Only_Matteo", L"xSlate_", L"Chase_99", L"Hadley_04", L"FuzzySpotter_21",
    L"Clearly_Caleb", L"Charles_02", L"Kai_14", L"Only_Evan", L"Isla_2008", L"DarkCrag_77", L"qThalassa_GG", L"Emily_TTV",
    L"TheReal_Nathan", L"Andrew_2001", L"vEclipse_x", L"Claire_08", L"Eden_04", L"Vivian_FN", L"qZealot_GG", L"Calmly_Chloe",
    L"Nathaniel_08", L"oGale_", L"Ella_x0", L"IroncladSamurai", L"sVex", L"Joshua_2007", L"Ian_02", L"ObsidianVoyager",
    L"ItsJustChase", L"Oliver_07", L"Finley_2006", L"dZealot_04", L"Spencer_GG", L"ArcticRidge", L"iiNirvana_GG", L"dEmber_x",
    L"qNomad_GG", L"iiCortex_", L"sVortex_99", L"RustyBlizzard_21", L"Aubrey_x0", L"qSolstice_99", L"Gabriel_14", L"Ridge_2003",
    L"Crisply_Clara", L"Gideon_04", L"StormyRobin_21", L"FierceSeeker_42", L"Joshua_02", L"Declan_11", L"x Zealot", L"iiDestiny_",
    L"rPyro_GG", L"LazyGale_21", L"Nathaniel_YT", L"vFringe", L"rRenegade_x0", L"Matthew_22", L"Kaylee_22", L"Elliott_07",
    L"HeyIts_Maya", L"GrizzlyWasp", L"iiTz_Camila", L"DefNot_Elijah", L"Nora_06", L"rOutlaw_07", L"Softly_Shane", L"ChillRover_07",
    L"FierceBison_77", L"zClaw_x", L"Aaron_FN", L"Just_Ezra", L"vOdyssey", L"kScythe_07", L"SavageGale_07", L"MellowCanyon_77",
    L"Only_Sullivan", L"Cooper_05", L"Not_Daniel", L"CrankySamurai_42", L"iiTz_Leonardo", L"xVapor", L"MysticNinja_07", L"zScythe_x",
    L"FadedHunter_X", L"HeyIts_Matteo", L"YoIts_Daisy", L"ShiftyFlare_X", L"Warmly_Wesley", L"DefNot_Drake", L"Brielle_2005", L"Greyson_12",
    L"xStalker_", L"CrimsonEcho_21", L"zDusk_", L"ScarletOsprey_21", L"SolarHarbor_", L"o Torque", L"vValor_99", L"Vastly_Vincent",
    L"dPrism_x", L"kAegis_04", L"sGlitch", L"GoldenHunter_99", L"zNirvana_", L"Easton_2009", L"Thomas_2003", L"dPrism_",
    L"Vivian_02", L"vValor", L"vSable_99", L"SilverBandit_21", L"Vivian_2003", L"PolarOsprey_42", L"Beckett_21", L"VibrantCheeto_42",
    L"qTether_x0", L"Colby_2002", L"WickedOsprey", L"Hudson_07", L"xJinx_x0", L"d Zenon", L"Neatly_Nathan", L"sSanctuary_GG",
    L"dNebula_", L"dGoliath_", L"MightyHeron_21", L"Carlos_Plays", L"Sadie_2007", L"Thomas_GG", L"vRogue_x", L"zHavoc_07",
    L"ScarletCrag", L"ItsJustAlice", L"Nolan_2010", L"CrankyMammoth_X", L"Crisply_Cora", L"FierceScout_42", L"Mostly_Maya", L"IroncladTitan_07",
    L"rMirage_x0", L"Isabella_2003", L"Just_Eli", L"NeonFalcon_X", L"Justly_Julian", L"Hudson_77", L"Ariana_77", L"ChillSummit_77",
    L"Ryan_x", L"sOrigin_GG", L"kMiracle_99", L"Jonathan_88", L"Isaiah_22", L"CosmicBeast_42", L"GildedRidge_X", L"SilverBeast_07",
    L"Colt_2010", L"Judah_TTV", L"YoIts_Ryan", L"dHavoc", L"Jameson_08", L"kValhalla_04", L"SmokyMoose_42", L"Ava_77",
    L"Vance_2001", L"Camila_GG", L"Isaiah_08", L"Greatly_Grayson", L"Dylan_2006", L"iiTz_Spencer", L"v Pontus", L"Aurora_99",
    L"BleakBadger_21", L"sStrafe_99", L"xHorizon_07", L"GildedWalker_99", L"Justly_Joseph", L"zVapor_99", L"Trace_2001", L"Sofia_77",
    L"SneakyCougar_", L"Declan_88", L"qPulse_07", L"MightyTyphoon_21", L"BrightGuardian", L"John_99", L"xHaze_04", L"iiCrest_x0",
    L"Briskly_Brock", L"Not_Kai", L"sStatic_07", L"QuietBlizzard_42", L"zHarmony_04", L"LazyMarten_07", L"Zoey_x", L"dBane_",
    L"vIgnite_", L"zZenith", L"kFrost", L"AmberCrane", L"zNova_", L"kHelix_07", L"ItsJustGarrett", L"rLegacy_x0",
    L"iiRaptor_x0", L"kVertex", L"kMatrix_04", L"Crisply_Chloe", L"Gael_04", L"sPhase_99", L"Ashton_07", L"Grant_11",
    L"Hadley_03", L"TheReal_Archer", L"Trace_99", L"MightyBlizzard_X", L"HeyIts_Ronan", L"r Shade", L"DefNot_Arlo", L"WhoIsHailey",
    L"Jackson_03", L"qCrest_GG", L"GildedAnvil", L"Cyrus_04", L"CopperFinch_07", L"rEmber_", L"Luna_03", L"xOmen_",
    L"oAegis_07", L"sEchoes_", L"BleakJaguar_X", L"Dallas_2008", L"Bennett_99", L"KeenCobra_07", L"TheReal_Quinn", L"sShard_GG",
    L"ItsMe_Eden", L"Sadie_FN", L"Zane_2005", L"Only_Bennett", L"Gael_23", L"Garrett_22", L"zUtopia_99", L"Only_Shane",
    L"Just_Aiden", L"LiquidArrow", L"Brayden_77", L"Aubrey_2002", L"Chloe_2009", L"SleekSentry_77", L"dTartarus_04", L"vSilhouette_x0",
    L"VividHawk_99", L"Elliott_2007", L"ItsJustIsla", L"SmokyDrifter_99", L"sEmpire_04", L"iiParadise_x0", L"rVandal_99", L"ShiftyBeacon_GG",
    L"dSpecter_GG", L"Wholly_Wyatt", L"z Echo", L"WickedBeetle_X", L"dTether_", L"Jonathan_15", L"Nora_x0", L"Elijah_22",
    L"RapidBadger_99", L"Evenly_Everett", L"Ryder_TTV", L"ItsJustRyder", L"oDrift_GG", L"ii Shard", L"vOlympus_07", L"oVandal_GG",
    L"Only_Penelope", L"Jonathan_06", L"vTalon_99", L"Easton_TTV", L"rAstral_x0", L"Evelyn_09", L"Brody_99", L"FierceCookie_GG",
    L"Pierce_09", L"LuckyBeast_77", L"Tobias_01", L"dValor_99", L"zKrono_04", L"RapidKnight", L"Emery_2002", L"PaleHarbor_07",
    L"xValhalla_07", L"xWraith_", L"Hank_TTV", L"Barely_Brooks", L"iiUtopia_x0", L"xAstro_", L"Boldly_Brody", L"ItsJustIsabella",
    L"rProwl", L"Delilah_77", L"Jaxon_x0", L"CrimsonSniper_42", L"qSol_GG", L"DustyArrow_77", L"xTether", L"dRhythm_04",
    L"Justly_Jett", L"Logan_09", L"Not_Gianna", L"xGlade_", L"Judah_88", L"Reid_12", L"dSlate_99", L"TheReal_Naomi",
    L"Isaiah_23", L"Nico_06", L"Boldly_Bentley", L"iiInfinity_x", L"Just_August", L"Gael_Plays", L"Ezra_11", L"iiTz_Mackenzie",
    L"GhostSurfer_", L"sZenith_", L"iiBliss_", L"Lily_09", L"Cameron_GG", L"Aaron_2005", L"kRavage_", L"GrizzlyRider_21",
    L"KeenViper_21", L"Mateo_2003", L"Faith_15", L"Grayson_10", L"Lane_77", L"Fiercely_Fiona", L"kFlux_x", L"Bennett_14",
    L"kVex_x", L"Barely_Bentley", L"Kaylee_04", L"Holden_x0", L"xWarden_04", L"EchoingAnvil_X", L"xHaze_", L"vCosmos",
    L"Mason_x", L"MellowLynx", L"zMatrix_07", L"Aiden_07", L"ItsJustDeclan", L"Swiftly_Sienna", L"Ezra_2001", L"Entirely_Emma",
    L"DustyRaven_21", L"Reid_2003", L"Lydia_11", L"LurkingGale_21", L"oMatrix_GG", L"Clara_GG", L"MightyGolem_99", L"HollowSparrow_21",
    L"rHorizon_GG", L"Sophia_08", L"Real_Austin", L"TheReal_Leonardo", L"GildedNomad_21", L"sChaos_07", L"LuckyRebel_X", L"CalmSpark",
    L"MysticGlacier_", L"dChronos_", L"Adrian_2002", L"Jason_x", L"Merely_Matteo", L"xSpectral_", L"Reagan_Plays", L"Zane_2007",
    L"Kayden_2005", L"Lucas_23", L"Scarlett_22", L"DefNot_Colby", L"SlickJaguar_21", L"zOdyssey_04", L"Gavin_YT", L"ArcticBandit_07",
    L"vAether_x0", L"oCortex_x", L"iiTz_Maverick", L"ShiftyQuiver_21", L"oZest_x0", L"oZest_", L"FuzzyBadger_", L"Fiona_09",
    L"Christian_YT", L"iiPulse", L"Real_Sawyer", L"Mostly_Matthew", L"q Drift", L"SubtleCanyon_X", L"Hadley_23", L"SturdyWaffle_99",
    L"SolarLynx_GG", L"SolarBeast", L"vAegis_GG", L"kPrism_GG", L"Kaylee_2010", L"zLoom", L"BrazenMonk_", L"sVex_",
    L"dTempest_x", L"iiCosmos_x", L"qHarbinger", L"oAether_GG", L"qHarmony", L"Easton_2010", L"kScythe_99", L"SavageGlacier_07",
    L"Evan_TTV", L"iiInfinity_99", L"ItsMe_Atticus", L"Eva_2010", L"kThalassa_x", L"rNesoi_99", L"Gladly_Gunner", L"vClinch_GG",
    L"xVigor_GG", L"Austin_23", L"d Phase", L"rHalo", L"xTorque_x", L"Briggs_2010", L"Drake_07", L"zCortex_x",
    L"Asher_06", L"kPulse_99", L"John_03", L"DefNot_Dawson", L"Gladly_Gianna", L"Matteo_2005", L"Merely_Mateo", L"StormyWeasel_99",
    L"LunarEmber_", L"Brielle_23", L"Nora_03", L"PrimalWeasel_77", L"iiSpectre_x0", L"oReign_x", L"Kayden_01", L"IronPanther_77",
    L"Emily_22", L"Sofia_03", L"MightyHawk_21", L"qDestiny_04", L"Eliana_x", L"Aaron_x", L"Madison_14", L"CopperSentry_21",
    L"SleekCobra_77", L"vHalo_07", L"ItsMe_Delilah", L"DefNot_Nathaniel", L"Leonardo_GG", L"Emmett_09", L"QuickWeasel", L"sTitan",
    L"Orion_01", L"Shane_23", L"Evenly_Evan", L"Faith_03", L"s Torque", L"Wesley_11", L"dNova_x", L"Just_Vance",
    L"Bentley_2001", L"Mia_05", L"xNesoi", L"sHelix_07", L"oDynasty_04", L"Gavin_2007", L"vVapor_99", L"vRift_",
    L"Tate_2004", L"John_11", L"SleepyHawk_99", L"rSpecter_04", L"rWraith_07", L"HeyIts_Damian", L"GrimCascade_77", L"rEnigma",
    L"iiTz_Ian", L"x Asgard", L"zAstro", L"Real_Scarlett", L"zCosmo_x0", L"ToxicCookie_", L"zTriton_99", L"Flynn_21",
    L"sZest_GG", L"xRhythm_", L"Greyson_02", L"LurkingOsprey", L"Hailey_03", L"sClaw_x", L"Bennett_03", L"dAnanke_04",
    L"Enzo_FN", L"Frankly_Flynn", L"Bryson_2006", L"IronCheeto_X", L"kOmen_04", L"DarkSniper", L"xDraco", L"Josiah_YT",
    L"rOlympus_GG", L"rSpectre_GG", L"iiDrift", L"SubtlePirate_07", L"Matthew_2005", L"sAero_99", L"s Pulse", L"sSnipez_x",
    L"oEden_x0", L"SmokyCobra_X", L"dAura_x", L"Only_Aaron", L"LunarBeast_X", L"ItsMe_Clara", L"VibrantBeetle_", L"John_10",
    L"ToxicCanyon_07", L"Alice_22", L"oPinnacle_x", L"ii Aura", L"sVertex_x0", L"Aaron_77", L"oJinx_99", L"CrispyRelic_21",
    L"Cole_2001", L"rRelic_99", L"Preston_09", L"William_14", L"Hudson_21", L"zVanguard", L"ItsJustRobert", L"FrostyKnight_99",
    L"Clearly_Colton", L"RapidValley", L"TheReal_Piper", L"FrostyCanyon_", L"TheReal_Maya", L"kRenegade_04", L"xVertex_x0", L"WickedBeetle_07",
    L"sPontus_99", L"CrankyFox_42", L"iiAstro_x", L"sStrata", L"YoIts_Stella", L"Callie_2005", L"Elias_2006", L"Kayden_2006",
    L"Only_Lucas", L"Briggs_2001", L"Ryan_07", L"Clearly_Cyrus", L"SmokyRunner_X", L"Lydia_21", L"Maya_05", L"SneakyVoyager_GG",
    L"qHavoc_99", L"BleakPirate_", L"Boldly_Bennett", L"Greyson_06", L"zVerve_99", L"Leonardo_06", L"SmokySentry_07", L"Briskly_Beckett",
    L"SleekMango", L"Hailey_07", L"PrimalRobin_77", L"sSovereign_99", L"Asher_2006", L"Hailey_YT", L"HeyIts_Isaiah", L"DefNot_Aurora",
    L"WhoIsCaleb", L"Clearly_Chloe", L"vZephyr_", L"Chloe_09", L"sNexus_99", L"Layla_01", L"v Vector", L"q Stasis",
    L"oDaze", L"kTalon_x0", L"Dax_2009", L"ToxicPanda_X", L"vRune_GG", L"Kaylee_x", L"ItsMe_Liam", L"MightyCheetah_X",
    L"iiRadiance_GG", L"sEclipse_x0", L"Andrew_TTV", L"x Prowl", L"Evelyn_22", L"dVortexx_04", L"GrizzlyFinch_X", L"FrostyBadger_99",
    L"Ozzie_21", L"dZealot_07", L"qScythe_x0", L"Only_Hunter", L"zTalon_07", L"kBlaze_04", L"iiGale_07", L"PaleEcho",
    L"Lucas_2008", L"Beau_2009", L"TwistedMoth_42", L"oHalo_99", L"qOrigin_GG", L"Greyson_2002", L"Colby_12", L"Gemma_GG",
    L"zRhythm_07", L"dVertex_99", L"DefNot_Parker", L"iiCipher_", L"z Prism", L"Nash_99", L"Elias_88", L"CobaltPanther_21",
    L"iiTartarus_x0", L"Lively_Luna", L"BrazenBison_21", L"iiTz_Sadie", L"vNomad", L"r Nesoi", L"Dallas_77", L"SmokyRidge_GG",
    L"Emily_06", L"Real_Ronan", L"kRelic_x0", L"ChillMango_99", L"Atticus_2010", L"Serenity_06", L"Beau_2002", L"Dalton_77",
    L"kCosmo_", L"IronRanger", L"Jace_03", L"Ridge_09", L"IronSeeker_42", L"Colby_2004", L"Dallas_2004", L"rVibe_04",
    L"SaltyMammoth", L"Joseph_11", L"Kellan_22", L"Owen_11", L"SubtleRebel_99", L"Matthew_14", L"ItsMe_Brock", L"EmeraldCanyon_99",
    L"Camden_07", L"Nathaniel_2010", L"oVortexx", L"Carter_08", L"Robert_GG", L"Emmett_x", L"HeyIts_Carter", L"GoldenGunner_GG",
    L"Levi_02", L"Just_Aria", L"qEclipse_x", L"xGale_07", L"oSpire", L"zDraco_04", L"Summer_03", L"ObsidianRebel_77",
    L"Declan_TTV", L"Gemma_TTV", L"Paisley_22", L"ii Omen", L"Rowan_77", L"Josiah_03", L"dTriton_04", L"SleepyBiscuit_GG",
    L"Only_Joseph", L"Tristan_21", L"Damian_14", L"sStrobe_", L"qErebus_", L"Only_Delilah", L"IronHornet_42", L"qSpectral_x0",
    L"Scarlett_2001", L"qTorrent_x0", L"sGlitch_", L"dValhalla_04", L"Declan_03", L"vPyro", L"xOmen_x", L"EchoingFalcon_GG",
    L"xAsgard_x0", L"xGale_99", L"TheReal_Oliver", L"SilentWalker_21", L"Quinn_2006", L"q Ourea", L"Willow_03", L"LunarRanger",
    L"vRaptor_", L"Scarlett_02", L"sCrest_04", L"xSpectre", L"TheReal_Wesley", L"Swiftly_Silas", L"Carter_07", L"SleepySpark_21",
    L"oTether_x", L"Cyrus_15", L"vChaos_07", L"Vance_88", L"ItsJustAubrey", L"qValkyrie_04", L"sOsprey_x0", L"Logan_05",
    L"SavageGale_", L"Jack_12", L"Benjamin_21", L"Promptly_Pierce", L"Rarely_Ryder", L"Aubrey_08", L"Kip_06", L"Tristan_22",
    L"GrizzlyCrane_X", L"dZephyr_GG", L"Real_Owen", L"GoldenRanger_07", L"zClaw_", L"vSol_GG", L"oValhalla_07", L"xHelix_04",
    L"vStyx_x", L"SaltyRidge_99", L"zSol_x0", L"QuietRunner_GG", L"Truly_Tyler", L"DarkJaguar_42", L"Kip_03", L"oHemera_",
    L"LurkingReef_99", L"ToxicRidge_", L"SneakyTrooper", L"GrimCactus_X", L"Clearly_Colby", L"Cooper_2009", L"LuckyCondor_GG", L"IronWalker_GG",
    L"Jaxon_2002", L"Isla_88", L"rStalker_04", L"SolarTrooper", L"Nova_x", L"iiTorrent_07", L"Kingston_23", L"Gavin_2001",
    L"o Shard", L"zSiphon_99", L"z Pontus", L"FadedViper_99", L"GrimHeron_07", L"oOsprey_x", L"Orion_77", L"Reagan_TTV",
    L"oJinx", L"Dalton_02", L"kSanctuary", L"Not_Brielle", L"Emilia_2010", L"Deftly_David", L"Skylar_04", L"EchoingSummit_99",
    L"zAstro_99", L"CalmBandit_GG", L"Henry_2005", L"CrimsonPanda_42", L"qVandal_", L"Micah_2010", L"oGoliath_07", L"r Pontus",
    L"dSol_07", L"iiTz_Dax", L"qSol_", L"ItsJustElizabeth", L"dTitan_07", L"Ava_2008", L"Colt_07", L"xStrobe_04",
    L"Luna_YT", L"Jason_2009", L"Nathaniel_x0", L"Sofia_99", L"DustyKnight_07", L"Ronan_07", L"Tate_05", L"Emilia_2001",
    L"q Frost", L"GrimBadger_99", L"Reagan_x0", L"ItsMe_Sebastian", L"WildFinch_77", L"SturdyGlacier", L"Naomi_05", L"dFlux_x0",
    L"SavagePilot_42", L"HeyIts_Grace", L"qAbyss_GG", L"Hudson_TTV", L"rValkyrie_", L"dNexus_x", L"Boldly_Beau", L"o Onyx",
    L"Nash_88", L"LurkingSpotter", L"sOsprey_x", L"Samuel_GG", L"Madelyn_2002", L"WildOtter_42", L"QuietCheetah_X", L"Adrian_2010",
    L"Emma_23", L"zGlitch_99", L"s Raptor", L"vStasis_x", L"Only_Colton", L"Neatly_Noah", L"Sofia_TTV", L"Keenly_Knox",
    L"Josiah_x", L"kSolace_07", L"Kingston_03", L"Evenly_Eden", L"sNova_x", L"Zane_14", L"LazyScout_42", L"Orion_11",
    L"Sloane_x", L"iiTz_Holden", L"Zoey_2005", L"Delilah_23", L"SlickEmber", L"sLyric_04", L"Evan_01", L"Real_Piper",
    L"zCipher_99", L"iiTz_Cameron", L"CrankyHawk_07", L"PrimalNomad_21", L"Asher_01", L"sFable_07", L"iiFrost_", L"TheReal_Zachary",
    L"Brayden_2008", L"Real_Sadie", L"ArcticSeeker_", L"xStyx_x0", L"dEden_", L"vGlitch", L"Real_Rowan", L"Nathaniel_10",
    L"Quinn_08", L"oVapor_GG", L"Cooper_77", L"oArcadia_x", L"William_11", L"Luke_07", L"Anthony_10", L"Brayden_FN",
    L"vThalassa", L"Emmett_88", L"zOlympus_99", L"kWraith_x", L"xVerve_x", L"Tate_14", L"LuckyBeetle_", L"CobaltPickle_99",
    L"GrimTrooper_X", L"xStrafe_99", L"ShadowBison", L"Real_Cameron", L"ShiftyCascade_", L"QuickMoth", L"Nora_14", L"Benjamin_06",
    L"WildOtter_07", L"Emily_05", L"v Wraith", L"k Ourea", L"Colt_Plays", L"vScythe_x0", L"Eli_88", L"k Abyss",
    L"sNomad_x0", L"rSolstice_07", L"Jackson_21", L"Sadie_2006", L"xGoliath", L"Santiago_TTV", L"Pierce_05", L"VelvetCheeto_GG",
    L"TheReal_Dax", L"xOdyssey_", L"vObsidian_04", L"vTartarus", L"Hadley_TTV", L"SleekPirate_X", L"Dante_08", L"sZephyr_GG",
    L"q Onyx", L"Beau_08", L"qLoom_x", L"Caleb_TTV", L"Daisy_23", L"Greatly_Grace", L"Keenly_Kaylee", L"rSovereign_07",
    L"xLegacy_GG", L"Asher_x0", L"dMatrix_07", L"Kellan_2009", L"RustyWizard_21", L"TheReal_Jason", L"vVandal_", L"Liam_TTV",
    L"xSpecter_GG", L"Flynn_99", L"iiTz_Felix", L"v Sol", L"ArcticCrane_42", L"dDaze_GG", L"Deeply_Declan", L"kFable_99",
    L"WhoIsGemma", L"zChasm_x", L"Vance_2003", L"rZenon_99", L"dGlade_07", L"xArcane_x0", L"SturdyBeast_", L"SolarCrane_77",
    L"Avery_2008", L"Elizabeth_x0", L"vStalker_x", L"CrankyBeacon", L"WhoIsPenelope", L"Kip_10", L"Elliott_21", L"MysticSurfer_GG",
    L"qSlate_04", L"Beckett_2001", L"Quinn_88", L"vCipher_x0", L"Claire_x", L"qIgnite_GG", L"Eden_2003", L"vWarden",
    L"q Dusk", L"ItsMe_Kai", L"Real_Mateo", L"Camden_21", L"xChaos_GG", L"ShiftyRhino", L"vEmpire_x", L"dBlaze_07",
    L"Oliver_FN", L"iiTz_Tristan", L"qKrono", L"iiDusk_GG", L"Lane_08", L"oSpecter_99", L"qPhantom_x", L"TheReal_Carlos",
    L"Simply_Sadie", L"WildVoyager_42", L"Briskly_Bodhi", L"oMystic_07", L"ItsJustElias", L"Carlos_2002", L"YoIts_Ruby", L"ShadowNomad_X",
    L"xSniperWolf", L"Kayzo_YT", L"NoScopeNate", L"ToxicTurtle77", L"GhostRider_99", L"Zyphr", L"Frostbyte_TTV", L"LilJimmy2009",
    L"SweatyMango", L"BuilderBob_42", L"Dr4gonSlay3r", L"CrankKing", L"NightOwlGG", L"Blitzkrieg_X", L"TacoTuesday88", L"PixelPanda",
    L"MrBushCamper", L"ShadowStrike21", L"Vortexx", L"JustAFloss", L"CaptainCrunchy", L"TheRealDefault", L"OmegaWolf_", L"HeadshotHarry",
    L"Sk8rBoi_14", L"CoolKid_Max", L"Lemonade_Jay", L"iiFlame", L"BananaBoat_7", L"KingKaiz", L"NoobMaster_69", L"Mystic_Ninja",
    L"Turbo_Tom", L"LlamaDrama22", L"xXSlayerXx", L"Raptor_GG", L"Ruby_Rose", L"EpicGamer2010", L"ChillVibes_", L"Moonwalker88",
    L"Crypt1c", L"ZeroGravity_", L"BigChungus_44", L"Fl1ckGod", L"SilentAssassin", L"SunnyDayz", L"Jaxon_Plays", L"OG_Tilted",
    L"Bacon_Bits99", L"WhyNoW1n", L"Sonic_Boom7", L"Kr4ken", L"FreshPrince_", L"GoldenGoose23", L"StormChaser_X", L"DabOnEm2018",
    L"Cactus_Jack11", L"Mav3rick_", L"PotatoAim", L"LuckyLoot", L"Nova_Strike", L"AquaMan_09", L"Glitchy_TV", L"DeltaForce_7",
    L"SpicyNugget", L"TiltedTom_", L"Wolfie_x0", L"ShotgunSally", L"Bl4zeRunner", L"FuzzyPickles", L"Vexxed", L"MrLoot_Llama",
    L"Cheeto_Dust4", L"Phantom_Ace", L"Ty_The_Guy", L"NinjaTurtl3", L"BlueBerry_Pie", L"Zapdos_99", L"ProBuilder_Z", L"SnipeyMcSnipe",
    L"Kenzo_YT", L"HypeTrain42", L"Rocket_Rex", L"IceColdKilla", L"Jumpman_23", L"Cosmic_Kitty", L"Dusty_Divot8", L"HungryHippo_",
    L"Echo_Six", L"Wildcat_Wes", L"Peely4Life", L"SlurpJuice_", L"Rookie_Ray", L"AimAssist_Andy", L"Groot_Gamer", L"Lazer_Tag88",
    L"CrispyChicken_", L"MidnightMoss", L"Viper_Venom", L"Daisy_Duke07", L"TheSaltyOne", L"Bolt_Action_Bri", L"Panda_Express", L"KiloWatt_",
    L"SweetChinMusic", L"Juno_x", L"RetailRowRat", L"xTrickShotx", L"Mango_Mike12", L"FlossBoss3000", L"Zeke_The_Freak", L"Pancake_Pete",
    L"Atomic_Annie", L"Shifty_Sam", L"CloudSurfer_", L"Tomatohead_Tim", L"BrickByBrick", L"Rage_Quit_Ray", L"Nebula_Nick", L"Kaylee_Plays",
    L"Brandon_2004", L"xKryptic_", L"ItsJustLucas", L"zVelo", L"Tyl3r_05", L"MasonPlays_", L"iiTz_Connor", L"Not_Dylan",
    L"logan_smith06", L"Aiden_x", L"Caleb_YT", L"xX_Hunter_Xx", L"Noah_2005", L"Ethan_GG", L"Liam_04", L"Jayden_99",
    L"Karter_x", L"Owen_Plays", L"Gavin_07", L"Carter_23", L"Wyatt_TTV", L"Luke_14", L"Jack_x0", L"Julian_03",
    L"Levi_GG", L"Isaac_2006", L"Gabriel_x", L"Anthony_11", L"Lincoln_08", L"Jaxon_05", L"Asher_YT", L"Christopher_98",
    L"Andrew_x", L"Theodore_07", L"Caleb_12", L"Ryan_2003", L"Nathan_GG", L"Adrian_04", L"Christian_x", L"Maverick_06",
    L"Colton_99", L"Elias_TTV", L"Aaron_05", L"Eli_Plays", L"Landon_21", L"Jonathan_02", L"Nolan_x", L"Hunter_08",
    L"Cameron_YT", L"Connor_15", L"Santiago_04", L"Jeremiah_x", L"Ezekiel_07", L"Angel_99", L"Roman_GG", L"Easton_06",
    L"Miles_x", L"Robert_2001", L"Jameson_05", L"Nicholas_19", L"Greyson_TTV", L"Cooper_03", L"Ian_Plays", L"Carson_x",
    L"Axel_08", L"Jaxson_10", L"Dominic_04", L"Leonardo_x", L"Luca_GG", L"Austin_2002", L"Jordan_23", L"Adam_06",
    L"Xavier_YT", L"Jose_99", L"Jace_x", L"Everett_07", L"Declan_05", L"Evan_Plays", L"Kayden_11", L"Parker_x",
    L"Wesley_04", L"Kai_TTV", L"Brayden_08", L"Bryson_99", L"Weston_x", L"Jason_2003", L"Emmett_GG", L"Sawyer_06",
    L"Silas_x", L"Bennett_05", L"Brooks_14", L"Micah_YT", L"Damian_02", L"Harrison_x", L"Waylon_07", L"Ayden_99",
    L"Vincent_GG", L"Ryder_04", L"Kingston_x", L"Rowan_08", L"George_2005", L"Luis_17", L"Chase_TTV", L"Cole_03",
    L"Nathaniel_x", L"Zachary_06", L"Ashton_Plays", L"Braxton_99", L"Gael_x", L"Tyler_2002", L"Bentley_07", L"Camden_GG",
    L"Beau_04", L"Gavin_x", L"Kaden_12", L"Max_YT", L"Matteo_05", L"Carlos_98", L"Kaiden_x", L"Elliott_06",
    L"Blake_TTV", L"Tristan_03", L"Grant_x", L"Tanner_08", L"vPulse", L"zStrafe", L"xClaw_", L"iiVortex",
    L"oSnipez", L"xVenom_99", L"zKarma", L"v Astro", L"xPhaze_", L"ii Frost", L"oHavoc", L"zRelic",
    L"vzephyr", L"x Apex", L"iiMirage", L"oCipher", L"zBane_", L"vKrono", L"xOnyx_", L"ii Jinx",
    L"oSpectre", L"zSurge", L"vMystic", L"xRogue_04", L"iiTitan", L"oWraith", L"zEnigma", L"vBlaze",
    L"xDusk_", L"iiZenith", L"oQuake", L"zDraco", L"vFlux", L"xNexus_", L"iiPyro", L"oTalon",
    L"zAether", L"vSolace", L"xReaper_99", L"iiValkyrie", L"oPhantom", L"zGoliath", L"vSynergy", L"xObsidian",
    L"iiTempest", L"oVanguard", L"zAbyss", L"vCatalyst", L"xEclipse_", L"iiHarbinger", L"oNomad", L"zOutlaw",
    L"vParadox", L"xRenegade", L"iiSovereign", L"oWarden", L"zZealot", L"vHorizon", L"xMiracle_", L"iiOdyssey",
    L"oPinnacle", L"zRadiance", L"vSanctuary", L"xValor_", L"iiVortex_", L"oLegacy", L"zEmpire", L"vDynasty",
    L"xTrinity", L"iiIllusion", L"oDestiny", L"zEternity", L"vInfinity", L"xHarmony", L"iiSerenity", L"oTranquil",
    L"zHalcyon", L"vEuphoria", L"xBliss_", L"iiNirvana", L"oParadise", L"zUtopia", L"vArcadia", L"xEden_",
    L"iiAvalon", L"oZion", L"zOlympus", L"vValhalla", L"xAsgard_", L"iiTartarus", L"oStyx", L"zLethe",
    L"vErebus", L"xNyx_", L"iiHemera", L"oAether", L"zChaos", L"vChronos", L"xAnanke_", L"iiPhanes",
    L"oNesoi", L"zOurea", L"vPontus", L"xThalassa", L"iiUranus", L"oGaia", L"zCoeus", L"vCrius",
    L"xHyperion", L"iiIapetus", L"oOceanus", L"zPhoebe", L"vRhea", L"xTethys", L"iiTheia", L"oThemis",
    L"ItsKev_", L"Not_Marcus", L"WhoIsDev", L"Just_Tariq", L"YoIts_Sam", L"Real_Dante", L"Im_Kobe", L"HeyIts_Trey",
    L"Only_Malik", L"TheReal_CJ", L"ItsMe_Zack", L"DefNot_Seth", L"Actually_Shane", L"Basically_Ben", L"Mostly_Matt", L"Simply_spencer",
    L"Purely_Paul", L"Truly_Travis", L"Honestly_Hank", L"Frankly_Frank", L"Clearly_Clark", L"Merely_mark", L"Solely_scott", L"Wholly_will",
    L"Fully_fred", L"Totally_todd", L"Entirely_eric", L"Utterly_uri", L"Deeply_dan", L"Greatly_greg", L"Highly_hal", L"Hugely_hugh",
    L"Vast_victor", L"Wide_wade", L"Broad_brad", L"Long_lance", L"Tall_trent", L"High_heath", L"Deep_drew", L"Low_lyle",
    L"Short_shawn", L"Small_saul", L"Tiny_timmy", L"Mini_mike", L"Micro_mack", L"Nano_ned", L"Pico_pete", L"Femto_finn",
    L"Atto_alec", L"Zepto_zane", L"Yocto_yuri", L"Kilo_kyle", L"Mega_miles", L"Giga_gabe", L"Tera_theo", L"Peta_phil",
    L"Exa_evan", L"Zetta_zack", L"Yotta_yale", L"Alpha_alex", L"Beta_blake", L"Gamma_grant", L"Delta_dean", L"Epsilon_eli",
    L"Zeta_zeke", L"Eta_ethan", L"Theta_theo", L"Iota_ian", L"Kappa_kurt", L"Lambda_luke", L"Mu_mark", L"Nu_nate",
    L"Xi_xander", L"Omicron_omar", L"Pi_peter", L"Rho_ryan", L"Sigma_seth", L"Tau_troy", L"Upsilon_uri", L"Phi_paul",
    L"Chi_chad", L"Psi_percy", L"Omega_owen", L"Ruby_04", L"Chloe_Plays", L"Mia_x0", L"Zoe_YT", L"Lily_2005",
    L"Hannah_GG", L"Emma_06", L"Olivia_x", L"Ava_TTV", L"Sophia_03", L"Isabella_99", L"Amelia_x", L"Evelyn_07",
    L"Abigail_Plays", L"Harper_04", L"Emily_x0", L"Elizabeth_YT", L"Avery_08", L"Sofia_GG", L"Ella_2006", L"Madison_x",
    L"Scarlett_05", L"Victoria_TTV", L"Aria_02", L"Grace_x", L"B4dger_01", L"W0lf_Pack99", L"F4lcon_Punch", L"Sn4ke_Eyes7",
    L"T1ger_Blood", L"Sh4rk_Bite", L"P4nther_x", L"C0bra_Kai88", L"V1per_Strike", L"H4wk_Eye04", L"E4gle_Soar", L"R4ven_Claw",
    L"Cr0w_Bar", L"Ow1_Night", L"D0ve_Peace", L"Sw4n_Song", L"G00se_Chase", L"D_u_c_k_y", L"Dr4ke_06", L"G4nder_x",
    L"H3n_House", L"R00ster_99", L"Ch1ck_Pea", L"P3acock_x", L"T_u_r_k_e_y", L"Qu4il_Man", L"Gr0use_05", L"Ph3asant_x",
    L"P4rtridge", L"P1geon_Toe", L"Sp4rrow_07", L"F1nch_x", L"R0bin_Hood", L"Bl_u_e_Jay", L"C4rdinal_99", L"C4nary_Yellow",
    L"P4rrot_Bay", L"M4caw_x", L"C0ckatoo_04", L"B_u_d_g_i_e", L"L0ve_Bird", L"L0rikeet_x", L"C0nure_06", L"C4ique_99",
    L"P1onus_x", L"P0icephalus", L"Am4zon_05", L"Gr3y_Parrot", L"Ec1ectus_x", L"K4kapo_08", L"K3a_Bird", L"K4ka_99",
    L"T0ucan_Sam", L"H0rnbill_x", L"W0odpecker", L"B4rbet_04", L"H0neyguide", L"J4camar_x", L"P_u_f_f_bird", L"Bee_E4ter",
    L"R0ller_06", L"K1ngfisher", L"M0mot_x", L"T0dy_99", L"H0opoe_05", L"Tr0gon_x", L"Qu3tzal_07", L"M0usebird",
    L"C_u_c_k_o_o", L"R0adrunner", L"An1_Bird", L"T_u_r_a_c_o", L"Ostr1ch_x", L"Rh3a_99", L"C4ssowary", L"Em_u_04",
    L"K1wi_Fruit", L"T1namou_x", L"P3nguin_06", L"A1batross", L"P3trel_99", L"Sh3arwater", L"St0rm_Petrel", L"D1ving_Petrel",
    L"Gr3be_x", L"Fl4mingo_05", L"Tr0picbird", L"P3lican_08", L"G4nnet_x", L"B0oby_Trap", L"C0rmorant", L"Sh4g_Carpet",
    L"Fr1gatebird", L"Anhinga_x", L"D4rter_99", L"H3ron_04", L"Egr3t_x", L"B1ttern_06", L"St0rk_Delivery", L"Ib1s_x",
    L"Sp0onbill", L"Shoeb1ll_99", L"H4mmerkop", L"Cr4ne_Game", L"L1mpkin_x", L"Tr_u_m_p_e_t", L"R4il_Road", L"Cr4ke_05",
    L"C0ot_x", L"M0orhen_07", L"Sw4mphen", L"F1nfoot_x", L"S_u_n_grebe", L"K4gu_99", L"S_u_n_bittern", L"S3riema_x",
    L"B_u_s_t_a_r_d", L"B_u_t_t_o_n", L"Pl4ins_Wander", L"S3ed_Snipe", L"Sh3athbill", L"St0ne_Curlew", L"Oysterc4tch", L"Ibisb1ll_x",
    L"St1lt_04", L"Av0cet_99", L"Pl0ver_x", L"L4pwing_06", L"P4inted_Snipe", L"J4cana_x", L"S4ndpiper", L"Sn1pe_Hunt",
    L"W0odcock_05", L"G0dwit_x", L"C_u_r_l_e_w", L"Wh1mbrel_99", L"Sh4nk_08", L"T4ttler_x", L"T_u_r_n_stone", L"K_n_o_t_04",
    L"S4nderling", L"D_u_n_l_i_n", L"St1nt_x", L"P_h_a_l_a_r", L"Cr4b_Plover", L"Pr4tincole", L"C0urser_99", L"Sk1mmer_x",
    L"G_u_l_l_06", L"K1ttiwake", L"T3rn_Around", L"N0ddy_x",
};
static constexpr int32_t NumBotNames = static_cast<int32_t>(sizeof(BotNames) / sizeof(BotNames[0]));

// A team set: each team once, in ascending order (the first is the lowest team).
static void AddTeam(TArray<uint8_t>& Teams, uint8_t Team)
{
    int32_t Index = 0;
    while (Index < Teams.Num() && Teams[Index] < Team)
    {
        ++Index;
    }
    if (Index == Teams.Num() || Teams[Index] != Team)
    {
        Teams.Insert(Team, Index);
    }
}

static bool SameAccounts(const TArray<FString>& A, const TArray<FString>& B)
{
    if (A.Num() != B.Num())
    {
        return false;
    }
    for (int32_t Index = 0; Index < A.Num(); ++Index)
    {
        if (A[Index] != B[Index])
        {
            return false;
        }
    }
    return true;
}

// Bots spawned in the warmup (CoreV2 #256): one at a time, at most one every MinSpawnInterval seconds and MinSpawnFrames
// frames (a third of a second at the server's 30 Hz, longer when its frames run long). Each spawn is a controller, a
// pawn and its loadout's cosmetics loaded from the paks, a heavy frame: one bot a frame, as the warmup's last 20 s
// (or a countdown the game shortened to 15 s) had it, hung the server. They are spread over the warmup up to
// SpawnDoneBeforeBus seconds before the bus, never closer, and the most MaxSpawnInterval apart. And how often the loot
// list is refreshed.
static constexpr float MinSpawnInterval = 0.5f;
static constexpr int32_t MinSpawnFrames = 10;
static constexpr float MaxSpawnInterval = 6.0f;
static constexpr float SpawnDoneBeforeBus = 20.0f;
static constexpr float LootRefreshInterval = 3.0f;

// Only where the build's FTickFunction registration isn't found (FTickFunction::ResolveNatives): the update runs
// from a looping timer on the world's timer manager, due more often than any server frame (Core's run at 30 Hz,
// #109; one left at a player's frame rate limit runs at that) so it comes due in every frame. FTimerManager::Tick
// calls a looping timer once for each of its periods a frame took, and the update takes the frame's first (Tick).
static constexpr float UpdateTimerRate = 1.0f / 240.0f;
static FTimerHandle UpdateTimerHandle;
// Set when a level didn't take the manager's tick function: the timer runs the update from then on.
static bool bTickFunctionRefused = false;

static void UpdateManager()
{
    if (!Instance)
    {
        return;
    }
    if (!Instance->GetGameMode())
    {
        // Gone with its world before the match ended (a session restarted in the warmup).
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the game mode is gone, the bot manager stops"));
        if (UWorld* World = GWorld)
        {
            World->GetTimerManager().ClearTimer(UpdateTimerHandle);
        }
        Instance.Reset();
        BotKills.Empty();
        NativeKillTargets.Empty();
        UAthenaNavSystem::ResetForNewMatch();
        return;
    }
    Instance->Tick();
}

static FVector LocationOf(const AActor* Actor)
{
    return Actor ? Actor->GetTransform().GetLocation() : FVector();
}

static float RandomRange(float Min, float Max)
{
    return Min + (Max - Min) * FMath::FRand();
}

static AFortGameStateAthena* AthenaGameStateOf(AFortGameModeAthena* GameMode)
{
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    return World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
}

static AFortPlayerStateAthena* AthenaStateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}

// Whether a player on Team (in Squad, when it isn't 0) is still in the match (the game mode's alive players).
static bool HasAlivePlayerOnTeam(AFortGameModeAthena* GameMode, uint8_t Team, uint8_t Squad = 0)
{
    if (!GameMode)
    {
        return false;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerStateAthena* State = AthenaStateOf(reinterpret_cast<AController*>(Alive[Index]));
        if (State && static_cast<uint8_t>(State->TeamIndex) == Team && (Squad == 0 || static_cast<uint8_t>(State->SquadId) == Squad))
        {
            return true;
        }
    }
    return false;
}

// An elimination for Team: each of its players' team eliminations (AFortPlayerStateAthena::TeamKillScore, the HUD's).
// A build with KillScore has the elimination in the killer's KillScore by now (a bot's AddKill and a player's kill
// of a bot both go through SetKillScore), and SetKillScore has set every teammate's TeamKillScore to the team's sum
// with it: adding it here too counted it twice (CoreV2 #418: 6.10's tournament alerts follow the count).
static void AddTeamKillScore(AFortGameModeAthena* GameMode, uint8_t Team)
{
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!AFortPlayerStateAthena::HasTeamKillScore() || AFortPlayerStateAthena::HasKillScore() || !GameState)
    {
        return;
    }
    for (APlayerState* Other : GameState->PlayerArray)
    {
        AFortPlayerStateAthena* Mate = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Other));
        if (Mate && static_cast<uint8_t>(Mate->TeamIndex) == Team)
        {
            Mate->TeamKillScore = Mate->TeamKillScore + 1;
        }
    }
}

static UClass* RangedWeaponClass()
{
    static UClass* Class = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortWeaponRangedItemDefinition");
    return Class;
}

void FCoreAthenaBotManager::Create(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    if (!World || (Instance && Instance->GetGameMode() == GameMode))
    {
        return;
    }
    // A new game mode is a new world (the server reloads the map after a match): nothing of the last match's bots is
    // kept. Their controllers and pawns went with the old world; Core only ever holds them weakly. The last match's
    // update, if it still ran, stops: its tick function is unregistered as the manager goes (its level, when gone, has
    // already let it go), and a fallback timer is cleared (the game instance's timer manager outlives the world). This
    // match's starts when the backend turns its bots on (SetSettings).
    World->GetTimerManager().ClearTimer(UpdateTimerHandle);
    Instance.Reset(new FCoreAthenaBotManager(GameMode));
    static bool bPreparedOnce = false;
    if (!bPreparedOnce && !HasNativePlayerBots())
    {
        bPreparedOnce = true;
        AddAsyncLoadHandler();
        // The finders the bots' play reaches first at play time, resolved now, as the match's world starts and before
        // anyone can join: each reads the bodies of functions the server hasn't run, whose pages are no longer in memory
        // by the time a match is on. AFortPawn::SetCurrentMovementStyle's vtable search, on a bot's first step in the
        // warmup, held the server for 6.9 s on a host PC (CoreV2 #427), and BeginSkydiving's held the first bot's arrival.
        // The engine's hang detector is held off meanwhile: they took 31 s on a busy PC (6 s else), and it ends the server
        // after 25 to 45 s without a heartbeat.
        const FSlowHeartBeatScope SuspendHeartBeat;
        const double Started = FPlatformTime::Seconds();
        const bool bMovementStyle = AFortPawn::CurrentMovementStyleOffset() > 0 && Finder::ResolveMovementStyleLive(AFortPawn::CurrentMovementStyleOffset());
        const bool bSkydive = AFortPlayerPawnAthena::HasIsSkydiving() && Finder::ResolveBotSkydiveLive(AFortPlayerPawnAthena::IsSkydivingOffset());
        const bool bTeams = Finder::ResolveTeamChangeLive() && Finder::ResolveTeamRemoveLive();
        const bool bSquadBar = AFortTeamPrivateInfo::ResolveSetHealthAndShield();
        // False before 8.30, where AddToTeam gives a bot its entries itself.
        const bool bSquadBarEntries = AFortTeamPrivateInfo::ResolvePlayerStateEntries();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the bots' finders resolved as the world starts (%.0f ms; movement style %s, skydiving %s, teams %s, squad bar health %s, bots' squad bar entries by Core %s)"),
            (FPlatformTime::Seconds() - Started) * 1000.0, bMovementStyle ? TEXT("true") : TEXT("false"), bSkydive ? TEXT("true") : TEXT("false"), bTeams ? TEXT("true") : TEXT("false"), bSquadBar ? TEXT("true") : TEXT("false"), bSquadBarEntries ? TEXT("true") : TEXT("false"));
        FCoreAthenaBotController::LogStartingPickaxe(GameMode);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale navigation: default query extents %s"), *UAthenaNavSystem::DescribeQueryExtents(World));
    }
    if (HasNativePlayerBots())
    {
        AFortAthenaMutator_Bots::RegisterTables();
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the bots' update is %s"), Instance->PrimaryManagerTick.GetTickFunction()
        ? L"the manager's tick function, registered with the match's level while it has bots" : L"a world timer (this build's FTickFunction registration wasn't found)");
    BotKills.Empty();
    NativeKillTargets.Empty();
    UAthenaNavSystem::ResetForNewMatch();
    FCoreAthenaBotController::ResetForNewMatch();
    static bool bReplicatesHealth = false;
    if (!bReplicatesHealth)
    {
        bReplicatesHealth = true;
        UNetDriver::AddPreReplicationCallback([]()
        {
            if (Instance)
            {
                Instance->ReplicateHealthAndShield();
            }
        });
    }
#endif
}

FCoreAthenaBotManager* FCoreAthenaBotManager::Get()
{
    return Instance.Get();
}

FCoreAthenaBotManager::~FCoreAthenaBotManager()
{
    for (FWeakObjectPtr& Held : HeldAssets)
    {
        if (UObject* Asset = Held.Get())
        {
            Asset->RemoveFromRoot();
        }
    }
}

bool FCoreAthenaBotManager::CanLoadAsync()
{
    return AsyncLoadCompleteFunction != nullptr;
}

void FCoreAthenaBotManager::AddAsyncLoadHandler()
{
#if WITH_SERVER_CODE
    // A finished UKismetSystemLibrary::LoadAsset resumes its FLatentActionInfo: the latent action manager calls the
    // callback target's ExecutionFunction with the Linkage as its one int32 parameter, as it resumes a Blueprint's
    // ExecuteUbergraph(EntryPoint). Core's native for it goes on the Battle Royale game mode's class (the game mode is the
    // callback target), with UObject::ExecuteUbergraph's parameters.
    UClass* AthenaClass = AFortGameModeAthena::StaticClass();
    UFunction* Signature = AthenaClass && UKismetSystemLibrary::HasLoadAsset() ? UObject::StaticClass()->FindFunctionByName(FName(L"ExecuteUbergraph", FNAME_Find)) : nullptr;
    if (Signature && Signature->ParmsSize == sizeof(int32_t))
    {
        AsyncLoadCompleteFunction = AthenaClass->AddNativeFunction(L"HandleBotAsyncLoadComplete", &execHandleBotAsyncLoadComplete, Signature);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the bots' assets load %s"), AsyncLoadCompleteFunction ? L"in the background (UKismetSystemLibrary::LoadAsset)"
        : L"as they are used (this build has no UKismetSystemLibrary::LoadAsset)");
#endif
}

DEFINE_FUNCTION(FCoreAthenaBotManager::execHandleBotAsyncLoadComplete)
{
    P_GET_PROPERTY(UIntProperty, Linkage);
    P_FINISH;
    P_NATIVE_BEGIN;
    if (Instance && reinterpret_cast<UObject*>(Instance->GetGameMode()) == Context)
    {
        Instance->HandleAsyncLoadComplete(Linkage);
    }
    P_NATIVE_END;
}

bool FCoreAthenaBotManager::RequestAsyncLoad(int32_t LoadoutId, const FString& Path, bool bSpecialization, bool bKeepLoaded)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !CanLoadAsync() || Path.IsEmpty())
    {
        return false;
    }
    const int32_t RequestId = NextAsyncLoadId++;
    AsyncLoadRequests.Add(RequestId, FAsyncLoadRequest{ LoadoutId, Path, bSpecialization, bKeepLoaded });
    // One already in memory (another bot's, or the game's) is asked for all the same: its handle is complete at the next
    // latent update, and it is held (and a specialization's parts asked for) like any other.
    const FLatentActionInfo LatentInfo{ RequestId, RequestId, AsyncLoadCompleteFunction->GetFName(), reinterpret_cast<UObject*>(Athena) };
    if (!UKismetSystemLibrary::LoadAsset(reinterpret_cast<UObject*>(Athena), Path, LatentInfo))
    {
        AsyncLoadRequests.Remove(RequestId);
        return false;
    }
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotManager::HandleAsyncLoadComplete(int32_t RequestId)
{
#if WITH_SERVER_CODE
    const FAsyncLoadRequest* Found = AsyncLoadRequests.Find(RequestId);
    if (!Found)
    {
        return;
    }
    const FAsyncLoadRequest Request = *Found;
    AsyncLoadRequests.Remove(RequestId);
    // The load's object, in memory now (null: it failed to load, and the bot's spawn tries again as it always did).
    UObject* Loaded = FindObject<UObject>(nullptr, *Request.Path);
    HoldAsset(Loaded, Request.bKeepLoaded);
    FBotLoadoutLoad* Load = nullptr;
    for (FBotLoadoutLoad& Entry : LoadoutLoads)
    {
        if (Entry.Id == Request.LoadoutId)
        {
            Load = &Entry;
            break;
        }
    }
    if (!Load)
    {
        return;
    }
    if (Request.bSpecialization && Loaded)
    {
        TArray<FString> Parts;
        FCoreAthenaBotController::GetSpecializationPartPaths(Loaded, Parts);
        for (const FString& Part : Parts)
        {
            if (RequestAsyncLoad(Load->Id, Part, false, false))
            {
                ++Load->PendingLoads;
                ++Load->Assets;
            }
        }
    }
    Load->PendingLoads = FMath::Max(Load->PendingLoads - 1, 0);
    if (Load->PendingLoads == 0)
    {
        Load->Loaded = FPlatformTime::Seconds();
    }
#endif
}

void FCoreAthenaBotManager::HoldAsset(UObject* Asset, bool bKeepLoaded)
{
    if (!Asset || Asset->IsRooted())
    {
        return;
    }
    Asset->AddToRoot();
    if (!bKeepLoaded)
    {
        HeldAssets.Emplace(Asset);
    }
}

void FCoreAthenaBotManager::PreloadBotAssets()
{
#if WITH_SERVER_CODE
    TArray<FString> Paths;
    if (CanLoadAsync())
    {
        FCoreAthenaBotController::GetPreloadAssetPaths(Paths);
    }
    int32_t Requested = 0;
    for (const FString& Path : Paths)
    {
        Requested += RequestAsyncLoad(0, Path, false, true) ? 1 : 0;
    }
    if (Requested == 0)
    {
        FCoreAthenaBotController::PreloadAssets();
        return;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the emotes' %d assets load in the background"), Requested);
#endif
}

void FCoreAthenaBotManager::PrepareBotLoadouts(int32_t Missing, float Now)
{
#if WITH_SERVER_CODE
    // One a frame, a few ahead of the bots still to come.
    if (!CanLoadAsync() || Now == LastLoadoutStart || LoadoutLoads.Num() >= FMath::Min(LoadoutsAhead, FMath::Max(Missing, 0)))
    {
        return;
    }
    LastLoadoutStart = Now;
    FBotLoadoutLoad& Load = LoadoutLoads[LoadoutLoads.Emplace()];
    Load.Id = NextLoadoutId++;
    Load.StartTime = Now;
    Load.Started = FPlatformTime::Seconds();
    Load.Loadout = FCoreAthenaBotController::ChooseLoadout();
    TArray<FString> Paths;
    FCoreAthenaBotController::GetLoadoutAssetPaths(Load.Loadout, GetGameMode(), Paths);
    // The outfit hero's specializations, whose character parts are asked for once each is in.
    UAthenaCharacterItemDefinition* Character = reinterpret_cast<UAthenaCharacterItemDefinition*>(Load.Loadout.Character);
    UFortHeroType* HeroType = Character ? static_cast<UFortHeroType*>(Character->HeroDefinition) : nullptr;
    TArray<FString> Specializations;
    if (HeroType && UFortHeroType::HasSpecializations())
    {
        const TArray<TAssetPtr<UFortHeroSpecialization>>& Soft = HeroType->Specializations;
        for (int32_t Index = 0; Index < Soft.Num(); ++Index)
        {
            Specializations.Add(SoftElementAt(Soft, Index).ToStringReference().ToString());
        }
    }
    for (const FString& Path : Paths)
    {
        const bool bSpecialization = Specializations.Contains(Path);
        if (RequestAsyncLoad(Load.Id, Path, bSpecialization, false))
        {
            ++Load.PendingLoads;
            ++Load.Assets;
        }
    }
#endif
}

bool FCoreAthenaBotManager::IsNextLoadoutLoaded(float Now) const
{
    if (!CanLoadAsync())
    {
        return true;
    }
    return LoadoutLoads.Num() > 0 && (LoadoutLoads[0].PendingLoads == 0 || Now - LoadoutLoads[0].StartTime >= LoadoutLoadTimeout);
}

FCoreAthenaBotManager::FCoreAthenaBotManager(AFortGameModeAthena* InGameMode)
    : GameMode(InGameMode)
{
#if WITH_SERVER_CODE
    // Set up as an actor's PrimaryActorTick is: every frame in TG_PrePhysics, on a dedicated server too, not while the
    // game is paused.
    PrimaryManagerTick.Target = this;
    if (FTickFunction* TickFunction = PrimaryManagerTick.Initialize() ? PrimaryManagerTick.GetTickFunction() : nullptr)
    {
        TickFunction->TickGroup = TG_PrePhysics;
        TickFunction->EndTickGroup = TG_PrePhysics;
        TickFunction->bCanEverTick = true;
        TickFunction->bStartWithTickEnabled = true;
        TickFunction->bAllowTickOnDedicatedServer = true;
        TickFunction->bTickEvenWhenPaused = false;
        TickFunction->TickInterval = 0.0f;
    }
#endif
}

void FCoreAthenaBotManagerTickFunction::ExecuteTick(float)
{
    // Epic's FActorTickFunction::ExecuteTick runs its target's TickActor; the manager computes its own delta from the
    // world's time (Tick).
    if (Target && Target->GetGameMode())
    {
        Target->Tick();
    }
}

FString FCoreAthenaBotManagerTickFunction::DiagnosticMessage() const
{
    return L"FCoreAthenaBotManager[Tick]";
}

const wchar_t* FCoreAthenaBotManager::SandboxPlaylistKind(const UFortPlaylistAthena* Playlist)
{
    if (!Playlist)
    {
        return nullptr;
    }
    if (UFortPlaylistAthena::HasEnableCreativeMode() && Playlist->bEnableCreativeMode)
    {
        return L"a Creative-mode playlist";
    }
    if (UFortPlaylistAthena::HasTeamSizes() && Playlist->MaxTeamCount == 1)
    {
        return L"one team";
    }
    // 16.00's Zero Crisis Finale (Playlist_Yogurt: SpecialEvent, no bot AI settings, no bots modifier) is a story each player plays alone, held in
    // the warmup; forced bots fought around the player there, and FortAthenaMutator_BotsWinCondition, which comes with them, ended the match.
    const FName SpecialEventTag(L"SpecialEvent", FNAME_Find);
    if (Playlist->MaxSocialPartySize == 1 && !SpecialEventTag.IsNone()
        && static_cast<FGameplayTagContainer>(Playlist->GameplayTagContainer).HasTag(FGameplayTag{ SpecialEventTag }))
    {
        return L"a special event each player plays alone";
    }
    return nullptr;
}

#if WITH_SERVER_CODE
// The bots not yet reported, as JSON, and whether a report is on its way: the ones named meanwhile go together in the next.
static FString PendingBotAccounts;
static bool bReportingBotAccounts = false;

static void SendBotAccounts()
{
    if (bReportingBotAccounts || PendingBotAccounts.IsEmpty())
    {
        return;
    }
    bReportingBotAccounts = true;
    const FString Body = FString::Printf(TEXT("{\"bots\":[%s]}"), *PendingBotAccounts);
    PendingBotAccounts.Empty();
    BackendRequest::PostJson(TEXT("Bots' accounts"), TEXT("/core/api/bots/accounts"), Body, FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [](uint32_t, const FString&)
    {
        GameThread::Enqueue([]
        {
            bReportingBotAccounts = false;
            SendBotAccounts();
        });
    });
}
#endif

void FCoreAthenaBotManager::ReportBotAccount(const FString& Id, const FString& Name)
{
#if WITH_SERVER_CODE
    if (Id.IsEmpty() || Name.IsEmpty())
    {
        return;
    }
    PendingBotAccounts += FString::Printf(TEXT("%s{\"id\":\"%s\",\"displayName\":\"%s\"}"), PendingBotAccounts.IsEmpty() ? TEXT("") : TEXT(","),
        *EscapeJsonString(Id), *EscapeJsonString(Name));
    SendBotAccounts();
#endif
}

bool FCoreAthenaBotManager::HasNativePlayerBots()
{
    // Epic's player bots go live in 8.30 (CL-5793395); 8.20 already has the bot classes (AFortAthenaAIBotController,
    // UFortServerBotManagerAthena) but doesn't run them, so the classes alone don't mark native bots. A build with no
    // changelist in its version string falls back to the class.
    //
    // Native Phoebe is used only on a build where Core has made it spawn bots, and that is none yet: 10.40 (CL-9380822)
    // has Phoebe's assets (BT_Phoebe loads) but Epic enabled no bots in any of its modes, and its spawning policy can't
    // place bots in the warmup (EQS_Phoebe_BaseNavigation runs once, around FortQueryContext_AthenaCurrentSafeZoneCenter,
    // which gives nothing until SafeZonePhase >= 0, and the island has no navmesh). So every build runs the backport. The
    // native spawn code (CreateServerBotManager's restore, AFortAthenaMutator_Bots::SpawnPhoebeMutator, SetSettings' native
    // branch) stays compiled and unused there; see D:\CoreWork\HANDOFF.md, "native Phoebe bots, part 3".
    // Chapter 2 (11.00 CL-9603448) is where Epic's bots went live: its Battle Royale playlists place them (ModifierList
    // GameplayMod_Phoebe_DM_*, whose Mutators are BP_Phoebe_Mutator_DM_* and FortAthenaMutator_BotsWinCondition) and its
    // paks have the island's navmesh level (Apollo_Nav_Gameplay). A build with Epic's mutator Blueprint runs Phoebe.
    static const bool bNative = []
    {
        const uint32_t Changelist = Packed::Changelist();
        const bool bNativeCode = Changelist ? Changelist >= 5793395 : FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController") != nullptr;
        const bool bSpawnsNativeBots = bNativeCode && AFortAthenaMutator_Bots::GetPlaylistPhoebeMutatorClass() != nullptr;
        // Native bots also need Phoebe's assets (missing in 8.30/8.40's paks, present in 10.40's), else the backport runs.
        return bSpawnsNativeBots && bNativeCode && StaticLoadObject(UObject::StaticClass(), nullptr, L"/Game/Athena/AI/Phoebe/BehaviorTrees/BT_Phoebe.BT_Phoebe", nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    }();
    return bNative;
}

void FCoreAthenaBotManager::BindNativeBotPawnDied(AController* Controller, AFortPawn* Pawn)
{
    if (HasNativePlayerBots())
    {
        AFortAthenaAIBotController::BindPossessedPawnDied(Controller, Pawn);
    }
}

// A bot restarted after its death, up to 13.40, has the health it died with. AFortGameMode::RestartPlayer gives a restarted
// pawn the death penalty's share of its health and shield, but up to 13.40 (0x2475690) it returns first for a controller that
// is no AFortPlayerController; 14.00 (0x24D7200) lets a bIsABot player state through. 13.40's other bot restart (0x1BD0C90, at
// a given place) makes up for it with the penalty's two calls (0x2455A40, 0x2456C70); RespawnPlayerAfterDeath (0x1BD0A20)
// doesn't. At health 0 the pawn counts as dead already, so AFortPawn's damage handling (14.20 0x2A54190, its test 0x2A58AA0)
// refuses every hit until the bot heals itself (#1230). Best guess at Epic's place: with the restart, as 14.00 has it. A bot
// with health is left alone: 14.00+, and every restart that follows no death.
static void ApplyDeathPenaltyToRestartedBot(AFortAthenaAIBotController* Bot)
{
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Bot->GetPawn()));
    if (!BotPawn || BotPawn->bIsDying || BotPawn->GetHealth() > 0.0f)
    {
        return;
    }
    UWorld* const World = Bot->GetWorld();
    AFortGameMode* const GameMode = World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    UFortGameDeathPenalty* const DeathPenalty = GameMode ? GameMode->GetDeathPenaltyData() : nullptr;
    // Shares of the maximum, 0 to 1 (0x2455A40 multiplies by them as they are). No health share would leave the bot as it is.
    const float PenaltyHealth = DeathPenalty && UFortGameDeathPenalty::HasPercentHealthOnRespawn() ? static_cast<float>(DeathPenalty->PercentHealthOnRespawn) : 1.0f;
    const float PenaltyShield = DeathPenalty && UFortGameDeathPenalty::HasPercentShieldOnRespawn() ? static_cast<float>(DeathPenalty->PercentShieldOnRespawn) : 0.0f;
    const float HealthShare = PenaltyHealth > 0.0f ? FMath::Min(PenaltyHealth, 1.0f) : 1.0f;
    const float ShieldShare = FMath::Clamp(PenaltyShield, 0.0f, 1.0f);
    BotPawn->SetHealth(BotPawn->GetMaxHealth() * HealthShare);
    BotPawn->SetShield(BotPawn->GetMaxShield() * ShieldShare);
    static int32_t Logged = 0;
    const float Health = BotPawn->GetHealth();
    if (Logged < 5 || Health <= 0.0f)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s came back with no health, it has %.0f of %.0f now (shield %.0f of %.0f)"), *Bot->GetName(), Health, BotPawn->GetMaxHealth(),
            BotPawn->GetShield(), BotPawn->GetMaxShield());
    }
}

// The playlist's health and shield mutator (Marvel Knockout's Mutator_HealthAndShieldSet: 200 of each) for a restarted bot.
// AFortGameModeAthena::RestartPlayer's last step gives a restarted pawn its values, but only an AFortPlayerControllerAthena's
// (14.60 0x2070D90), so a bot came back without the shield a player has (#1247). Best guess at Epic's place: with the
// restart, as for a player. Match bots only; henchmen have their spawner's health.
static void ApplyMutatorHealthAndShieldToRestartedBot(AFortAthenaAIBotController* Bot)
{
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Bot->GetPawn()));
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Bot->GetWorld()->GetGameState()));
    if (Packed::Changelist() < 14211474 || !BotPawn || BotPawn->bIsDying || !GameState || !Bot->IsAnAthenaGameParticipant() || !GameState->HasActiveHealthAndShieldMutator())
    {
        return;
    }
    const float HealthBefore = BotPawn->GetHealth();
    const float ShieldBefore = BotPawn->GetShield();
    const bool bApplied = GameState->EvaluateHealthAndShieldMutators(Bot);
    static int32_t Logged = 0;
    if (Logged++ < 5)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s came back and %s the playlist's health and shield mutator's values (health %.0f -> %.0f of %.0f, shield %.0f -> %.0f of %.0f)"),
            *Bot->GetName(), bApplied ? L"has" : L"didn't get", HealthBefore, BotPawn->GetHealth(), BotPawn->GetMaxHealth(), ShieldBefore, BotPawn->GetShield(), BotPawn->GetMaxShield());
    }
}

void FCoreAthenaBotManager::NotifyNativeBotRestarted(AController* Controller)
{
    AFortAthenaAIBotController* const Bot = Controller && HasNativePlayerBots() ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    UWorld* const World = Bot ? Bot->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
#if WITH_SERVER_CODE
    // Knockout: its team's fight, and a player's squad it fills, are where it comes back to (#1265). Wick's and Mando's
    // Bounty: its squad's credits and lives (a 15.30 squad's four came back on teams 15 to 18, and the squad counted as out
    // with its first member's last life). Team Rumble: its two teams never change (15.21: the bots came back on teams 5 and 6,
    // against both sides, their eliminations scored for the second team, and the losers' place was 3). Not every mode: some
    // move a respawning bot to another team.
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const bool bInMatch = GameState && GameState->GamePhase >= EAthenaGamePhase::GetAircraft();
    const AFortAthenaMutator_Cobalt* const Knockout = bInMatch ? AFortAthenaMutator_Cobalt::GetCurrent(Bot) : nullptr;
    const AFortAthenaMutator_TDM* const TDM = bInMatch && AFortAthenaMutator_TDM::HasIsTwoTeamTDM() ? AFortAthenaMutator_TDM::GetCurrent(World) : nullptr;
    const bool bKeepsTeam = Knockout ? Knockout->RespawnsPlayers() : bInMatch && (AFortAthenaMutator_Wax::GetCurrent(World) || (TDM && TDM->bIsTwoTeamTDM));
    if (UFortServerBotManagerAthena* const Manager = bKeepsTeam ? UFortServerBotManagerAthena::GetServerBotManager(Bot) : nullptr)
    {
        Manager->KeepTeamAfterRespawn(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))));
    }
#endif
    const FWeakObjectPtr WeakBot(Bot);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakBot]()
    {
        if (AFortAthenaAIBotController* const RestartedBot = static_cast<AFortAthenaAIBotController*>(WeakBot.Get()))
        {
            ApplyDeathPenaltyToRestartedBot(RestartedBot);
            ApplyMutatorHealthAndShieldToRestartedBot(RestartedBot);
            RestartedBot->NotifyPawnLoaded();
        }
    }));
}

FCoreAthenaBotManager::FProcessIo FCoreAthenaBotManager::ProcessIo()
{
    FProcessIo Io;
    IO_COUNTERS Counters = {};
    if (GetProcessIoCounters(GetCurrentProcess(), &Counters))
    {
        Io.ReadBytes = Counters.ReadTransferCount;
    }
    PROCESS_MEMORY_COUNTERS Memory = {};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &Memory, sizeof(Memory)))
    {
        Io.PageFaults = Memory.PageFaultCount;
    }
    return Io;
}

AFortGameModeAthena* FCoreAthenaBotManager::GetGameMode() const
{
    return static_cast<AFortGameModeAthena*>(GameMode.Get());
}

void FCoreAthenaBotManager::SetTickEnabled(bool bTickEnabled)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* Athena = GetGameMode();
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    ULevel* Level = World ? static_cast<ULevel*>(World->PersistentLevel) : nullptr;
    if (!World)
    {
        return;
    }
    if (FTickFunction* TickFunction = bTickFunctionRefused ? nullptr : PrimaryManagerTick.GetTickFunction())
    {
        if (bTickEnabled == TickFunction->IsTickFunctionRegistered() || (bTickEnabled && !Level))
        {
            return;
        }
        if (!bTickEnabled)
        {
            TickFunction->UnRegisterTickFunction();
            return;
        }
        // A fresh start: no frame before it is measured, and the first update's bots move no time on.
        LastTickTime = -1.0f;
        LastFrameStart = 0.0;
        // AActor::RegisterActorTickFunctions' order: enabled, then registered with the actor's level.
        TickFunction->SetTickFunctionEnable(true);
        TickFunction->RegisterTickFunction(Level);
        if (TickFunction->IsTickFunctionRegistered())
        {
            return;
        }
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: the manager's tick function wasn't registered with %s, the bots' update runs from a world timer"), *Level->GetName());
        bTickFunctionRefused = true;
    }
    if (bTickEnabled == UpdateTimerHandle.IsValid())
    {
        return;
    }
    if (!bTickEnabled)
    {
        World->GetTimerManager().ClearTimer(UpdateTimerHandle);
        return;
    }
    LastTickTime = -1.0f;
    LastFrameStart = 0.0;
    World->GetTimerManager().SetTimer(UpdateTimerHandle, FTimerDelegate::CreateLambda([]() { UpdateManager(); }), UpdateTimerRate, true);
#endif
}

void FCoreAthenaBotManager::SetSettings(bool bInEnabled, const FCoreAthenaBotSettings& InSettings, bool bMatchPlaylist)
{
    // Against the panel's switch, not bEnabled, which Epic's own bots keep off: every warmup report's answer counted as a
    // change, and logged the playlist's Phoebe each time (#835).
    const bool bChanged = !bHasSettings || bInEnabled != bSettingsEnabled || InSettings.Count != Settings.Count || InSettings.Level != Settings.Level
        || InSettings.StartingHealth != Settings.StartingHealth || InSettings.StartingShield != Settings.StartingShield
        || InSettings.bEliminationsCountForQuests != Settings.bEliminationsCountForQuests || InSettings.BotFightChance != Settings.BotFightChance
        || InSettings.bFillPlayerTeams != Settings.bFillPlayerTeams || !SameAccounts(InSettings.NoFillAccounts, Settings.NoFillAccounts);
    bHasSettings = true;
    bSettingsEnabled = bInEnabled;
    if (HasNativePlayerBots())
    {
        // Epic's own bots (Phoebe, 11.00+): the backport stays off. The playlists Epic gave bots place their own mutator,
        // with no setting needed.
        bEnabled = false;
        Settings = InSettings;
        if (bInEnabled)
        {
            ForceNativeBots(bMatchPlaylist, bChanged);
        }
        return;
    }
    if (!bChanged)
    {
        return;
    }
    // The match keeps the bots it has once the bus has left; how they behave follows the panel.
    if (bAircraftStarted)
    {
        Settings.bEliminationsCountForQuests = InSettings.bEliminationsCountForQuests;
        Settings.BotFightChance = InSettings.BotFightChance;
        return;
    }
    bEnabled = bInEnabled;
    Settings = InSettings;
    if (bEnabled)
    {
        // The match's bots are on: their update starts, and runs until the match ends (Tick).
        SetTickEnabled(true);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Force player AIs is %s: up to %d bots; players' teams %s; level %d, %.0f health, %.0f shield, eliminations %s for quests, %d%% bot fights"),
            Settings.Count > 0 ? L"on" : L"off", Settings.Count,
            *(Settings.bFillPlayerTeams ? FString::Printf(L"filled with bots (%d players without fill)", Settings.NoFillAccounts.Num()) : FString(L"not filled")), Settings.Level,
            Settings.StartingHealth, Settings.StartingShield, Settings.bEliminationsCountForQuests ? L"count" : L"don't count", Settings.BotFightChance);
    }
    else
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Force player AIs and Fill players' teams with bots are off"));
    }
}

void FCoreAthenaBotManager::LogNoNativeBots(const UFortPlaylistAthena* Playlist) const
{
    if (!Playlist || bNativeBotsSettled)
    {
        return;
    }
    const wchar_t* const SandboxKind = SandboxPlaylistKind(Playlist);
    FString Reason;
    if (SandboxKind)
    {
        Reason = FString::Printf(TEXT("it is %s, with no place for them"), SandboxKind);
    }
    else if (!bHasSettings)
    {
        Reason = TEXT("Epic's data gives it none and the backend sent no bot settings");
    }
    else if (!bSettingsEnabled)
    {
        Reason = TEXT("Epic's data gives it none and the host hasn't turned them on (admin panel, Player bots: Force player AIs with a Bot count above 0)");
    }
    else
    {
        Reason = TEXT("Epic's data gives it none and the host's bot settings came after the warmup");
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has no player bots: %s"), *Playlist->GetName(), *Reason);
}

void FCoreAthenaBotManager::ForceNativeBots(bool bMatchPlaylist, bool bChanged)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const Athena = GetGameMode();
    UWorld* const World = Athena ? Athena->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (bNativeBotsSettled || !GameState)
    {
        return;
    }
    // A dedicated server's world waits on no playlist of its own until its match is assigned. A mutator placed there (as
    // Core's forced one was) has no assigned players (+0x438, its BeginPlay's only read of them) and builds its spawning
    // infos in the assignment's broadcast, before the game mode takes the match's playlist: for 0 bots, once and for all
    // (11.00 CL-9603448 InitializeMMRInfos 0x13F5670, UpdateSpawningInfos), so its spawning update never spawned one
    // (CoreV2 #896). Epic's are placed by the playlist's modifiers as the playlist loads; the forced one is placed at the
    // first answer after that (AFortGameModeAthena::HandleCurrentPlaylistLoaded asks for it), still before
    // HandleMatchHasStarted asks the mutators to hold the warmup.
    if (!bMatchPlaylist)
    {
        if (bChanged)
        {
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is on; Epic's Phoebe is placed once the match's playlist is in, where that has none of its own"),
                Settings.Count > 0 ? L"Force player AIs" : L"Fill players' teams with bots");
        }
        return;
    }
    // Too late for this match: the bots ride the bus.
    if (static_cast<uint8_t>(GameState->GamePhase) > EAthenaGamePhase::GetWarmup())
    {
        return;
    }
    bNativeBotsSettled = true;
    const TArray<AActor*> PlaylistMutators = UGameplayStatics::GetAllActorsOfClass(Athena, AFortAthenaMutator_Bots::StaticClass());
    if (PlaylistMutators.Num() > 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the playlist's own Phoebe (%s) runs the match's bots"), *PlaylistMutators[0]->GetName());
        return;
    }
    // One team against the AI (11.10's Storm King and Horde Rush, whose mutators give the team its place at the end): Epic
    // gave these no bots, and the mode can't carry them. The playlist has one team, the players', and the bots' spawner
    // wants a team of its own for each ("No more team for this Bot"); the only navmesh is the Fiends', around the
    // objective, so a bot that lands off it stands there until the storm has it (#905, live: 15 of 15 bots).
    // Operation: Payload's teams wait for its end too: Core's restored rounds teleport and hold players only
    // (AFortAthenaMutator_Uranium), and nothing has a bot push the cart.
    UFortPlaylistAthena* const Playlist = GameState->GetCurrentPlaylist();
    // Impossible Escape's players fend for themselves until they squad up, and a bot can too: forced there (Core's own).
    if (Athena->ShouldDeferPlayerTeamPlacementOnPawnDied(nullptr) && !AFortAthenaMutator_Daybreak::GetCurrent())
    {
        const bool bTeams = Playlist && UFortPlaylistAthena::HasTeamSizes() && Playlist->MaxTeamCount > 1;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s, with no place for player bots: none are forced"),
            bTeams ? L"the match's rounds are for players only" : L"the match is one team against the AI");
        return;
    }
    // Forced onto Battle Lab, all 15 bots joined the player's team and could not be hurt.
    if (const wchar_t* const SandboxKind = SandboxPlaylistKind(Playlist))
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is %s, with no place for player bots: none are forced"), *Playlist->GetName(), SandboxKind);
        return;
    }
    // The game mode made its server bot manager without a mutator once Force player AIs was off (CoreV2 #1088: the
    // henchmen's spawners need one); a mutator placed now would meet it in its BeginPlay and skip Core's SetBotMutator.
    UObject* const ExistingManager = Athena->GetServerBotManager();
    if (ExistingManager && !Athena->IsServerBotManagerWaitingForPlaylist() && UFortServerBotManagerAthena::IsAvailable() && ExistingManager->IsA(UFortServerBotManagerAthena::StaticClass())
        && !reinterpret_cast<UFortServerBotManagerAthena*>(ExistingManager)->CachedBotMutator)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: Force player AIs came on after %s was made without bots: none are forced this match"), *ExistingManager->GetName());
        return;
    }
    // Impossible Escape has no warmup: placed now, the mutator asks its one base query (16.40 0x46B5D54, its BeginPlay) before
    // the navmesh has a tile, and its placement query looks through those no points for the rest of the match. The mode
    // places it once it is set up (PlaceNativeBotsAtStart); its guards come from a manager without a mutator, as with no bots.
    if (AFortAthenaMutator_Daybreak::GetCurrent())
    {
        bNativeBotsWaitForStart = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s places them once it is set up"), Playlist ? *Playlist->GetName() : L"the match");
        return;
    }
    PlaceNativeBots(Athena);
#endif
}

void FCoreAthenaBotManager::PlaceNativeBotsAtStart()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const Athena = GetGameMode();
    if (!bNativeBotsWaitForStart || !Athena)
    {
        return;
    }
    bNativeBotsWaitForStart = false;
    PlaceNativeBots(Athena);
    if (wcsstr(GetCommandLineW(), L"-CoreBotMatch") && Finder::ResolvePhoebeInitializeMMRInfosLive()) for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(Athena, AFortAthenaMutator_Bots::StaticClass())) { // TEST ONLY
        int32_t& Assigned = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(Mutator) + Natives::AFortAthenaMutator_Bots_AssignedPlayersOffset); Assigned = FMath::Max(Assigned, 1);
        Natives::AFortAthenaMutator_Bots_InitializeMMRInfos(reinterpret_cast<AFortAthenaMutator_Bots*>(Mutator)); UE_LOG(LogAthenaBots, Log, TEXT("ESC test: %s"), *reinterpret_cast<AFortAthenaMutator_Bots*>(Mutator)->DescribeSpawningInfos()); }
    // The mutator's BeginPlay gives itself to the manager that is there (the build's SetBotMutator, 16.40 0x46231D4).
    UObject* const Manager = Athena->GetServerBotManager();
    if (Manager && UFortServerBotManagerAthena::IsAvailable() && Manager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(Manager)->StartBotMutatorServicesNextTick();
    }
#endif
}

void FCoreAthenaBotManager::PlaceNativeBots(AFortGameModeAthena* Athena)
{
#if WITH_SERVER_CODE
    constexpr int32_t FullMatchBots = 100;
    if (!AFortAthenaMutator_Bots::SpawnPhoebeMutator(Athena, Settings.Count > 0 ? Settings.Count : FullMatchBots))
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: this build has Epic's own player bots, but its bots mutator couldn't be made, so the match has none"));
    }
#endif
}

void FCoreAthenaBotManager::ShuffleBotNames()
{
    if (NameOrder.Num() > 0)
    {
        return;
    }
    for (int32_t Index = 0; Index < NumBotNames; ++Index)
    {
        NameOrder.Add(Index);
    }
    for (int32_t Index = NumBotNames - 1; Index > 0; --Index)
    {
        Swap(NameOrder[Index], NameOrder[FMath::Rand() % (Index + 1)]);
    }
}

TArray<FString> FCoreAthenaBotManager::CandidateBotNames()
{
    // The first names of this match's order: a match has at most 100 bots, and the rest leave room for names the backend
    // says are taken (the list has thousands, so it isn't sent whole).
    ShuffleBotNames();
    TArray<FString> Names;
    for (int32_t Slot = 0; Slot < FMath::Min(NumBotNames, CheckedBotNames); ++Slot)
    {
        Names.Add(FString(BotNames[NameOrder[Slot]]));
    }
    return Names;
}

void FCoreAthenaBotManager::SetTakenBotNames(const TArray<FString>& Names)
{
    TakenBotNames.Empty();
    for (const FString& Name : Names)
    {
        TakenBotNames.Add(Name);
    }
    if (!bHasTakenBotNames)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d of the bot names are registered players' display names, so no bot takes them"), TakenBotNames.Num());
    }
    bHasTakenBotNames = true;
}

void FCoreAthenaBotManager::SetFillAnswered(const TArray<FString>& AccountIds)
{
    for (const FString& AccountId : AccountIds)
    {
        FillAnsweredAccounts.Add(AccountId);
    }
}

bool FCoreAthenaBotManager::IsFillPlayer(const FString& AccountId) const
{
    return FillAnsweredAccounts.Contains(AccountId) && !Settings.NoFillAccounts.Contains(AccountId);
}

FCoreAIBotSkills FCoreAthenaBotManager::SkillsForLevel(int32_t Level)
{
    // Core's levels 🟡 (Epic's bot skill came from matchmaking): levels 1-10 as Phoebe_SkillSets' x (Epic's bot skill
    // rating; 11.40's rows are keyed 0-3000). InitializeSkills reads the perception, aiming and shot-timing rows at it.
    // Level 5, the default, is the skill of the panel's Hard for Chapter 2's bots, 6 of its Very hard. They were spread
    // evenly (5 was 1333, a beginner's bot). None is above 2400: from there to 3000 the aim gets as good as perfect.
    static constexpr float SkillLevels[10] = { 0.0f, 900.0f, 1250.0f, 1550.0f, 1800.0f, 2000.0f, 2100.0f, 2333.0f, 2367.0f, 2400.0f };
    FCoreAIBotSkills Skills;
    Skills.SkillLevel = SkillLevels[FMath::Clamp(Level, 1, 10) - 1];
    const float T = Skills.SkillLevel / SkillLevels[9];
    // Building (Chapter 2's bots, 21.40's building skill set and bunker perk, scaled by level as their FScalableFloats
    // are): a better bot builds faster and boxes up more. The defensive builds' delay and templates are Phoebe's own
    // rows, read in InitializeSkills.
    FCoreAthenaBotBuildingSkills& Building = Skills.Building;
    Building.DelayBetweenBuildPieces = FMath::Lerp(0.6f, 0.2f, T);
    // The best bot has 21.40's class defaults (UFortAthenaAIPerk_Bunker's constructor 0x15322e6a0; UFortAIPerkBase's
    // 0x1531c6cd0: OddsToActivate 1, no cooldown); how far a weaker one falls short of them, and the cooldown, are Core's.
    Building.BunkerOddsToActivate = FMath::Lerp(0.35f, 1.0f, T);
    Building.BunkerCooldownDuration = FMath::Lerp(45.0f, 15.0f, T);
    Building.OddsToBeUsedAgainstUnknownThreat = FMath::Lerp(0.2f, 0.8f, T);
    Building.OddsToUseRoofBuilding = 0.25f;
    Building.OddsToBuildForwardRamp = 0.25f;
    Building.InitialBuildDelay = FMath::Lerp(0.7f, 0.2f, T);
    Building.SamePieceBuildDelay = FMath::Lerp(0.5f, 0.2f, T);
    Building.SamePieceBuildDelayRandomDeviation = 0.1f;
    Building.DifferentPieceBuildDelay = FMath::Lerp(0.7f, 0.4f, T);
    Building.DifferentPieceBuildDelayRandomDeviation = 0.1f;
    // Core's: cover when shot at, and the ramp towards an enemy above.
    Building.CoverOdds = FMath::Lerp(0.3f, 0.9f, T);
    Building.UnderFireDelayBetweenBuilds = FMath::Lerp(9.0f, 3.5f, T);
    Building.OffensiveOdds = FMath::Lerp(0.15f, 0.75f, T);
    Building.OffensiveDelayBetweenBuilds = FMath::Lerp(30.0f, 12.0f, T);
    return Skills;
}

int32_t FCoreAthenaBotManager::GetAliveBotCount() const
{
    // 21.40's AliveBots, which RemoveFromAliveBots leaves a bot the playlist brings back in, as a player's death only
    // takes them out of AlivePlayers when they won't respawn (Core's AFortPlayerControllerAthena::OnPawnDied returns
    // before RemoveFromAlivePlayers when IsRespawningAllowed says so; 21.40 asks the mutators' ShouldRemoveFromAlivePlayers).
    // A respawning bot was counted out between its death and its respawn: the game state's PlayersLeft, which
    // UpdateCounts sets from this each frame, dropped by one and came back (CoreV2 #432). Where the playlist doesn't
    // bring players back, no bot waits to respawn and this is the bots alive.
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [](const auto& Bot) { return Bot->IsInMatch(); }));
}

int32_t FCoreAthenaBotManager::GiveItemToBots(UFortItemDefinition* Definition, int32_t Count, bool bInfiniteAmmo)
{
    int32_t Given = 0;
    for (const auto& Bot : PlayerBots)
    {
        Given += Bot->IsInMatch() && Bot->GiveGrantedItem(Definition, Count, bInfiniteAmmo) ? 1 : 0;
    }
    return Given;
}

int32_t FCoreAthenaBotManager::RemoveItemFromBots(UFortItemDefinition* Definition)
{
    int32_t Removed = 0;
    for (const auto& Bot : PlayerBots)
    {
        Removed += Bot->IsInMatch() && Bot->RemoveGrantedItem(Definition) ? 1 : 0;
    }
    return Removed;
}

FCoreAthenaBotController* FCoreAthenaBotManager::FindBot(const UObject* PawnOrPlayerState) const
{
    if (!PawnOrPlayerState)
    {
        return nullptr;
    }
    for (const auto& Bot : PlayerBots)
    {
        if (reinterpret_cast<const UObject*>(Bot->GetPawn()) == PawnOrPlayerState || reinterpret_cast<const UObject*>(Bot->GetPlayerState()) == PawnOrPlayerState
            || reinterpret_cast<const UObject*>(Bot->GetController()) == PawnOrPlayerState)
        {
            return Bot.Get();
        }
    }
    return nullptr;
}

bool FCoreAthenaBotManager::IsBotPawn(const UObject* Object)
{
    return Instance && Instance->FindBot(Object) != nullptr;
}

int32_t FCoreAthenaBotManager::BotKillsOf(const AFortPlayerStateAthena* PlayerState)
{
    for (const TPair<TWeakObjectPtr<AFortPlayerStateAthena>, int32_t>& Entry : BotKills)
    {
        if (Entry.Key.Get() == PlayerState)
        {
            return Entry.Value;
        }
    }
    return 0;
}

void FCoreAthenaBotManager::AddBotKill(AFortGameModeAthena* GameMode, AFortPlayerStateAthena* KillerState)
{
    if (!KillerState)
    {
        return;
    }
    TPair<TWeakObjectPtr<AFortPlayerStateAthena>, int32_t>* Found = nullptr;
    for (TPair<TWeakObjectPtr<AFortPlayerStateAthena>, int32_t>& Entry : BotKills)
    {
        if (Entry.Key.Get() == KillerState)
        {
            Found = &Entry;
            break;
        }
    }
    if (Found)
    {
        ++Found->Value;
    }
    else
    {
        BotKills.Add({ TWeakObjectPtr<AFortPlayerStateAthena>(KillerState), 1 });
    }
    if (AFortPlayerStateAthena::CountsKills())
    {
        KillerState->Kills = KillerState->Kills + 1;
        KillerState->ForceNetUpdate();
    }
    else if (AFortPlayerStateAthena::HasKillScore())
    {
        KillerState->SetKillScore(KillerState->GetKills() + 1);
    }
    AddTeamKillScore(GameMode, static_cast<uint8_t>(KillerState->TeamIndex));
}

bool FCoreAthenaBotManager::ShouldCountQuestEvent(const UObject* Target)
{
    return !Instance || Instance->Settings.bEliminationsCountForQuests;
}

void FCoreAthenaBotManager::NoteNativeKillEvent(const UObject* Target, uint8_t Type)
{
    NativeKillTargets.RemoveAll([](const TPair<TWeakObjectPtr<UObject>, uint8_t>& Entry) { return !Entry.Key.Get(); });
    if (!HasNativeKillEvent(Target, Type))
    {
        NativeKillTargets.Add({ TWeakObjectPtr<UObject>(const_cast<UObject*>(Target)), Type });
    }
}

bool FCoreAthenaBotManager::HasNativeKillEvent(const UObject* Target, uint8_t Type)
{
    return Algo::AnyOf(NativeKillTargets, [Target, Type](const auto& Entry) { return Entry.Key.Get() == Target && Entry.Value == Type; });
}

bool FCoreAthenaBotManager::IsWarmup()
{
    return Instance && !Instance->bAircraftStarted;
}

void FCoreAthenaBotManager::AddKillEventTags(const UObject* Target, AController* Killer, FGameplayTagContainer& TargetTags, FGameplayTagContainer& SourceTags)
{
#if WITH_SERVER_CODE
    // 3.1's AFortGameModeZone::Killed (0xB5E890) sends the killer's Kill event with the dead pawn's own tags as the
    // target's and the killer's (their player state's hero, UFortPlayerController 0xE466C0) with their pawn's as the
    // source's. Battle Royale's kill objectives read both (AthenaObjectiveStatTable: killingblow_athena_player asks for
    // Homebase.Class in each, killingblow_athena_player_shotgun for Weapon.Ranged.shotgun in the source's too). A bot's
    // pawn has no hero of a player's: its class is its outfit's hero's (HID_*: Homebase.Class.IsCommando...), and the
    // weapon is the one the killer holds (its item's GameplayTags).
    FCoreAthenaBotController* Bot = Instance ? Instance->FindBot(Target) : nullptr;
    if (!Bot)
    {
        return;
    }
    UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(Bot->GetPawn()), TargetTags);
    UAthenaCharacterItemDefinition* Character = Cast<UAthenaCharacterItemDefinition>(Bot->GetLoadoutCharacter());
    if (UFortHeroType* Hero = Character ? static_cast<UFortHeroType*>(Character->HeroDefinition) : nullptr)
    {
        TargetTags.AppendTags(static_cast<FGameplayTagContainer&>(reinterpret_cast<UFortItemDefinition*>(Hero)->GameplayTags));
    }
    AFortPawn* KillerPawn = Killer ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Killer->Pawn))) : nullptr;
    AFortWeapon* Weapon = KillerPawn ? static_cast<AFortWeapon*>(KillerPawn->CurrentWeapon) : nullptr;
    if (UFortWeaponItemDefinition* WeaponData = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr)
    {
        SourceTags.AppendTags(static_cast<FGameplayTagContainer&>(reinterpret_cast<UFortItemDefinition*>(WeaponData)->GameplayTags));
    }
#endif
}

bool FCoreAthenaBotManager::ShouldHoldNativeWinCheck() const
{
    // An Endgame match (8.50) is won by its mutator (MutatorControlled: the stones, the villains' respawns), which the
    // game's removal asks; the bots' last-team check stands aside there.
    if (IsMutatorControlledMatch())
    {
        return false;
    }
    return HasAliveBots();
}

void FCoreAthenaBotManager::HoldNativeWinCheck(AFortGameStateAthena* GameState, bool bSquadPlay)
{
    if (!ShouldHoldNativeWinCheck())
    {
        return;
    }
    // Battle Royale's player bots (CoreV2 #233) are in the match's counts but not among its alive players: while any is
    // left, the game's solo win (the last of the alive players, once the count it had was more than 1) mustn't run, so
    // its count before is held at 0; the bots' manager puts the counts right and checks the win after.
    // Its team win too (with bSquadPlay: TeamsLeft at 1 or fewer once the team this player leaves without players is
    // taken off it, 3.5.2 0x9FA050, 3.3 0x9FD930), whose count has the bots' teams in it: in 50v50 a player's death took
    // it from 2 to 1 and ended the match with both sides' bots still in. It is held above 1 the same way.
    GameState->PlayersLeft = 0;
    if (bSquadPlay)
    {
        GameState->TeamsLeft = FMath::Max(static_cast<int32_t>(GameState->TeamsLeft), 1) + 2;
    }
    bNativeWinCheckHeld = true;
}

void FCoreAthenaBotManager::ReleaseNativeWinCheck()
{
    if (bNativeWinCheckHeld)
    {
        UpdateCounts();
    }
}

void FCoreAthenaBotManager::HoldNativeTeamWinCheck()
{
    if (ShouldHoldNativeWinCheck() && !HeldTeamAliveBots)
    {
        HeldTeamAliveBots = MakeUnique<FScopedTeamAliveBots>(this);
        bNativeWinCheckHeld = true;
    }
}

bool FCoreAthenaBotManager::IsMutatorControlledMatch() const
{
    AFortGameModeAthena* Athena = GetGameMode();
    return Athena && AFortAthenaMutator_Ashton::GetCurrent(Athena->GetWorld()) != nullptr;
}

FCoreAthenaBotManager::FScopedTeamAliveBots::FScopedTeamAliveBots(const FCoreAthenaBotManager* Manager)
{
    AFortGameModeAthena* Athena = Manager ? Manager->GetGameMode() : nullptr;
    if (!Athena || !AFortGameModeAthena::HasTeamAlivePlayers())
    {
        return;
    }
    constexpr int32_t MaxTeams = 100;
    const uint8_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    Added.AddZeroed(MaxTeams);
    for (const auto& Bot : Manager->PlayerBots)
    {
        // A bot waiting to respawn is still its team's, as a respawning player stays in TeamAlivePlayers.
        const int32_t Index = static_cast<int32_t>(Bot->GetTeam()) - static_cast<int32_t>(FirstTeam);
        if (Bot->IsInMatch() && Index >= 0 && Index < MaxTeams)
        {
            ++Added[Index];
        }
    }
    GameMode = TWeakObjectPtr<AFortGameModeAthena>(Athena);
    for (int32_t Index = 0; Index < MaxTeams; ++Index)
    {
        if (!Athena->AddTeamAlivePlayers(Index, Added[Index]))
        {
            Added[Index] = 0;
        }
    }
}

FCoreAthenaBotManager::FScopedTeamAliveBots::~FScopedTeamAliveBots()
{
    AFortGameModeAthena* const Athena = GameMode.Get();
    if (!Athena)
    {
        return;
    }
    for (int32_t Index = 0; Index < Added.Num(); ++Index)
    {
        Athena->AddTeamAlivePlayers(Index, -Added[Index]);
    }
}

void FCoreAthenaBotManager::OnPlayerRemoved(AFortPlayerStateAthena* KillerState, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause)
{
    if (FCoreAthenaBotController* Killer = FindBot(KillerState))
    {
        Killer->AddKill(false);
    }
    UpdateCounts();
    CheckWinConditionLastManStanding(FinisherPawn, FinishingWeapon, DeathCause);
}

void FCoreAthenaBotManager::OnRespawningPlayerKilled(AFortPlayerStateAthena* KillerState)
{
    if (FCoreAthenaBotController* Killer = FindBot(KillerState))
    {
        Killer->AddKill(false);
    }
}

void FCoreAthenaBotManager::PostTeamChange()
{
#if WITH_SERVER_CODE
    // 21.40's AFortGameMode::PostTeamChange, the bots' share. A Playground team switch (6.00's
    // AFortPlayerControllerAthena::SetTeam_Implementation, 0xC694D0: the playlist's teams, IsRespawningAllowed, the game
    // mode's AttemptChangeTeam, then the pawn's ForceKill with Gameplay.Damage.TeamSwitchSuicide) moves the player in
    // SetTeam (0xE8C990): PreTeamChange (AFortGameModeAthena's, 0xC2C980) takes them out of the alive players with
    // RemoveFromAlivePlayers (0xC307B0; death cause TeamSwitchSuicide and its last parameter true, which skips the win
    // check, CheckWinConditionLastManStanding 0xC155A0 or a mutator's), and PostTeamChange (0xC2C4C0) puts them back on
    // the new team (AddToAlivePlayers, 0xC13760). The switch's death is a respawn, never an elimination: the game's
    // PawnPendingDestroy (controller slot 0xD3, 0xC656F0) leaves a TeamSwitchSuicide death alone too. So the switch only
    // changes which teams are in: the counts, and the most teams the match has had (MostTeamsAlive), no win check. The
    // same on 6.02 (PreTeamChange 0xBD7220).
    if (!bAircraftStarted || bMatchEnded)
    {
        return;
    }
    UpdateCounts();
    const int32_t TeamsNow = AliveTeams(true).Num();
    MostTeamsAlive = FMath::Max(MostTeamsAlive, TeamsNow);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a player changed teams: %d teams are in the match, %d at most since the bus left; no win check, as the game's PreTeamChange has none"),
        TeamsNow, MostTeamsAlive);
#endif
}

bool FCoreAthenaBotManager::GetSafeZone(FVector& OutCenter, float& OutRadius) const
{
    AFortGameModeAthena* Athena = GetGameMode();
    AFortSafeZoneIndicator* Indicator = Athena ? static_cast<AFortSafeZoneIndicator*>(Athena->SafeZoneIndicator) : nullptr;
    if (!Indicator || !AFortSafeZoneIndicator::HasNextCenter())
    {
        return false;
    }
    OutCenter = Indicator->NextCenter;
    OutRadius = Indicator->NextRadius;
    // The last circle closes to nothing (Default.SafeZone.Radius's last row, 8.51 Endgame's circle 5: 10000 to 0): a safe zone
    // of radius 0. Before the first circle there is no shrink time.
    return OutRadius > 0.0f || (static_cast<float>(Indicator->Radius) > 0.0f && GetSafeZoneFinishShrinkTime() > 0.0f);
}

bool FCoreAthenaBotManager::GetCurrentSafeZone(FVector& OutCenter, float& OutRadius) const
{
    AFortGameModeAthena* Athena = GetGameMode();
    AFortSafeZoneIndicator* Indicator = Athena ? static_cast<AFortSafeZoneIndicator*>(Athena->SafeZoneIndicator) : nullptr;
    if (!Indicator)
    {
        return false;
    }
    OutCenter = Indicator->GetSafeZoneCenter();
    OutRadius = Indicator->Radius;
    // The last circle closed to nothing: everyone is outside it. The indicator's Tick sets Radius to NextRadius once the
    // shrink is over (7.40 0x11F5430), 0 there. Only a circle that did shrink from something: an indicator no circle was
    // set on (before the first one, a mode without a storm) has radius 0 too.
    if (OutRadius > 0.0f)
    {
        return true;
    }
    const float Finish = GetSafeZoneFinishShrinkTime();
    return Finish > 0.0f && Finish > static_cast<float>(Indicator->SafeZoneStartShrinkTime) && Athena->GetWorld()->GetTimeSeconds() >= Finish
        && static_cast<float>(Indicator->NextRadius) <= 0.0f && AFortSafeZoneIndicator::HasLastRadius() && static_cast<float>(Indicator->LastRadius) > 0.0f;
}

float FCoreAthenaBotManager::GetSafeZoneFinishShrinkTime() const
{
    AFortGameModeAthena* Athena = GetGameMode();
    AFortSafeZoneIndicator* Indicator = Athena ? static_cast<AFortSafeZoneIndicator*>(Athena->SafeZoneIndicator) : nullptr;
    if (!Indicator || !AFortSafeZoneIndicator::HasShrinkTimes())
    {
        return -1.0f;
    }
    const float Finish = Indicator->SafeZoneFinishShrinkTime;
    return Finish > 0.0f ? Finish : -1.0f;
}

// The storm's damage a second to Pawn at circle Level, from the effect's own definition as the ability system works it
// out: GE_OutsideSafeZoneDamage_C (1.7.2 to 12.30 reflect the same members) is periodic (Period 1 s on 12.30) with
// FortDamageFormulaExecutionCalculation given OutgoingBaseDamage (FortDamageSet) = the target's MaxHealth (FortHealthSet) x
// AthenaGameData's Default.SafeZone.Damage at the effect's level, which each circle raises to SafeZonePhase
// (StartNewSafeZonePhase, 6.10 0xC327B0). Unset when the effect has no such modifier Core can work out.
static TOptional<float> OutsideSafeZoneDamagePerSecond(UClass* EffectClass, const AFortPawn* Pawn, float Level)
{
    UGameplayEffect* Effect = EffectClass && UGameplayEffect::HasExecutions() ? Cast<UGameplayEffect>(EffectClass->GetDefaultObject()) : nullptr;
    static UClass* DamageSet = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortDamageSet");
    static UClass* HealthSet = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortHealthSet");
    static UProperty* BaseDamage = DamageSet ? DamageSet->FindPropertyByName(FName(L"OutgoingBaseDamage", FNAME_Find)) : nullptr;
    static UProperty* MaxHealth = HealthSet ? HealthSet->FindPropertyByName(FName(L"MaxHealth", FNAME_Find)) : nullptr;
    if (!Effect || !Pawn || !BaseDamage)
    {
        return {};
    }
    const float Period = static_cast<const FScalableFloat&>(Effect->Period).GetValueAtLevel(Level);
    if (Period <= 0.0f)
    {
        return {};
    }
    // The captured MaxHealth is the target's (the pawn's): the only backing attribute Core reads.
    const auto BackingAttributeValue = [Pawn](const FGameplayEffectAttributeCaptureDefinition& Backing) -> TOptional<float>
    {
        const FGameplayAttribute& Attribute = Backing.AttributeToCapture;
        if (MaxHealth && Attribute.GetUProperty() == MaxHealth && Backing.AttributeSource == EGameplayEffectAttributeCaptureSource::GetTarget())
        {
            return Pawn->GetMaxHealth();
        }
        return {};
    };
    const TStructArray<FGameplayEffectExecutionDefinition>& Executions = Effect->Executions;
    for (int32_t Index = 0; Index < Executions.Num(); ++Index)
    {
        const TStructArray<FGameplayEffectExecutionScopedModifierInfo>& Modifiers = Executions[Index].CalculationModifiers;
        for (int32_t ModifierIndex = 0; ModifierIndex < Modifiers.Num(); ++ModifierIndex)
        {
            const FGameplayEffectExecutionScopedModifierInfo& Modifier = Modifiers[ModifierIndex];
            const FGameplayEffectAttributeCaptureDefinition& Captured = Modifier.CapturedAttribute;
            if (static_cast<const FGameplayAttribute&>(Captured.AttributeToCapture).GetUProperty() != BaseDamage)
            {
                continue;
            }
            const TOptional<float> Damage = static_cast<const FGameplayEffectModifierMagnitude&>(Modifier.ModifierMagnitude).AttemptCalculateMagnitude(Level, BackingAttributeValue);
            if (Damage.IsSet() && Damage.GetValue() > 0.0f)
            {
                return Damage.GetValue() / Period;
            }
        }
    }
    return {};
}

float FCoreAthenaBotManager::GetStormDamagePerSecond(const AFortPawn* Pawn) const
{
    // For a bot pawn the game's storm doesn't reach (TakeStormDamage): the game mode's own storm effect worked out for the
    // pawn at the circle's level, so it loses what a player there would.
    AFortGameModeAthena* Athena = GetGameMode();
    const int32_t Phase = Athena ? static_cast<int32_t>(Athena->SafeZonePhase) : 0;
    UClass* StormEffect = Athena && AFortGameModeAthena::HasOutsideSafeZoneEffect() ? static_cast<UClass*>(Athena->GE_OutsideSafeZone) : nullptr;
    const TOptional<float> GameDamage = OutsideSafeZoneDamagePerSecond(StormEffect, Pawn, static_cast<float>(Phase));
    // Core's stand-in where the build has no such effect (1.1 and 1.2 reflect no GE_OutsideSafeZone) or its damage isn't
    // one Core can work out: 1 a second in the first circles, more later 🟡.
    const float Damage = GameDamage.IsSet() ? GameDamage.GetValue() : Phase <= 2 ? 1.0f : Phase <= 4 ? 2.0f : Phase <= 6 ? 5.0f : 10.0f;
    static int32_t LoggedPhase = -1;
    if (LoggedPhase != Phase)
    {
        LoggedPhase = Phase;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the storm of circle %d takes %.1f a second off a bot it doesn't reach (%s)"), Phase, Damage,
            GameDamage.IsSet() ? *FString::Printf(L"%s at level %d", *StormEffect->GetName(), Phase) : L"Core's stand-in: the game mode's storm effect can't be worked out");
    }
    return Damage;
}

bool FCoreAthenaBotManager::FindGroundNear(const FVector& Around, float Radius, FVector& OutLocation) const
{
    AFortGameModeAthena* Athena = GetGameMode();
    for (int32_t Attempt = 0; Athena && Attempt < 6; ++Attempt)
    {
        const float Angle = RandomRange(0.0f, 6.2831853f);
        const float Distance = Radius * FMath::Sqrt(FMath::FRand());
        const FVector Top(Around.X + FMath::Cos(Angle) * Distance, Around.Y + FMath::Sin(Angle) * Distance, 30000.0f);
        FVector Hit;
        if (UKismetSystemLibrary::LineTraceSingle(Athena, Top, FVector(Top.X, Top.Y, -5000.0f), 0, false, false, Hit))
        {
            OutLocation = Hit;
            return true;
        }
    }
    return false;
}

bool FCoreAthenaBotManager::GetWarmupSpot(FVector& OutLocation) const
{
    if (WarmupSpots.Num() == 0)
    {
        return false;
    }
    OutLocation = WarmupSpots[FMath::Rand() % WarmupSpots.Num()];
    return true;
}

uint8_t FCoreAthenaBotManager::TeamOfPawn(const APawn* Pawn) const
{
    AFortPlayerStateAthena* State = Pawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState))) : nullptr;
    return State ? static_cast<uint8_t>(State->TeamIndex) : 0xFF;
}

void FCoreAthenaBotManager::ForgetLoot(AFortPickup* Pickup)
{
    Loot.RemoveAll([Pickup](const FCoreAthenaBotLoot& Entry) { return Entry.Pickup.Get() == Pickup; });
}

TArray<uint8_t> FCoreAthenaBotManager::HumanTeams() const
{
    TArray<uint8_t> Teams;
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (!GameState)
    {
        return Teams;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (AthenaState && !FindBot(AthenaState) && AthenaState->TeamIndex != EFortTeam::GetSpectator())
        {
            AddTeam(Teams, static_cast<uint8_t>(AthenaState->TeamIndex));
        }
    }
    return Teams;
}

bool FCoreAthenaBotManager::HasPlayersConnected() const
{
    // A player's player state stays in the game state's PlayerArray, out of the match or not, until they leave
    // (AGameModeBase::Logout); a bot's has an AI controller for its owner.
    AFortGameStateAthena* GameState = AthenaGameStateOf(GetGameMode());
    if (!GameState)
    {
        return false;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (AthenaState && !FindBot(AthenaState) && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner())))
        {
            return true;
        }
    }
    return false;
}

TArray<uint8_t> FCoreAthenaBotManager::AliveTeams(bool bIncludeHumans) const
{
    // A bot the playlist brings back is still in, as a respawning player stays among the alive players and in their
    // team's count (only a player the game doesn't bring back is taken out, RemoveFromAlivePlayers): a team whose bots
    // all wait to respawn isn't a team gone.
    TArray<uint8_t> Teams;
    for (const auto& Bot : PlayerBots)
    {
        if (Bot->IsInMatch())
        {
            AddTeam(Teams, Bot->GetTeam());
        }
    }
    AFortGameModeAthena* Athena = GetGameMode();
    if (bIncludeHumans && Athena)
    {
        const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
        for (int32_t Index = 0; Index < Alive.Num(); ++Index)
        {
            if (AFortPlayerStateAthena* State = AthenaStateOf(reinterpret_cast<AController*>(Alive[Index])))
            {
                AddTeam(Teams, static_cast<uint8_t>(State->TeamIndex));
            }
        }
    }
    return Teams;
}

void FCoreAthenaBotManager::Tick()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    if (!GameState || !World)
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    // Once a frame: the tick function runs once a frame, the fallback timer can come due more than once in one.
    if (Now == LastTickTime)
    {
        return;
    }
    const float DeltaSeconds = LastTickTime < 0.0f ? 0.0f : FMath::Max(Now - LastTickTime, 0.0f);
    LastTickTime = Now;
    // The server's frame (wall clock, the 30 Hz cap included) and the bots' share of it, for the summary.
    const double FrameStart = FPlatformTime::Seconds();
    const FProcessIo FrameIo = ProcessIo();
    if (LastFrameStart > 0.0)
    {
        const double FrameMs = (FrameStart - LastFrameStart) * 1000.0;
        FrameMsSum += FrameMs;
        if (FrameMs > FrameMsMax)
        {
            FrameMsMax = FrameMs;
            FrameMaxIo = FrameIo.Since(LastFrameIo);
        }
        FrameSpikes += FrameMs >= 50.0 ? 1 : 0;
        ++FrameCount;
    }
    LastFrameStart = FrameStart;
    LastFrameIo = FrameIo;
    if (!bEnabled && PlayerBots.Num() == 0)
    {
        // The backend turned the bots off and the warmup's are gone: nothing to update until it turns them on again.
        SetTickEnabled(false);
        return;
    }

    const uint8_t Phase = GameState->GamePhase;
    if (!bAircraftStarted)
    {
        ReadPlaylistTeams();
    }
    StartBotMatchIfAsked();
    if (Phase != LastPhase)
    {
        LastPhase = Phase;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the match is in %s with %d bots"), *GameState->GamePhase.ToString(), GetAliveBotCount());
        if (Phase == EAthenaGamePhase::GetAircraft() && !bAircraftStarted)
        {
            OnAircraftPhaseStarted(Now);
        }
        if (Phase == EAthenaGamePhase::GetEndGame())
        {
            // The match is over and the bots stand still (the winners' screen is up): their update stops once the
            // winners dance.
            bMatchEnded = true;
            VictoryEmotesUntil = Now + 10.0f;
            for (const auto& Bot : PlayerBots)
            {
                Bot->OnMatchEnded(Now);
            }
        }
    }
    else if (VictoryEmotesUntil > 0.0f)
    {
        bool bOwed = false;
        for (const auto& Bot : PlayerBots)
        {
            bOwed = Bot->TickVictoryEmote(Now) || bOwed;
        }
        if (!bOwed || Now >= VictoryEmotesUntil)
        {
            VictoryEmotesUntil = 0.0f;
            SetTickEnabled(false);
        }
        return;
    }
    if (Phase == EAthenaGamePhase::GetWarmup())
    {
        TickWarmup(Now);
        UpdateCounts();
    }

    if (bHasNavigation)
    {
        const double NavigationStart = FPlatformTime::Seconds();
        UAthenaNavSystem::Tick(World);
        NavigationMsSum += (FPlatformTime::Seconds() - NavigationStart) * 1000.0;
    }
    RefreshEnemies(Now);
    // The warmup island's weapons too, once the bots are in (they pick them up for a fight there).
    if ((bAircraftStarted || bNavigationTried) && Now >= NextLootRefresh)
    {
        NextLootRefresh = Now + LootRefreshInterval;
        const double LootStart = FPlatformTime::Seconds();
        RefreshLoot(Now);
        const double LootMs = (FPlatformTime::Seconds() - LootStart) * 1000.0;
        LootRefreshMsSum += LootMs;
        LootRefreshMsMax = FMath::Max(LootRefreshMsMax, LootMs);
    }
    if (bAircraftStarted && !bLandingAssigned && !bMatchEnded)
    {
        UpdateFlightPath(Now);
    }
    if (!bMatchEnded)
    {
        UpdatePlayerTeamBots(Now);
    }
    // Once the match has ended the bots stand still (the winners' screen is up).
    for (int32_t Index = 0; Index < PlayerBots.Num() && !bMatchEnded; ++Index)
    {
        const double BotStart = FPlatformTime::Seconds();
        PlayerBots[Index]->BeginUpdateSteps();
        PlayerBots[Index]->Tick(Now, DeltaSeconds);
        const double BotMs = (FPlatformTime::Seconds() - BotStart) * 1000.0;
        BotTicksMsSum += BotMs;
        if (BotMs > BotTickMsMax)
        {
            BotTickMsMax = BotMs;
            SlowestBotTick = PlayerBots[Index]->GetBotName();
        }
        // A bot's update that held the server (#427's endgame hitches: 0.25 to 1 s for an equip, a bandage, a piece
        // broken or built, on a host whose game files are on a hard drive), or whose steps waited on a read of the game's
        // files (a synchronous load: quick where the files are cached, slow on a hard drive), is named with its steps, a
        // few a match.
        if (BotMs >= LoadingUpdateMs && SlowUpdatesLogged < MaxSlowUpdateLogs)
        {
            const FProcessIo BotIo = PlayerBots[Index]->GetUpdateStepsIo();
            if (BotMs >= SlowUpdateMs || BotIo.ReadBytes >= LoadingUpdateBytes)
            {
                ++SlowUpdatesLogged;
                PlayerBots[Index]->LogSlowUpdate(BotMs, BotIo);
            }
        }
    }
    // The counts only: the win is checked where the game checks it, as someone is taken out (OnPlayerRemoved,
    // RemoveFromAliveBots), not every frame. A frame's look at the teams also saw a Playground team switch as a team
    // gone and ended the match with a win (#411's log; PostTeamChange).
    if (bAircraftStarted && !bMatchEnded)
    {
        UpdateCounts();
    }
    const double BotsMs = (FPlatformTime::Seconds() - FrameStart) * 1000.0;
    BotsMsSum += BotsMs;
    BotsMsMax = FMath::Max(BotsMsMax, BotsMs);
    LogSummary(Now);
#endif
}

void FCoreAthenaBotManager::StartBotMatchIfAsked()
{
#if WITH_SERVER_CODE
    // Testing only (-CoreBotMatch): a match of bots alone. Nobody's coming, so nothing assigns the match or starts its
    // warmup (HandleMatchHasStarted, 3.0 0x9AFB60, runs StartWarmupPhase once the match state goes InProgress); and at
    // the warmup's end UpdateWarmupPhase (0x9CC140) restarts the session when GetNumPlayers is 0 ("All players
    // disconnected during warmup phase"), so the bus is started a second early.
    if (!Configuration::Get().bBotMatch || !bEnabled)
    {
        return;
    }
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    if (!GameState || !World)
    {
        return;
    }
    if (!bBotMatchStarted && GameState->GamePhase <= EAthenaGamePhase::GetSetup() && World->GetTimeSeconds() > 5.0f)
    {
        if (!bBotMatchPlaylistSet)
        {
            bBotMatchPlaylistSet = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: -CoreBotMatch: starting a match of bots only"));
            // The match's playlist comes with its assignment, and nobody assigns this one. 3.5.1 to 4.1's InitGameState
            // (4.1 0xA2B880) gives the game state the game mode's playlist at the world's start anyway; from 4.2 it is
            // left to OnGivenMatchAssignment (4.2 0xA1B5F0, 5.21 0xBD59E0; 5.30 strips it), so the world had no playlist
            // data: no aircraft paths, no safe zone locations (OnPlaylistDataLoaded, 0xA1BE40). The assignment's own call
            // runs here, on the world's playlist.
            if (AFortGameStateAthena::HasCurrentPlaylist() && !GameState->GetCurrentPlaylist() && Athena->CurrentPlaylistId >= 0)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: -CoreBotMatch: the game state has no playlist, so it takes the world's playlist %d"), static_cast<int32_t>(Athena->CurrentPlaylistId));
                GameState->SetCurrentPlaylistId(static_cast<int32_t>(Athena->CurrentPlaylistId));
            }
        }
        // An assigned match starts once its playlist has loaded, and 5.30's StartWarmupPhase (0xBFC260) spawns the
        // aircraft on the paths OnPlaylistDataLoaded builds (0xBC3800 reads FlightInfos[0] unchecked), so this one waits
        // while the playlist's assets load.
        if (AFortGameStateAthena::HasPlaylistDataLoadState() && GameState->bPlaylistDataIsActivelyLoading)
        {
            return;
        }
        bBotMatchStarted = true;
        if (AFortGameStateAthena::HasPlaylistDataLoadState() && !GameState->bPlaylistDataIsLoaded && Athena->InitializeFlightPath())
        {
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: -CoreBotMatch: the playlist didn't load, so the aircraft paths are built before the warmup"));
        }
        reinterpret_cast<AGameMode*>(Athena)->StartMatch();
    }
    if (!bBotMatchAircraftStarted && GameState->GamePhase == EAthenaGamePhase::GetWarmup() && AFortGameStateAthena::HasWarmupCountdown()
        && GameState->WarmupCountdownEndTime > 0.0f && World->GetTimeSeconds() >= GameState->WarmupCountdownEndTime - 2.0f && Athena->GetNumConnectedPlayers() == 0)
    {
        bBotMatchAircraftStarted = true;
        if (Natives::AFortGameModeAthena_StartAircraftPhase)
        {
            // Where the playlist didn't load, OnPlaylistDataLoaded never built the aircraft paths. 3.5.1 to 4.1's
            // StartWarmupPhase and StartAircraftPhase build them anyway; 4.2's don't, and its StartAircraftPhase spawns
            // the aircraft on FlightInfos[0] unchecked: the game's own build runs first (nothing once they are built).
            if (Athena->InitializeFlightPath())
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: -CoreBotMatch: no playlist loaded, so the aircraft paths are built before the bus leaves"));
            }
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: -CoreBotMatch: the bus leaves with %d bots"), GetAliveBotCount());
            Natives::AFortGameModeAthena_StartAircraftPhase(Athena, false);
        }
        else
        {
            UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: -CoreBotMatch: AFortGameModeAthena::StartAircraftPhase wasn't found, the bus can't leave"));
        }
    }
#endif
}

void FCoreAthenaBotManager::ReadPlaylistTeams()
{
    // The reservation beacon's teams, while it has them: a match whose players never came (the bots-only test match)
    // loses its beacon when its match starts, and the game session's own room is Save the World's 4.
    AFortGameModeAthena* Athena = GetGameMode();
    int32_t Teams = Athena ? Athena->GetNumTeams() : 0;
    int32_t TeamSize = Athena ? Athena->GetPlayersPerTeam() : 0;
    if (const int32_t Forced = Configuration::Get().BotTeamSize; Forced > 0 && Configuration::Get().bBotMatch)
    {
        // -CoreBotTeamSize (testing only, with -CoreBotMatch): duos or squads in a bots-only match.
        TeamSize = Forced;
        Teams = 100 / Forced;
    }
    if (Teams > 0 && TeamSize > 0 && (Teams != PlaylistTeams || TeamSize != PlaylistTeamSize))
    {
        PlaylistTeams = Teams;
        PlaylistTeamSize = TeamSize;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the playlist has %d teams of %d"), Teams, TeamSize);
    }
}

int32_t FCoreAthenaBotManager::MatchCapacity() const
{
    // The playlist's most players, not its team slots: the beacon's NumTeams x NumPlayersPerTeam is 100 x 2 in duos and
    // 100 x 4 in squads (GetMaxTeamInfoForPlaylist), while every Battle Royale playlist of these seasons takes 100
    // players (FortPlaylistAthena MaxPlayers: solo, duos, squads and 50v50). Duos and squads with bots went past 100.
    // The playlist's own MaxPlayers, where the build has one (3.5 onwards): Playground's 4 teams of 4 take 4 players
    // (CoreV2 #374: the beacon's 16 slots filled it with bots on teams of their own), every other playlist 100.
    AFortGameModeAthena* Athena = GetGameMode();
    int32_t PlaylistMaxPlayers = 100;
    AFortGameStateAthena* GameState = UFortPlaylist::HasMaxPlayers() && AFortGameStateAthena::HasCurrentPlaylist() ? AthenaGameStateOf(Athena) : nullptr;
    if (const UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr; Playlist && Playlist->MaxPlayers > 0)
    {
        PlaylistMaxPlayers = FMath::Min(static_cast<int32_t>(Playlist->MaxPlayers), PlaylistMaxPlayers);
    }
    const int32_t Slots = PlaylistTeams > 0 ? PlaylistTeams * PlaylistTeamSize : Athena ? Athena->GetMatchCapacity() : 0;
    return Slots > 0 ? FMath::Min(Slots, PlaylistMaxPlayers) : 0;
}

int32_t FCoreAthenaBotManager::WantedBotCount(int32_t PlayerTeamBots) const
{
    // bots = min(requested, MaxPlayers - connected players), re-checked until the bus leaves. Bots play on teams of
    // their own, filled to the playlist's team size: when the room is what limits them, whole teams only, and never
    // more than the teams no player is on can hold. The bots in players' teams' empty places ("Fill players' teams with
    // bots") are counted first: they take their room from these, so the match stays at its size. A large team game
    // (Teams of 20, HasSquadsInTeams) has only the playlist's few teams, players' teams too: the bots fill the room left
    // on them, in squads (GetNextBotTeamAndSquadId).
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !bEnabled || Settings.Count <= 0)
    {
        return 0;
    }
    const int32_t Capacity = MatchCapacity();
    int32_t Room = Capacity > 0 ? Capacity - Athena->GetNumConnectedPlayers() - PlayerTeamBots : Settings.Count;
    const int32_t TeamSize = GetTeamSize();
    if (HasSquadsInTeams())
    {
        return FMath::Clamp(FMath::Min(Settings.Count, Room), 0, 100);
    }
    if (Room < Settings.Count && TeamSize > 1)
    {
        Room = Room / TeamSize * TeamSize;
    }
    if (PlaylistTeams > 0)
    {
        Room = FMath::Min(Room, (PlaylistTeams - HumanTeams().Num()) * TeamSize);
    }
    return FMath::Clamp(FMath::Min(Settings.Count, Room), 0, 100);
}

uint16_t FCoreAthenaBotManager::SquadKeyOf(const FCoreAthenaBotController* Bot) const
{
    return SquadKey(Bot->GetTeam(), HasSquadsInTeams() ? Bot->GetSquad() : 0);
}

void FCoreAthenaBotManager::PlayerTeamSlots(TMap<uint16_t, int32_t>& OutSlots) const
{
    // "Fill players' teams with bots", in duos and squads (teams of 2 to 4, not solo), and in a large team game (Teams of
    // 20) a player's squad of 4 (AFortPlayerStateAthena::SquadId, the match assignment's or Core's for a late
    // player; a player without one yet waits for it). A team (squad) gets bots once a player of it is in the match, for
    // the places its players don't take: those in the match and those its reservations still bring (a party's other
    // members, or another party that fills, loading in; a reservation has a team, not a squad, so only duos' and squads'
    // count). A team with a player whose party doesn't fill (the backend's noFill) gets none. The bots count in the
    // match's size: no more of them than its room leaves.
    //
    // The noFill list comes with the warmup answer to a report naming the player (every second in the warmup), and the
    // settings the server has before then are an earlier answer's: the one from before anyone joined has nobody in noFill
    // (CoreV2 #330: a no-fill squad's player got a bot the frame they reached the island, which the answer 0.1 s later
    // sent away). So a team gets bots only once an answer has covered each of its players in the match.
    OutSlots.Empty();
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
    const int32_t SquadSize = bSquads ? GetSquadSize() : PlaylistTeamSize;
    if (!bEnabled || !Settings.bFillPlayerTeams || !GameState || SquadSize < 2 || SquadSize > MaxSquadSize)
    {
        return;
    }
    // Each squad's players, each once (Core's TMap can't hold a TSet: its values are copied in).
    TMap<uint16_t, TArray<FString>> Players;
    TSet<uint16_t> Unanswered;
    int32_t InMatch = 0;
    int32_t Unnamed = 0;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!AthenaState || FindBot(reinterpret_cast<const UObject*>(AthenaState)) || AthenaState->TeamIndex == EFortTeam::GetSpectator())
        {
            continue;
        }
        ++InMatch;
        const uint8_t Squad = bSquads ? static_cast<uint8_t>(AthenaState->SquadId) : 0;
        if (bSquads && Squad == 0)
        {
            continue;
        }
        const bool bHasId = AthenaState->UniqueId.IsValid();
        const FString Id = bHasId ? AthenaState->UniqueId.ToString() : FString::Printf(L"#%d", Unnamed++);
        const uint16_t Key = SquadKey(static_cast<uint8_t>(AthenaState->TeamIndex), Squad);
        Players.FindOrAdd(Key).AddUnique(Id);
        if (bHasId && !FillAnsweredAccounts.Contains(Id))
        {
            Unanswered.Add(Key);
        }
    }
    for (const TPair<uint8_t, FString>& Reservation : Athena->GetTeamReservations())
    {
        TArray<FString>* Found = bSquads ? nullptr : Players.Find(SquadKey(Reservation.Key, 0));
        if (Found && !Found->Contains(Reservation.Value))
        {
            Found->Add(Reservation.Value);
            ++InMatch;
        }
    }
    // In key order: the room goes to the lowest teams (squads) first.
    Players.KeySort([](uint16_t A, uint16_t B) { return A < B; });
    const int32_t Capacity = MatchCapacity();
    int32_t Room = Capacity > 0 ? Capacity - FMath::Max(InMatch, Athena->GetNumConnectedPlayers()) : 100;
    for (const TPair<uint16_t, TArray<FString>>& Squad : Players)
    {
        const bool bNoFill = Algo::AnyOf(Squad.Value, [this](const FString& Id) { return Settings.NoFillAccounts.Contains(Id); });
        const int32_t Free = FMath::Min(SquadSize - Squad.Value.Num(), Room);
        if (!bNoFill && !Unanswered.Contains(Squad.Key) && Free > 0)
        {
            OutSlots.Add(Squad.Key, Free);
            Room -= Free;
        }
    }
}

int32_t FCoreAthenaBotManager::CountAliveBots(bool bPlayersTeams) const
{
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [bPlayersTeams](const auto& Bot) { return Bot->IsAlive() && Bot->IsOnPlayersTeam() == bPlayersTeams; }));
}

void FCoreAthenaBotManager::TickWarmup(float Now)
{
#if WITH_SERVER_CODE
    if (!Finder::ResolveBotSkydiveLive(AFortPlayerPawnAthena::IsSkydivingOffset()) || !AAIController::StaticClass())
    {
        if (!bWarnedUnsupported && bEnabled)
        {
            bWarnedUnsupported = true;
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale: bots aren't supported on this build (no AAIController or AFortPlayerPawnAthena::BeginSkydiving), the match runs without them"));
        }
        return;
    }
    TMap<uint16_t, int32_t> TeamSlots;
    PlayerTeamSlots(TeamSlots);
    int32_t TeamBots = 0;
    for (const TPair<uint16_t, int32_t>& Slot : TeamSlots)
    {
        TeamBots += Slot.Value;
    }
    const int32_t Wanted = WantedBotCount(TeamBots);
    if (Wanted != LastLoggedWanted || TeamBots != LastLoggedTeamBots)
    {
        AFortGameModeAthena* Athena = GetGameMode();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d bots for the match (asked for %d, room for %d of %d with %d players connected)%s"), Wanted, Settings.Count,
            Athena ? MatchCapacity() - Athena->GetNumConnectedPlayers() : 0, MatchCapacity(), Athena ? Athena->GetNumConnectedPlayers() : 0,
            *(Settings.bFillPlayerTeams ? FString::Printf(L", and %d in the empty places of %d players' teams", TeamBots, TeamSlots.Num()) : FString()));
        LastLoggedWanted = Wanted;
        LastLoggedTeamBots = TeamBots;
    }
    RemoveSurplusBots(Wanted, TeamSlots);
    LastWantedTotal = Wanted + TeamBots;
    LastWantedOwnTeams = Wanted;
    ++FramesSinceSpawn;
    const int32_t Missing = FMath::Max(Wanted - CountAliveBots(false), 0) + FMath::Max(TeamBots - CountAliveBots(true), 0);
    if (Missing > 0)
    {
        // Bots come in as players do (#233): none before the first player is on the island (a server nobody joined
        // spends nothing on them), then one at a time, a few sooner when another player joins, spread over the warmup
        // up to 20 s before the bus. Never more than one a frame, nor closer than MinSpawnInterval and MinSpawnFrames
        // (#256): when the warmup is too short for them all at that rate, fewer are in when the bus leaves, which
        // OnAircraftPhaseStarted logs. -CoreBotMatch (no players) brings them in at that rate from the start. A
        // player's team's bots come first.
        AFortGameModeAthena* Athena = GetGameMode();
        AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
        const int32_t Humans = Athena ? Athena->GetNumConnectedPlayers() : 0;
        const bool bBotMatch = Configuration::Get().bBotMatch;
        if (bBotMatch || HasHumanSpawned())
        {
            if (Humans > LastHumanCount && !bBotMatch)
            {
                // Another player joined: a few bots with them, the next one now and the others at the quickest rate.
                JoinBotsLeft = FMath::Min(Missing, 1 + static_cast<int32_t>(FMath::Rand() % 3));
                NextPacedSpawn = FMath::Min(NextPacedSpawn, Now);
            }
            LastHumanCount = Humans;
            // The next bots' looks load in the background while they wait their turn; a bot whose turn has come waits
            // for its own to finish (a few frames at most, and LoadoutLoadTimeout at the longest).
            PrepareBotLoadouts(Missing, Now);
            if (Now >= NextPacedSpawn && Now - LastSpawnTime >= MinSpawnInterval && FramesSinceSpawn >= MinSpawnFrames && IsNextLoadoutLoaded(Now))
            {
                const float EndTime = GameState && AFortGameStateAthena::HasWarmupCountdown() ? static_cast<float>(GameState->WarmupCountdownEndTime) : 0.0f;
                // Spread evenly over the time left to 20 s before the bus (the warmup's countdown); with no countdown
                // yet, or past that point, at the quickest rate.
                const float TimeLeft = EndTime > 0.0f ? EndTime - SpawnDoneBeforeBus - Now : 0.0f;
                const float Interval = FMath::Clamp(TimeLeft / static_cast<float>(Missing), MinSpawnInterval, MaxSpawnInterval);
                if (!bLoggedSpawnStart)
                {
                    bLoggedSpawnStart = true;
                    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s spawning %d bots, about one every %.1f s (%.0f s of warmup left)"), bBotMatch ? L"-CoreBotMatch:" : L"a player is on the island:",
                        Missing, Interval, EndTime > 0.0f ? EndTime - Now : -1.0f);
                    if (const int32_t Fit = EndTime > 0.0f ? FMath::Max(static_cast<int32_t>((EndTime - Now) / MinSpawnInterval), 0) : Missing; Fit < Missing)
                    {
                        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: the warmup has room for about %d of the %d bots at one every %.1f s at most, so about %d won't be in by the bus ")
                            TEXT("(a longer warmup on the admin panel's Matchmaking tab brings them all)"), Fit, Missing, MinSpawnInterval, Missing - Fit);
                    }
                }
                const double SpawnStart = FPlatformTime::Seconds();
                SpawnNextBot(Wanted, TeamSlots, Now);
                SpawnMsMax = FMath::Max(SpawnMsMax, (FPlatformTime::Seconds() - SpawnStart) * 1000.0);
                LastSpawnTime = Now;
                FramesSinceSpawn = 0;
                JoinBotsLeft = FMath::Max(JoinBotsLeft - 1, 0);
                NextPacedSpawn = Now + (JoinBotsLeft > 0 ? MinSpawnInterval : FMath::Max(Interval * RandomRange(0.6f, 1.4f), MinSpawnInterval));
            }
        }
    }
    // The navigation (its octree and first build take a quarter of a second in one frame) and the assets the bots load
    // on first use (emotes) are set up as soon as the first bots are in, not as the bus leaves with every player on
    // the server ("ping spikes" with bots on, #233). Once the playlist's additional levels are in: one can bring the
    // island's navmesh (6.20's Deimos_Gameplay, UAthenaNavSystem::InitializeForBots).
    const AFortGameStateAthena* NavigationGameState = AthenaGameStateOf(GetGameMode());
    if (!bNavigationTried && Wanted + TeamBots > 0 && GetAliveBotCount() > 0 && (!NavigationGameState || NavigationGameState->HasStreamedAdditionalPlaylistLevels()))
    {
        bNavigationTried = true;
        PreloadBotAssets();
        FCoreAthenaBotController::PreloadThrowables();
        RefreshLoot(Now);
        GatherContainers();
        InitializeNavigation();
        ListenForExplosions();
    }
#endif
}

bool FCoreAthenaBotManager::HasHumanSpawned() const
{
    // A player on the island: a player state that isn't a bot's, whose controller has a pawn.
    AFortGameStateAthena* GameState = AthenaGameStateOf(GetGameMode());
    if (!GameState)
    {
        return false;
    }
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        AController* Owner = AthenaState && !FindBot(reinterpret_cast<const UObject*>(AthenaState)) ? Cast<AController>(reinterpret_cast<UObject*>(AthenaState->GetOwner())) : nullptr;
        if (Owner && static_cast<APawn*>(Owner->Pawn))
        {
            return true;
        }
    }
    return false;
}

bool FCoreAthenaBotManager::SpawnNextBot(int32_t Wanted, const TMap<uint16_t, int32_t>& TeamSlots, float Now)
{
    if (Now < NextRegisterTime)
    {
        return false;
    }
    // A player's team (squad) first: its bots are in with it, well before the bus.
    for (const TPair<uint16_t, int32_t>& Slot : TeamSlots)
    {
        const uint16_t Key = Slot.Key;
        const int32_t Free = Slot.Value;
        const int32_t OnTeam = static_cast<int32_t>(Algo::CountIf(PlayerBots, [this, Key](const auto& Bot)
        {
            return Bot->IsAlive() && Bot->IsOnPlayersTeam() && SquadKeyOf(Bot.Get()) == Key;
        }));
        if (OnTeam < Free)
        {
            if (!RegisterBot(Now, static_cast<uint8_t>(Key & 0xFF), static_cast<uint8_t>(Key >> 8), true))
            {
                // Try again in a while (a spawn failed).
                NextRegisterTime = Now + 2.0f;
                return false;
            }
            return true;
        }
    }
    if (CountAliveBots(false) >= Wanted)
    {
        return false;
    }
    uint8_t Team = 0xFF;
    uint8_t Squad = 0;
    if (!GetNextBotTeamAndSquadId(Team, Squad))
    {
        if (!bLoggedCap)
        {
            bLoggedCap = true;
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: no team is free for another bot"));
        }
        NextRegisterTime = Now + 2.0f;
        return false;
    }
    if (!RegisterBot(Now, Team, Squad, false))
    {
        NextRegisterTime = Now + 2.0f;
        return false;
    }
    return true;
}

void FCoreAthenaBotManager::RemoveSurplusBots(int32_t Wanted, const TMap<uint16_t, int32_t>& TeamSlots)
{
    // Bots on players' teams (squads): a team keeps as many as it has empty places (a party member loading in late takes
    // one back; the setting turned off, or a player without fill joining the team, takes them all). Bots on teams of their
    // own: the newest go first, a bot on a team a player has since joined (late joining) before them; in a large team
    // game, whose teams players and bots share, only the newest.
    TMap<uint16_t, int32_t> OnTeams;
    for (const auto& Bot : PlayerBots)
    {
        OnTeams.FindOrAdd(SquadKeyOf(Bot.Get())) += Bot->IsAlive() && Bot->IsOnPlayersTeam() ? 1 : 0;
    }
    bool bSurplus = CountAliveBots(false) > Wanted;
    for (const TPair<uint16_t, int32_t>& OnTeam : OnTeams)
    {
        const int32_t* Slot = TeamSlots.Find(OnTeam.Key);
        bSurplus = bSurplus || OnTeam.Value > (Slot ? *Slot : 0);
    }
    if (!bSurplus)
    {
        return;
    }
    const TArray<uint8_t> Humans = HasSquadsInTeams() ? TArray<uint8_t>() : HumanTeams();
    Algo::StableSort(PlayerBots, [&Humans](const auto& A, const auto& B)
    {
        const bool bAHuman = !A->IsOnPlayersTeam() && Humans.Contains(A->GetTeam());
        const bool bBHuman = !B->IsOnPlayersTeam() && Humans.Contains(B->GetTeam());
        if (bAHuman != bBHuman)
        {
            return !bAHuman;
        }
        return A->GetBotIndex() < B->GetBotIndex();
    });
    TMap<uint16_t, int32_t> Kept;
    int32_t KeptOwn = 0;
    for (int32_t Index = 0; Index < PlayerBots.Num();)
    {
        FCoreAthenaBotController* Bot = PlayerBots[Index].Get();
        bool bKeep = true;
        int32_t Room = Wanted;
        if (Bot->IsAlive() && Bot->IsOnPlayersTeam())
        {
            const uint16_t Key = SquadKeyOf(Bot);
            const int32_t* Slot = TeamSlots.Find(Key);
            Room = Slot ? *Slot : 0;
            int32_t& KeptOnTeam = Kept.FindOrAdd(Key);
            bKeep = KeptOnTeam < Room;
            KeptOnTeam += bKeep ? 1 : 0;
        }
        else if (Bot->IsAlive())
        {
            bKeep = KeptOwn < Wanted;
            KeptOwn += bKeep ? 1 : 0;
        }
        if (bKeep)
        {
            ++Index;
            continue;
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves to make room (%s)"), *Bot->GetBotName(), Bot->IsOnPlayersTeam()
            ? *FString::Printf(L"%s has %d empty places for bots", *EFortTeam{ Bot->GetTeam() }.ToString(), Room)
            : *FString::Printf(L"the match wants %d bots on teams of their own", Wanted));
        Bot->Destroy();
        PlayerBots.RemoveAt(Index);
    }
}

bool FCoreAthenaBotManager::GetNextBotTeamAndSquadId(uint8_t& OutTeam, uint8_t& OutSquadId) const
{
    // 21.40's GetNextBotTeamAndSquadId (8.30's RegisterBot fills the playlist's teams in order, cycling LastBotTeam).
    // Core's bots play on teams of their own (the owner's choice): a team no player is on, from the last (HumanPvP_Team100
    // on solo's 100 teams) down, while players' teams come from the first, filled to the playlist's team size.
    // A large team game (Teams of 20's 5 teams of 20) has no teams of their own to give them: they fill
    // the playlist's teams in squads of 4, as its players do. The team with the fewest players (those in the match or
    // reserved, and its bots) that has room, the first on a tie; in it, a bots' squad with room, else a new squad.
    OutTeam = 0xFF;
    OutSquadId = 0;
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const int32_t TeamSize = GetTeamSize();
    const int32_t NumTeams = PlaylistTeams > 0 ? FMath::Min(PlaylistTeams, 100) : 100;
    const uint8_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    if (!HasSquadsInTeams())
    {
        const TArray<uint8_t> Humans = HumanTeams();
        for (int32_t Index = NumTeams - 1; Index >= 0; --Index)
        {
            const uint8_t Team = static_cast<uint8_t>(FirstTeam + Index);
            if (Humans.Contains(Team))
            {
                continue;
            }
            const int32_t OnTeam = static_cast<int32_t>(Algo::CountIf(PlayerBots, [Team](const auto& Bot) { return Bot->IsAlive() && Bot->GetTeam() == Team; }));
            if (OnTeam < TeamSize)
            {
                OutTeam = Team;
                return true;
            }
        }
        return false;
    }
    if (!Athena || !GameState || PlaylistTeams <= 0)
    {
        return false;
    }

    // Each team's players, each once.
    TMap<uint8_t, TArray<FString>> Players;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (AthenaState && !FindBot(reinterpret_cast<const UObject*>(AthenaState)) && AthenaState->TeamIndex != EFortTeam::GetSpectator())
        {
            Players.FindOrAdd(static_cast<uint8_t>(AthenaState->TeamIndex)).AddUnique(AthenaState->UniqueId.IsValid() ? AthenaState->UniqueId.ToString() : AthenaState->GetName());
        }
    }
    for (const TPair<uint8_t, FString>& Reservation : Athena->GetTeamReservations())
    {
        Players.FindOrAdd(Reservation.Key).AddUnique(Reservation.Value);
    }
    int32_t Fewest = TeamSize;
    for (int32_t Index = 0; Index < NumTeams; ++Index)
    {
        const uint8_t Team = static_cast<uint8_t>(FirstTeam + Index);
        const TArray<FString>* Found = Players.Find(Team);
        const int32_t OnTeam = (Found ? Found->Num() : 0)
            + static_cast<int32_t>(Algo::CountIf(PlayerBots, [Team](const auto& Bot) { return Bot->IsAlive() && Bot->GetTeam() == Team; }));
        if (OnTeam < Fewest)
        {
            Fewest = OnTeam;
            OutTeam = Team;
        }
    }
    if (OutTeam == 0xFF)
    {
        return false;
    }
    // The fullest of the team's bots' squads that has room, so they make whole squads.
    TMap<uint8_t, int32_t> BotSquads;
    for (const auto& Bot : PlayerBots)
    {
        if (Bot->IsAlive() && !Bot->IsOnPlayersTeam() && Bot->GetTeam() == OutTeam && Bot->GetSquad() != 0)
        {
            ++BotSquads.FindOrAdd(Bot->GetSquad());
        }
    }
    // In key order: the lowest squad on a tie.
    BotSquads.KeySort([](uint8_t A, uint8_t B) { return A < B; });
    int32_t Fullest = 0;
    for (const TPair<uint8_t, int32_t>& BotSquad : BotSquads)
    {
        if (BotSquad.Value < GetSquadSize() && BotSquad.Value > Fullest)
        {
            Fullest = BotSquad.Value;
            OutSquadId = BotSquad.Key;
        }
    }
    if (OutSquadId == 0)
    {
        OutSquadId = GetNextUniqueSquadID();
    }
    return true;
}

uint8_t FCoreAthenaBotManager::GetNextUniqueSquadID() const
{
    // A squad no player state (a player's or a bot's) is in. The match assignment's squads count up from 1 and its players
    // may still be loading, so, as late players' do (PlaceLatePlayerInSquad), the bots' count down from 255, clear of them.
    TSet<uint8_t> Used;
    AFortGameStateAthena* GameState = AthenaGameStateOf(GetGameMode());
    if (GameState && AFortPlayerStateAthena::HasSquadId())
    {
        for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
        {
            if (AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState)))
            {
                Used.Add(static_cast<uint8_t>(AthenaState->SquadId));
            }
        }
    }
    for (const auto& Bot : PlayerBots)
    {
        Used.Add(Bot->GetSquad());
    }
    for (uint32_t Candidate = 255; Candidate > 0; --Candidate)
    {
        if (!Used.Contains(static_cast<uint8_t>(Candidate)))
        {
            return static_cast<uint8_t>(Candidate);
        }
    }
    return 0;
}

void FCoreAthenaBotManager::PlaceBotOnTeam(FCoreAthenaBotController* Bot)
{
#if WITH_SERVER_CODE
    // 21.40's AFortGameModeAthena::PlaceBotOnTeam: the bot's controller joins its team as a joining player's does in
    // PlacePlayerOnTeam, with the game mode's AttemptChangeTeamInfoForController: the team's AFortTeamInfo takes the
    // controller (TeamMembers) and its player state the team (PlayerTeam and PlayerTeamPrivate, replicated, and
    // TeamIndex). Then its squad (SquadId: the squad bar's, and the squad's relevancy), as Battle Royale's
    // PlacePlayerOnTeam (3.2 0x9C6240) gives a player theirs. Without the finder's slot, or for a team without its
    // AFortTeamInfo, the bot keeps the old way: TeamIndex alone.
    AFortGameModeAthena* Athena = GetGameMode();
    AAIController* Controller = Bot->GetController();
    AFortPlayerStateAthena* State = Bot->GetPlayerState();
    if (!Athena || !Controller || !State)
    {
        return;
    }
    const uint8_t Team = Bot->GetTeam();
    if (Finder::ResolveTeamChangeLive())
    {
        // The team in a whole register: the game compares all of edx with Spectator (3.2 0xB526C0, "cmp r14d, 67h").
        CallVirtual<bool>(static_cast<AFortGameMode*>(Athena), Natives::AFortGameMode_AttemptChangeTeamInfoForControllerIndex, static_cast<uint32_t>(Team),
            reinterpret_cast<AController*>(Controller));
    }
    static bool bLoggedTeam = false;
    if (static_cast<uint8_t>(State->TeamIndex) != Team)
    {
        State->TeamIndex = EFortTeam{ Team };
        if (!bLoggedTeam)
        {
            bLoggedTeam = true;
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s isn't in %s's AFortTeamInfo, so only its TeamIndex is set"), *Bot->GetBotName(), *EFortTeam{ Team }.ToString());
        }
    }
    else if (!bLoggedTeam)
    {
        bLoggedTeam = true;
        AFortTeamInfo* TeamInfo = static_cast<AFortTeamInfo*>(State->PlayerTeam);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s joins %s as a player does (%s)"), *Bot->GetBotName(), *EFortTeam{ Team }.ToString(),
            TeamInfo ? *TeamInfo->GetName() : L"no AFortTeamInfo");
    }
    // 8.30+: AddToTeam left the bot (bIsABot) out of its team's AFortTeamPrivateInfo, so ReplicateHealthAndShield's
    // SetHealthAndShield had no entry to set and a bot squadmate's squad bar health stayed blank (CoreV2 #641).
    AFortTeamPrivateInfo* TeamPrivate = AFortPlayerState::HasPlayerTeamPrivate() ? static_cast<AFortTeamPrivateInfo*>(State->PlayerTeamPrivate) : nullptr;
    if (TeamPrivate && TeamPrivate->AddPlayerState(State))
    {
        static bool bLoggedTeamPrivate = false;
        if (!bLoggedTeamPrivate)
        {
            bLoggedTeamPrivate = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s gets its entries in %s, which the team's AddToTeam gives players only"), *Bot->GetBotName(), *TeamPrivate->GetName());
        }
    }
    if (Bot->GetSquad() != 0 && AFortPlayerStateAthena::HasSquadId())
    {
        State->SquadId = Bot->GetSquad();
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    // A bot on a team of its own outside a large team game has no squad from the manager, and AddPlayerStateToGameMemberInfo
    // leaves a squad 0 out, so it was never in the server's team and squad maps (GameMemberInfoArray's add fills them).
    // Code reading a team's players from those maps never saw a bot team: 9.41's Wick's Bounty sums a team's tokens and
    // picks its top player from the team map (the mutator's team score, 0x126CC50: TopPlayerInSquadID), and builds
    // TeamLeadersInOrder and the top three map/compass markers (First/Second/ThirdPlaceIfAboveThreshold, 0x12826C0) from
    // that, so no bot team reached the Top Bounties board or a marker (CoreV2 #951). As the game gives every player a
    // squad: a teammate's, else one clear of the match's squads, counting down from 255 as Core's late players' do. A bot
    // on a player's team waits for its player's (the update's team sync). Only where the game keeps those maps (7.40+).
    if (GameState && Bot->GetSquad() == 0 && AFortPlayerStateAthena::HasSquadId() && AFortGameStateAthena::HasGameMemberInfoArray() && static_cast<uint8_t>(State->SquadId) == 0)
    {
        uint8_t Squad = 0;
        TSet<uint8_t> Used;
        for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
        {
            const AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
            const uint8_t OtherSquad = Other && Other != State ? static_cast<uint8_t>(Other->SquadId) : 0;
            if (OtherSquad == 0)
            {
                continue;
            }
            Used.Add(OtherSquad);
            Squad = Squad == 0 && static_cast<uint8_t>(Other->TeamIndex) == Team ? OtherSquad : Squad;
        }
        for (uint32_t Candidate = 255; Squad == 0 && !Bot->IsOnPlayersTeam() && Candidate > 0; --Candidate)
        {
            Squad = Used.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
        }
        State->SquadId = Squad;
    }
    State->ForceNetUpdate();
    // 7.40: the squad for the clients' squad maps too (GameMemberInfoArray), as a player's.
    if (GameState)
    {
        GameState->AddPlayerStateToGameMemberInfo(State);
    }
#endif
}

bool FCoreAthenaBotManager::RegisterBot(float Now, uint8_t Team, uint8_t Squad, bool bPlayersTeam)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* Athena = GetGameMode();
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    if (!World || Team == 0xFF)
    {
        return false;
    }

    if (WarmupSpots.Num() == 0)
    {
        UClass* WarmupStartClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerStartWarmup");
        for (AActor* Start : UGameplayStatics::GetAllActorsOfClass(Athena, WarmupStartClass))
        {
            if (Start)
            {
                WarmupSpots.Add(LocationOf(Start));
            }
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d warmup spots"), WarmupSpots.Num());
        if (WarmupSpots.Num() == 0)
        {
            return false;
        }
    }

    // Epic's bot controller class where the build has it (AFortAthenaAIBotController, 8.20 on), else a stock
    // AAIController, with a player state of the game mode's class (bWantsPlayerState, read as the controller finishes
    // spawning: AAIController::PostInitializeComponents' InitPlayerState). Without Phoebe's Blueprint (its behaviour
    // tree, perception senses and skill sets) and the stripped bot manager, Epic's class only caches the game mode and
    // binds its pawn's DBNO and death delegates (8.30 BeginPlay 0xD3C780, OnPossess 0xD508F0); Core's brain drives it.
    static UClass* const BotControllerClass = []
    {
        UClass* EpicClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
        return EpicClass && EpicClass->IsChildOf(AAIController::StaticClass()) ? EpicClass : AAIController::StaticClass();
    }();
    FTransform SpawnTransform;
    SpawnTransform.Rotation.W = 1.0f;
    AAIController* Controller = Cast<AAIController>(UGameplayStatics::BeginDeferredActorSpawnFromClass(Athena, BotControllerClass, SpawnTransform,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
    if (!Controller)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: couldn't spawn an AIController"));
        return false;
    }
    Controller->bWantsPlayerState = true;
    Controller->bStopAILogicOnUnposses = false;
    UGameplayStatics::FinishSpawningActor(Controller, SpawnTransform);
    AFortPlayerStateAthena* PlayerState = AthenaStateOf(Controller);
    if (!PlayerState)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s has no Athena player state (%s), so it can't play"), *Controller->GetName(),
            Controller->PlayerState ? *static_cast<APlayerState*>(Controller->PlayerState)->GetClass()->GetName() : L"none");
        FCoreAthenaBotController::DestroyController(Controller);
        return false;
    }

    const int32_t BotIndex = NextBotIndex++;
    auto Bot = MakeUnique<FCoreAthenaBotController>(this, Controller, BotIndex, Team);
    Bot->SetSquad(Squad);
    Bot->SetOnPlayersTeam(bPlayersTeam);
    ShuffleBotNames();
    // Its name: the next in this match's order that no registered player has as their display name (the backend's
    // answer, SetTakenBotNames) and no one in the match goes by, compared without case (CoreV2 #446: a bot could share
    // a player's name). Picked now, so a player registered since the last match is passed over from this one on.
    TSet<FString> InUse;
    if (AFortGameStateAthena* NameState = AthenaGameStateOf(GetGameMode()))
    {
        for (APlayerState* Other : static_cast<const TArray<APlayerState*>&>(NameState->PlayerArray))
        {
            if (Other && reinterpret_cast<UObject*>(Other) != reinterpret_cast<UObject*>(PlayerState))
            {
                InUse.Add(Other->GetPlayerName());
            }
        }
    }
    for (const auto& Other : PlayerBots)
    {
        InUse.Add(Other->GetBotName());
    }
    FString Name;
    for (int32_t Tries = 0; Tries < NumBotNames && Name.IsEmpty(); ++Tries, ++NextNameSlot)
    {
        const wchar_t* const BaseName = BotNames[NameOrder[NextNameSlot % NumBotNames]];
        FString Candidate = NextNameSlot < NumBotNames ? FString(BaseName) : FString::Printf(L"%s%d", BaseName, NextNameSlot / NumBotNames + 1);
        if (!TakenBotNames.Contains(Candidate) && !InUse.Contains(Candidate))
        {
            Name = MoveTemp(Candidate);
        }
    }
    if (Name.IsEmpty())
    {
        Name = FString::Printf(L"%s%d", BotNames[NameOrder[BotIndex % NumBotNames]], 100 + BotIndex);
    }
    Bot->AssignDisplayName(Name);
    PlaceBotOnTeam(Bot.Get());
    Bot->InitializeSkills(Settings.Level);
    // Its look, chosen and loaded ahead (PrepareBotLoadouts).
    if (LoadoutLoads.Num() > 0)
    {
        const FBotLoadoutLoad Load = LoadoutLoads[0];
        LoadoutLoads.RemoveAt(0);
        Bot->SetLoadout(Load.Loadout);
        if (LoadoutsLogged < 3 || Load.PendingLoads > 0)
        {
            ++LoadoutsLogged;
            if (Load.PendingLoads > 0)
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's look has %d of its %d assets still loading after %.0f s, so they load as it comes in"), *Name, Load.PendingLoads, Load.Assets, LoadoutLoadTimeout);
            }
            else
            {
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's look loaded ahead: %d assets in the background in %.0f ms"), *Name, Load.Assets,
                    ((Load.Assets > 0 ? Load.Loaded : Load.Started) - Load.Started) * 1000.0);
            }
        }
    }
    FVector Spot = WarmupSpots[FMath::Rand() % WarmupSpots.Num()];
    // A bot on a player's team (squad) comes in by its player, when they have a pawn on the island.
    if (AFortGameStateAthena* GameState = bPlayersTeam ? AthenaGameStateOf(Athena) : nullptr)
    {
        const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
        for (APlayerState* Other : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
        {
            AFortPlayerStateAthena* OtherState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Other));
            AController* Owner = OtherState && static_cast<uint8_t>(OtherState->TeamIndex) == Team && (!bSquads || static_cast<uint8_t>(OtherState->SquadId) == Squad)
                && !FindBot(reinterpret_cast<const UObject*>(OtherState)) ? Cast<AController>(reinterpret_cast<UObject*>(OtherState->GetOwner())) : nullptr;
            if (APawn* OtherPawn = Owner ? static_cast<APawn*>(Owner->Pawn) : nullptr)
            {
                const FVector Near = LocationOf(reinterpret_cast<const AActor*>(OtherPawn));
                Spot = FVector(Near.X + RandomRange(-250.0f, 250.0f), Near.Y + RandomRange(-250.0f, 250.0f), Near.Z);
                break;
            }
        }
    }
    if (!Bot->SpawnPawnAt(FVector(Spot.X + RandomRange(-150.0f, 150.0f), Spot.Y + RandomRange(-150.0f, 150.0f), Spot.Z + 100.0f), RandomRange(0.0f, 360.0f), false))
    {
        Bot->Destroy();
        return false;
    }
    AddToAliveBots(Bot.Get());
    PlayerBots.Add(MoveTemp(Bot));
    return true;
#else
    return false;
#endif
}

void FCoreAthenaBotManager::AddToAliveBots(FCoreAthenaBotController* Bot)
{
    AFortPlayerStateAthena* State = Bot->GetPlayerState();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s joins %s%s (%s, %s)"), *Bot->GetBotName(), Bot->IsOnPlayersTeam() ? L"a player's team, " : L"on ",
        *(State ? static_cast<EFortTeam>(State->TeamIndex).ToString() : FString(L"no team")), Bot->GetController() ? *Bot->GetController()->GetName() : L"", Bot->GetPawn() ? *Bot->GetPawn()->GetName() : L"no pawn");
}

AFortAthenaAircraft* FCoreAthenaBotManager::AircraftOfTeam(AFortGameStateAthena* GameState, uint8_t Team, AFortAthenaAircraft* DefaultAircraft)
{
#if WITH_SERVER_CODE
    // 3.5's AFortGameStateAthena::GetAircraftIndex (3.5.1 0x9E5750) for a bot's team: with OpposingAirCraftForEachTeam
    // (50v50: one bus per team) the aircraft is Aircrafts[the team less HumanPvP_Team1], else the only one (index 0). The
    // index is unbounded during the setup and the warmup, and from the aircraft phase on it is 0 outside Aircrafts.
    if (!GameState || !AFortGameStateAthena::HasAircrafts() || GameState->AirCraftBehavior != 1)
    {
        return DefaultAircraft;
    }
    const TArray<AFortAthenaAircraft*>& Aircrafts = GameState->GetMember_Aircrafts();
    int32_t Index = static_cast<int32_t>(Team) - static_cast<int32_t>(EFortTeam::GetHumanPvP_Team1());
    if (Index < 0 || Index >= Aircrafts.Num())
    {
        Index = 0;
    }
    return Aircrafts.IsValidIndex(Index) && Aircrafts[Index] ? Aircrafts[Index] : DefaultAircraft;
#else
    return DefaultAircraft;
#endif
}

void FCoreAthenaBotManager::OnAircraftPhaseStarted(float Now)
{
#if WITH_SERVER_CODE
    bAircraftStarted = true;
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    AFortAthenaAircraft* Aircraft = nullptr;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Athena, AFortAthenaAircraft::StaticClass()))
    {
        Aircraft = Aircraft ? Aircraft : Cast<AFortAthenaAircraft>(Actor);
    }
    float DropStart = Now + 5.0f;
    float DropEnd = Now + 60.0f;
    if (Aircraft && AFortAthenaAircraft::HasDropTimes() && Aircraft->DropEndTime > Aircraft->DropStartTime)
    {
        DropStart = Aircraft->DropStartTime;
        DropEnd = Aircraft->DropEndTime;
    }
    DropStartTime = DropStart;
    DropEndTime = DropEnd;
    CurrentAircraft = FWeakObjectPtr(reinterpret_cast<UObject*>(Aircraft));
    if (!Aircraft)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: no aircraft found, the bots drop from where they are"));
    }
    for (const auto& Bot : PlayerBots)
    {
        if (Bot->IsAlive())
        {
            // 21.40's JumpOffBus picks its moment along the path; Core's spread the bots over the drop zone, most of them
            // in its first two thirds.
            // A bot on a player's team waits for its player (UpdatePlayerTeamBots), else goes at the drop zone's end.
            const float T = Bot->IsOnPlayersTeam() && HasAlivePlayerOnTeam(Athena, Bot->GetTeam(), HasSquadsInTeams() ? Bot->GetSquad() : 0) ? 1.0f : FMath::Pow(FMath::FRand(), 1.4f);
            Bot->EnterAircraft(AircraftOfTeam(GameState, Bot->GetTeam(), Aircraft), DropStart + 1.0f + (DropEnd - DropStart - 3.0f) * T, DropEnd - 1.0f);
        }
    }
    BotsAtStart = GetAliveBotCount();
    HumansAtStart = Athena ? Athena->AlivePlayers.Num() : 0;
    MostTeamsAlive = AliveTeams(true).Num();
    // The match's starting players (the count the players outlived is worked out from, copied from PlayersLeft as the
    // aircraft starts) and its players and teams left count the bots.
    if (GameState && Natives::AFortGameStateAthena_StartingPlayers > 0)
    {
        int32_t& StartingPlayers = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(GameState) + Natives::AFortGameStateAthena_StartingPlayers);
        StartingPlayers = HumansAtStart + BotsAtStart;
    }
    UpdateCounts();
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the bus leaves with %d players and %d bots (drop zone %.0f s to %.0f s from now)"), HumansAtStart, BotsAtStart, DropStart - Now, DropEnd - Now);
    if (bLoggedSpawnStart && BotsAtStart < LastWantedTotal)
    {
        // Paced spawning (#256): the warmup ran out before every bot was in, and the rest don't come in a burst.
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %d bots short of the %d wanted: the warmup ran out at one bot every %.1f s at most (a longer warmup on the admin panel's Matchmaking tab brings them all)"),
            LastWantedTotal - BotsAtStart, LastWantedTotal, MinSpawnInterval);
    }
    if (BotsAtStart > 0)
    {
        RefreshLoot(Now);
        GatherContainers();
        GatherLandingSpots();
        if (!bNavigationTried)
        {
            bNavigationTried = true;
            InitializeNavigation();
            ListenForExplosions();
        }
    }
#endif
}

void FCoreAthenaBotManager::GatherLandingSpots()
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_FreeFalling lands at a POI (_SelectNextPOI). 3.x's named locations are its
    // AFortPoiVolumes tagged Athena.Location.POI.* (Core gives the shapeless ones a box, FortPoiVolume.cpp); the loot
    // elsewhere is in clusters of chests (houses and farms), which count as spots too.
    LandingSpots.Empty();
    int32_t Named = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(GetGameMode(), AFortPoiVolume::StaticClass()))
    {
        AFortPoiVolume* Volume = static_cast<AFortPoiVolume*>(Actor);
        FString Name;
        for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
        {
            const FString TagName = Tag.TagName.ToString();
            if (TagName.StartsWith(L"Athena.Location.POI.", ESearchCase::CaseSensitive))
            {
                Name = TagName.Mid(20);
            }
        }
        if (Name.IsEmpty())
        {
            continue;
        }
        const FBox Box = Volume->GetFallbackBox();
        const FVector Center = Box.IsValid ? Box.GetCenter() : LocationOf(Volume);
        const float Radius = Box.IsValid ? FMath::Clamp(FMath::Max(Box.GetExtent().X, Box.GetExtent().Y), 4000.0f, 15000.0f) : 8000.0f;
        if (FMath::Abs(Center.X) < 1.0f && FMath::Abs(Center.Y) < 1.0f)
        {
            continue;
        }
        const float Value = LootAround(Center, Radius);
        if (Value >= 2.0f)
        {
            LandingSpots.Add({ Center, Radius, Name, Value, GunsAround(Center, Radius), 0 });
            ++Named;
        }
    }
    // Clusters of chests away from the named locations: a 60 m grid, three chests or more to a cell.
    // Keyed by the cell's X (high half) and Y (low half), in (X, Y) order: the clusters' order breaks the sort's ties below.
    TMap<uint64_t, TArray<FVector>> Cells;
    for (const FCoreAthenaBotContainer& Container : Containers)
    {
        if (Container.bChest)
        {
            const uint32_t CellX = static_cast<uint32_t>(static_cast<int32_t>(FMath::FloorToFloat(Container.Location.X / 6000.0f)));
            const uint32_t CellY = static_cast<uint32_t>(static_cast<int32_t>(FMath::FloorToFloat(Container.Location.Y / 6000.0f)));
            Cells.FindOrAdd(static_cast<uint64_t>(CellX) << 32 | CellY).Add(Container.Location);
        }
    }
    Cells.KeySort([](uint64_t A, uint64_t B)
    {
        const int32_t AX = static_cast<int32_t>(static_cast<uint32_t>(A >> 32));
        const int32_t BX = static_cast<int32_t>(static_cast<uint32_t>(B >> 32));
        return AX != BX ? AX < BX : static_cast<int32_t>(static_cast<uint32_t>(A)) < static_cast<int32_t>(static_cast<uint32_t>(B));
    });
    for (const TPair<uint64_t, TArray<FVector>>& Cell : Cells)
    {
        const TArray<FVector>& Chests = Cell.Value;
        if (Chests.Num() < 3)
        {
            continue;
        }
        FVector Center;
        for (const FVector& Chest : Chests)
        {
            Center = Center + Chest * (1.0f / static_cast<float>(Chests.Num()));
        }
        bool bNearNamed = false;
        for (int32_t Index = 0; Index < Named; ++Index)
        {
            const FCoreAthenaBotLandingSpot& Spot = LandingSpots[Index];
            bNearNamed = bNearNamed || (Spot.Location.X - Center.X) * (Spot.Location.X - Center.X) + (Spot.Location.Y - Center.Y) * (Spot.Location.Y - Center.Y) < Spot.Radius * Spot.Radius;
        }
        if (!bNearNamed)
        {
            LandingSpots.Add({ Center, 4500.0f, FString::Printf(L"chests at (%.0f, %.0f)", Center.X, Center.Y), LootAround(Center, 4500.0f), GunsAround(Center, 4500.0f), 0 });
        }
    }
    // Stable: spots of equal loot keep the order they were found in.
    Algo::StableSort(LandingSpots, [](const FCoreAthenaBotLandingSpot& A, const FCoreAthenaBotLandingSpot& B) { return A.Loot > B.Loot; });
    FString Top;
    for (int32_t Index = 0; Index < LandingSpots.Num() && Index < 8; ++Index)
    {
        Top += FString::Printf(L"%s%s (%.0f, %d guns)", Index ? L", " : L"", *LandingSpots[Index].Name, LandingSpots[Index].Loot, LandingSpots[Index].Room);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d landing spots, %d of them named locations; the richest: %s"), LandingSpots.Num(), Named, *Top);
#endif
}

int32_t FCoreAthenaBotManager::GunsAround(const FVector& Center, float Radius) const
{
    const auto IsIn = [&](const FVector& Location) { return (Location.X - Center.X) * (Location.X - Center.X) + (Location.Y - Center.Y) * (Location.Y - Center.Y) < Radius * Radius; };
    int32_t Guns = 0;
    for (const FCoreAthenaBotContainer& Container : Containers)
    {
        Guns += Container.bChest && IsIn(Container.Location) ? 1 : 0;
    }
    for (const FCoreAthenaBotLoot& Entry : Loot)
    {
        Guns += Entry.bWeapon && IsIn(Entry.Location) ? 1 : 0;
    }
    return Guns;
}

float FCoreAthenaBotManager::LootAround(const FVector& Center, float Radius) const
{
    float Value = 0.0f;
    for (const FCoreAthenaBotContainer& Container : Containers)
    {
        const float Dx = Container.Location.X - Center.X;
        const float Dy = Container.Location.Y - Center.Y;
        Value += Dx * Dx + Dy * Dy < Radius * Radius ? (Container.bChest ? 1.0f : 0.3f) : 0.0f;
    }
    for (const FCoreAthenaBotLoot& Entry : Loot)
    {
        const float Dx = Entry.Location.X - Center.X;
        const float Dy = Entry.Location.Y - Center.Y;
        Value += Entry.bWeapon && Dx * Dx + Dy * Dy < Radius * Radius ? 0.3f : 0.0f;
    }
    return Value;
}

int32_t FCoreAthenaBotManager::FindNextBestPOI(const FVector& From, const TArray<int32_t>& Visited) const
{
#if WITH_SERVER_CODE
    // 21.40's UFortAthenaAIBotEvaluator_SelectNextPOI::FindNextBestPOI: the spots are the world's own (its AFortPoiVolumes'
    // Athena.Location.POI.* tags and its chest clusters, GatherLandingSpots), so every build's map has its own. A spot
    // counts with loot still in it (its containers unsearched), inside the next safe zone, and near (Core's 🟡: within
    // 400 m); the loot left weighs it, the distance (squared) and the bots already there count against it.
    constexpr float MaxDistance = 40000.0f;
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    const bool bHasZone = GetSafeZone(ZoneCenter, ZoneRadius);
    int32_t Best = -1;
    float BestScore = 0.0f;
    for (int32_t Index = 0; Index < LandingSpots.Num(); ++Index)
    {
        const FCoreAthenaBotLandingSpot& Spot = LandingSpots[Index];
        if (Visited.Contains(Index))
        {
            continue;
        }
        const float Dx = Spot.Location.X - From.X;
        const float Dy = Spot.Location.Y - From.Y;
        const float Distance = FMath::Sqrt(Dx * Dx + Dy * Dy);
        if (Distance > MaxDistance || Distance < Spot.Radius * 0.5f || IsBehindBarrier(From, Spot.Location))
        {
            continue;
        }
        if (bHasZone)
        {
            const float Zx = Spot.Location.X - ZoneCenter.X;
            const float Zy = Spot.Location.Y - ZoneCenter.Y;
            if (FMath::Sqrt(Zx * Zx + Zy * Zy) > ZoneRadius * 0.85f)
            {
                continue;
            }
        }
        const float Value = LootAround(Spot.Location, Spot.Radius);
        if (Value < 1.0f)
        {
            continue;
        }
        int32_t BotsThere = 0;
        for (const auto& Bot : PlayerBots)
        {
            if (Bot->GetState() != ECoreAthenaBotState::Landed || !Bot->GetPawn())
            {
                continue;
            }
            const FVector Other = LocationOf(reinterpret_cast<const AActor*>(Bot->GetPawn()));
            const float Ox = Other.X - Spot.Location.X;
            const float Oy = Other.Y - Spot.Location.Y;
            BotsThere += Bot->GetNextPOI() == static_cast<int32_t>(Index) || Ox * Ox + Oy * Oy < Spot.Radius * Spot.Radius ? 1 : 0;
        }
        // The nearest come first (a big named location 300 m off outscored the chests next door): the weight falls with
        // the square of the distance in 100 m.
        const float Hundreds = Distance / 10000.0f;
        const float Score = Value * RandomRange(0.8f, 1.2f) / (1.0f + Hundreds * Hundreds) / (1.0f + 0.5f * static_cast<float>(BotsThere));
        if (Score > BestScore)
        {
            BestScore = Score;
            Best = static_cast<int32_t>(Index);
        }
    }
    return Best;
#else
    return -1;
#endif
}

int32_t FCoreAthenaBotManager::FindPOIAt(const FVector& Location) const
{
    int32_t Found = -1;
    float Nearest = 1e18f;
    for (int32_t Index = 0; Index < LandingSpots.Num(); ++Index)
    {
        const FCoreAthenaBotLandingSpot& Spot = LandingSpots[Index];
        const float DistanceSquared = (Spot.Location.X - Location.X) * (Spot.Location.X - Location.X) + (Spot.Location.Y - Location.Y) * (Spot.Location.Y - Location.Y);
        if (DistanceSquared < Spot.Radius * Spot.Radius && DistanceSquared < Nearest)
        {
            Nearest = DistanceSquared;
            Found = Index;
        }
    }
    return Found;
}

const FCoreAthenaBotLandingSpot* FCoreAthenaBotManager::GetPOI(int32_t Index) const
{
    return LandingSpots.IsValidIndex(Index) ? &LandingSpots[Index] : nullptr;
}

int32_t FCoreAthenaBotManager::CountHuntersOf(const AFortPawn* Target, const FCoreAthenaBotController* Except) const
{
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [Target, Except](const auto& Bot) { return Bot.Get() != Except && Bot->IsAlive() && Bot->GetHuntTarget() == Target; }));
}

int32_t FCoreAthenaBotManager::CountBotsAfter(const AFortPawn* Target, const FCoreAthenaBotController* Except) const
{
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [Target, Except](const auto& Bot) { return Bot.Get() != Except && Bot->IsAlive() && (Bot->GetCurrentTarget() == Target || Bot->GetHuntTarget() == Target); }));
}

void FCoreAthenaBotManager::ReportNoise(ECoreAthenaBotNoise Noise, AFortPawn* NoiseMaker, float MaxRange, const FVector& NoiseLocation, float Now)
{
#if WITH_SERVER_CODE
    if (!NoiseMaker || MaxRange <= 0.0f)
    {
        return;
    }
    const uint8_t Team = TeamOfPawn(NoiseMaker);
    for (const auto& Bot : PlayerBots)
    {
        AFortPlayerPawnAthena* const Pawn = Bot->IsAlive() && Bot->GetTeam() != Team ? Bot->GetPawn() : nullptr;
        if (Pawn && (LocationOf(Pawn) - NoiseLocation).Size() <= MaxRange)
        {
            Bot->HandleNoise(Noise, NoiseMaker, NoiseLocation, Now);
        }
    }
#endif
}

void FCoreAthenaBotManager::ReportFiringNoise(AFortPawn* NoiseMaker, UFortWeaponItemDefinition* Weapon, float Now)
{
    if (NoiseMaker)
    {
        ReportNoise(ECoreAthenaBotNoise::WeaponFiring, NoiseMaker, FCoreAthenaBotController::GetFiringNoiseRange(Weapon), LocationOf(NoiseMaker), Now);
    }
}

void FCoreAthenaBotManager::ReportExplosionNoise(AActor* Actor)
{
#if WITH_SERVER_CODE
    // The range DoExplosion passes for every projectile (8.51 0x188620B).
    constexpr float ExplosionNoiseRange = 2000.0f;
    AFortPawn* const Pawn = Actor ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Actor->Instigator))) : nullptr;
    UWorld* const World = Pawn && Actor->Role == ROLE_Authority ? Actor->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    if (FPlayerWatch* const Watch = PlayerWatches.FindByPredicate([Pawn](const FPlayerWatch& Entry) { return Entry.Pawn.Get() == Pawn; }))
    {
        if (Now < Watch->NextExplosionNoiseTime)
        {
            return;
        }
        // The rows' ExplosionLoudnessIgnoreTime, the same at every skill.
        Watch->NextExplosionNoiseTime = Now + 0.5f;
    }
    ReportNoise(ECoreAthenaBotNoise::ProjectileExplosion, Pawn, ExplosionNoiseRange, LocationOf(Actor), Now);
#endif
}

bool FCoreAthenaBotManager::IsLiveExplosive(AActor* Projectile)
{
    AFortGameplayEffectDeliveryActor* const DeliveryActor = Projectile && !Projectile->IsPendingKill() ? Cast<AFortGameplayEffectDeliveryActor>(reinterpret_cast<UObject*>(Projectile)) : nullptr;
    return DeliveryActor && !(AFortGameplayEffectDeliveryActor::HasExplodedFlag() && DeliveryActor->bHasExploded);
}

void FCoreAthenaBotManager::ListenForExplosions()
{
#if WITH_SERVER_CODE
    // DoExplosion makes the noise itself (8.51 0x1886040), but its MakeNoiseEventAtLocation only reaches a hearing sense a
    // listener registered, and Core's bots have no perception component. The same explosion's OnExplodedDelegate does.
    static TWeakObjectPtr<UWorld> ListeningWorld;
    UWorld* const World = GetGameMode() ? GetGameMode()->GetWorld() : nullptr;
    if (!World || ListeningWorld.Get() == World || !AFortGameplayEffectDeliveryActor::StaticClass())
    {
        return;
    }
    static bool bHearsExplosions = false;
    bHearsExplosions = Finder::ResolveOnExplodedDelegateLive();
    const FDelegateHandle Handle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        AFortGameplayEffectDeliveryActor* const DeliveryActor = Cast<AFortGameplayEffectDeliveryActor>(reinterpret_cast<UObject*>(Actor));
        FCoreAthenaBotManager* const BotManager = DeliveryActor && FCoreAthenaBotController::IsThrownExplosive(reinterpret_cast<UObject*>(Actor)->GetClass()) ? FCoreAthenaBotManager::Get() : nullptr;
        if (BotManager)
        {
            BotManager->ThrownExplosives.RemoveAll([](const TWeakObjectPtr<AActor>& Entry) { return !Entry.IsValid(); });
            BotManager->ThrownExplosives.Add(Actor);
        }
        if (DeliveryActor && bHearsExplosions)
        {
            DeliveryActor->OnExplodedDelegate.AddLambda([](AActor* Exploded, const TArray<AActor*>&, const FScriptArray&)
            {
                if (FCoreAthenaBotManager* const Manager = FCoreAthenaBotManager::Get())
                {
                    Manager->ReportExplosionNoise(Exploded);
                }
            });
        }
    }));
    if (Handle.IsValid())
    {
        ListeningWorld = World;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: they run from grenades%s"), bHearsExplosions ? L" and hear what explodes (AFortGameplayEffectDeliveryActor::OnExplodedDelegate)" : L"");
    }
#endif
}

void FCoreAthenaBotManager::WatchPlayerFootsteps(AFortPawn* Pawn, FPlayerWatch& Watch, float Now)
{
#if WITH_SERVER_CODE
    // UAthenaAIPerceptionManager's tick (12.61 0x1665900, 10.40 0xF5A3B0): each moving player's pawn that isn't down makes a
    // noise by its speed, or its vehicle's. That manager hands them to the hearing sense, which Core's bots aren't on, and
    // builds before 6.x have none. Phoebe's settings: UAthenaAISettings' own (12.61 0x1635E60) with
    // Phoebe_Default_AISettings' MaxFootstepHearingRange (14.10's; the older builds have no such asset).
    constexpr float MaxPlayerSpeedScaleFootstepSounds = 440.0f;
    constexpr float MinFootstepHearingRange = 150.0f;
    constexpr float MaxFootstepHearingRange = 3000.0f;
    constexpr float CrouchHearingModifier = 0.1f;
    const ACharacter* const Character = static_cast<ACharacter*>(static_cast<APawn*>(Pawn));
    const UCharacterMovementComponent* const Movement = Character->CharacterMovement;
    if (Now < Watch.NextFootstepNoiseTime || !Movement || Pawn->bIsDBNO || Pawn->bIsDying)
    {
        return;
    }
    // The rows' DefaultLoudnessIgnoreTime, the same at every skill.
    Watch.NextFootstepNoiseTime = Now + 0.2f;
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn));
    const AActor* const Vehicle = PlayerPawn ? PlayerPawn->GetVehicleActor() : nullptr;
    const float Speed = (Vehicle ? Vehicle->GetVelocity() : static_cast<FVector>(Movement->Velocity)).Size();
    if (Speed < 1.0f)
    {
        return;
    }
    const float Crouched = ACharacter::HasIsCrouched() && Character->bIsCrouched ? CrouchHearingModifier : 1.0f;
    const float Range = FMath::Min(Speed / MaxPlayerSpeedScaleFootstepSounds, 1.0f) * (MaxFootstepHearingRange - MinFootstepHearingRange) * Crouched + MinFootstepHearingRange;
    ReportNoise(ECoreAthenaBotNoise::Default, Pawn, Range, LocationOf(Pawn), Now);
#endif
}

void FCoreAthenaBotManager::UpdateFlightPath(float Now)
{
#if WITH_SERVER_CODE
    // The bus flies a straight line at a steady speed: two of its locations a moment apart give its path.
    AActor* Aircraft = GetAircraft();
    if (!Aircraft || LandingSpots.Num() == 0)
    {
        bLandingAssigned = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: no %s, the bots drop near the bus's path"), Aircraft ? L"landing spots" : L"aircraft");
        return;
    }
    const auto AddFlight = [this, Now](AActor* Bus)
    {
        if (Bus && Algo::NoneOf(Flights, [Bus](const FAircraftFlight& Flight) { return reinterpret_cast<AActor*>(Flight.Aircraft.Get()) == Bus; }))
        {
            FAircraftFlight Flight;
            Flight.Aircraft = FWeakObjectPtr(reinterpret_cast<UObject*>(Bus));
            Flight.Sample = LocationOf(Bus);
            Flight.SampleTime = Now;
            Flights.Add(Flight);
        }
    };
    // Every bus the game has out, also one that comes after the first or has only players on it.
    AddFlight(Aircraft);
    if (AFortGameStateAthena* GameState = AFortGameStateAthena::HasAircrafts() ? AthenaGameStateOf(GetGameMode()) : nullptr)
    {
        const TArray<AFortAthenaAircraft*>& Aircrafts = GameState->GetMember_Aircrafts();
        for (int32_t Index = 0; Index < Aircrafts.Num(); ++Index)
        {
            AddFlight(reinterpret_cast<AActor*>(Aircrafts[Index]));
        }
    }
    for (const auto& Bot : PlayerBots)
    {
        AddFlight(Bot->GetAircraft());
    }
    bool bAllKnown = true;
    for (FAircraftFlight& Flight : Flights)
    {
        AActor* const Bus = reinterpret_cast<AActor*>(Flight.Aircraft.Get());
        if (Flight.bKnown || !Bus)
        {
            continue;
        }
        const FVector Location = LocationOf(Bus);
        const float Moved = FMath::Sqrt((Location.X - Flight.Sample.X) * (Location.X - Flight.Sample.X) + (Location.Y - Flight.Sample.Y) * (Location.Y - Flight.Sample.Y));
        if (Moved < 2000.0f || Now - Flight.SampleTime < 0.5f)
        {
            // The bus waiting on its start: sampled again from where it is.
            if (Now - Flight.SampleTime > 2.0f && Moved < 100.0f)
            {
                Flight.Sample = Location;
                Flight.SampleTime = Now;
            }
            bAllKnown = false;
            continue;
        }
        Flight.Speed = Moved / (Now - Flight.SampleTime);
        Flight.Direction = FVector((Location.X - Flight.Sample.X) / Moved, (Location.Y - Flight.Sample.Y) / Moved, 0.0f);
        Flight.Sample = Location;
        Flight.SampleTime = Now;
        Flight.bKnown = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the bus flies at %.0f u/s heading (%.2f, %.2f)"), Flight.Speed, Flight.Direction.X, Flight.Direction.Y);
    }
    // One that still stands as the drop zone starts isn't waited for, but some bus is: after a hitch the first look at
    // them can come only then, and no bot would get a spot.
    if (!bAllKnown && (Now < DropStartTime || Algo::NoneOf(Flights, [](const FAircraftFlight& Flight) { return Flight.bKnown; })))
    {
        return;
    }
    bLandingAssigned = true;
    for (const FAircraftFlight& Flight : Flights)
    {
        if (Flight.bKnown)
        {
            AssignLandingSpots(Now, Flight);
        }
    }
#endif
}

void FCoreAthenaBotManager::AssignLandingSpots(float Now, const FAircraftFlight& Flight)
{
#if WITH_SERVER_CODE
    // Each spot's moment: when the bus passes closest to it, within the drop zone. It is reachable from there when a
    // skydive covers the distance (Core's 🟡: 700 m; a bot glides ~12 m/s through a 60-80 s fall).
    constexpr float MaxReach = 70000.0f;
    struct FCandidate
    {
        int32_t Spot;
        // When the bus passes closest to the spot (not held to the drop zone), and the spot's distance from the flight's
        // line there, across and below: what the bot's jump angle is measured against (GetRandomJumpOffAngle).
        float ClosestTime;
        float LineDistance;
    };
    TArray<FCandidate> Candidates;
    float Earliest = DropStartTime;
    float Latest = DropEndTime;
    AFortAthenaAircraft* const Bus = Cast<AFortAthenaAircraft>(Flight.Aircraft.Get());
    if (Bus && AFortAthenaAircraft::HasDropTimes() && Bus->DropEndTime > Bus->DropStartTime)
    {
        Earliest = Bus->DropStartTime;
        Latest = Bus->DropEndTime;
    }
    Earliest = FMath::Max(Earliest + 1.0f, Now + 0.5f);
    Latest -= 1.0f;
    for (int32_t Index = 0; Index < LandingSpots.Num() && Latest > Earliest; ++Index)
    {
        const FVector& Spot = LandingSpots[Index].Location;
        const float Along = (Spot.X - Flight.Sample.X) * Flight.Direction.X + (Spot.Y - Flight.Sample.Y) * Flight.Direction.Y;
        const float Time = FMath::Clamp(Flight.SampleTime + Along / Flight.Speed, Earliest, Latest);
        const float Travelled = (Time - Flight.SampleTime) * Flight.Speed;
        const float JumpX = Flight.Sample.X + Flight.Direction.X * Travelled;
        const float JumpY = Flight.Sample.Y + Flight.Direction.Y * Travelled;
        const float Reach = FMath::Sqrt((Spot.X - JumpX) * (Spot.X - JumpX) + (Spot.Y - JumpY) * (Spot.Y - JumpY));
        // Another team's bus passing closer has the spot on that team's side of the map.
        const auto DistanceTo = [&Spot](const FAircraftFlight& Path)
        {
            return FMath::Abs((Spot.X - Path.Sample.X) * Path.Direction.Y - (Spot.Y - Path.Sample.Y) * Path.Direction.X);
        };
        const float OwnDistance = DistanceTo(Flight);
        const bool bOtherSide = Algo::AnyOf(Flights, [&](const FAircraftFlight& Other) { return &Other != &Flight && Other.bKnown && DistanceTo(Other) + 1000.0f < OwnDistance; });
        if (Reach <= MaxReach && !bOtherSide)
        {
            const float Across = (Spot.X - Flight.Sample.X) * Flight.Direction.Y - (Spot.Y - Flight.Sample.Y) * Flight.Direction.X;
            const float Below = Flight.Sample.Z - Spot.Z;
            Candidates.Add({ Index, Flight.SampleTime + Along / Flight.Speed, FMath::Sqrt(Across * Across + Below * Below) });
        }
    }
    if (Candidates.Num() == 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: no landing spot in reach of the bus's path, the bots drop near it"));
        return;
    }
    // Spread at random by the room left at each spot, a bot for each gun there (Core's). 12.10's
    // UFortServerBotManagerAthena drop location pick (0xffff80090f129b80) gives every drop zone in reach a bot (a squad)
    // before any gets a second, whatever its loot; its drop zones are a list of Epic's own, while Core's spots go from
    // three chests to a town, and the small ones filled past their guns (3.7 and 10.40 logs: 13 to 19 of 99 bots never
    // got a gun, and a third of a lobby was out before the first circle moved). By its room a town gets more bots than a
    // farm, as players' drops did, and no spot more than it can arm while another has room (CoreV2 #1034: the richest
    // spots took several bots each before the small ones got any). -CoreBotHotDrop sends everyone to the richest one.
    const bool bHotDrop = Configuration::Get().bBotHotDrop;
    int32_t Assigned = 0;
    // A squad lands together (duos and squads: the team): its first bot picks the spot and the jump, its squadmates follow
    // it out. A large team game's team is several squads (Teams of 20: five teams of 20 in squads of 4), which land apart:
    // each squad picks its own spot, a spot another squad of its team has taken scoring lower, and a bot without a squad
    // picks alone (CoreV2 #233: a whole team of 20 landed at Shifty Shafts).
    const bool bSquadsInTeams = HasSquadsInTeams();
    TMap<uint16_t, TPair<const FCandidate*, float>> SquadSpots;
    // Keyed by the team (high half) and the spot's index.
    TMap<uint64_t, int32_t> TeamSquadsAtSpot;
    const auto TeamSpotKey = [](uint8_t Team, int32_t Spot) { return static_cast<uint64_t>(Team) << 32 | static_cast<uint32_t>(Spot); };
    for (const auto& Bot : PlayerBots)
    {
        if (!Bot->IsAlive() || Bot->GetState() != ECoreAthenaBotState::InAircraft)
        {
            continue;
        }
        // A bot on a player's team goes when its player does (UpdatePlayerTeamBots: FollowTeammateDrop): its spot and
        // jump are for a player who leaves it on the bus, at the drop zone's end.
        if (Bot->IsFollowingTeammateDrop())
        {
            ++Assigned;
            continue;
        }
        // The spots are timed along this bus's path (50v50 has one for each team).
        if (Bot->GetAircraft() != reinterpret_cast<AActor*>(Flight.Aircraft.Get()))
        {
            continue;
        }
        const bool bWaitsForPlayer = Bot->IsOnPlayersTeam() && HasAlivePlayerOnTeam(GetGameMode(), Bot->GetTeam());
        const bool bLandsWithSquad = PlaylistTeamSize > 1 && (!bSquadsInTeams || Bot->GetSquad() != 0);
        const uint16_t Squad = SquadKeyOf(Bot.Get());
        if (const TPair<const FCandidate*, float>* Chosen = bLandsWithSquad ? SquadSpots.Find(Squad) : nullptr)
        {
            FCoreAthenaBotLandingSpot& Spot = LandingSpots[Chosen->Key->Spot];
            ++Spot.Bots;
            Bot->SetLandingSpot(Spot.Location, Spot.Radius, bWaitsForPlayer ? Latest : FMath::Clamp(Chosen->Value + RandomRange(0.1f, 0.6f), Earliest, Latest));
            ++Assigned;
            continue;
        }
        const FCandidate* Best = nullptr;
        if (bHotDrop)
        {
            for (const FCandidate& Candidate : Candidates)
            {
                Best = !Best || LandingSpots[Candidate.Spot].Loot > LandingSpots[Best->Spot].Loot ? &Candidate : Best;
            }
        }
        else
        {
            // In a large team game, a spot the bot's team has squads at already is that much less likely.
            const auto RoomAt = [&](const FCandidate& Candidate)
            {
                const FCoreAthenaBotLandingSpot& Spot = LandingSpots[Candidate.Spot];
                const int32_t* TeamSquads = bSquadsInTeams ? TeamSquadsAtSpot.Find(TeamSpotKey(Bot->GetTeam(), Candidate.Spot)) : nullptr;
                const float Taken = static_cast<float>(1 + (TeamSquads ? *TeamSquads : 0));
                return static_cast<float>(FMath::Max(Spot.Room - Spot.Bots, 0)) / (Taken * Taken);
            };
            float Total = 0.0f;
            for (const FCandidate& Candidate : Candidates)
            {
                Total += RoomAt(Candidate);
            }
            float Roll = FMath::FRand() * Total;
            for (const FCandidate& Candidate : Candidates)
            {
                const float Room = RoomAt(Candidate);
                if (Room > 0.0f)
                {
                    Best = &Candidate;
                    Roll -= Room;
                    if (Roll <= 0.0f)
                    {
                        break;
                    }
                }
            }
            // All full: the least crowded for its guns.
            if (!Best)
            {
                const auto Crowd = [&](const FCandidate& Candidate) { return static_cast<float>(LandingSpots[Candidate.Spot].Bots) / static_cast<float>(FMath::Max(LandingSpots[Candidate.Spot].Room, 1)); };
                for (const FCandidate& Candidate : Candidates)
                {
                    Best = !Best || Crowd(Candidate) < Crowd(*Best) ? &Candidate : Best;
                }
            }
        }
        FCoreAthenaBotLandingSpot& Spot = LandingSpots[Best->Spot];
        ++Spot.Bots;
        // The jump: once the spot lies the bot's own angle round from the flight's direction (12.10's JumpOffBus
        // evaluator), before the bus passes it or after; Core jumped every bot within 1.5 s of the closest pass.
        const float JumpAngle = Bot->GetRandomJumpOffAngle() * (3.1415926535897932f / 180.0f);
        const float JumpAt = FMath::Clamp(Best->ClosestTime - Best->LineDistance * FMath::Cos(JumpAngle) / FMath::Sin(JumpAngle) / Flight.Speed, Earliest, Latest);
        Bot->SetLandingSpot(Spot.Location, Spot.Radius, bWaitsForPlayer ? Latest : JumpAt);
        if (bLandsWithSquad)
        {
            SquadSpots.Add(Squad, { Best, JumpAt });
        }
        if (bSquadsInTeams)
        {
            ++TeamSquadsAtSpot.FindOrAdd(TeamSpotKey(Bot->GetTeam(), Best->Spot));
        }
        ++Assigned;
    }
    FString Used;
    int32_t SpotsUsed = 0;
    for (const FCoreAthenaBotLandingSpot& Spot : LandingSpots)
    {
        if (Spot.Bots > 0)
        {
            Used += FString::Printf(L"%s%s x%d (%d guns)", SpotsUsed++ ? L", " : L"", *Spot.Name, Spot.Bots, Spot.Room);
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d bots land at %d of %d reachable spots: %s"), Assigned, SpotsUsed, Candidates.Num(), *Used);
#endif
}

void FCoreAthenaBotManager::GatherContainers()
{
#if WITH_SERVER_CODE
    // Battle Royale's chests and ammo boxes (the tiered containers a player searches; not the floor loot spawners).
    Containers.Empty();
    int32_t Chests = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(GetGameMode(), ABuildingContainer::StaticClass()))
    {
        ABuildingContainer* Container = Cast<ABuildingContainer>(Actor);
        const FString ClassName = Container ? reinterpret_cast<UObject*>(Container)->GetClass()->GetName() : FString();
        const bool bChest = ClassName.Contains(L"Chest", ESearchCase::CaseSensitive);
        const bool bAmmo = ClassName.Contains(L"Ammo", ESearchCase::CaseSensitive);
        if (!Container || Container->IsPendingKill() || Container->bDestroyed || (!bChest && !bAmmo) || ClassName.Contains(L"FloorLoot", ESearchCase::CaseSensitive))
        {
            continue;
        }
        Containers.Add({ TWeakObjectPtr<ABuildingContainer>(Container), LocationOf(Container), bChest });
        Chests += bChest ? 1 : 0;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d chests and %d ammo boxes to search"), Chests, Containers.Num() - Chests);
#endif
}

void FCoreAthenaBotManager::OnContainerSearched(ABuildingContainer* Container)
{
    Containers.RemoveAll([Container](const FCoreAthenaBotContainer& Entry) { return Entry.Container.Get() == Container; });
    // Its loot is on the floor now: the bots see it on the next tick.
    NextLootRefresh = 0.0f;
}

void FCoreAthenaBotManager::InitializeNavigation()
{
#if WITH_SERVER_CODE
    // Everything the bots go to (the loot and the containers): InitializeForBots builds the island around it.
    FBox Island;
    for (const FCoreAthenaBotLoot& Entry : Loot)
    {
        Island += Entry.Location;
    }
    for (const FCoreAthenaBotContainer& Entry : Containers)
    {
        Island += Entry.Location;
    }
    if (!Island.IsValid)
    {
        return;
    }
    AFortGameModeAthena* Athena = GetGameMode();
    bHasNavigation = !Configuration::Get().bBotNoNavigation && UAthenaNavSystem::InitializeForBots(Athena ? Athena->GetWorld() : nullptr, Island);
#endif
}

void FCoreAthenaBotManager::UpdateCounts()
{
    bNativeWinCheckHeld = false;
    HeldTeamAliveBots.Reset();
    // 21.40 counts bots in the game state's players and teams left (AddToAliveBots / RemoveFromAliveBots); 3.0's game
    // mode only counts its alive players, so the bots are added to its numbers.
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (!GameState)
    {
        return;
    }
    // Each team's count too, until the last bot that was in it is gone (the warmup's surplus bots leave).
    UpdateTeamPlayersLeft(Athena, GameState);
    // A tournament's warmup (CoreV2 #427): 6.10's and later clients take every change of the game state's TeamsLeft for
    // their team's placement. The Showdown HUD's alert (UFortShowdownScoringHUDAlert, its OnTeamPlacementChanged bound to
    // OnTeamsLeftChanged, which OnRep_TeamsLeft broadcasts, 6.20 0xC7BF50) plays a placement tier the moment the count
    // equals its keyValue and is below the last one played (0x7FFFFFFF at first, 0x309E0C0), and adds it to the window's
    // score. Bots come in one at a time over the warmup, so the count went 1, 2, 3...: the player alone on the island
    // was "Victory Royale" (or Top 10 as the tenth team came in), and with that the match's real placements below it
    // were never played. While a tournament's bots are coming, the count is the teams the match is for: those in and
    // those still to come.
    UFortPlaylistAthena* Playlist = AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const bool bTournamentWarmup = !bAircraftStarted && LastWantedOwnTeams > 0 && Playlist && Playlist->IsShowdownPlaylist();
    if ((bAircraftStarted && BotsAtStart == 0) || (!bAircraftStarted && PlayerBots.Num() == 0 && !bTournamentWarmup))
    {
        return;
    }
    // On the warmup island too: its player count (the game state's, which the game mode counts for its players) has
    // the bots in it, as 21.40's AddToAliveBots counts them.
    const int32_t PlayersLeft = Athena->AlivePlayers.Num() + GetAliveBotCount();
    if (!bAircraftStarted && AFortGameStateAthena::HasTotalPlayers() && GameState->TotalPlayers != PlayersLeft)
    {
        GameState->TotalPlayers = PlayersLeft;
    }
    int32_t TeamsLeft = AliveTeams(true).Num();
    if (bTournamentWarmup)
    {
        const int32_t TeamSize = FMath::Max(PlaylistTeamSize, 1);
        TeamsLeft += (FMath::Max(LastWantedOwnTeams - CountAliveBots(false), 0) + TeamSize - 1) / TeamSize;
    }
    if (GameState->PlayersLeft != PlayersLeft || GameState->TeamsLeft != TeamsLeft)
    {
        GameState->PlayersLeft = PlayersLeft;
        GameState->TeamsLeft = TeamsLeft;
        GameState->ForceNetUpdate();
    }
}

void FCoreAthenaBotManager::UpdateTeamPlayersLeft(AFortGameModeAthena* Athena, AFortGameStateAthena* GameState)
{
    // The HUD's "1 : 0" in Teams of 20 with bots on every team (#242): AddToAlivePlayers (3.2 0x9AE8D0) counts each
    // player into the game mode's TeamAlivePlayers and, in a large team game, the game state's TeamXPlayersLeft (growing
    // it to the player's team), and RemoveFromAlivePlayers (0x9CA730) takes them out of both. The bots' controllers aren't
    // players' (AddToAlivePlayers writes AFortPlayerControllerAthena's members), so, as 21.40's AddToAliveBots and
    // RemoveFromAliveBots do, each team's count is its alive players' and its alive bots': the game's own count of the
    // team's players, and Core's of its bots. TeamAlivePlayers stays the players' (the game's own win check, which
    // ShouldHoldNativeWinCheck holds while bots are in, reads it). The HUD redraws its count when PlayersLeft changes
    // (3.2 0x2746410), which UpdateCounts sets after this; the map screen reads it each frame (0x2747150).
    // 50v50 too, not only Teams of 20: 3.5.1's HUD (0x2882780) shows "<Team>{YourTeamAlive}</>:<EnemyTeam>{EnemyTeamAlive}</>"
    // whenever the game state's bIsLargeTeamGame is set and TeamXPlayersLeft has two teams or more, in place of
    // PlayersLeft, and its AddToAlivePlayers (0x9DBFB0) counts a player into TeamXPlayersLeft on the same flag. 50v50's
    // two sides were left out here, so its HUD stayed at the players' "1 : 0" as the bots came in and went.
    // Before 3.0 there is no TeamXPlayersLeft: 50v50's HUD (2.5 0x26B1300) shows the game state's
    // FiftyFiftyTeam1PlayersLeft and FiftyFiftyTeam2PlayersLeft instead, which AddToAlivePlayers (0x9903D0) and
    // RemoveFromAlivePlayers (0x9B1620) count players into only while the game mode's CurrentPlaylistId is 50v50's
    // ("cmp dword ptr [GameMode + 0x428], 11"). Those were never given the bots, so 2.5's 50v50 stayed at "1 : 0" with
    // the player's bot squadmates beside them (#482).
    if (!AFortGameModeAthena::HasTeamAlivePlayers())
    {
        return;
    }
    constexpr int32_t FiftyFiftyPlaylistId = 11;
    const bool bTeamXPlayersLeft = AFortGameStateAthena::HasTeamXPlayersLeft();
    const bool bFiftyFiftyTeams = !bTeamXPlayersLeft && AFortGameStateAthena::HasFiftyFiftyTeamPlayersLeft() && Athena->CurrentPlaylistId == FiftyFiftyPlaylistId;
    if (!bTeamXPlayersLeft && !bFiftyFiftyTeams)
    {
        return;
    }
    // Not a large team game's: the game state doesn't say it is one, and no player was counted into it (before 3.5 the
    // gate was the playlist's or the game type's, 3.2 0x9AE8D0).
    const bool bLargeTeamGame = AFortGameStateAthena::HasLargeTeamGame() && GameState->bIsLargeTeamGame;
    if (bTeamXPlayersLeft && !bLargeTeamGame && GameState->GetMember_TeamXPlayersLeft().Num() == 0)
    {
        return;
    }
    const uint8_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    // A bot waiting to respawn stays in its team's count, as a respawning player stays in TeamAlivePlayers (#432).
    TMap<int32_t, int32_t> Bots;
    // One past the highest team with bots.
    int32_t BotTeams = 0;
    for (const auto& Bot : PlayerBots)
    {
        if (Bot->IsInMatch() && Bot->GetTeam() >= FirstTeam)
        {
            ++Bots.FindOrAdd(Bot->GetTeam() - FirstTeam);
            BotTeams = FMath::Max(BotTeams, Bot->GetTeam() - FirstTeam + 1);
        }
    }
    if (bFiftyFiftyTeams)
    {
        // As AddToAlivePlayers counts them: HumanPvP_Team1's into Team1's, every other team's into Team2's.
        int32_t Team1 = 0;
        int32_t Team2 = 0;
        for (int32_t Index = 0; Index < 100; ++Index)
        {
            int32_t& Side = Index == 0 ? Team1 : Team2;
            Side += Athena->GetTeamAlivePlayers(Index) + Bots.FindRef(Index);
        }
        if (GameState->FiftyFiftyTeam1PlayersLeft != Team1 || GameState->FiftyFiftyTeam2PlayersLeft != Team2)
        {
            GameState->FiftyFiftyTeam1PlayersLeft = Team1;
            GameState->FiftyFiftyTeam2PlayersLeft = Team2;
            GameState->ForceNetUpdate();
        }
        return;
    }
    TArray<int32_t>& TeamXPlayersLeft = GameState->GetMember_TeamXPlayersLeft();
    const int32_t Teams = FMath::Max(PlaylistTeams, BotTeams);
    if (TeamXPlayersLeft.Num() < Teams)
    {
        TeamXPlayersLeft.AddZeroed(Teams - TeamXPlayersLeft.Num());
    }
    bool bChanged = false;
    for (int32_t Index = 0; Index < TeamXPlayersLeft.Num(); ++Index)
    {
        const int32_t Left = Athena->GetTeamAlivePlayers(Index) + Bots.FindRef(Index);
        if (TeamXPlayersLeft[Index] != Left)
        {
            TeamXPlayersLeft[Index] = Left;
            bChanged = true;
        }
    }
    if (bChanged)
    {
        GameState->ForceNetUpdate();
    }
}

void FCoreAthenaBotManager::RemoveFromAliveBots(FCoreAthenaBotController* Bot, AFortPlayerStateAthena* KillerState)
{
#if WITH_SERVER_CODE
    // 21.40's AFortGameModeAthena::RemoveFromAliveBots. The team's place is the teams left when its last player is out
    // (counted before this bot is).
    AFortGameModeAthena* Athena = GetGameMode();
    const int32_t TeamsBefore = AliveTeams(true).Num();
    AFortPlayerStateAthena* State = Bot->GetPlayerState();
    FCoreAthenaBotController* KillerBot = FindBot(KillerState);
    if (KillerBot && KillerBot != Bot)
    {
        KillerBot->AddKill(true);
        // A bot on a player's team: the elimination is its team's, as a player teammate's is.
        if (KillerBot->IsOnPlayersTeam())
        {
            AddTeamKillScore(Athena, KillerBot->GetTeam());
        }
        // The tags a player's kill event for this bot would carry, once a match (what the kill challenges match).
        if (!bLoggedKillTags)
        {
            bLoggedKillTags = true;
            FGameplayTagContainer TargetTags;
            FGameplayTagContainer SourceTags;
            AddKillEventTags(reinterpret_cast<UObject*>(Bot->GetPawn()), reinterpret_cast<AController*>(KillerBot->GetController()), TargetTags, SourceTags);
            const auto Names = [](const FGameplayTagContainer& Tags)
            {
                FString Text;
                for (const FGameplayTag& Tag : Tags.GameplayTags)
                {
                    Text += (Text.IsEmpty() ? L"" : L", ") + Tag.TagName.ToString();
                }
                return Text.IsEmpty() ? FString(L"none") : Text;
            };
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: a kill event for %s has the target tags [%s] and the killer's weapon tags [%s]"), *Bot->GetBotName(), *Names(TargetTags), *Names(SourceTags));
        }
    }
    AFortPlayerControllerAthena* KillerPlayer = KillerState && !KillerBot ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(KillerState->GetOwner())) : nullptr;
    if (KillerPlayer)
    {
        KillerState->ClientReportKill(State);
        AddBotKill(Athena, KillerState);

        // Quests: the game's own kill events for this pawn went through UFortQuestManager already, with the bot's tags
        // added (SendStatEventWithTagsHK). AFortGameModeZone::Killed (3.1 0xB5E890, 4.0 0xC1B530) sends each damage
        // contributor's KillContribution, but the killer's Kill only when GetTeamAttitude says the killer and the dead
        // pawn's controller are hostile (4.0 0xC8F200: each one's IFortTeamActorInterface team, or its Instigator's).
        // A bot's controller is a stock AAIController, which has no team and no Instigator, so the attitude is neutral
        // and the game sends no Kill for a bot: the KillContribution it did send isn't the elimination ("Eliminate
        // opponents in Flush Factory", killingblow_athena_player_*). With the setting on, Core sends the events the game
        // didn't, as Killed does: KillContribution, then Kill, with the tags its Kill has: the dead pawn's and the
        // location tags of where it died for the target, the killer's, their weapon's and the location tags of where
        // they are for the source (AFortGameMode::GetPoiTagsFor, 4.0 0xC1BBE7 and 0xC1BBFA).
        UObject* Target = reinterpret_cast<UObject*>(Bot->GetPawn());
        const bool bNativeKill = HasNativeKillEvent(Target, EFortQuestObjectiveStatEvent::GetKill());
        const bool bNativeContribution = HasNativeKillEvent(Target, EFortQuestObjectiveStatEvent::GetKillContribution());
        UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(KillerPlayer->MyPlayerInfo);
        UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
        FString Location;
        if (Settings.bEliminationsCountForQuests && !bNativeKill && QuestManager)
        {
            FGameplayTagContainer SourceTags;
            FGameplayTagContainer ContextTags;
            QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
            FGameplayTagContainer TargetTags;
            AddKillEventTags(Target, reinterpret_cast<AController*>(KillerPlayer), TargetTags, SourceTags);
            if (!bNativeContribution)
            {
                QuestManager->SendStatEvent(EFortQuestObjectiveStatEvent::GetKillContribution(), Target, TargetTags, SourceTags, ContextTags, 1, false);
            }
            // Killed (4.2 0xC167B0) builds the Kill's source from the killer's tags and appends the tags it was called
            // with (0xC16DEB), the dead pawn's DeathTags: the damage tags of the hit that killed it. A trap's hit carries
            // its TrapData's tags there (trap.hostile, which killingblow_athena_player_with_trap asks for in the source,
            // CoreV2 #315); the killer's held weapon says nothing about a trap.
            AFortPawn* TargetPawn = Cast<AFortPawn>(Target);
            if (TargetPawn && AFortPawn::HasDeathTags())
            {
                SourceTags.AppendTags(TargetPawn->DeathTags);
            }
            if (Athena)
            {
                FGameplayTagContainer KillerLocation;
                FGameplayTagContainer TargetLocation;
                Athena->GetPoiTagsFor(reinterpret_cast<AActor*>(static_cast<APawn*>(KillerPlayer->Pawn)), KillerLocation);
                Athena->GetPoiTagsFor(reinterpret_cast<AActor*>(Target), TargetLocation);
                SourceTags.AppendTags(KillerLocation);
                TargetTags.AppendTags(TargetLocation);
                for (const FGameplayTag& Tag : TargetLocation.GameplayTags)
                {
                    Location += (Location.IsEmpty() ? L"" : L", ") + Tag.TagName.ToString();
                }
            }
            QuestManager->SendStatEvent(EFortQuestObjectiveStatEvent::GetKill(), Target, TargetTags, SourceTags, ContextTags, 1, false);
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s eliminated %s (%d bots now; quests: %s%s)"), *KillerState->GetPlayerName(), *Bot->GetBotName(), BotKillsOf(KillerState),
            !Settings.bEliminationsCountForQuests ? L"off" : bNativeKill ? L"the game's event" : !QuestManager ? L"no quest manager"
                : bNativeContribution ? L"the game's KillContribution, Core's Kill" : L"Core's events",
            *(Location.IsEmpty() ? FString() : L", at " + Location));
    }

    // A player's team is out once its players are out too (Core's death handler left its place to its bots then); in a
    // large team game any of the team's players. A teammate waiting to respawn keeps it in, as in AliveTeams (#432).
    const bool bPlayersTeam = Bot->IsOnPlayersTeam() || (HasSquadsInTeams() && HumanTeams().Contains(Bot->GetTeam()));
    const bool bTeamOut = Algo::NoneOf(PlayerBots, [Bot](const auto& Other) { return Other.Get() != Bot && Other->IsInMatch() && Other->GetTeam() == Bot->GetTeam(); })
        && !(bPlayersTeam && HasAlivePlayerOnTeam(Athena, Bot->GetTeam()));
    Bot->OnPossesedPawnDied(KillerState);
    // The killer earned the kill, a player or a bot of another team, once the bus has left: the game state's mutators
    // hear of it (Team Rumble's adds it to the killer's team score), as for a player's death (AFortPlayerControllerAthena::
    // OnPawnDied). Not for a death to the storm or a fall: the bot's eliminator is whoever hurt it last, but a player's
    // death there names no one else (the storm's damage names the victim's own controller), so nobody earned it and
    // 6.31's Team Rumble gives no team a point for it. The death cause is the one OnPossesedPawnDied just stored.
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const uint8_t DeathCause = State && AFortPlayerStateAthena::HasEliminator() && AFortPlayerStateAthena::HasToDeathCause() ? static_cast<uint8_t>(State->DeathInfo.DeathCause) : EDeathCause::GetUnspecified();
    const bool bEnvironmentDeath = DeathCause == EDeathCause::GetOutsideSafeZone() || DeathCause == EDeathCause::GetFallDamage();
    if (GameState && bAircraftStarted && State && KillerState && KillerState != State && !bEnvironmentDeath
        && static_cast<uint8_t>(KillerState->TeamIndex) != static_cast<uint8_t>(State->TeamIndex))
    {
        GameState->OnPostEarnedKill(KillerState);
        AFortPlayerControllerAthena::SendEarnedEliminationEvent(KillerState, Bot->GetPawn());
    }
    if (bAircraftStarted)
    {
        AFortAthenaMutator_Payback::NotifyDeadStateChanged(GameState, State, true);
    }
    // A playlist that brings its players back (Playground, CoreV2 #344): the bot is still in the match, as a respawning
    // player stays among the alive players; no place, no outlive events, the counts stay.
    if (Bot->IsRespawnPending())
    {
        return;
    }
    if (bTeamOut && bAircraftStarted)
    {
        for (const auto& Member : PlayerBots)
        {
            AFortPlayerStateAthena* MemberState = Member->GetTeam() == Bot->GetTeam() ? Member->GetPlayerState() : nullptr;
            if (MemberState)
            {
                MemberState->Place = TeamsBefore;
                MemberState->ForceNetUpdate();
            }
        }
        if (bPlayersTeam)
        {
            SetPlayersTeamPlace(Bot->GetTeam(), TeamsBefore);
        }
    }
    // Who the elimination went to (CoreV2 #486: on 1.8 a player's eliminations of bots weren't counted, and the log
    // didn't say whether the bot's death found its eliminator).
    const FString EliminatedBy = KillerBot && KillerBot != Bot ? KillerBot->GetBotName()
        : KillerPlayer ? KillerState->GetPlayerName() : KillerState && KillerState != State ? FString(L"an unknown player state") : FString(L"nobody");
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is out%s, eliminated by %s (%d bots left)"), *Bot->GetBotName(), *(bTeamOut && bAircraftStarted ? FString::Printf(L", place %d", TeamsBefore) : FString()),
        *EliminatedBy, GetAliveBotCount());
    // Every player still in the match outlived the bot ("Outlive opponents", AthenaOutlive), as they outlive a player who
    // is out, with the setting on.
    if (Athena && bAircraftStarted && Settings.bEliminationsCountForQuests)
    {
        Athena->SendOutliveStatEvents(reinterpret_cast<AFortPawn*>(Bot->GetPawn()));
    }
    if (Athena)
    {
        // The elimination's finisher (the killer's pawn and the weapon it holds) and the death cause the bot's death
        // stored, as RemoveFromAlivePlayers hands a player's to the game's check: the winner's ClientNotifyWon plays its
        // win effects (the victory music and the slow motion, Athena_PlayerController's PlayWinEffects) only with a
        // finisher's pawn (5.10 0xBF1960, ClientNotifyTeamWon's 0xBF1560 the same; CoreV2 #376).
        AFortPlayerPawn* FinisherPawn = KillerState && KillerState != State ? KillerState->GetCurrentPawn() : nullptr;
        AFortWeapon* FinishingWeapon = FinisherPawn ? static_cast<AFortWeapon*>(FinisherPawn->CurrentWeapon) : nullptr;
        const uint8_t DeathCause = State && AFortPlayerStateAthena::HasEliminator() && AFortPlayerStateAthena::HasToDeathCause()
            ? State->DeathInfo.DeathCause : EDeathCause::GetUnspecified();
        const UFortWeaponItemDefinition* const FinishingWeaponData = FinishingWeapon ? static_cast<UFortWeaponItemDefinition*>(FinishingWeapon->WeaponData) : nullptr;
        const int32_t PlayersLeftBefore = GameState ? static_cast<int32_t>(GameState->PlayersLeft) : 0;
        UpdateCounts();
        if (bAircraftStarted && !Bot->IsRespawnPending())
        {
            Athena->SendPlacementUpdateStatEvents();
        }
        // Endgame (CoreV2 #653): the mutator's win, as RemoveFromAlivePlayers asks it for a player (8.51 0xFAEDBB). Its
        // override (0x105CBE0) reads neither the controller nor the killer, and a bot has no AFortPlayerControllerAthena.
        AFortAthenaMutator_Ashton* Ashton = bAircraftStarted && !bMatchEnded ? AFortAthenaMutator_Ashton::GetCurrent(Athena->GetWorld()) : nullptr;
        if (Ashton)
        {
            const FScopedTeamAliveBots TeamAliveBots(this);
            Ashton->FortGameModeAthena_CheckWinConditionOnPlayerRemoval(nullptr, KillerState, PlayersLeftBefore, FinisherPawn, FinishingWeaponData, DeathCause);
        }
        CheckWinConditionLastManStanding(FinisherPawn, FinishingWeaponData, DeathCause);
    }
#endif
}

void FCoreAthenaBotManager::ApplyBotDamage(FCoreAthenaBotController* Attacker, AFortPawn* Victim, float Damage, UFortWeaponItemDefinition* Weapon)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* Athena = GetGameMode();
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    if (!Attacker || !Victim || !World || Victim->bIsDying || Victim->IsPendingKill() || Damage <= 0.0f)
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    NoteBotHit(Attacker, Victim);
    // A pawn that can't be damaged (everyone on the warmup island: AFortGameModeAthena's warmup restart turns
    // bCanBeDamaged off; a player in god mode) takes nothing, as the game's own damage leaves it.
    if (IsInvulnerable(Victim))
    {
        return;
    }

    const float Shield = Victim->GetShield();
    const float ToShield = FMath::Min(Shield, Damage);
    if (ToShield > 0.0f)
    {
        Victim->SetShield(Shield - ToShield);
    }
    const float Health = Victim->GetHealth() - (Damage - ToShield);
    if (Health > 0.5f)
    {
        Victim->SetHealth(Health);
        return;
    }
    // The hit's damage tag is the weapon's own (the kill feed's weapon).
    FGameplayTag DeathReason{ FName(L"Gameplay.Damage.Physical", FNAME_Find) };
    if (Weapon)
    {
        const FGameplayTagContainer& Tags = Weapon->GameplayTags;
        for (const FGameplayTag& Tag : Tags.GameplayTags)
        {
            DeathReason = Tag;
            break;
        }
    }
    // Squads: down, not out, while a teammate stands (the next hit on a downed bot finishes it).
    if (FCoreAthenaBotController* VictimBot = FindBot(reinterpret_cast<const UObject*>(Victim)); VictimBot && VictimBot->CanGoDBNO())
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s knocks %s down with %s"), *Attacker->GetBotName(), *VictimBot->GetBotName(), Weapon ? *Weapon->GetName() : L"the harvesting tool");
        FGameplayTagContainer DamageTags;
        DamageTags.AddTag(DeathReason);
        VictimBot->EnterDBNO(Attacker->GetPlayerState(), Now, DamageTags);
        return;
    }
    // The elimination: the killer is the bot.
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s eliminates %s with %s"), *Attacker->GetBotName(), *Victim->GetName(), Weapon ? *Weapon->GetName() : L"the harvesting tool");
    Victim->SetHealth(1.0f);
    Victim->ForceKillWithReason(DeathReason, reinterpret_cast<AController*>(Attacker->GetController()), reinterpret_cast<AActor*>(Attacker->GetPawn()));
#endif
}

bool FCoreAthenaBotManager::IsInvulnerable(AFortPawn* Victim)
{
    // The pawn's damage check (3.3 0xE6AB30) gives a hit no damage while bCanBeDamaged is off or bIsInvulnerable (the
    // god cheat's) is on; the unlimitedhealth cheat's bUnlimitedHealth is read by the same damage path (1.9 0x7AE300).
    // Core's own bot damage (a hit the game's damage didn't take, or a team playlist's bot) asks the same (CoreV2 #252:
    // "cheat god" didn't stop the bots' hits).
    if (!Victim || !Victim->bCanBeDamaged)
    {
        return true;
    }
    if (AFortPawn::HasInvulnerable() && Victim->bIsInvulnerable)
    {
        return true;
    }
    APlayerController* Player = Cast<APlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Victim->Controller)));
    UFortCheatManager* Cheats = Player ? Cast<UFortCheatManager>(static_cast<UObject*>(Player->CheatManager)) : nullptr;
    return Cheats && UFortCheatManager::HasUnlimitedHealthFlag() && Cheats->bUnlimitedHealth;
}

bool FCoreAthenaBotManager::UsesGameDamage(const AFortPawn* Victim) const
{
    return Victim && (!IsBotPawn(reinterpret_cast<const UObject*>(Victim)) || GetTeamSize() <= 1);
}

void FCoreAthenaBotManager::NoteBotHit(FCoreAthenaBotController* Attacker, AFortPawn* Victim)
{
    AFortGameModeAthena* Athena = GetGameMode();
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    if (!Attacker || !Victim || !World)
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    BotHits.RemoveAll([Now, Victim](const FBotHit& Hit) { return !Hit.Victim.Get() || Hit.Victim.Get() == Victim || Now - Hit.Time > 15.0f; });
    BotHits.Add({ TWeakObjectPtr<AFortPawn>(Victim), TWeakObjectPtr<AFortPlayerStateAthena>(Attacker->GetPlayerState()), Now });
}

TArray<FCoreAthenaBotController*> FCoreAthenaBotManager::TeammatesOf(const FCoreAthenaBotController* Bot) const
{
    // In a large team game a bot's squad: the rest of its team of 20 isn't who it lands, regroups and revives with.
    TArray<FCoreAthenaBotController*> Teammates;
    for (const auto& Other : PlayerBots)
    {
        if (Other.Get() != Bot && Other->IsAlive() && SquadKeyOf(Other.Get()) == SquadKeyOf(Bot))
        {
            Teammates.Add(Other.Get());
        }
    }
    return Teammates;
}

TArray<AFortPlayerPawnAthena*> FCoreAthenaBotManager::PlayerTeammatesOf(const FCoreAthenaBotController* Bot) const
{
    TArray<AFortPlayerPawnAthena*> Teammates;
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !Bot->IsOnPlayersTeam())
    {
        return Teammates;
    }
    const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        AFortPlayerStateAthena* State = AthenaStateOf(reinterpret_cast<AController*>(Player));
        AFortPlayerPawnAthena* Pawn = State && static_cast<uint8_t>(State->TeamIndex) == Bot->GetTeam() && (!bSquads || static_cast<uint8_t>(State->SquadId) == Bot->GetSquad())
            ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Player->GetPawn())) : nullptr;
        if (Pawn && !Pawn->bIsDying && !Pawn->IsPendingKill())
        {
            Teammates.Add(Pawn);
        }
    }
    return Teammates;
}

TArray<AFortPlayerControllerAthena*> FCoreAthenaBotManager::EliminatedPlayerTeammatesOf(const FCoreAthenaBotController* Bot) const
{
    TArray<AFortPlayerControllerAthena*> Teammates;
    AFortGameStateAthena* GameState = AthenaGameStateOf(GetGameMode());
    if (!GameState || !Bot->IsOnPlayersTeam())
    {
        return Teammates;
    }
    const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!State || static_cast<uint8_t>(State->TeamIndex) != Bot->GetTeam() || (bSquads && static_cast<uint8_t>(State->SquadId) != Bot->GetSquad()))
        {
            continue;
        }
        AFortPlayerControllerAthena* Player = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner()));
        if (Player && !Player->bMarkedAlive)
        {
            Teammates.Add(Player);
        }
    }
    return Teammates;
}

bool FCoreAthenaBotManager::GetSquadMapMarker(const FCoreAthenaBotController* Bot, const FVector& From, FVector& OutLocation, FString& OutPlayer) const
{
    // A player's marker is their player state's MapIndicatorPos (3.3: ServerPlaceMapCursor sets it, ServerRemoveMapCursor
    // zeroes it), which their squad's map and compass show: the squad's players in the match, as PlayerTeammatesOf has them.
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !Bot->IsOnPlayersTeam() || (!AFortPlayerStateAthena::HasMapIndicatorPos() && SquadMarkers.Num() == 0))
    {
        return false;
    }
    const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    float Best = -1.0f;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerStateAthena* State = AthenaStateOf(reinterpret_cast<AController*>(Alive[Index]));
        if (!State || static_cast<uint8_t>(State->TeamIndex) != Bot->GetTeam() || (bSquads && static_cast<uint8_t>(State->SquadId) != Bot->GetSquad()))
        {
            continue;
        }
        FVector2D Marker = AFortPlayerStateAthena::HasMapIndicatorPos() ? static_cast<FVector2D>(State->MapIndicatorPos) : FVector2D(0.0f, 0.0f);
        for (const FSquadMarker& Placed : SquadMarkers)
        {
            if (Placed.Owner.Get() == State)
            {
                Marker = FVector2D(Placed.Location.X, Placed.Location.Y);
            }
        }
        if (Marker.IsZero())
        {
            continue;
        }
        const FVector Location(Marker.X, Marker.Y, From.Z);
        const float Distance = FMath::Sqrt((Location.X - From.X) * (Location.X - From.X) + (Location.Y - From.Y) * (Location.Y - From.Y));
        if (Best < 0.0f || Distance < Best)
        {
            Best = Distance;
            OutLocation = Location;
            OutPlayer = State->GetPlayerName();
        }
    }
    return Best >= 0.0f;
}

void FCoreAthenaBotManager::OnSquadMarkerAdded(AFortPlayerStateAthena* MarkerOwner, int32_t InstanceID, const FVector& Location)
{
    SquadMarkers.RemoveAll([MarkerOwner](const FSquadMarker& Marker) { return !Marker.Owner.Get() || Marker.Owner.Get() == MarkerOwner; });
    SquadMarkers.Add(FSquadMarker{ TWeakObjectPtr<AFortPlayerStateAthena>(MarkerOwner), InstanceID, Location });
}

void FCoreAthenaBotManager::OnSquadMarkerRemoved(const AFortPlayerStateAthena* MarkerOwner, int32_t InstanceID)
{
    // By id: the client may take the old marker back after it placed the next one.
    SquadMarkers.RemoveAll([MarkerOwner, InstanceID](const FSquadMarker& Marker) { return Marker.Owner.Get() == MarkerOwner && Marker.InstanceID == InstanceID; });
}

AFortPlayerStateAthena* FCoreAthenaBotManager::FindPlayerToSpectate(const FCoreAthenaBotController* Bot, AFortPlayerStateAthena* KillerState) const
{
    // SpectateOnDeath (3.3 0xA31650) watches the one who eliminated them (PlayerToSpectateOnDeath) while alive, else a
    // squadmate or anyone alive. A bot only ever watches its eliminator, and only a player (CoreV2 #255: with a
    // teammate or anyone alive as the fallback, the match's dead bots all piled onto the last player standing): a player
    // still in the match (the game mode's AlivePlayers) with a pawn alive. KillerState is only compared, never read (a
    // player who left leaves it stale).
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !KillerState || FindBot(reinterpret_cast<const UObject*>(KillerState)) || KillerState == Bot->GetPlayerState())
    {
        return nullptr;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        AFortPlayerStateAthena* State = AthenaStateOf(reinterpret_cast<AController*>(Player));
        if (!State || State != KillerState)
        {
            continue;
        }
        AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Player->GetPawn()));
        return Pawn && !Pawn->IsDead() && !Pawn->IsPendingKill() ? State : nullptr;
    }
    return nullptr;
}

bool FCoreAthenaBotManager::HasStandingTeammate(const FCoreAthenaBotController* Bot) const
{
    // The game's choice between down and out (AFortPlayerPawnAthena's, 3.3 0xA31C20, after AFortPawn's health ran out,
    // 0xE5BAE0): in squad play, another Athena pawn on the pawn's team, the whole team in a large team game and not its
    // squad, neither DBNO nor dead (AFortPawn::IsDead), skydiving or on the ground.
    const auto Standing = [](AFortPawn* Pawn) { return Pawn && !Pawn->bIsDBNO && !Pawn->IsDead(); };
    for (const auto& Other : PlayerBots)
    {
        if (Other.Get() != Bot && Other->GetTeam() == Bot->GetTeam() && Standing(reinterpret_cast<AFortPawn*>(Other->GetPawn())))
        {
            return true;
        }
    }
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena)
    {
        return false;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        AFortPlayerStateAthena* State = Player ? AthenaStateOf(reinterpret_cast<AController*>(Player)) : nullptr;
        if (State && static_cast<uint8_t>(State->TeamIndex) == Bot->GetTeam() && Standing(Cast<AFortPawn>(reinterpret_cast<UObject*>(Player->GetPawn()))))
        {
            return true;
        }
    }
    return false;
}

bool FCoreAthenaBotManager::HasPlayersTeamBotsLeft(uint8_t Team) const
{
    // A bot waiting to respawn is still the team's (#432).
    const bool bSquads = HasSquadsInTeams();
    return Algo::AnyOf(PlayerBots, [Team, bSquads](const auto& Bot) { return Bot->IsInMatch() && (bSquads || Bot->IsOnPlayersTeam()) && Bot->GetTeam() == Team; });
}

void FCoreAthenaBotManager::SetPlayersTeamPlace(uint8_t Team, int32_t Place)
{
#if WITH_SERVER_CODE
    // What Core's death handler does for the team's last player out (AFortPlayerControllerAthena::OnPawnDied: the game's
    // SetTeamPlace on them): here its bots were the last, so on one of its players, any still connected; every player
    // state of the team takes the place too (one who left has no controller).
    AFortGameStateAthena* GameState = AthenaGameStateOf(GetGameMode());
    if (!GameState)
    {
        return;
    }
    AFortPlayerControllerAthena* Player = nullptr;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!AthenaState || static_cast<uint8_t>(AthenaState->TeamIndex) != Team || FindBot(reinterpret_cast<const UObject*>(AthenaState)))
        {
            continue;
        }
        AthenaState->Place = Place;
        AthenaState->ForceNetUpdate();
        Player = Player ? Player : Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner()));
    }
    if (Player && Natives::AFortPlayerControllerAthena_SetTeamPlace)
    {
        Natives::AFortPlayerControllerAthena_SetTeamPlace(Player, Place);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s (a player's team) is out with its bots, place %d"), *EFortTeam{ Team }.ToString(), Place);
#endif
}

void FCoreAthenaBotManager::NotifyTeamWon(uint8_t Team, AFortPlayerControllerAthena* Winner, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause)
{
#if WITH_SERVER_CODE
    // 5.10 0xBDCD70's place 1: each player state of the game state's PlayerArray on the team whose owner is a player's
    // controller takes the place (SetTeamPlace), the time alive (one still in has none yet) and ClientNotifyTeamWon
    // with the win's finisher. The winner had them from StartEndGamePhase.
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (!GameState)
    {
        return;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!AthenaState || static_cast<uint8_t>(AthenaState->TeamIndex) != Team || FindBot(reinterpret_cast<const UObject*>(AthenaState)))
        {
            continue;
        }
        AFortPlayerControllerAthena* Player = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner()));
        if (!Player || Player == Winner)
        {
            continue;
        }
        if (Natives::AFortPlayerControllerAthena_SetTeamPlace)
        {
            Natives::AFortPlayerControllerAthena_SetTeamPlace(Player, 1);
        }
        AthenaState->Place = 1;
        if (AFortPlayerStateAthena::HasGetSecondsAlive() && Alive.Contains(Player))
        {
            AthenaState->SecondsAlive = AthenaState->GetSecondsAlive();
        }
        AthenaState->ForceNetUpdate();
        Player->ClientNotifyTeamWon(FinisherPawn, FinishingWeapon, EDeathCause{ DeathCause });
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s wins with its team"), *Player->GetName());
    }
#endif
}

void FCoreAthenaBotManager::UpdatePlayerTeamBots(float Now)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (!GameState || Algo::NoneOf(PlayerBots, [](const auto& Bot) { return Bot->IsAlive() && Bot->IsOnPlayersTeam(); }))
    {
        return;
    }
    // The team's squad (AFortPlayerStateAthena::SquadId: the squad bar lists a squad's players, OnRep_SquadId), once one of
    // its players has one, checked every second. In a large team game the bot has its squad from the start (its player's).
    if (AFortPlayerStateAthena::HasSquadId() && !HasSquadsInTeams() && Now >= NextPlayerTeamSync)
    {
        NextPlayerTeamSync = Now + 1.0f;
        TMap<uint8_t, uint8_t> Squads;
        for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
        {
            AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
            if (AthenaState && static_cast<uint8_t>(AthenaState->SquadId) != 0 && !FindBot(reinterpret_cast<const UObject*>(AthenaState)))
            {
                if (!Squads.Contains(static_cast<uint8_t>(AthenaState->TeamIndex)))
                {
                    Squads.Add(static_cast<uint8_t>(AthenaState->TeamIndex), static_cast<uint8_t>(AthenaState->SquadId));
                }
            }
        }
        for (const auto& Bot : PlayerBots)
        {
            AFortPlayerStateAthena* State = Bot->IsAlive() && Bot->IsOnPlayersTeam() ? Bot->GetPlayerState() : nullptr;
            const uint8_t* Squad = State ? Squads.Find(Bot->GetTeam()) : nullptr;
            if (Squad && static_cast<uint8_t>(State->SquadId) != *Squad)
            {
                State->SquadId = *Squad;
                State->ForceNetUpdate();
                GameState->AddPlayerStateToGameMemberInfo(State);
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is in squad %u with its player teammates"), *Bot->GetBotName(), *Squad);
            }
        }
    }
    // After the bus: a bot on a player's team goes when its player does, and falls towards them. A player in the aircraft
    // has no pawn (StartAircraftPhase takes the warmup's); the one they have once the drop zone opens is their skydive.
    if (!bAircraftStarted || Now < DropStartTime)
    {
        return;
    }
    const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
    TMap<uint16_t, AFortPlayerPawnAthena*> Jumped;
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        AFortPlayerStateAthena* State = AthenaStateOf(reinterpret_cast<AController*>(Player));
        AFortPlayerPawnAthena* Pawn = State ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Player->GetPawn())) : nullptr;
        if (Pawn && !Pawn->bIsDying)
        {
            const uint16_t Key = SquadKey(static_cast<uint8_t>(State->TeamIndex), bSquads ? static_cast<uint8_t>(State->SquadId) : 0);
            if (!Jumped.Contains(Key))
            {
                Jumped.Add(Key, Pawn);
            }
        }
    }
    // Each squad's spots taken so far this tick: its player's, then each following bot's (CoreV2 #446: the bots landed
    // on the player's own roof, so the squad looted one building).
    TMap<uint16_t, TArray<FVector>> Taken;
    for (const auto& Bot : PlayerBots)
    {
        const bool bFalling = Bot->GetState() == ECoreAthenaBotState::InAircraft || Bot->GetState() == ECoreAthenaBotState::Skydiving;
        const uint16_t Key = SquadKeyOf(Bot.Get());
        AFortPlayerPawnAthena* const* Player = Bot->IsOnPlayersTeam() && bFalling ? Jumped.Find(Key) : nullptr;
        if (Player)
        {
            AFortPlayerPawnAthena* Pawn = *Player;
            const FVector Where = LocationOf(reinterpret_cast<const AActor*>(Pawn));
            TArray<FVector>* Spots = Taken.Find(Key);
            if (!Spots)
            {
                Spots = &Taken.Add(Key, TArray<FVector>{ Where });
            }
            const FVector Spot = SquadDropSpot(Where, *Spots, Bot->GetBotIndex());
            Spots->Add(Spot);
            Bot->FollowTeammateDrop(Where, Spot, !Pawn->bIsSkydiving && !Pawn->bIsParachuteOpen, Now);
        }
    }
#endif
}

FVector FCoreAthenaBotManager::PickLandingGun(const FCoreAthenaBotController* Bot, const TArray<FVector>& Guns) const
{
    TArray<FVector> Taken;
    FVector SquadmateSpot;
    bool bHasSquadmate = false;
    // As AssignLandingSpots has it: a bot without a squad in a large team lands on its own.
    const bool bLandsWithSquad = PlaylistTeamSize > 1 && (!HasSquadsInTeams() || Bot->GetSquad() != 0);
    for (const auto& Other : PlayerBots)
    {
        if (Other.Get() == Bot || (Other->GetState() != ECoreAthenaBotState::Skydiving && Other->GetState() != ECoreAthenaBotState::Landed))
        {
            continue;
        }
        Taken.Add(Other->GetDropTarget());
        if (bLandsWithSquad && !bHasSquadmate && SquadKeyOf(Other.Get()) == SquadKeyOf(Bot))
        {
            bHasSquadmate = true;
            SquadmateSpot = Other->GetDropTarget();
        }
    }
    const auto NearestTaken = [&Taken](const FVector& Gun)
    {
        float Nearest = 1.0e12f;
        for (const FVector& Spot : Taken)
        {
            Nearest = FMath::Min(Nearest, (Gun - Spot).SizeSquared());
        }
        return Nearest;
    };
    // The squad's first bot looks at a few guns at random and takes the one farthest from anyone else's; the others take the
    // free gun nearest to its.
    constexpr int32_t GunsLookedAt = 6;
    constexpr float SameGun = 100.0f;
    const FVector* Best = nullptr;
    float BestScore = 0.0f;
    const int32_t Looks = bHasSquadmate ? Guns.Num() : FMath::Min(Guns.Num(), GunsLookedAt);
    for (int32_t Index = 0; Index < Looks; ++Index)
    {
        const FVector& Gun = Guns[bHasSquadmate ? Index : FMath::Rand() % Guns.Num()];
        const float Free = NearestTaken(Gun);
        const float Score = bHasSquadmate ? -(Gun - SquadmateSpot).SizeSquared() : Free;
        if ((!bHasSquadmate || Free > SameGun * SameGun) && (!Best || Score > BestScore))
        {
            Best = &Gun;
            BestScore = Score;
        }
    }
    return Best ? *Best : Guns[FMath::Rand() % Guns.Num()];
}

FVector FCoreAthenaBotManager::SquadDropSpot(const FVector& PlayerLocation, const TArray<FVector>& Taken, int32_t BotIndex) const
{
    // Where a bot following its player's drop lands: in the same area as them, but at another building's loot (a chest or
    // ammo box, else a floor weapon) at least SquadDropSpacing from the player's spot and from each squadmate bot's, the
    // nearest such to the player within SquadDropAreaRange. None there: a spot SquadDropSpacing out, to the bot's own side.
    constexpr float SquadDropSpacing = 1500.0f;
    constexpr float SquadDropAreaRange = 8000.0f;
    const auto Dist2DSquared = [](const FVector& A, const FVector& B) { return (A.X - B.X) * (A.X - B.X) + (A.Y - B.Y) * (A.Y - B.Y); };
    const auto Free = [&](const FVector& Spot)
    {
        return Algo::AllOf(Taken, [&](const FVector& Other) { return Dist2DSquared(Spot, Other) >= SquadDropSpacing * SquadDropSpacing; });
    };
    float Best = SquadDropAreaRange * SquadDropAreaRange;
    const FVector* Found = nullptr;
    const auto Consider = [&](const FVector& Spot)
    {
        const float Distance = Dist2DSquared(Spot, PlayerLocation);
        if (Distance < Best && Free(Spot))
        {
            Best = Distance;
            Found = &Spot;
        }
    };
    for (const FCoreAthenaBotContainer& Container : Containers)
    {
        if (Container.Container.Get())
        {
            Consider(Container.Location);
        }
    }
    if (!Found)
    {
        for (const FCoreAthenaBotLoot& Entry : Loot)
        {
            if (Entry.bWeapon && Entry.Pickup.Get())
            {
                Consider(Entry.Location);
            }
        }
    }
    if (Found)
    {
        return *Found;
    }
    const float Angle = static_cast<float>(BotIndex % 8) * 0.785398f + static_cast<float>(Taken.Num()) * 1.3f;
    return FVector(PlayerLocation.X + FMath::Cos(Angle) * SquadDropSpacing * 1.5f, PlayerLocation.Y + FMath::Sin(Angle) * SquadDropSpacing * 1.5f, PlayerLocation.Z);
}

void FCoreAthenaBotManager::ReplicateHealthAndShield()
{
#if WITH_SERVER_CODE
    // As the game's own pass does for a player controller's pawn (3.5.1 0x9F7440): the pawn's GetHealth, GetMaxHealth,
    // GetShield and GetMaxShield onto the player state's replicated CurrentHealth, MaxHealth, CurrentShield and
    // MaxShield, then the team's copy of them (AFortTeamPrivateInfo::SetHealthAndShield). A client's squad bar reads a
    // squadmate's health from that copy, not from the player state (3.5.1 0xF703D0 reads the player state only for the
    // local player): with the player state alone, a bot teammate's bar stayed at the game pass's 0 (CoreV2 #264, #275).
    if (!AFortPlayerStateZone::HasHealthAndShield() || !GetGameMode() || PlayerBots.Num() == 0)
    {
        return;
    }
    // Also a bot of a team of its own that a player has joined since (Playground's team switching, CoreV2 #374).
    const TArray<uint8_t> Humans = HumanTeams();
    for (const auto& Bot : PlayerBots)
    {
        AFortPlayerPawnAthena* Pawn = Bot->IsAlive() && (Bot->IsOnPlayersTeam() || Humans.Contains(Bot->GetTeam())) ? Bot->GetPawn() : nullptr;
        AFortPlayerStateAthena* State = Pawn && !Pawn->bIsDying ? Bot->GetPlayerState() : nullptr;
        if (!State)
        {
            continue;
        }
        State->CurrentHealth = Pawn->GetHealth();
        State->MaxHealth = Pawn->GetMaxHealth();
        State->CurrentShield = Pawn->GetShield();
        State->MaxShield = Pawn->GetMaxShield();
        if (AFortTeamPrivateInfo* TeamPrivate = AFortPlayerState::HasPlayerTeamPrivate() ? static_cast<AFortTeamPrivateInfo*>(State->PlayerTeamPrivate) : nullptr)
        {
            TeamPrivate->SetHealthAndShield(State);
        }
    }
#endif
}

AFortPlayerStateAthena* FCoreAthenaBotManager::LastBotAttackerOf(const AFortPawn* Pawn) const
{
    for (int32_t Index = BotHits.Num() - 1; Index >= 0; --Index)
    {
        if (BotHits[Index].Victim.Get() == Pawn)
        {
            return BotHits[Index].Attacker.Get();
        }
    }
    return nullptr;
}

void FCoreAthenaBotManager::CheckWinConditionLastManStanding(APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause)
{
#if WITH_SERVER_CODE
    // 21.40's AFortGameModeAthena::CheckWinConditionLastManStanding, for a match with bots in it: the game's own check
    // only sees its alive players. A team is left alone: its players win (the game's StartEndGamePhase), or, a bots'
    // team, it takes place 1 and the match ends. Bots never keep a match going: once its players are all out, it ends.
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (bMatchEnded || !bAircraftStarted || BotsAtStart == 0 || !GameState || GameState->GamePhase >= EAthenaGamePhase::GetEndGame()
        || !Natives::AFortGameModeAthena_StartEndGamePhase || IsMutatorControlledMatch())
    {
        return;
    }
    const TArray<uint8_t> Teams = AliveTeams(true);
    // The game's check (4.5 0xA5FCB0, 6.00 0xC155A0) runs only as someone is taken out (RemoveFromAlivePlayers, which
    // hands it the count from before; a Playground team switch's removal skips it), and so does this one: a player's
    // elimination or leaving (OnPlayerRemoved), a bot's (RemoveFromAliveBots). Its solo win needs that count above 1,
    // its team win TeamsLeft brought down to 1. A match that only ever had one team (Playground's "1 teams of 4", a
    // player and their fill bots) never has a last team standing: declaring one as the bus left ended it with a win the
    // game never gives. Once nobody is left at all, the match is over all the same.
    MostTeamsAlive = FMath::Max(MostTeamsAlive, Teams.Num());
    if (MostTeamsAlive <= 1 && Teams.Num() > 0)
    {
        return;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    const int32_t HumansLeft = Alive.Num();
    if (Teams.Num() <= 1)
    {
        bMatchEnded = true;
        if (HumansLeft > 0)
        {
            AFortPlayerControllerAthena* Winner = Alive[0];
            // A team's win (5.10 0xBB69B0: the playlist's MaxTeamSize above 1, TeamsLeft down to 1) names the killer's
            // player state its winner when it is on the winning team, else the first alive player's; the game state's
            // WinningPlayerState is the one StartEndGamePhase is handed here.
            const bool bTeamWin = GetTeamSize() > 1 && Winner;
            AFortPlayerControllerAthena* Finisher = bTeamWin && FinisherPawn ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(FinisherPawn->Controller)) : nullptr;
            AFortPlayerStateAthena* FinisherState = Finisher ? AthenaStateOf(reinterpret_cast<AController*>(Finisher)) : nullptr;
            AFortPlayerStateAthena* WinnerState = Winner ? AthenaStateOf(reinterpret_cast<AController*>(Winner)) : nullptr;
            if (FinisherState && WinnerState && static_cast<uint8_t>(FinisherState->TeamIndex) == static_cast<uint8_t>(WinnerState->TeamIndex)
                && Alive.Contains(Finisher))
            {
                Winner = Finisher;
                WinnerState = FinisherState;
            }
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is the last team standing, it wins"), Winner ? *Winner->GetName() : L"");
            // Its bots (a player's team filled with bots) win with it.
            for (const auto& Bot : PlayerBots)
            {
                AFortPlayerStateAthena* State = Bot->IsInMatch() && Teams.Contains(Bot->GetTeam()) ? Bot->GetPlayerState() : nullptr;
                if (State)
                {
                    State->Place = 1;
                    State->ForceNetUpdate();
                }
            }
            // As the game's own check ends a team's match (15.10 0x20B5270, MaxTeamSize above 1): StartEndGamePhaseTeam, which
            // puts the whole team in WinningPlayerList, places it and tells each of its players (ClientNotifyTeamWon,
            // ClientFinishedInteractionInZone), then EndGamePhaseShared, all StartEndGamePhase does without a winner. It does
            // nothing for a team outside the playlist's, hence the place asked after.
            if (bTeamWin && WinnerState && Finder::ResolveStartEndGamePhaseTeamLive())
            {
                Natives::AFortGameModeAthena_StartEndGamePhaseTeam(Athena, static_cast<uint8_t>(WinnerState->TeamIndex), WinnerState, 1, FinisherPawn, FinishingWeapon, DeathCause);
                if (static_cast<int32_t>(WinnerState->Place) == 1)
                {
                    Natives::AFortGameModeAthena_StartEndGamePhase(Athena, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
                    return;
                }
            }
            Natives::AFortGameModeAthena_StartEndGamePhase(Athena, Winner, FinisherPawn, FinishingWeapon, DeathCause);
            // Without it (before 12.50), StartEndGamePhase is the solo win: only the winner hears of it (ClientNotifyWon). The
            // game's team placement (5.10 0xBDCD70) tells every player of the winning team, alive or out (CoreV2 #378: a duo's other player had
            // no Victory Royale and kept moving); their clients then play the slow motion from the game state's
            // OnRep_WinningPlayerState (0xBCF480: a winner's player state that isn't their own), the finisher's from
            // its notice. From 4.4, where the notice takes the finisher.
            if (bTeamWin && WinnerState && AFortPlayerControllerAthena::HasClientNotifyTeamWonFinisher())
            {
                NotifyTeamWon(static_cast<uint8_t>(WinnerState->TeamIndex), Winner, FinisherPawn, FinishingWeapon, DeathCause);
            }
            return;
        }
        bool bPlayersTeamWon = false;
        for (const auto& Bot : PlayerBots)
        {
            if (Bot->IsInMatch())
            {
                if (AFortPlayerStateAthena* State = Bot->GetPlayerState())
                {
                    State->Place = 1;
                    State->ForceNetUpdate();
                }
                bPlayersTeamWon = bPlayersTeamWon || Bot->IsOnPlayersTeam() || (HasSquadsInTeams() && HumanTeams().Contains(Bot->GetTeam()));
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s wins the match (%s)"), *Bot->GetBotName(), Bot->IsOnPlayersTeam() ? L"for its players' team" : L"a bots' team");
            }
        }
        // The players whose bots won: their team's place is 1.
        if (bPlayersTeamWon && Teams.Num() > 0)
        {
            SetPlayersTeamPlace(Teams[0], 1);
        }
        Natives::AFortGameModeAthena_StartEndGamePhase(Athena, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
        return;
    }
    // Every player out: the match goes on while one of them is still connected, watching it (CoreV2 #255: ending it at
    // the last player's elimination stopped the bots, so those spectating saw them freeze), until a team is left; once
    // none is, it ends.
    if (HumansAtStart > 0 && HumansLeft == 0 && !HasPlayersConnected())
    {
        bMatchEnded = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: every player is out and gone with %d bots left, so the match ends"), GetAliveBotCount());
        // A players' team whose bots are still in shares the place of the teams left.
        for (const uint8_t Team : Teams)
        {
            if (HasPlayersTeamBotsLeft(Team) && (!HasSquadsInTeams() || HumanTeams().Contains(Team)))
            {
                SetPlayersTeamPlace(Team, Teams.Num());
            }
        }
        Natives::AFortGameModeAthena_StartEndGamePhase(Athena, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
    }
#endif
}

void FCoreAthenaBotManager::RefreshEnemies(float Now)
{
    EnemyPawns.Empty();
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena)
    {
        return;
    }
    for (const auto& Bot : PlayerBots)
    {
        if (Bot->IsAlive() && Bot->GetPawn())
        {
            EnemyPawns.Emplace(reinterpret_cast<AFortPawn*>(Bot->GetPawn()));
        }
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        AFortPawn* Pawn = Player ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Player->GetPawn())) : nullptr;
        if (Pawn)
        {
            EnemyPawns.Emplace(Pawn);
            WatchPlayer(Pawn, Now);
        }
    }
    // The AI pawns (CoreV2 #446: bots took the Cube Monsters' hits and never fought back). AFortAIPawn is every build's
    // (Save the World's husks), but a Battle Royale match has such pawns only where its playlist spawns them (6.20-6.22's
    // Deimos playlists: the AI director's Deimos_Fiend and Deimos_Brute, team Monster); elsewhere the list stays empty
    // and the bots' targeting is unchanged. Looked up twice a second (the world's actors of the class) rather than every
    // frame.
    if (Now >= NextMonsterRefresh)
    {
        NextMonsterRefresh = Now + 0.5f;
        MonsterPawns.Empty();
        UClass* AIPawnClass = AFortAIPawn::StaticClass();
        if (AIPawnClass && UFortKismetLibrary::FindStaticFunction_GetTeamAffiliation())
        {
            for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Athena, AIPawnClass))
            {
                AFortPawn* Monster = Actor ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Actor)) : nullptr;
                if (Monster && !Monster->bIsDying && !Monster->IsPendingKill() && Monster->GetHealth() > 0.0f)
                {
                    MonsterPawns.Emplace(Monster);
                }
            }
        }
    }
    // DBNO timing (CoreV2 #233): note when each downed pawn (player or bot) was knocked and forget it once it is revived,
    // eliminated or gone, so a bot can give a knocked enemy a few seconds before thirsting it.
    DBNODowned.RemoveAll([](const FDBNODown& Down) { AFortPawn* Pawn = Down.Pawn.Get(); return !Pawn || !Pawn->bIsDBNO || Pawn->IsPendingKill(); });
    for (const TWeakObjectPtr<AFortPawn>& Weak : EnemyPawns)
    {
        AFortPawn* Pawn = Weak.Get();
        if (Pawn && Pawn->bIsDBNO && Algo::NoneOf(DBNODowned, [Pawn](const FDBNODown& Down) { return Down.Pawn.Get() == Pawn; }))
        {
            DBNODowned.Add({ TWeakObjectPtr<AFortPawn>(Pawn), Now });
        }
    }
}

void FCoreAthenaBotManager::WatchPlayer(AFortPawn* Pawn, float Now)
{
    PlayerWatches.RemoveAll([](const FPlayerWatch& Watch) { return !Watch.Pawn.Get(); });
    FPlayerWatch* Watch = PlayerWatches.FindByPredicate([Pawn](const FPlayerWatch& Entry) { return Entry.Pawn.Get() == Pawn; });
    const float HealthShield = Pawn->GetHealth() + Pawn->GetShield();
    if (!Watch)
    {
        FPlayerWatch NewWatch;
        NewWatch.Pawn = Pawn;
        NewWatch.HealthShield = HealthShield;
        PlayerWatches.Add(NewWatch);
        return;
    }
    if (HealthShield < Watch->HealthShield - 0.5f)
    {
        FVector Center;
        float Radius = 0.0f;
        const FVector Location = LocationOf(Pawn);
        if (!GetCurrentSafeZone(Center, Radius) || FVector(Location.X - Center.X, Location.Y - Center.Y, 0.0f).Size() <= Radius)
        {
            Watch->HurtTime = Now;
        }
    }
    Watch->HealthShield = HealthShield;
    // Core's bots are on no perception system, so the shot's own noise event doesn't reach them: the magazine tells it.
    AFortWeapon* const Weapon = AFortPawn::HasCurrentWeapon() ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const int32_t Rounds = Weapon ? static_cast<int32_t>(Weapon->AmmoCount) : 0;
    if (Weapon && Watch->Weapon.Get() == Weapon && Rounds < Watch->Rounds && Now >= Watch->NextNoiseTime)
    {
        // The rows' WeaponFiringLoudnessIgnoreTime, the same at every skill.
        Watch->NextNoiseTime = Now + 0.4f;
        ReportFiringNoise(Pawn, static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData), Now);
    }
    Watch->Weapon = Weapon;
    Watch->Rounds = Rounds;
    WatchPlayerFootsteps(Pawn, *Watch, Now);
}

bool FCoreAthenaBotManager::WasPlayerHurt(const AFortPawn* Player, float Now) const
{
    const FPlayerWatch* const Watch = PlayerWatches.FindByPredicate([Player](const FPlayerWatch& Entry) { return Entry.Pawn.Get() == Player; });
    return Watch && Now - Watch->HurtTime < 5.0f;
}

bool FCoreAthenaBotManager::IsHostileTo(const AFortPawn* BotPawn, const AFortPawn* Other)
{
    // EFortTeamAffiliation::Hostile.
    return BotPawn && Other && UFortKismetLibrary::GetTeamAffiliation(reinterpret_cast<const AActor*>(BotPawn), reinterpret_cast<const AActor*>(Other)) == 2;
}

float FCoreAthenaBotManager::DBNODownedElapsed(const AFortPawn* Pawn, float Now) const
{
    for (const FDBNODown& Down : DBNODowned)
    {
        if (Down.Pawn.Get() == Pawn)
        {
            return FMath::Max(Now - Down.DownedAt, 0.0f);
        }
    }
    return FLT_MAX;
}

float FCoreAthenaBotManager::NearestStandingSquadmateDistance(const AFortPawn* Downed) const
{
    AFortPlayerStateAthena* DownedState = Downed ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Downed->PlayerState))) : nullptr;
    if (!DownedState)
    {
        return FLT_MAX;
    }
    // A teammate who could revive: the same team, and the same squad in a large team game (Teams of 20's squads revive
    // their own); neither DBNO nor dead (AFortPawn::IsDead), as HasStandingTeammate counts standing.
    const bool bSquads = HasSquadsInTeams() && AFortPlayerStateAthena::HasSquadId();
    const uint8_t Team = static_cast<uint8_t>(DownedState->TeamIndex);
    const uint8_t Squad = bSquads ? static_cast<uint8_t>(DownedState->SquadId) : 0;
    const FVector DownedLocation = LocationOf(reinterpret_cast<const AActor*>(Downed));
    float Nearest = FLT_MAX;
    for (const TWeakObjectPtr<AFortPawn>& Weak : EnemyPawns)
    {
        AFortPawn* Pawn = Weak.Get();
        if (!Pawn || Pawn == Downed || Pawn->bIsDBNO || Pawn->IsDead() || Pawn->IsPendingKill())
        {
            continue;
        }
        AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState)));
        if (!State || static_cast<uint8_t>(State->TeamIndex) != Team || (bSquads && static_cast<uint8_t>(State->SquadId) != Squad))
        {
            continue;
        }
        Nearest = FMath::Min(Nearest, (LocationOf(reinterpret_cast<const AActor*>(Pawn)) - DownedLocation).Size());
    }
    return Nearest;
}

int32_t FCoreAthenaBotManager::PlayersLeft() const
{
    AFortGameModeAthena* Athena = GetGameMode();
    return (Athena ? Athena->AlivePlayers.Num() : 0) + GetAliveBotCount();
}

void FCoreAthenaBotManager::RefreshSupplyDrops()
{
#if WITH_SERVER_CODE
    // Endgame's carry its stones, which have their own rules (RefreshLoot).
    AFortGameModeAthena* Athena = GetGameMode();
    TArray<FCoreAthenaBotSupplyDrop> Previous = MoveTemp(SupplyDrops);
    SupplyDrops.Empty();
    if (!Athena || !AFortAthenaSupplyDrop::StaticClass() || IsMutatorControlledMatch())
    {
        return;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Athena, AFortAthenaSupplyDrop::StaticClass()))
    {
        AFortAthenaSupplyDrop* SupplyDrop = Cast<AFortAthenaSupplyDrop>(Actor);
        if (!SupplyDrop || SupplyDrop->IsPendingKill() || SupplyDrop->IsOpened())
        {
            continue;
        }
        const FVector Location = LocationOf(SupplyDrop);
        const FCoreAthenaBotSupplyDrop* Known = Previous.FindByPredicate([SupplyDrop](const FCoreAthenaBotSupplyDrop& Entry) { return Entry.SupplyDrop.Get() == SupplyDrop; });
        SupplyDrops.Add({ TWeakObjectPtr<AFortAthenaSupplyDrop>(SupplyDrop), Location, Known && (Known->Location - Location).Size() < 10.0f });
    }
#endif
}

void FCoreAthenaBotManager::OnSupplyDropOpened(AFortAthenaSupplyDrop* SupplyDrop)
{
    SupplyDrops.RemoveAll([SupplyDrop](const FCoreAthenaBotSupplyDrop& Entry) { return Entry.SupplyDrop.Get() == SupplyDrop; });
    NextLootRefresh = 0.0f;
}

int32_t FCoreAthenaBotManager::CountBotsGoingFor(const AFortAthenaSupplyDrop* SupplyDrop) const
{
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [SupplyDrop](const auto& Bot) { return Bot->IsAlive() && Bot->GetSupplyDropTarget() == SupplyDrop; }));
}

void FCoreAthenaBotManager::RefreshCapturePoints()
{
#if WITH_SERVER_CODE
    CapturePoints.Empty();
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !AAthenaCapturePoint::HasActivated())
    {
        return;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Athena, AAthenaCapturePoint::StaticClass()))
    {
        AAthenaCapturePoint* CapturePoint = Cast<AAthenaCapturePoint>(Actor);
        if (!CapturePoint || CapturePoint->IsPendingKill() || !CapturePoint->bActivated)
        {
            continue;
        }
        USceneComponent* CaptureComponent = AAthenaCapturePoint::HasCaptureComponent() ? static_cast<USceneComponent*>(CapturePoint->CaptureComponent) : nullptr;
        CapturePoints.Add({ TWeakObjectPtr<AAthenaCapturePoint>(CapturePoint), CaptureComponent ? CaptureComponent->GetComponentLocation() : LocationOf(CapturePoint) });
    }
#endif
}

int32_t FCoreAthenaBotManager::CountBotsAtCapturePoint(const AAthenaCapturePoint* CapturePoint, uint8_t TeamNum) const
{
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [CapturePoint, TeamNum](const auto& Bot)
    {
        AFortPlayerStateAthena* PlayerState = Bot->IsAlive() && Bot->GetCapturePointTarget() == CapturePoint ? Bot->GetPlayerState() : nullptr;
        return PlayerState && static_cast<uint8_t>(PlayerState->TeamIndex) == TeamNum;
    }));
}

void FCoreAthenaBotManager::UpdateJewelCarriers()
{
#if WITH_SERVER_CODE
    // The tag the jewel's ability set puts on its carrier (AS_Athena_Bling_Pack's GE_Athena_BlingPackEquipped), which the
    // mutator looks for on a pawn at a van (AFortAthenaMutator_Heist, 7.40 0x11DB0D0). Only players carry one: the van
    // takes in the player controllers of the carrier's team and no one else (0x11D72F0), so a bot's team would be placed
    // first and stay behind on the island.
    JewelCarriers.Empty();
    static const FName CarrierTag(L"Ability.BlingPack.Equipped", FNAME_Find);
    AFortGameModeAthena* Athena = GetGameMode();
    if (!Athena || !AFortAthenaExitCraft::StaticClass() || CarrierTag.IsNone())
    {
        return;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = Athena->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        AFortPawn* Pawn = Player ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Player->GetPawn())) : nullptr;
        if (Pawn && !Pawn->bIsDying && FCoreAthenaBotController::HasMatchingGameplayTag(Pawn, CarrierTag))
        {
            JewelCarriers.Emplace(Pawn);
        }
    }
#endif
}

int32_t FCoreAthenaBotManager::CountBotsAfterCarrier(const AFortPawn* Carrier) const
{
    return static_cast<int32_t>(Algo::CountIf(PlayerBots, [Carrier](const auto& Bot) { return Bot->IsAlive() && Bot->GetJewelCarrierTarget() == Carrier; }));
}

void FCoreAthenaBotManager::UpdateBarrier()
{
#if WITH_SERVER_CODE
    bBarrierUp = false;
    Mascots.Empty();
    AFortGameModeAthena* Athena = GetGameMode();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const TArray<UObject*>* Mutators = GameState && AFortAthenaMutator_Barrier::StaticClass() && AFortGameStateAthena::HasTeamFlightPaths() ? Athena->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        AFortAthenaMutator_Barrier* Mutator = Cast<AFortAthenaMutator_Barrier>((*Mutators)[Index]);
        AAthenaBigBaseWall* Wall = Mutator ? static_cast<AAthenaBigBaseWall*>(Mutator->BigBaseWall) : nullptr;
        if (Wall && !Wall->IsPendingKill() && Wall->BarrierState != EBarrierState::GetBarrierDown())
        {
            // The wall stands along the line between the two buses' paths (SpawnBigBaseWall).
            const FAircraftFlightInfo& MidLine = GameState->FlightPathMidLine;
            const float Yaw = static_cast<FRotator>(MidLine.FlightStartRotation).Yaw * (3.1415926535897932f / 180.0f);
            BarrierLocation = MidLine.FlightStartLocation;
            BarrierRight = FVector(-FMath::Sin(Yaw), FMath::Cos(Yaw), 0.0f);
            bBarrierUp = true;
        }
        for (FBarrierTeamState* TeamState : { Mutator ? &static_cast<FBarrierTeamState&>(Mutator->Team_0_State) : nullptr, Mutator ? &static_cast<FBarrierTeamState&>(Mutator->Team_1_State) : nullptr })
        {
            AAthenaBarrierObjective* Mascot = TeamState ? static_cast<AAthenaBarrierObjective*>(TeamState->ObjectiveObject) : nullptr;
            if (!bBarrierUp && Mascot && !Mascot->IsPendingKill() && Mascot->bAllowDamage && Mascot->GetHealth() > 0.0f)
            {
                // Its middle: the actor's own location is at the food head's foot.
                FVector Center;
                FVector Extent;
                Mascot->GetActorBounds(true, Center, Extent);
                Mascots.Add({ TWeakObjectPtr<AAthenaBarrierObjective>(Mascot), Extent.Z > 1.0f ? Center : LocationOf(Mascot), static_cast<uint8_t>(TeamState->TeamNum) });
            }
        }
    }
#endif
}

bool FCoreAthenaBotManager::IsBehindBarrier(const FVector& From, const FVector& To) const
{
    return bBarrierUp && ((From - BarrierLocation) | BarrierRight) * ((To - BarrierLocation) | BarrierRight) < 0.0f;
}

FVector FCoreAthenaBotManager::KeepToSideOfBarrier(const FVector& From, const FVector& To) const
{
    if (!IsBehindBarrier(From, To))
    {
        return To;
    }
    const float Side = ((From - BarrierLocation) | BarrierRight) >= 0.0f ? 1.0f : -1.0f;
    return To + BarrierRight * (500.0f * Side - ((To - BarrierLocation) | BarrierRight));
}

void FCoreAthenaBotManager::RefreshLoot(float Now)
{
#if WITH_SERVER_CODE
    UpdateBarrier();
    RefreshSupplyDrops();
    RefreshCapturePoints();
    UpdateJewelCarriers();
    Loot.Empty();
    AFortGameModeAthena* Athena = GetGameMode();
    UClass* RangedClass = RangedWeaponClass();
    // 8.50's Endgame: its stones, found by the mutator's own stone lookup on the pickup's item. While the mutator has
    // no Thanos yet (VillainLeaderPC) and a human is on the villains' side, the bots leave them: the first capture
    // promotes its captor only when that is a player controller (0x106EC40 -> 0x1070E70), so a bot's first capture left
    // the match without Thanos (CoreV2 #650).
    const AFortAthenaMutator_Ashton* Ashton = Athena ? AFortAthenaMutator_Ashton::GetCurrent(Athena->GetWorld()) : nullptr;
    if (Ashton && AFortAthenaMutator_Ashton::HasVillainMembers() && !const_cast<AFortAthenaMutator_Ashton*>(Ashton)->VillainLeaderPC)
    {
        AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
        const TArray<APlayerState*>* PlayerArray = GameState ? &static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : nullptr;
        for (int32_t Index = 0; PlayerArray && Ashton && Index < PlayerArray->Num(); ++Index)
        {
            AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>((*PlayerArray)[Index]));
            if (AthenaState && !FindBot(AthenaState) && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner())) && Ashton->IsVillain(AthenaState))
            {
                Ashton = nullptr;
            }
        }
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Athena, AFortPickup::StaticClass()))
    {
        AFortPickup* Pickup = Cast<AFortPickup>(Actor);
        if (!Pickup || Pickup->bPickedUp || Pickup->IsPendingKill())
        {
            continue;
        }
        FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
        UFortItemDefinition* Definition = Entry.ItemDefinition;
        UFortWeaponItemDefinition* Weapon = Cast<UFortWeaponItemDefinition>(Definition);
        // A gun: a ranged weapon whose ammo is an ammo item (consumables, such as the shield potion, are ranged weapons
        // that are their own ammo; grenades have none).
        bool bWeapon = false;
        if (Weapon && RangedClass && reinterpret_cast<UObject*>(Weapon)->IsA(RangedClass))
        {
            if (const bool* Known = GunDefinitions.Find(Weapon))
            {
                bWeapon = *Known;
            }
            else
            {
                UFortWorldItemDefinition* AmmoDefinition = static_cast<TAssetPtr<UFortWorldItemDefinition>&>(Weapon->AmmoData).LoadSynchronous();
                bWeapon = AmmoDefinition && Cast<UFortAmmoItemDefinition>(AmmoDefinition) != nullptr;
                GunDefinitions.Add(Weapon, bWeapon);
            }
        }
        const bool bAmmo = Cast<UFortAmmoItemDefinition>(Definition) != nullptr;
        // A bandage, medkit, shield potion or Chug Jug (21.40's _Loot takes healing items too).
        // Or a throwable explosive.
        const bool bConsumable = !bWeapon && !bAmmo && Weapon && (FCoreAthenaBotController::GetConsumableInfo(Definition) || FCoreAthenaBotController::GetThrowableInfo(Definition));
        // Wood, stone and metal on the floor, which bots take for building (CoreV2 #252).
        const bool bMaterial = !Weapon && FCoreAthenaBotController::MaterialKindOf(Definition) >= 0;
        const int32_t Stone = Ashton && !bWeapon && !bAmmo && !bConsumable && !bMaterial ? Ashton->FindStoneIndex(Cast<UFortWorldItemDefinition>(Definition)) : -1;
        const bool bObjective = Stone >= 0 && !Ashton->IsStoneCaptured(Stone);
        if (bWeapon || bAmmo || bConsumable || bMaterial || bObjective)
        {
            Loot.Add({ TWeakObjectPtr<AFortPickup>(Pickup), LocationOf(Pickup), bWeapon, bConsumable, bObjective });
        }
    }
#endif
}

void FCoreAthenaBotManager::LogSummary(float Now)
{
    if (Now < NextSummaryLog || PlayerBots.Num() == 0)
    {
        return;
    }
    NextSummaryLog = Now + 15.0f;
    int32_t ByState[5] = {};
    int32_t OnNavMesh = 0;
    AFortGameModeAthena* Athena = GetGameMode();
    UWorld* World = Athena ? Athena->GetWorld() : nullptr;
    for (const auto& Bot : PlayerBots)
    {
        ++ByState[static_cast<int32_t>(Bot->GetState())];
        if (bHasNavigation && Bot->GetState() == ECoreAthenaBotState::Landed && Bot->GetPawn() && UAthenaNavSystem::IsOnNavMesh(World, LocationOf(reinterpret_cast<const AActor*>(Bot->GetPawn()))))
        {
            ++OnNavMesh;
        }
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const FProcessIo SummaryIoNow = ProcessIo();
    const FProcessIo WindowIo = SummaryIoNow.Since(SummaryIo);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d in the warmup, %d in the aircraft, %d skydiving, %d landed (%d on the navmesh), %d out; %d loot pickups seen; players left %d, teams left %d; ")
        TEXT("frame %.1f ms average, %.1f ms max (%.1f MB read from files and %llu page faults in it; %.1f MB and %llu page faults in all), %d over 50 ms; bots %.2f ms a frame, %.1f ms max (one bot %.1f ms: %s, loot list %.1f ms, a spawn %.1f ms; of the average, looking for enemies %.2f ms, for loot %.2f ms, moving %.2f ms, fighting %.2f ms, the rest of their updates %.2f ms, the loot list %.2f ms, the navmesh %.2f ms)"),
        ByState[0], ByState[1], ByState[2], ByState[3], OnNavMesh, ByState[4], Loot.Num(), GameState ? static_cast<int32_t>(GameState->PlayersLeft) : 0, GameState ? static_cast<int32_t>(GameState->TeamsLeft) : 0,
        FrameCount ? FrameMsSum / FrameCount : 0.0, FrameMsMax, static_cast<double>(FrameMaxIo.ReadBytes) / (1024.0 * 1024.0), FrameMaxIo.PageFaults,
        static_cast<double>(WindowIo.ReadBytes) / (1024.0 * 1024.0), WindowIo.PageFaults, FrameSpikes, FrameCount ? BotsMsSum / FrameCount : 0.0, BotsMsMax, BotTickMsMax,
        *SlowestBotTick, LootRefreshMsMax, SpawnMsMax, FrameCount ? PerceptionMsSum / FrameCount : 0.0, FrameCount ? LootSearchMsSum / FrameCount : 0.0,
        FrameCount ? MovementMsSum / FrameCount : 0.0, FrameCount ? FightMsSum / FrameCount : 0.0,
        FrameCount ? FMath::Max(BotTicksMsSum - PerceptionMsSum - LootSearchMsSum - MovementMsSum - FightMsSum, 0.0) / FrameCount : 0.0,
        FrameCount ? LootRefreshMsSum / FrameCount : 0.0, FrameCount ? NavigationMsSum / FrameCount : 0.0);
    SummaryIo = SummaryIoNow;
    FrameMsSum = 0.0;
    FrameMsMax = 0.0;
    FrameMaxIo = {};
    BotsMsSum = 0.0;
    PerceptionMsSum = 0.0;
    LootSearchMsSum = 0.0;
    MovementMsSum = 0.0;
    FightMsSum = 0.0;
    BotTicksMsSum = 0.0;
    LootRefreshMsSum = 0.0;
    NavigationMsSum = 0.0;
    FrameCount = 0;
    FrameSpikes = 0;
    BotsMsMax = 0.0;
    BotTickMsMax = 0.0;
    LootRefreshMsMax = 0.0;
    SpawnMsMax = 0.0;
    SlowestBotTick.Empty();
}
