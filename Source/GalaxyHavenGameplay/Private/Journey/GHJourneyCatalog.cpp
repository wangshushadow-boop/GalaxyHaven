#include "Journey/GHJourneyCatalog.h"
#include "Building/GHWallCatalog.h"
#include "Data/GHDataTables.h"
#include "Data/GHJourneyRows.h"
#include "Data/GHCatalogLimits.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourneyRules.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"

int32 FGHJourneyNumber::Get(const UWorld* World) const
{
    return Parameter < uint16(EGHParam::Count) ? int32(GH::Debug::Read(World, EGHParam(Parameter))) : Constant;
}

void FGHJourneyCatalog::CaptureValues(const UWorld* World)
{
    // 参数和版本来自同一份权威快照。无调试权限的客户端也能按这份报价提交。
    const auto* Store = World->GetSubsystem<UGHDebugTuning>();
    TradeRevision = Store ? Store->Revision(EGHParam::BuyMetalPrice) : 0;
    RecipeRevision = Store ? Store->Revision(EGHParam::OrderWood) : 0;
    for (auto& Entry : Entries)
    {
        Entry.Quantity.Constant = Entry.Quantity.Get(World);
        Entry.UnitPrice.Constant = Entry.UnitPrice.Get(World);
        Entry.DurationMs.Constant = Entry.DurationMs.Get(World);
        for (auto& Input : Entry.Inputs) Input.Quantity.Constant = Input.Quantity.Get(World);
    }
}

const FGHJourneyDefinition* FGHJourneyCatalog::Find(int32 Id) const
{
    return Id > 0 ? Entries.FindByPredicate([Id](const FGHJourneyDefinition& Entry){ return Entry.Id == Id; }) : nullptr;
}

namespace GH::Journey
{
    namespace Catalog
    {
        using namespace GH::Inventory;
        using P = EGHParam;
        using K = EGHJourneyKind;

        static bool Integer(const FString& Text, int32 Minimum, int32 Maximum, int32& Out)
        {
            if (Text.IsEmpty()) return false;
            int64 Value = 0;
            for (const TCHAR Digit : Text)
            {
                if (Digit < '0' || Digit > '9') return false;
                Value = Value * 10 + Digit - '0';
                if (Value > Maximum) return false;
            }
            Out = int32(Value);
            return Value >= Minimum;
        }

        // 按字段限定可用键。专服保存校验过的索引，报价时无需解析文本。
        static bool Number(const FString& Text, FGHJourneyNumber& Out, int32 Maximum,
                           std::initializer_list<P> Allowed, int32 Minimum = 1)
        {
            if (Integer(Text, Minimum, Maximum, Out.Constant)) return true;
            for (P Id : Allowed)
            {
                const auto& Def = Debug::Def(Id);
                if (Text.Equals(Def.Key, ESearchCase::CaseSensitive) && Def.Integer &&
                    Def.Min >= Minimum && Def.Max <= Maximum)
                {
                    Out.Parameter = uint16(Id);
                    return true;
                }
            }
            return false;
        }

        static const TCHAR* Parse(const FGHShopRow& Row, FGHJourneyDefinition& Entry)
        {
            if (Row.Kind == TEXT("Sell")) Entry.Kind = K::Sell;
            else if (Row.Kind == TEXT("Buy")) Entry.Kind = K::Buy;
            else return TEXT("Kind");
            if (Row.Station != TEXT("Camp")) return TEXT("Station");
            Entry.Item = MaterialIndex(Row.Item);
            if (Entry.Item >= ResourceCount) return TEXT("Item");
            const bool Sell = Entry.Kind == K::Sell;
            if (Sell ? !Number(Row.Quantity, Entry.Quantity, 2048, {P::SellMetalCount, P::SellWoodCount})
                     : !Number(Row.Quantity, Entry.Quantity, 2048, {})) return TEXT("Quantity");
            if (Sell ? !Number(Row.UnitPrice, Entry.UnitPrice, 100000, {P::SellMetalPrice, P::SellWoodPrice})
                     : !Number(Row.UnitPrice, Entry.UnitPrice, 100000, {P::BuyBrickPrice, P::BuyMetalPrice}))
                return TEXT("UnitPrice");
            return nullptr;
        }

