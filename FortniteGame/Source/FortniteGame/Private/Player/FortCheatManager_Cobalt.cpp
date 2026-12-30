#include "pch.h"
#include "Player/FortCheatManager_Cobalt.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogCobaltCheat, Log, All);

void UFortCheatManager_Cobalt::AwardCobaltTeamPoints(uint8_t TeamToAward, int32_t PointsToAward)
{
#if WITH_SERVER_CODE
    const UFortCheatManager* const CheatManager = Cast<UFortCheatManager>(GetOuter());
    AFortPlayerController* const PlayerController = CheatManager ? CheatManager->GetPlayerController() : nullptr;
    AFortAthenaMutator_Cobalt* const Mutator = PlayerController ? AFortAthenaMutator_Cobalt::GetCurrent(reinterpret_cast<UObject*>(PlayerController)) : nullptr;
    const TCHAR* Message = TEXT("Knockout isn't on");
    if (Mutator)
    {
        // The build's own does nothing for a team without a fight in this round.
        Message = !Mutator->GetStormShieldForTeam(TeamToAward) ? TEXT("That team has no fight in this round")
            : Mutator->AwardTeamScore(PointsToAward, TeamToAward) ? TEXT("Done")
                                                                 : TEXT("This build's AwardTeamScore wasn't found");
    }
    AFortPlayerController* const Receiver = UFortCheatManager::ReplyTo ? UFortCheatManager::ReplyTo : PlayerController;
    UE_LOG(LogCobaltCheat, Log, TEXT("%s: AwardCobaltTeamPoints %d %d: %s"), *GetNameSafe(Receiver), static_cast<int32_t>(TeamToAward), PointsToAward, Message);
    if (Receiver)
    {
        Receiver->ClientMessage(FString(Message));
    }
#endif
}

DEFINE_FUNCTION(UFortCheatManager_Cobalt::execAwardCobaltTeamPoints)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_TeamToAward);
    P_GET_PROPERTY(UIntProperty, Z_Param_PointsToAward);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Cobalt*>(Context)->AwardCobaltTeamPoints(Z_Param_TeamToAward, Z_Param_PointsToAward);
    P_NATIVE_END;
}

void UFortCheatManager_Cobalt::HookNatives()
{
    // Its own native: the empty exec is shared.
    UFunction* const Function = StaticClass() && (Natives::FFrame_Step || Finder::ResolveScriptFrame()) ? FindStaticFunction_AwardCobaltTeamPoints() : nullptr;
    if (Function)
    {
        Function->SetNativeFunc(&execAwardCobaltTeamPoints);
        UE_LOG(LogCobaltCheat, Log, TEXT("Hook UFortCheatManager_Cobalt::AwardCobaltTeamPoints: native"));
    }
}
