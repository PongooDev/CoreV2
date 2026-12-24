#include "pch.h"
#include "GameFramework/InputSettings.h"
#include "Logging/LogMacros.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogInputSettings, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogInputSettings)

// The console opens on Tilde (the paks' DefaultInput.ini) and, on a German layout, on Caret, which
// UInputSettings::PostInitProperties adds (13.40 0x4DF5ED0). Neither exists there (#1217): the key left of 1 is a dead key,
// MapVirtualKeyW returns it with the top bit set, so FWindowsPlatformInput::GetKeyMap (0x3546880) doesn't see the '^' of
// its character table and names the key "^". A saved Input.ini can't add a key either, a cooked build reads back only
// GameUserSettings.ini (0x32B81A0).
// Only once the default object is up: PostInitProperties adds a layout's own key only while Tilde is alone in the array.
void UInputSettings::AddConsoleKey(const wchar_t* KeyName)
{
    UInputSettings* const Settings = GetMutableDefault<UInputSettings>();
    const UProperty* const Property = Settings ? Settings->GetClass()->FindPropertyByName(FName(L"ConsoleKeys", FNAME_Find)) : nullptr;
    const UProperty* const Inner = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<const UArrayProperty*>(Property)->Inner : nullptr;
    // The array's own stride: a build with another FKey keeps its keys as they are.
    if (!Inner || static_cast<size_t>(Inner->ElementSize) != sizeof(FKey))
    {
        return;
    }
    // UConsole compares the names only (0x4DF1410), and FKey looks its details up when they are first asked for.
    Settings->ConsoleKeys.AddUnique(FKey{ FName(KeyName) });
    UE_LOG(LogInputSettings, Log, TEXT("Console: %s opens it too, %d keys in all"), KeyName, Settings->ConsoleKeys.Num());
}