        static const TCHAR* Parse(const FGHRecipeRow& Row, FGHJourneyDefinition& Entry)
        {
            if (Row.Kind == TEXT("Work")) Entry.Kind = K::Work;
            else if (Row.Kind == TEXT("Craft")) Entry.Kind = K::Craft;
            else return TEXT("Kind");
            const bool Work = Entry.Kind == K::Work;
            if (Work)
            {
                if (Row.Station != TEXT("Mill") && !Integer(Row.Station, 1, MAX_int32, Entry.FacilityId))
                    return TEXT("Station");
            }
            else if (Row.Station != TEXT("Portable")) return TEXT("Station");
            Entry.Item = MaterialIndex(Row.Product);
            if (Work ? Entry.Item >= ResourceCount : Row.Product != TEXT("SurveyPack")) return TEXT("Product");
            if (Work && Entry.Item == Plank ? !Number(Row.Quantity, Entry.Quantity, 2048, {P::OrderPlanks})
                                            : !Integer(Row.Quantity, 1, Work ? 2048 : 1, Entry.Quantity.Constant))
                return TEXT("Quantity");
            if (Work ? !Number(Row.DurationMs, Entry.DurationMs, 600000, {P::OrderDurationMs}, 10)
                     : Row.DurationMs != TEXT("-")) return TEXT("DurationMs");
            return nullptr;
        }

        static const TCHAR* Parse(const FGHFacilityRow& Row, FGHJourneyDefinition& Entry)
        {
            if (Row.Station != TEXT("Foundation")) return TEXT("Station");
            if (Row.Behavior != TEXT("Mill")) return TEXT("Behavior");
            Entry.Kind = K::Facility;
            Entry.Item = ResourceCount;
            Entry.Quantity.Constant = 1;
            return nullptr;
        }

        static const TCHAR* AddInput(const FGHMaterialCostRow& Row, FGHJourneyDefinition& Entry)
        {
            const uint8 Index = MaterialIndex(Row.Material);
            if (Index >= ResourceCount) return TEXT("Material 未知");
            if (Entry.Inputs.ContainsByPredicate([Index](const auto& Input){ return Input.Item == Index; }))
                return TEXT("Material 重复");
            auto& Input = Entry.Inputs.AddDefaulted_GetRef();
            Input.Item = Index;
            P Key = P::Count;
            if (Entry.Kind == K::Work && Index == Wood) Key = P::OrderWood;
            if (Entry.Kind == K::Facility && Index == Wood) Key = P::MillWood;
            if (Entry.Kind == K::Craft && Index == Plank) Key = P::GearPlank;
            if (Entry.Kind == K::Craft && Index == Metal) Key = P::GearMetal;
            if (Key == P::Count ? !Integer(Row.Quantity, 1, 2048, Input.Quantity.Constant)
                                : !Number(Row.Quantity, Input.Quantity, 2048, {Key})) return TEXT("Quantity");
            return nullptr;
        }

        // 对已排序的生效条目和调参绑定求版本。行名、源文件顺序、F10 本局报价均不参与。
        static int32 Version(const TArray<FGHJourneyDefinition>& Entries)
        {
            uint32 Hash = 0;
            const auto Add = [&Hash](int32 Value) { Hash = FCrc::MemCrc32(&Value, sizeof(Value), Hash); };
            const auto AddNumber = [&Add](const FGHJourneyNumber& Value)
            {
                Add(Value.Constant);
                Add(Value.Parameter);
            };
            for (const auto& Entry : Entries)
            {
                Add(Entry.Id);
                Add(Entry.SortOrder);
                Add(int32(Entry.Kind));
                Add(Entry.FacilityId);
                Add(Entry.Item);
                Add(Entry.Label.Len());
                Hash = FCrc::StrCrc32(*Entry.Label, Hash);
                AddNumber(Entry.Quantity);
                AddNumber(Entry.UnitPrice);
                AddNumber(Entry.DurationMs);
                Add(Entry.Inputs.Num());
                for (const auto& Input : Entry.Inputs)
                {
                    Add(Input.Item);
                    AddNumber(Input.Quantity);
                }
            }
            return FMath::Max(1, int32(Hash & MAX_int32));
        }
    }

