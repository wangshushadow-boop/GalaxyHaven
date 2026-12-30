#include "Data/GHOfferCatalog.h"
#include "Data/GHDataTables.h"
#include "Data/GHJourneyRows.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHCatalogLimits.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHMaterials.h"
#include "Planet/GHPlanetCatalog.h"
#include "Data/GHOfferRules.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"

int32 FGHOfferNumber::Get(const UWorld* World) const
{
    return GH::Debug::Valid(EGHParam(Parameter)) ? int32(GH::Debug::Read(World, EGHParam(Parameter))) : Constant;
}

uint8 FGHOffer::Material() const
{
    if (ProductId < 0 || ProductId > MAX_uint8) return GH::Inventory::ResourceCount;
    return GH::Pack::MaterialIndex(GH::Pack::EEntry(ProductId));
}

const GH::Pack::FItemDefinition* FGHOffer::EquipmentProduct() const
{
    if (Kind != EGHOfferKind::Craft || ProductId < 0 || ProductId > MAX_uint8) return nullptr;
    const auto* Item = GH::Pack::FindItem(GH::Pack::EEntry(ProductId));
    return Item && !Item->bStackable && Item->IsWearable() ? Item : nullptr;
}

bool FGHOffers::CanProcessAtCamp(uint8 Material) const
{
    // 停用配方不进入目录。只有公共工单不要求私人设施，解析时已排除工单的前置委托。
    return Recipes.Entries.ContainsByPredicate([Material](const FGHOffer& Recipe)
    {
        return Recipe.Kind == EGHOfferKind::Work && !Recipe.FacilityId && Recipe.Material() == Material;
    });
}

bool FGHOffers::CaptureValues(const UWorld* World, bool bOnlyChanged)
{
    bool bChanged = false;
    const auto Refresh = [&](FGHOfferCatalog& Catalog, EGHAction Action)
    {
        if (!Catalog.Version) return;
        const int32 Revision = GH::Offers::TuningRevision(World, Action);
        if (bOnlyChanged && Catalog.Revision == Revision) return;
        Catalog.CaptureValues(World, Revision);
        bChanged = true;
    };
    Refresh(Shops, EGHAction::Trade);
    Refresh(Recipes, EGHAction::StartRecipe);
    Refresh(Facilities, EGHAction::BuildMill);
    return bChanged;
}

void FGHOfferCatalog::CaptureValues(const UWorld* World, int32 NewRevision)
{
    Revision = NewRevision;
    for (auto& Entry : Entries)
    {
        Entry.Quantity.Constant = Entry.Quantity.Get(World);
        Entry.UnitPrice.Constant = Entry.UnitPrice.Get(World);
        Entry.DurationMs.Constant = Entry.DurationMs.Get(World);
        for (auto& Input : Entry.Inputs) Input.Quantity.Constant = Input.Quantity.Get(World);
    }
}

const FGHOffer* FGHOfferCatalog::Find(int32 Id) const
{
    return Id > 0 ? Entries.FindByPredicate([Id](const FGHOffer& Entry){ return Entry.Id == Id; }) : nullptr;
}

namespace GH::Offers
{
    namespace Catalog
    {
        using namespace GH::Inventory;
        using F = EGHOfferField;
        using K = EGHOfferKind;

        // 常量直接使用。调参键在注册表声明用途和材料，数字编号与名称先统一成同一材料。
        static bool Number(const FString& Text, FGHOfferNumber& Out, F Field, uint8 Material)
        {
            const auto Range = NumberRange(Field);
            if (Data::ParseInteger(Text, Range.Min, Range.Max, Out.Constant)) return true;
            const auto* Def = Debug::Find(Text);
            if (!Def || Def->Field != Field || !Def->Material || MaterialIndex(Def->Material) != Material) return false;
            Out.Parameter = uint16(Def->Id);
            return true;
        }

        static bool ResolveProduct(const FString& Key, FGHOffer& Entry)
        {
            const auto* Product = Pack::FindItem(Key);
            if (!Product) return false;
            Entry.ProductId = int32(Product->Entry);
            if (Entry.Kind == K::Craft) return !Product->bStackable && Product->IsWearable();
            return Product->bStackable && Entry.Material() < MaterialCount();
        }

