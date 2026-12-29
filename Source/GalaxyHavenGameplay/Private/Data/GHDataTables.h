#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

namespace GH::Data
{
    // 路径同时对应 GameData 下的 CSV 和 /Game/GalaxyHaven/DataTables 下的资产。
    struct FRegistry
    {
        TMap<FString, UScriptStruct*> Types;

        template<typename Row>
        void Add(const TCHAR* Path)
        {
            static_assert(TIsDerivedFrom<Row, FTableRowBase>::IsDerived);
            check(!Types.Contains(Path));
            Types.Add(Path, Row::StaticStruct());
        }
    };

    void RegisterItems(FRegistry& Registry);
    void RegisterOffers(FRegistry& Registry);
    void RegisterProgression(FRegistry& Registry);
    void RegisterPlanets(FRegistry& Registry);
    FString ValidateOffers();
    FString ValidateProgression();
    FString ValidateProjectCapacity(const FString& Settings);
    FString ValidateStoredCapacity();
    // 正式表只解析一次，编辑器导入期间改用本批候选基线。
    const TArray<double>& ParameterDefaults();

    FString PackageName(const FString& Path);
    UDataTable* FindTable(const TCHAR* Path);

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
    FString ParseCSV(const FString& Text, UScriptStruct* Type, UDataTable& Out);
    FString ImportCSV(const FString& File, UScriptStruct* Type, UDataTable& Out);
#endif
#if WITH_EDITOR
    using FCandidates = TMap<FString, TStrongObjectPtr<UDataTable>>;
    FString ValidateItems(TFunctionRef<FString()> CheckReferences);
    FString ValidateCandidates(const FCandidates& Tables);
#endif

#if WITH_DEV_AUTOMATION_TESTS
    bool UseItemFixture();

    // 变体和正式表共用同一行类型与导入校验，测试数据不随游戏发布。
    template<typename Row>
    FString AppendFixture(const TCHAR* Fixture, TArray<Row>& Out)
    {
        auto* Extra = NewObject<UDataTable>();
        const FString File = FPaths::ProjectDir() / TEXT("Tests/GameData") / FString(Fixture) + TEXT(".csv");
        if (FString Error = ImportCSV(File, Row::StaticStruct(), *Extra); !Error.IsEmpty()) return Error;
        Extra->ForeachRow<Row>(Fixture, [&Out](FName, const Row& Value) { Out.Add(Value); });
        return {};
    }

    template<typename Row>
    FString ReadFixture(const TCHAR* Fixture, TArray<Row>& Out)
    {
        Out.Reset();
        return AppendFixture(Fixture, Out);
    }
#endif

    template<typename Row>
    FString Read(const TCHAR* Path, TArray<Row>& Out, const TCHAR* Fixture = nullptr)
    {
        const UDataTable* Table = FindTable(Path);
        if (!Table || Table->GetRowStruct() != Row::StaticStruct() || Table->GetRowMap().IsEmpty())
            return FString::Printf(TEXT("数据表 %s 缺失、为空或行类型错误，请重新导入"), Path);
        Out.Reset(Table->GetRowMap().Num());
        Table->ForeachRow<Row>(Path, [&Out](FName, const Row& Value) { Out.Add(Value); });
#if WITH_DEV_AUTOMATION_TESTS
        if (Fixture) return AppendFixture(Fixture, Out);
#endif
        return {};
    }
}
