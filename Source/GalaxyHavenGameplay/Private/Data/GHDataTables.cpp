#include "Data/GHDataTables.h"
#include "Data/GHBusinessDefaults.h"
#include "Data/GHPlanetRows.h"
#include "Planet/GHPlanetCatalog.h"
#include "Debug/GHDebug.h"
#include "Misc/CommandLine.h"

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
#include "Data/GHJourneyRows.h"
#include "DataTableUtils.h"
#include "Misc/FileHelper.h"
#include "Serialization/Csv/CsvParser.h"
#include "UObject/UnrealType.h"
#endif

namespace GH::Data
{
    FString PackageName(const FString& Path)
    {
        return TEXT("/Game/GalaxyHaven/DataTables/") + Path;
    }

#if WITH_EDITOR
    // 仅在导入命令同步校验期间替换读源，绝不混用旧资产与本批候选表。
    static const FCandidates* Pending = nullptr;
    static const TArray<double>* PendingDefaults = nullptr;
#endif

#if WITH_DEV_AUTOMATION_TESTS
    bool UseItemFixture()
    {
#if WITH_EDITOR
        if (Pending) return false;
#endif
        return FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest"));
    }
#endif

    static FString ReadDefaults(TArray<double>& Out)
    {
        Out.Reserve(Debug::Definitions().Num());
        for (const auto& Def : Debug::Definitions()) Out.Add(Def.Setting.Get(0.));
        return ReadBusinessDefaults(Out);
    }

    const TArray<double>& ParameterDefaults()
    {
#if WITH_EDITOR
        if (PendingDefaults) return *PendingDefaults;
#endif
        static const TArray<double> Defaults = []
        {
            TArray<double> Values;
            if (const FString Error = ReadDefaults(Values); !Error.IsEmpty())
                UE_LOG(LogTemp, Fatal, TEXT("业务默认值无效，请重新导入 CSV。%s"), *Error);
            return Values;
        }();
        return Defaults;
    }

#if WITH_EDITOR
    FString ValidateCandidates(const FCandidates& Tables)
    {
        TGuardValue<const FCandidates*> Guard(Pending, &Tables);
        TArray<double> Defaults;
        if (FString Error = ReadDefaults(Defaults); !Error.IsEmpty()) return Error;
        TGuardValue<const TArray<double>*> DefaultGuard(PendingDefaults, &Defaults);
        const auto* Catalog = GetDefault<UGHPlanetCatalog>();
        const auto* Default = Catalog->Find(Catalog->DefaultId);
        if (!Default) return TEXT("无有效的默认星球定义");
        FGHPlanetTemplateRow Template;
        if (FString Error = ReadPlanetTemplate(Default->Templates[0], Template); !Error.IsEmpty()) return Error;
        return ValidateItems([]() -> FString
        {
            // 按本批材料目录检查收购引用，运行时调参独立于区域收购配置。
            if (auto Error = ValidateRegionalDemand(GetDefault<UGHOfferTuning>()->RegionalDemand); !Error.IsEmpty())
                return Error;
            if (FString Error = ValidateProgression(); !Error.IsEmpty()) return Error;
            return ValidateStoredCapacity();
        });
    }
#endif

    UDataTable* FindTable(const TCHAR* Path)
    {
#if WITH_EDITOR
        if (Pending)
        {
            const auto* Table = Pending->Find(Path);
            return Table ? Table->Get() : nullptr;
        }
#endif
        const FString Object = PackageName(Path) + TEXT(".") + FPaths::GetCleanFilename(Path);
        return LoadObject<UDataTable>(nullptr, *Object);
    }

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
    // UE 可宽松转换数值并规范化行名。先按列检查，避免错字、超界 ID 被静默转换。
    static FString CheckCells(const FString& Text, const UScriptStruct* Type)
    {
        const FCsvParser Parser(Text);
        const auto& Rows = Parser.GetRows();
        if (Rows.Num() < 2 || Rows[0].IsEmpty() || FCString::Strcmp(Rows[0][0], TEXT("Name")))
            return TEXT("首列须为 Name 且至少需要一行数据");
        TMap<FString, FProperty*> Fields;
        for (TFieldIterator<FProperty> It(Type); It; ++It) Fields.Add(It->GetName(), *It);
        TArray<FProperty*> Columns;
        Columns.Add(nullptr);
        for (int32 I = 1; I < Rows[0].Num(); ++I)
        {
            FProperty* Field = nullptr;
            if (!Fields.RemoveAndCopyValue(Rows[0][I], Field))
                return FString::Printf(TEXT("第 %d 列 %s 未知或重复"), I + 1, Rows[0][I]);
            Columns.Add(Field);
        }
        if (!Fields.IsEmpty()) return TEXT("缺少列 ") + Fields.CreateConstIterator().Key();

        for (int32 I = 1; I < Rows.Num(); ++I)
        {
            const auto& Cells = Rows[I];
            if (Cells.Num() != Columns.Num()) return FString::Printf(TEXT("第 %d 行列数错误"), I + 1);
            for (int32 J = 0; J < Cells.Num(); ++J)
            {
                const FString Value(Cells[J]);
                if (Value.IsEmpty() && J > 0 && (Columns[J]->GetFName() == TEXT("Comment") ||
                    (Type == FGHShopRow::StaticStruct() && Columns[J]->GetFName() == GET_MEMBER_NAME_CHECKED(FGHShopRow, PlanetId)))) continue;
                bool Valid = !Value.IsEmpty() && Value == Value.TrimStartAndEnd();
                if (!J)
                    Valid &= Value.Len() < NAME_SIZE && !FName(*Value).IsNone() &&
                        DataTableUtils::MakeValidName(Value) == FName(*Value);
                else if (Columns[J]->IsA<FIntProperty>())
                {
                    int32 Number = 0;
                    Valid &= LexTryParseString(Number, *Value) && LexToString(Number) == Value;
                }
                else if (Columns[J]->IsA<FBoolProperty>())
                    Valid &= Value == TEXT("true") || Value == TEXT("false");
                else if (Columns[J]->IsA<FFloatProperty>())
                {
                    float Number = 0;
                    Valid &= Value.IsNumeric() && LexTryParseString(Number, *Value) && FMath::IsFinite(Number);
                }
                if (!Valid)
                    return FString::Printf(TEXT("第 %d 行 %s 列无效 [%s]"), I + 1, Rows[0][J], *Value);
            }
        }
        return {};
    }

    FString ParseCSV(const FString& Text, UScriptStruct* Type, UDataTable& Out)
    {
        if (FString Error = CheckCells(Text, Type); !Error.IsEmpty()) return Error;
        Out.RowStruct = Type;
        const TArray<FString> Errors = Out.CreateTableFromCSVString(Text);
        return FString::Join(Errors, TEXT(" / "));
    }

    FString ImportCSV(const FString& File, UScriptStruct* Type, UDataTable& Out)
    {
        FString Text;
        if (!FFileHelper::LoadFileToString(Text, *File)) return TEXT("未能读取 ") + File;
        FString Error = ParseCSV(Text, Type, Out);
        return Error.IsEmpty() ? FString() : File + TEXT(" ") + Error;
    }
#endif
}