        static const TCHAR* Parse(const FGHShopRow& Row, FGHOffer& Entry)
        {
            if (Row.Kind == TEXT("Sell")) Entry.Kind = K::Sell;
            else if (Row.Kind == TEXT("Buy")) Entry.Kind = K::Buy;
            else return TEXT("Kind");
            if (Row.Station != TEXT("Camp")) return TEXT("Station");
            if (!Row.PlanetId.IsEmpty() && !GetDefault<UGHPlanetCatalog>()->Find(Row.PlanetId)) return TEXT("PlanetId");
            Entry.PlanetId = Row.PlanetId;
            if (!ResolveProduct(Row.Item, Entry)) return TEXT("Item");
            const bool Sell = Entry.Kind == K::Sell;
            if (!Number(Row.Quantity, Entry.Quantity, Sell ? F::SellQuantity : F::BuyQuantity, Entry.Material()))
                return TEXT("Quantity");
            if (!Number(Row.UnitPrice, Entry.UnitPrice, Sell ? F::SellPrice : F::BuyPrice, Entry.Material()))
                return TEXT("UnitPrice");
            return nullptr;
        }

        static const TCHAR* Parse(const FGHRecipeRow& Row, FGHOffer& Entry)
        {
            if (Row.Kind == TEXT("Work")) Entry.Kind = K::Work;
            else if (Row.Kind == TEXT("Craft")) Entry.Kind = K::Craft;
            else return TEXT("Kind");
            const bool Work = Entry.Kind == K::Work;
            if (Row.RequiredQuest < 0 || (Work && Row.RequiredQuest)) return TEXT("RequiredQuest");
            Entry.RequiredQuest = Row.RequiredQuest;
            if (Work)
            {
                if (Row.Station != TEXT("Mill") && !Data::ParseInteger(Row.Station, 1, MAX_int32, Entry.FacilityId))
                    return TEXT("Station");
            }
            else if (Row.Station != TEXT("Portable")) return TEXT("Station");
            if (!ResolveProduct(Row.Product, Entry)) return TEXT("Product");
            if (Work ? !Number(Row.Quantity, Entry.Quantity, F::WorkOutput, Entry.Material())
                     : !Data::ParseInteger(Row.Quantity, 1, 1, Entry.Quantity.Constant)) return TEXT("Quantity");
            if (Work ? !Number(Row.DurationMs, Entry.DurationMs, F::WorkDuration, Entry.Material())
                     : Row.DurationMs != TEXT("-")) return TEXT("DurationMs");
            return nullptr;
        }

        static const TCHAR* Parse(const FGHFacilityRow& Row, FGHOffer& Entry)
        {
            if (Row.Station != TEXT("Foundation")) return TEXT("Station");
            if (Row.Behavior != TEXT("Mill")) return TEXT("Behavior");
            Entry.Kind = K::Facility;
            Entry.Quantity.Constant = 1;
            return nullptr;
        }

        static const TCHAR* AddInput(const FGHMaterialCostRow& Row, FGHOffer& Entry)
        {
            const uint8 Index = MaterialIndex(Row.Material);
            if (Index >= MaterialCount()) return TEXT("Material 未知");
            if (Entry.Inputs.ContainsByPredicate([Index](const auto& Input){ return Input.Item == Index; }))
                return TEXT("Material 重复");
            auto& Input = Entry.Inputs.AddDefaulted_GetRef();
            Input.Item = Index;
            const F Field = Entry.Kind == K::Work ? F::WorkInput :
                Entry.Kind == K::Craft ? F::CraftInput : F::FacilityInput;
            return Number(Row.Quantity, Input.Quantity, Field, Index) ? nullptr : TEXT("Quantity");
        }

        // 基础商品、配方和锯木厂的编号约定只在加载目录时检查。
        static bool ValidFixedEntry(const FGHOffer& Entry)
        {
            if (Entry.Id >= 1001 && Entry.Id <= 1004 && !Entry.IsTrade()) return true;
            if ((Entry.Id == 2001 || Entry.Id == 2002) && Entry.Kind != K::Work && Entry.Kind != K::Craft) return true;
            switch (Entry.Id)
            {
            case 1001: return Entry.Kind == K::Sell && Entry.Material() == Metal;
            case 1002: return Entry.Kind == K::Sell && Entry.Material() == Wood;
            case 1003: return Entry.Kind == K::Buy && Entry.Material() == Brick;
            case 1004: return Entry.Kind == K::Buy && Entry.Material() == Metal;
            case 2001: return Entry.Kind == K::Work && !Entry.FacilityId && Entry.Material() == Plank &&
                Entry.Inputs.Num() == 1 && Entry.Inputs[0].Item == Wood;
            case 2002: return Entry.Kind == K::Craft;
            default: return true;
            }
        }

