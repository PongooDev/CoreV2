#include "pch.h"
#include "Creative/CreativeUserContentManager.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/UnrealTemplate.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreative)

namespace
{
    struct FStoredContent
    {
        FWeakObjectPtr Manager;
        FName Name;
        TSharedPtr<FCreativeUserContent> Content;
    };
}

static TArray<FStoredContent> StoredContents;

void UCreativeUserContentManager::SetContent(FName ContentName, TSharedPtr<FCreativeUserContent> Content)
{
    for (int32_t Index = StoredContents.Num() - 1; Index >= 0; --Index)
    {
        const UObject* const Manager = StoredContents[Index].Manager.Get();
        // Those of players who left go too.
        if (!Manager || (Manager == this && StoredContents[Index].Name == ContentName))
        {
            StoredContents.RemoveAt(Index);
        }
    }
    StoredContents.Add(FStoredContent{ FWeakObjectPtr(this), ContentName, MoveTemp(Content) });
}

TSharedPtr<FCreativeUserContent> UCreativeUserContentManager::FindContent(FName ContentName) const
{
    for (const FStoredContent& Stored : StoredContents)
    {
        if (Stored.Name == ContentName && Stored.Manager.Get() == this)
        {
            return Stored.Content;
        }
    }
    return nullptr;
}

bool UFortCreativeUserPrefabItemDefinition::ServerExecute(const UFortItem* Item, AFortPlayerController* Controller)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const FortPC = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
    UCreativeUserContentManager* const Manager = FortPC ? FortPC->GetCreativeUserContentManager() : nullptr;
    const FName ContentName = UserSaveContentName;
    const TSharedPtr<FCreativeUserContent> Content = Manager ? Manager->FindContent(ContentName) : nullptr;
    AFortPawn* const Pawn = FortPC ? static_cast<AFortPawn*>(FortPC->MyFortPawn) : nullptr;
    AFortCreativeMoveTool* const Phone = Pawn ? Cast<AFortCreativeMoveTool>(static_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))) : nullptr;
    const wchar_t* const Refusal = !Content ? L"the slot has nothing saved" : !Phone ? L"the phone isn't in hand" : !FortPC->IsCreativeModeEnabledOnServer() ? L"no edit rights here"
        : !Phone->AddContentToMoveTool(FortPC, *Content) ? L"the phone didn't take it" : nullptr;
    UE_LOG(LogFortCreative, Log, TEXT("Creative quickbar: %s uses %s: %s"), *GetNameSafe(reinterpret_cast<UObject*>(FortPC)), *ContentName.ToString(),
        Refusal ? *FString::Printf(TEXT("refused, %s"), Refusal) : *FString::Printf(TEXT("%d actor(s) in the phone"), Content->Actors.Num()));
    return !Refusal;
#else
    return false;
#endif
}

bool UFortCreativeUserPrefabItemDefinition::ServerExecuteHK(UFortCreativeUserPrefabItemDefinition* This, const UFortItem* Item, AFortPlayerController* Controller)
{
    return This->ServerExecute(Item, Controller);
}

void UFortCreativeUserPrefabItemDefinition::RestoreStrippedServerFunctions()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() && Member_UserSaveContentName.IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || (Natives::UFortWorldItemDefinition_ServerExecuteIndex < 0 && !Finder::ResolveWorldItemDefinitionLive()))
    {
        return;
    }
    const int32_t Index = Natives::UFortWorldItemDefinition_ServerExecuteIndex;
    void** const VTable = *reinterpret_cast<void***>(Default);
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Finder: UFortCreativeUserPrefabItemDefinition::ServerExecute (slot 0x%X) is native in this build"), Index);
        return;
    }
    Hooks::SwapVTable(L"UFortCreativeUserPrefabItemDefinition::ServerExecute", VTable, Index, reinterpret_cast<void*>(&ServerExecuteHK));
#endif
}
