#include "pch.h"
#include "Pawns/FortPawnComponent_Convert.h"
#include "Finder.h"
#include "Pawns/FortPawn.h"
#include "UObject/Class.h"

UFortPawnComponent_Convert* UFortPawnComponent_Convert::Get(const AFortPawn* Pawn)
{
    const TArray<UActorComponent*> Components = Pawn && StaticClass() ? Pawn->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortPawnComponent_Convert*>(Components[0]) : nullptr;
}

bool UFortPawnComponent_Convert::ConvertPawn(AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    // ConvertPawn itself is stripped from 15.00 (CL-14835335); InternalConvertPawn, which it shares with ConvertPawnFromDBNO
    // (0x2462D20), is intact: the team and squad, the affiliation, following and the emotes.
    using FInternalConvertPawn = void (*)(UFortPawnComponent_Convert*, AFortPawn&, UFortPawnComponent_Convert&);
    static const FInternalConvertPawn InternalConvertPawn = reinterpret_cast<FInternalConvertPawn>(Finder::InternalConvertPawn());
    UFortPawnComponent_Convert* const PawnComponent = Get(Pawn);
    if (!InternalConvertPawn || !PawnComponent || static_cast<AFortPlayerState*>(PawnComponent->ConverterPlayerState))
    {
        return false;
    }
    InternalConvertPawn(this, *Pawn, *PawnComponent);
    return static_cast<AFortPlayerState*>(PawnComponent->ConverterPlayerState) != nullptr;
#else
    return false;
#endif
}