    FString BuildCatalog(const FCatalogRows& Rows, FGHJourneyCatalog& Out)
    {
        using K = EGHJourneyKind;
        const int32 Count = Rows.Shops.Num() + Rows.Recipes.Num() + Rows.Facilities.Num();
        if (!Count) return TEXT("Shops、Recipes 和 Facilities 不能为空");
        FGHJourneyCatalog Candidate;
        TMap<int32, int32> Source;
        TSet<int32> Disabled;
        const auto AddRows = [&](const auto& Lines, const TCHAR* Table) -> FString
        {
            for (const auto& Row : Lines)
            {
                auto& Entry = Candidate.Entries.AddDefaulted_GetRef();
                Entry.Id = Row.Id;
                Entry.SortOrder = Row.SortOrder;
                Entry.Label = Row.Label;
                const TCHAR* Error = nullptr;
                if (Entry.Id <= 0 || Source.Contains(Entry.Id)) Error = TEXT("Id 非正或重复");
                else if (Entry.SortOrder < 0) Error = TEXT("SortOrder");
                else if (Row.Enabled != TEXT("On") && Row.Enabled != TEXT("Off")) Error = TEXT("Enabled");
                else if (Entry.Label.TrimStartAndEnd().IsEmpty() || Entry.Label.Len() > 32) Error = TEXT("Label");
                else Error = Catalog::Parse(Row, Entry);
                if (Error) return FString::Printf(TEXT("%s Id=%d 字段 %s 无效"), Table, Entry.Id, Error);
                Source.Add(Entry.Id, Candidate.Entries.Num() - 1);
                if (Row.Enabled == TEXT("Off")) Disabled.Add(Entry.Id);
            }
            return {};
        };
        if (auto Error = AddRows(Rows.Shops, TEXT("Shops")); !Error.IsEmpty()) return Error;
        if (auto Error = AddRows(Rows.Recipes, TEXT("Recipes")); !Error.IsEmpty()) return Error;
        if (auto Error = AddRows(Rows.Facilities, TEXT("Facilities")); !Error.IsEmpty()) return Error;

        const auto AddCosts = [&](const TArray<FGHMaterialCostRow>& Costs, bool bFacilities) -> FString
        {
            for (const auto& Cost : Costs)
            {
                const int32* Index = Source.Find(Cost.OwnerId);
                auto* Entry = Index ? &Candidate.Entries[*Index] : nullptr;
                const bool Match = Entry && (bFacilities ? Entry->Kind == K::Facility :
                    Entry->Kind == K::Work || Entry->Kind == K::Craft);
                const TCHAR* Error = Match ? Catalog::AddInput(Cost, *Entry) : TEXT("OwnerId 未定义或指向错误主表");
                if (Error)
                    return FString::Printf(TEXT("%s OwnerId=%d Material=%s 字段 %s 无效"),
                        bFacilities ? TEXT("FacilityCosts") : TEXT("RecipeInputs"), Cost.OwnerId, *Cost.Material, Error);
            }
            return {};
        };
        if (auto Error = AddCosts(Rows.RecipeInputs, false); !Error.IsEmpty()) return Error;
        if (auto Error = AddCosts(Rows.FacilityCosts, true); !Error.IsEmpty()) return Error;
        for (auto& Entry : Candidate.Entries)
        {
            if (Entry.Inputs.IsEmpty() && Entry.Kind != K::Buy && Entry.Kind != K::Sell)
                return FString::Printf(TEXT("%s OwnerId=%d 缺少材料"),
                    Entry.Kind == K::Facility ? TEXT("FacilityCosts") : TEXT("RecipeInputs"), Entry.Id);
            Entry.Inputs.Sort([](const auto& L, const auto& R){ return L.Item < R.Item; });

            // 主表、投入、设施引用全部到齐后，再核对固定编号与专用工位。
            using A = EGHAction;
            if (Entry.FacilityId && (!ResolveDefinition(A::BuildMill, Entry.FacilityId, Candidate) ||
                (!Disabled.Contains(Entry.Id) && Disabled.Contains(Entry.FacilityId))))
                return FString::Printf(TEXT("Recipes Id=%d 字段 Station=%d 设施无效或已停用"), Entry.Id, Entry.FacilityId);
            for (A Action : {A::SellMetal, A::SellWood, A::BuyBrick, A::BuyMetal, A::Start, A::Craft, A::BuildMill})
                if (Entry.Id == DefaultId(Action) && !ResolveDefinition(Action, Entry.Id, Candidate))
                    return FString::Printf(TEXT("Shops/Recipes/Facilities Id=%d 字段 Kind/Item 与固定编号不符"), Entry.Id);
        }
        // 导入时连停用行也检查。数量键必须按本次 CSV 基线解析，不能取到上次发布的值。
        if (auto Error = CheckQuantities(Candidate, Data::ParameterDefaults()); !Error.IsEmpty()) return Error;
        Candidate.Entries.RemoveAll([&Disabled](const auto& Entry){ return Disabled.Contains(Entry.Id); });
        if (auto Error = Data::CheckRows(TEXT("Shops、Recipes、Facilities 启用总数"), Candidate.Entries.Num()); !Error.IsEmpty())
            return Error;
        Candidate.Entries.Sort([](const FGHJourneyDefinition& A, const FGHJourneyDefinition& B)
        {
            return A.SortOrder != B.SortOrder ? A.SortOrder < B.SortOrder : A.Id < B.Id;
        });
        Candidate.Version = Catalog::Version(Candidate.Entries);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString FCatalogRows::Read()
    {
        if (auto Error = Data::Read(TEXT("Economy/Shops"), Shops); !Error.IsEmpty()) return Error;
        if (auto Error = Data::Read(TEXT("Economy/Recipes"), Recipes); !Error.IsEmpty()) return Error;
        if (auto Error = Data::Read(TEXT("Economy/RecipeInputs"), RecipeInputs); !Error.IsEmpty()) return Error;
        if (auto Error = Data::Read(TEXT("Building/Facilities"), Facilities); !Error.IsEmpty()) return Error;
        if (auto Error = Data::Read(TEXT("Building/FacilityCosts"), FacilityCosts); !Error.IsEmpty()) return Error;
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHJourneyCatalogTest")))
        {
            if (auto Error = Data::AppendFixture(TEXT("JourneyCatalog/Shops"), Shops); !Error.IsEmpty()) return Error;
            if (auto Error = Data::AppendFixture(TEXT("JourneyCatalog/Recipes"), Recipes); !Error.IsEmpty()) return Error;
            if (auto Error = Data::AppendFixture(TEXT("JourneyCatalog/RecipeInputs"), RecipeInputs); !Error.IsEmpty()) return Error;
            if (FParse::Param(FCommandLine::Get(), TEXT("GHExpandedCatalog")))
            {
                // 在既有商品和联机验证的木板商品之间插入四页，客户端只依赖复制的目录。
                const auto* Source = Shops.FindByPredicate([](const FGHShopRow& Row) { return Row.Id == 1091; });
                if (!Source) return TEXT("扩容测试缺少商品 1091");
                FGHShopRow Extra = *Source;
                Extra.SortOrder = 45;
                for (int32 I = 0; I < 64; ++I)
                {
                    Extra.Id = 91000 + I;
                    Extra.Label = FString::Printf(TEXT("扩容商品 %d"), I + 1);
                    Shops.Add(Extra);
                }
            }
        }
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHFacilityVariantTest")))
        {
            if (auto Error = Data::AppendFixture(TEXT("FacilityVariant/Facilities"), Facilities); !Error.IsEmpty()) return Error;
            if (auto Error = Data::AppendFixture(TEXT("FacilityVariant/FacilityCosts"), FacilityCosts); !Error.IsEmpty()) return Error;
            if (auto Error = Data::AppendFixture(TEXT("FacilityVariant/Recipes"), Recipes); !Error.IsEmpty()) return Error;
            if (auto Error = Data::AppendFixture(TEXT("FacilityVariant/RecipeInputs"), RecipeInputs); !Error.IsEmpty()) return Error;
        }
#endif
        return {};
    }

    FString LoadCatalog(FGHJourneyCatalog& Out)
    {
        FCatalogRows Rows;
        if (auto Error = Rows.Read(); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Out);
    }
}

namespace GH::Data
{
    void RegisterJourney(FRegistry& Registry)
    {
        Registry.Add<FGHShopRow>(TEXT("Economy/Shops"));
        Registry.Add<FGHRecipeRow>(TEXT("Economy/Recipes"));
        Registry.Add<FGHMaterialCostRow>(TEXT("Economy/RecipeInputs"));
        Registry.Add<FGHFacilityRow>(TEXT("Building/Facilities"));
        Registry.Add<FGHMaterialCostRow>(TEXT("Building/FacilityCosts"));
        Registry.Add<FGHWallRow>(TEXT("Building/Walls"));
        Registry.Add<FGHWallMaterialRow>(TEXT("Building/WallMaterials"));
        Registry.Add<FGHMaterialCostRow>(TEXT("Building/WallCosts"));
    }

    FString ValidateJourney()
    {
        FGHJourneyCatalog JourneyCatalog;
        if (auto Error = Journey::LoadCatalog(JourneyCatalog); !Error.IsEmpty()) return Error;
        FGHWallCatalog WallCatalog;
        return Building::LoadWallCatalog(WallCatalog, nullptr);
    }
}
