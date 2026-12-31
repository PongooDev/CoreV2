#pragma once

#include "Containers/Map.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

struct FDataTableCategoryHandle
{
    DefineUnrealStruct(FDataTableCategoryHandle, Engine)
};

class UDataTable : public UObject
{
    DefineUnrealClass(UDataTable, Engine)

public:
    DefineUProperty(UScriptStruct*, RowStruct)

    TMap<FName, uint8_t*>& GetRowMap() const;
    uint8_t* FindRowUnchecked(FName RowName) const;
    uint8_t* AddRow(FName RowName);
    // InTable's row struct and copies of its rows in place of this one's; the problems. Nothing where the build's isn't found.
    TArray<FString> CreateTableFromOtherTable(const UDataTable* InTable);

    template <class T>
    T* FindRow(FName RowName, const wchar_t* ContextString, bool bWarnIfRowMissing = true) const
    {
        return reinterpret_cast<T*>(FindRowChecked(T::StaticStruct(), RowName, ContextString, bWarnIfRowMissing));
    }

private:
    uint8_t* FindRowChecked(UScriptStruct* Type, FName RowName, const wchar_t* ContextString, bool bWarnIfRowMissing) const;
};

// From UE 4.21's engine (Fortnite's playlists use it from Season 12: AthenaCompositeLTD_Low); older builds reflect none.
class UCompositeDataTable : public UDataTable
{
    DefineUnrealClass(UCompositeDataTable, Engine)

public:
    DefineUProperty(TArray<UDataTable*>, ParentTables)

    static bool HasParentTables() { return StaticClass() && Member_ParentTables.IsAvailable(); }
};

struct FDataTableRowHandle
{
    DefineUnrealStruct(FDataTableRowHandle, Engine)
    DefineUProperty(UDataTable*, DataTable)
    DefineUProperty(FName, RowName)
};