        // 对已排序的生效条目和调参绑定求版本。行名、源文件顺序、F10 本局报价均不参与。
        static int32 Version(const TArray<FGHOffer>& Entries)
        {
            const auto Materials = Pack::MaterialEntries();
            uint32 Hash = 0;
            const auto Add = [&Hash](int32 Value) { Hash = FCrc::MemCrc32(&Value, sizeof(Value), Hash); };
            const auto AddNumber = [&Add](const FGHOfferNumber& Value)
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
                Add(Entry.ProductId);
                if (Entry.Kind == K::Craft) Add(Entry.RequiredQuest);
                Add(Entry.Label.Len());
                Hash = FCrc::StrCrc32(*Entry.Label, Hash);
                if (Entry.IsTrade()) Hash = FCrc::StrCrc32(*Entry.PlanetId, Hash);
                AddNumber(Entry.Quantity);
                AddNumber(Entry.UnitPrice);
                AddNumber(Entry.DurationMs);
                Add(Entry.Inputs.Num());
                for (const auto& Input : Entry.Inputs)
                {
                    Add(int32(Materials[Input.Item]));
                    AddNumber(Input.Quantity);
                }
            }
            return FMath::Max(1, int32(Hash & MAX_int32));
        }
    }

    template<typename TRow>
    static FString BuildTable(const TArray<TRow>& Lines, const TCHAR* Table,
        const TArray<FGHMaterialCostRow>& Costs, const TCHAR* CostTable, FGHOfferCatalog& Out,
        const FGHOfferCatalog* Stations = nullptr, const TSet<int32>* DisabledStations = nullptr)
    {
        FGHOfferCatalog Candidate;
        TMap<int32, int32> Source;
        TSet<int32> Disabled;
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
        for (const auto& Cost : Costs)
        {
            const int32* Index = Source.Find(Cost.OwnerId);
            auto* Entry = Index ? &Candidate.Entries[*Index] : nullptr;
            const TCHAR* Error = Entry ? Catalog::AddInput(Cost, *Entry) : TEXT("OwnerId 未定义或指向错误主表");
            if (Error)
                return FString::Printf(TEXT("%s OwnerId=%d Material=%s 字段 %s 无效"),
                    CostTable, Cost.OwnerId, *Cost.Material, Error);
        }
        for (auto& Entry : Candidate.Entries)
        {
            if (Entry.Inputs.IsEmpty() && !Entry.IsTrade())
                return FString::Printf(TEXT("%s OwnerId=%d 缺少材料"), CostTable, Entry.Id);
            Entry.Inputs.Sort([](const auto& L, const auto& R){ return L.Item < R.Item; });

            if (Entry.FacilityId && (!Stations || (!Stations->Find(Entry.FacilityId) &&
                !(Disabled.Contains(Entry.Id) && DisabledStations && DisabledStations->Contains(Entry.FacilityId)))))
                return FString::Printf(TEXT("Recipes Id=%d 字段 Station=%d 设施无效或已停用"), Entry.Id, Entry.FacilityId);
            if (!Catalog::ValidFixedEntry(Entry))
                return FString::Printf(TEXT("%s Id=%d 字段 Kind/Item 与固定编号不符"), Table, Entry.Id);
        }
        // 导入时连停用行也检查。数量键必须按本次 CSV 基线解析，不能取到上次发布的值。
        if (auto Error = CheckQuantities(Candidate, Data::ParameterDefaults()); !Error.IsEmpty()) return Error;
        Candidate.Entries.RemoveAll([&Disabled](const auto& Entry){ return Disabled.Contains(Entry.Id); });
        if (auto Error = Data::CheckRows(Table, Candidate.Entries.Num()); !Error.IsEmpty())
            return Error;
        Candidate.Entries.Sort([](const FGHOffer& A, const FGHOffer& B)
        {
            return A.SortOrder != B.SortOrder ? A.SortOrder < B.SortOrder : A.Id < B.Id;
        });
        Candidate.Version = Catalog::Version(Candidate.Entries);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString BuildCatalog(const FCatalogRows& Rows, FGHOffers& Published)
    {
        if (Rows.Shops.IsEmpty() && Rows.Recipes.IsEmpty() && Rows.Facilities.IsEmpty() &&
            Rows.ShopError.IsEmpty() && Rows.RecipeError.IsEmpty() && Rows.FacilityError.IsEmpty())
            return TEXT("Shops、Recipes 和 Facilities 不能为空");
        // 各域可以独立更新，但新旧条目组合也必须通过整条生产链的收支检查。
        FGHOffers Out = Published;
        const FString Shops = Rows.ShopError.IsEmpty() ?
            BuildTable(Rows.Shops, TEXT("Shops"), {}, nullptr, Out.Shops) : Rows.ShopError;
        FGHOfferCatalog Stations;
        const FString Facilities = Rows.FacilityError.IsEmpty() ?
            BuildTable(Rows.Facilities, TEXT("Facilities"), Rows.FacilityCosts, TEXT("FacilityCosts"), Stations)
            : Rows.FacilityError;
        TSet<int32> Disabled;
        for (const auto& Row : Rows.Facilities)
            if (Row.Enabled == TEXT("Off")) Disabled.Add(Row.Id);
        const FString Recipes = Rows.RecipeError.IsEmpty() ?
            BuildTable(Rows.Recipes, TEXT("Recipes"), Rows.RecipeInputs, TEXT("RecipeInputs"), Out.Recipes,
                Facilities.IsEmpty() ? &Stations : nullptr, &Disabled) : Rows.RecipeError;
        // 若旧配方因错误而保留，不能同时撤下它引用的工位。
        if (Facilities.IsEmpty() && !Out.Recipes.Entries.ContainsByPredicate([&Stations](const FGHOffer& Entry)
            { return Entry.FacilityId && !Stations.Find(Entry.FacilityId); }))
            Out.Facilities = MoveTemp(Stations);
        const FMarket Market[] = {{&Out, Data::ParameterDefaults()}};
        if (auto Error = CheckEconomy(Market); !Error.IsEmpty()) return Error;
        Published = MoveTemp(Out);
        return Shops + Facilities + Recipes;
    }

    FString FCatalogRows::Read()
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (Data::UseItemFixture())
        {
            ShopError = Data::ReadFixture(TEXT("ItemVariant/Shops"), Shops);
            RecipeError = Data::ReadFixture(TEXT("ItemVariant/Recipes"), Recipes);
            RecipeError += Data::ReadFixture(TEXT("ItemVariant/RecipeInputs"), RecipeInputs);
            FacilityError = Data::ReadFixture(TEXT("ItemVariant/Facilities"), Facilities);
            FacilityError += Data::ReadFixture(TEXT("ItemVariant/FacilityCosts"), FacilityCosts);
            return ShopError + FacilityError + RecipeError;
        }
#endif
        ShopError = Data::Read(TEXT("Economy/Shops"), Shops);
        RecipeError = Data::Read(TEXT("Economy/Recipes"), Recipes);
        if (RecipeError.IsEmpty()) RecipeError = Data::Read(TEXT("Economy/RecipeInputs"), RecipeInputs);
        FacilityError = Data::Read(TEXT("Building/Facilities"), Facilities);
        if (FacilityError.IsEmpty()) FacilityError = Data::Read(TEXT("Building/FacilityCosts"), FacilityCosts);
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHJourneyCatalogTest")))
        {
            ShopError += Data::AppendFixture(TEXT("JourneyCatalog/Shops"), Shops);
            RecipeError += Data::AppendFixture(TEXT("JourneyCatalog/Recipes"), Recipes);
            RecipeError += Data::AppendFixture(TEXT("JourneyCatalog/RecipeInputs"), RecipeInputs);
            if (ShopError.IsEmpty() && FParse::Param(FCommandLine::Get(), TEXT("GHExpandedCatalog")))
            {
                // 在既有商品和联机验证的木板商品之间插入四页，客户端只依赖复制的目录。
                const auto* Source = Shops.FindByPredicate([](const FGHShopRow& Row) { return Row.Id == 1091; });
                if (!Source) ShopError = TEXT("扩容测试缺少商品 1091");
                else
                {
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
        }
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHFacilityVariantTest")))
        {
            FacilityError += Data::AppendFixture(TEXT("FacilityVariant/Facilities"), Facilities);
            FacilityError += Data::AppendFixture(TEXT("FacilityVariant/FacilityCosts"), FacilityCosts);
            RecipeError += Data::AppendFixture(TEXT("FacilityVariant/Recipes"), Recipes);
            RecipeError += Data::AppendFixture(TEXT("FacilityVariant/RecipeInputs"), RecipeInputs);
        }
#endif
        return ShopError + FacilityError + RecipeError;
    }

    FString LoadCatalog(FGHOffers& Out)
    {
        FCatalogRows Rows;
        Rows.Read();
        return BuildCatalog(Rows, Out);
    }
}

namespace GH::Data
{
    void RegisterOffers(FRegistry& Registry)
    {
        Registry.Add<FGHShopRow>(TEXT("Economy/Shops"));
        Registry.Add<FGHRecipeRow>(TEXT("Economy/Recipes"));
        Registry.Add<FGHMaterialCostRow>(TEXT("Economy/RecipeInputs"));
        Registry.Add<FGHFacilityRow>(TEXT("Building/Facilities"));
        Registry.Add<FGHMaterialCostRow>(TEXT("Building/FacilityCosts"));
    }
}
