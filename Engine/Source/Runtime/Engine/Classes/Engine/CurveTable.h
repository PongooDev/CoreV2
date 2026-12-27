#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

class UCurveTable : public UObject
{
    DefineUnrealClass(UCurveTable, Engine)

public:
    // Replaces this table's rows with a copy of InTable's; gives the problems.
    TArray<FString> CreateTableFromOtherTable(const UCurveTable* InTable);
};

// From UE 4.21's engine, as UCompositeDataTable.
class UCompositeCurveTable : public UCurveTable
{
    DefineUnrealClass(UCompositeCurveTable, Engine)

public:
    DefineUProperty(TArray<UCurveTable*>, ParentTables)

    static bool HasParentTables() { return StaticClass() && Member_ParentTables.IsAvailable(); }

    // Fills the table from its ParentTables again.
    void UpdateCachedRowMap(bool bWarnOnInvalidChildren);
    // Whether one of its ParentTables is a composite too.
    bool HasCompositeParent();
};

struct FCurveTableRowHandle
{
    DefineUnrealStruct(FCurveTableRowHandle, Engine)
    DefineUProperty(UCurveTable*, CurveTable)
    DefineUProperty(FName, RowName)

    // UE 4.22's bool form (7.20 CL-4727874 0x27C3800): the row's curve at XValue into YValue. False, and YValue left as
    // it is, when the handle has no table or the table has no such row.
    bool Eval(float XValue, float* YValue, const wchar_t* ContextString) const;
};
