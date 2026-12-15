#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_ExternalEmote.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortExternalEmote, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortExternalEmote)

void AFortAthenaMutator_ExternalEmote::HandleInitNewPlayer(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = UFortControllerComponent_ExternalEmote::StaticClass();
    UScriptStruct* const CategoryStruct = FExternalEmoteCategory::StaticStruct();
    if (!NewPlayer || !ComponentClass || !CategoryStruct)
    {
        return;
    }
    // As Epic's component makers do (PerkSystemMutator's, 12.41 0x7FF7BEFFA350): the controller's own if it has one, else a
    // new one, replicated and registered.
    UFortControllerComponent_ExternalEmote* Component = nullptr;
    const TArray<UActorComponent*> Existing = NewPlayer->GetComponentsByClass(ComponentClass);
    if (Existing.Num() > 0)
    {
        Component = static_cast<UFortControllerComponent_ExternalEmote*>(Existing[0]);
    }
    else
    {
        Component = static_cast<UFortControllerComponent_ExternalEmote*>(UCreativeQuickbarComponent::CreateFor(NewPlayer, ComponentClass));
    }
    if (!Component)
    {
        UE_LOG(LogFortExternalEmote, Warning, TEXT("ExternalEmote: %s got no emote component (UActorComponent::RegisterComponentWithWorld not found)"), *NewPlayer->GetName());
        return;
    }
    const TStructArray<FExternalEmoteCategory>& Source = GlobalEmotes;
    TStructArray<FExternalEmoteCategory>& Target = Component->ExternalEmotes;
    Target.Empty();
    for (int32_t Index = 0; Index < Source.Num(); ++Index)
    {
        CategoryStruct->CopyScriptStruct(&Target.AddDefaulted(), &Source[Index]);
    }
    UE_LOG(LogFortExternalEmote, Log, TEXT("ExternalEmote: %s gives %s its %d emote page(s)"), *GetName(), *NewPlayer->GetName(), Target.Num());
#endif
}

void AFortAthenaMutator_ExternalEmote::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !NewPlayer)
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_ExternalEmote*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(NewPlayer);
    }
#endif
}
