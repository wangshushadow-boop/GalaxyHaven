#include "Rewards/GHLootTable.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHCatalogLimits.h"
#include "Data/GHProgressionRows.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHMaterials.h"
#include "Misc/Crc.h"
#include <gametools/loot/draw.hpp>

uint32 FGHLootTable::TotalWeight() const
{
    if (Entries.Num() != Weights.Num()) return 0;
    const auto Result = gametools::loot::total_weight({Weights.GetData(), size_t(Weights.Num())});
    return Result.status == gametools::loot::LootStatus::Success ? Result.total : 0;
}

const FGHLootEntry* FGHLootTable::Draw(uint32 Ticket) const
{
    if (Entries.Num() != Weights.Num()) return nullptr;
    const auto Result = gametools::loot::select_entry({Weights.GetData(), size_t(Weights.Num())}, Ticket);
    return Result.status == gametools::loot::LootStatus::Success ? &Entries[int32(Result.index)] : nullptr;
}

void FGHLootTable::CaptureValues(const UWorld* World)
{
    const auto Materials = GH::Pack::MaterialEntries();
    uint32 TableHash = FCrc::MemCrc32(&Id, sizeof(Id));
    for (int32 I = 0; I < Entries.Num(); ++I)
    {
        const auto& Entry = Entries[I];
        if (Entry.WeightKey != EGHParam::Invalid) Weights[I] = uint32(GH::Debug::Read(World, Entry.WeightKey));
        const int32 ItemId = Materials.IsValidIndex(Entry.Material) ? int32(Materials[Entry.Material]) : INDEX_NONE;
        const int32 Fields[] = {ItemId, Entry.Amount, int32(Weights[I])};
        TableHash = FCrc::MemCrc32(Fields, sizeof(Fields), TableHash);
    }
    Version = FMath::Max(1, int32(TableHash & MAX_int32));
}

namespace GH::Rewards
{
    using P = EGHParam;

    static const TCHAR* ParseEntry(const FGHLootEntryRow& Row, FGHLootTable& Table, const UWorld* World)
    {
        auto& Entry = Table.Entries.AddDefaulted_GetRef();
        Entry.Material = Inventory::MaterialIndex(Row.Material);
        if (Entry.Material < 0 || Entry.Material >= Inventory::MaterialCount()) return TEXT("Material");
        const P Limit = Entry.Material == Inventory::Wood ? P::WoodLimit : P::MaterialLimit;
        if (Row.Amount <= 0 || Row.Amount > Inventory::DefaultLimit(Entry.Material) ||
            Row.Amount > Debug::Read(World, Limit)) return TEXT("Amount");
        Entry.Amount = Row.Amount;
        int32 Value;
        if (!Data::ParseInteger(Row.Weight, 0, int32(Debug::Def(P::LootOne).Max), Value))
        {
            const auto* Def = Debug::Find(Row.Weight);
            if (!Def || (Def->Id != P::LootOne && Def->Id != P::LootTwo && Def->Id != P::LootThree))
                return TEXT("Weight");
            Entry.WeightKey = Def->Id;
            Value = int32(Debug::Read(World, Def->Id));
        }
        Table.Weights.Add(uint32(Value));
        return nullptr;
    }

    static FString EntryError(const FGHLootEntryRow& Row, const TCHAR* Field)
    {
        return FString::Printf(TEXT("World/LootEntries.csv TableId=%d SortOrder=%d 字段 %s 无效"),
            Row.TableId, Row.SortOrder, Field);
    }

    // 同一张表可以只绑定部分权重。全局三项之和为正时，仍须逐表排除全零候选。
    static bool ValidWeights(TConstArrayView<FGHLootTable> Tables, TFunctionRef<double(EGHParam)> ReadWeight)
    {
        for (const auto& Table : Tables)
        {
            if (Table.Entries.Num() != Table.Weights.Num()) return false;
            bool bPositive = false;
            for (int32 I = 0; I < Table.Entries.Num(); ++I)
            {
                const P Key = Table.Entries[I].WeightKey;
                if (Key == P::Invalid ? Table.Weights[I] > 0 : ReadWeight(Key) > 0)
                {
                    bPositive = true;
                    break;
                }
            }
            if (!bPositive) return false;
        }
        return true;
    }

