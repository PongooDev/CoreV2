#include "pch.h"
#include "VendettaHunterAIBotController.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Finder.h"
#include "FortAffiliationFunctionLibrary.h"
#include "FortTeamInfo.h"
#include "GameFramework/Controller.h"
#include "Logging/LogMacros.h"
#include "Math/Vector.h"
#include "Templates/Casts.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogVendettaHunter, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogVendettaHunter)

TWeakObjectPtr<AFortPlayerStateAthena>* AVendettaHunterAIBotController::GetBountyTarget()
{
    // Not reflected: after bHostileTowardTargetSquad and four bytes (15.30 +0xE1C), as the class's own virtual reads it.
    static const ptrdiff_t Offset = []() -> ptrdiff_t
    {
        UObject* const Default = StaticClass() && Member_bHostileTowardTargetSquad.IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
        UObject* const ParentDefault = Default ? AFortAthenaAIBotController::StaticClass()->GetDefaultObject(false) : nullptr;
        if (!ParentDefault)
        {
            return -1;
        }
        const int32_t Expected = static_cast<int32_t>(Member_bHostileTowardTargetSquad.GetOffsetChecked()) + FScalableFloat::StaticStruct()->GetStructureSize() + 4;
        void** const VTable = *reinterpret_cast<void***>(Default);
        void** const ParentVTable = *reinterpret_cast<void***>(ParentDefault);
        // The class has 0x107 slots, as its parent, and the last one is it (15.30 0xFC6270).
        for (int32_t Index = 1; Index < 0x107; ++Index)
        {
            const uintptr_t Own = VTable[Index] != ParentVTable[Index] ? Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) : 0;
            const uintptr_t End = Own ? Finder::FunctionEnd(Own) : 0;
            for (uintptr_t At = Own; End > Own && At + sizeof(Expected) <= End; ++At)
            {
                if (std::memcmp(reinterpret_cast<const void*>(At), &Expected, sizeof(Expected)) == 0)
                {
                    UE_LOG(LogVendettaHunter, Log, TEXT("Finder: AVendettaHunterAIBotController's bounty target is +0x%X (slot 0x%X)"), Expected, Index);
                    return Expected;
                }
            }
        }
        UE_LOG(LogVendettaHunter, Warning, TEXT("Finder: AVendettaHunterAIBotController's bounty target not found at +0x%X"), Expected);
        return -1;
    }();
    return Offset > 0 ? reinterpret_cast<TWeakObjectPtr<AFortPlayerStateAthena>*>(reinterpret_cast<uint8_t*>(this) + Offset) : nullptr;
}

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

void AVendettaHunterAIBotController::SetBountyTarget(AFortPlayerStateAthena* NewTarget)
{
#if WITH_SERVER_CODE
    if (TWeakObjectPtr<AFortPlayerStateAthena>* const Target = GetBountyTarget())
    {
        *Target = NewTarget;
    }
    UpdateBountyTarget();
#endif
}

void AVendettaHunterAIBotController::UpdateBountyTarget()
{
#if WITH_SERVER_CODE
    const TWeakObjectPtr<AFortPlayerStateAthena>* const Weak = GetBountyTarget();
    AFortPlayerStateAthena* const Target = Weak ? Weak->Get() : nullptr;
    AController* const TargetController = Target ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(Target)->GetOwner())) : nullptr;
    AFortPlayerPawnAthena* const TargetPawn = LivingPawnOf(TargetController);
    AFortPawn* const OwnPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(GetPawn()));
    if (OwnPawn && !OwnPawn->IsDead() && TargetPawn && HasQueueStim())
    {
        // The hunters' faction (VendettaFactionMapping, Athena.Faction.Vendetta.AIHunter) is neutral to everybody, and a bot drops a
        // stimulus of somebody who isn't hostile (IsValidTarget, 15.30 0x1E08BB0). The faction's members forget a hostility 5 s
        // after they lose sight of its subject and 10 s after the last damage, so each update says it again.
        const auto MakeHostile = [OwnPawn](AFortPlayerPawnAthena* Pawn)
        {
            UFortAffiliationFunctionLibrary::ChangeAttitudeBetweenActors(reinterpret_cast<UObject*>(OwnPawn), reinterpret_cast<AActor*>(OwnPawn), reinterpret_cast<AActor*>(Pawn), EFortFactionAttitude::GetHostile());
        };
        MakeHostile(TargetPawn);
        AFortTeamInfo* const Team = Member_bHostileTowardTargetSquad.IsAvailable() && bHostileTowardTargetSquad.GetValueAtLevel(0.0f) > 0.0f && AFortPlayerState::HasPlayerTeam() && AFortTeamInfo::HasTeamMembers()
            ? static_cast<AFortTeamInfo*>(Target->PlayerTeam) : nullptr;
        if (Team)
        {
            for (AController* const Member : static_cast<const TArray<AController*>&>(Team->TeamMembers))
            {
                AFortPlayerPawnAthena* const MemberPawn = LivingPawnOf(Member);
                if (MemberPawn && MemberPawn != TargetPawn)
                {
                    MakeHostile(MemberPawn);
                }
            }
        }
        QueueStim(reinterpret_cast<AActor*>(TargetPawn), TargetPawn->GetTransform().GetLocation(), FVector(), EStimType::GetEnemy(), 1.0f, FName());
    }
#endif
}