    static FString TableError(int32 Id, const TCHAR* Field)
    {
        return FString::Printf(TEXT("World/LootTables.csv Id=%d 字段 %s 无效"), Id, Field);
    }

    FString BuildCatalog(const FLootRows& Rows, FGHLootCatalog& Out, const UWorld* World)
    {
        if (auto Error = Data::CheckRows(TEXT("World/LootTables"), Rows.Tables.Num(), Data::LootTables); !Error.IsEmpty())
            return Error;
        FGHLootCatalog Candidate;
        // 抽样票号依赖明细顺序。只按同表内的唯一正序号分配，不能依赖 DataTable 的遍历顺序。
        TMap<int32, TArray<const FGHLootEntryRow*>> Grouped;
        for (const auto& Row : Rows.Tables)
        {
            if (Row.Id <= 0) return TableError(Row.Id, TEXT("Id"));
            if (Grouped.Contains(Row.Id)) return TableError(Row.Id, TEXT("Id 重复"));
            Grouped.Add(Row.Id);
        }
        for (const auto& Row : Rows.Entries)
        {
            auto* Group = Grouped.Find(Row.TableId);
            if (!Group) return EntryError(Row, TEXT("TableId"));
            if (Group->Num() >= Data::LootEntriesPerTable)
                return Data::CheckRows(*FString::Printf(TEXT("World/LootEntries TableId=%d"), Row.TableId),
                    Group->Num() + 1, Data::LootEntriesPerTable);
            Group->Add(&Row);
        }
        for (auto& Group : Grouped)
        {
            auto& Table = Candidate.Tables.AddDefaulted_GetRef();
            Table.Id = Group.Key;
            if (Group.Value.IsEmpty()) return TableError(Table.Id, TEXT("Entries"));
            Group.Value.Sort([](const FGHLootEntryRow& A, const FGHLootEntryRow& B){ return A.SortOrder < B.SortOrder; });
            int32 Last = 0;
            for (const auto* Entry : Group.Value)
            {
                if (Entry->SortOrder <= Last) return EntryError(*Entry, TEXT("SortOrder"));
                Last = Entry->SortOrder;
                if (const TCHAR* Reason = ParseEntry(*Entry, Table, World))
                    return EntryError(*Entry, Reason);
            }
            if (!Table.TotalWeight()) return TableError(Table.Id, TEXT("TotalWeight"));
        }
        Candidate.Tables.Sort([](const auto& A, const auto& B){ return A.Id < B.Id; });
        if (!Candidate.CaptureValues(World)) return TEXT("World/LootTables.csv 缺少有效掉落表");
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHLootCatalog& Out, const UWorld* World)
    {
        Data::EWorldFixture Fixture;
        if (auto Error = Data::SelectWorldFixture(Fixture); !Error.IsEmpty()) return Error;
        FLootRows Rows;
        if (auto Error = Rows.Read(Fixture); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Out, World);
    }
}

const FGHLootTable* FGHLootCatalog::Find(int32 Id) const
{
    return Tables.FindByPredicate([Id](const auto& Table){ return Table.Id == Id; });
}

bool FGHLootCatalog::AllowsWeights(TConstArrayView<double> Values) const
{
    return GH::Rewards::ValidWeights(Tables, [Values](EGHParam Key)
    {
        return Values.IsValidIndex(uint16(Key)) ? Values[uint16(Key)] : 0.;
    });
}

bool FGHLootCatalog::CaptureValues(const UWorld* World)
{
    // 先核对所有表，再改权重。拒绝时旧表和旧版本同时保持有效。
    const auto Read = [World](EGHParam Key){ return GH::Debug::Read(World, Key); };
    if (Tables.IsEmpty() || !GH::Rewards::ValidWeights(Tables, Read)) return false;
    uint32 Hash = 0;
    for (auto& Table : Tables)
    {
        Table.CaptureValues(World);
        Hash = FCrc::MemCrc32(&Table.Version, sizeof(Table.Version), Hash);
    }
    const int32 Previous = Version;
    Version = FMath::Max(1, int32(Hash & MAX_int32));
    return Version != Previous;
}
