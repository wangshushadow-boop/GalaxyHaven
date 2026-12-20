#include "Journey/GHJourneyCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourneyRules.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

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

        static bool Ingredients(const FString& Text, FGHJourneyDefinition& Entry)
        {
            TArray<FString> Parts;
            Text.ParseIntoArray(Parts, TEXT(","), false);
            if (Parts.IsEmpty() || Parts.Num() > ResourceCount) return false;
            for (const FString& Part : Parts)
            {
                FString Name, Amount;
                if (!Part.Split(TEXT("="), &Name, &Amount)) return false;
                const uint8 Index = MaterialIndex(Name);
                // 同一种材料只允许一行。数量按 2048 封顶，防止重复累加和越界。
                if (Index >= ResourceCount || Entry.Inputs.ContainsByPredicate(
                    [Index](const FGHJourneyIngredient& Input){ return Input.Item == Index; })) return false;
                auto& Input = Entry.Inputs.AddDefaulted_GetRef();
                Input.Item = Index;
                P Key = P::Count;
                if (Entry.Kind == K::Work && Index == Wood) Key = P::OrderWood;
                if (Entry.Kind == K::Facility && Index == Wood) Key = P::MillWood;
                if (Entry.Kind == K::Craft && Index == Plank) Key = P::GearPlank;
                if (Entry.Kind == K::Craft && Index == Metal) Key = P::GearMetal;
                if (Key == P::Count ? !Integer(Amount, 1, 2048, Input.Quantity.Constant)
                                    : !Number(Amount, Input.Quantity, 2048, {Key})) return false;
            }
            return true;
        }

        static const TCHAR* Parse(const TArray<FString>& V, FGHJourneyDefinition& Entry)
        {
            if (V.Num() < 9 || V.Num() > 10) return TEXT("Fields");
            if (!Integer(V[0], 1, MAX_int32, Entry.Id)) return TEXT("Id");
            if (!Integer(V[1], 0, MAX_int32, Entry.SortOrder)) return TEXT("SortOrder");
            if (V[2] != TEXT("On") && V[2] != TEXT("Off")) return TEXT("Enabled");
            if (V[3] == TEXT("Buy")) Entry.Kind = K::Buy;
            else if (V[3] == TEXT("Sell")) Entry.Kind = K::Sell;
            else if (V[3] == TEXT("Work")) Entry.Kind = K::Work;
            else if (V[3] == TEXT("Craft")) Entry.Kind = K::Craft;
            else if (V[3] == TEXT("Facility")) Entry.Kind = K::Facility;
            else return TEXT("Kind");
            const bool Work = Entry.Kind == K::Work;
            const bool Craft = Entry.Kind == K::Craft;
            const bool Facility = Entry.Kind == K::Facility;
            if (Work)
            {
                if (V[4] != TEXT("Mill") && !Integer(V[4], 1, MAX_int32, Entry.FacilityId)) return TEXT("Station");
            }
            else if (V[4] != (Facility ? TEXT("Foundation") : Craft ? TEXT("Portable") : TEXT("Camp")))
                return TEXT("Station");
            if (V[5].IsEmpty() || V[5].Len() > 32) return TEXT("Label");
            Entry.Label = V[5];
            Entry.Item = MaterialIndex(V[6]);
            if (Facility ? V[6] != TEXT("Mill") : Craft ? V[6] != TEXT("SurveyPack") : Entry.Item >= ResourceCount)
                return TEXT("Item");
            if (Entry.Kind == K::Buy || Entry.Kind == K::Sell)
            {
                if (V.Num() != 9) return TEXT("Fields");
                const bool Sell = Entry.Kind == K::Sell;
                if (Sell ? !Number(V[7], Entry.Quantity, 2048, {P::SellMetalCount, P::SellWoodCount})
                         : !Number(V[7], Entry.Quantity, 2048, {})) return TEXT("Quantity");
                if (Sell ? !Number(V[8], Entry.UnitPrice, 100000, {P::SellMetalPrice, P::SellWoodPrice})
                         : !Number(V[8], Entry.UnitPrice, 100000, {P::BuyBrickPrice, P::BuyMetalPrice})) return TEXT("UnitPrice");
                return nullptr;
            }
            if (Work && Entry.Item == Plank ? !Number(V[7], Entry.Quantity, 2048, {P::OrderPlanks})
                                            : !Integer(V[7], 1, Work ? 2048 : 1, Entry.Quantity.Constant))
                return TEXT("Quantity");
            if (Work ? !Number(V[8], Entry.DurationMs, 600000, {P::OrderDurationMs}, 10)
                     : V[8] != TEXT("-")) return TEXT("DurationMs");
            if (V.Num() != 10 || !Ingredients(V[9], Entry)) return TEXT("Inputs");
            return nullptr;
        }
    }

    FString BuildCatalog(TConstArrayView<FString> Rows, FGHJourneyCatalog& Out)
    {
        if (Rows.IsEmpty() || Rows.Num() > 64) return TEXT("GHJourneySettings.Entries 需有 1 至 64 条");
        FGHJourneyCatalog Candidate;
        TMap<int32, int32> Source;
        TSet<int32> Disabled;
        TArray<FString> Canonical;
        for (int32 I = 0; I < Rows.Num(); ++I)
        {
            TArray<FString> Fields;
            Rows[I].ParseIntoArray(Fields, TEXT("|"), false);
            for (auto& Field : Fields) Field.TrimStartAndEndInline();
            auto& Entry = Candidate.Entries.AddDefaulted_GetRef();
            const TCHAR* Error = Catalog::Parse(Fields, Entry);
            if (!Error && Source.Contains(Entry.Id)) Error = TEXT("Id 重复");
            // 固定编号可停用、改名和调价，但不能换用途。沿用旧指令的身份校验。
            using A = EGHAction;
            for (A Action : {A::SellMetal, A::SellWood, A::BuyBrick, A::BuyMetal, A::Start, A::Craft, A::BuildMill})
                if (!Error && Entry.Id == DefaultId(Action) && !ResolveDefinition(Action, Entry.Id, Candidate))
                    Error = TEXT("Kind/Item 与固定编号不符");
            if (Error)
                return FString::Printf(TEXT("GHJourneySettings.Entries[%d] Id=%s 字段 %s 无效"),
                    I, Fields.IsEmpty() ? TEXT("?") : *Fields[0], Error);
            Source.Add(Entry.Id, I);
            if (Fields[2] == TEXT("Off")) Disabled.Add(Entry.Id);
            else Canonical.Add(FString::Join(Fields, TEXT("|")));
        }
        // 支持前向引用。停用工单也需引用真实设施，启用工单不可指向已停用设施。
        for (const auto& Entry : Candidate.Entries)
        {
            if (!Entry.FacilityId) continue;
            if (!ResolveDefinition(EGHAction::BuildMill, Entry.FacilityId, Candidate) ||
                (!Disabled.Contains(Entry.Id) && Disabled.Contains(Entry.FacilityId)))
                return FString::Printf(TEXT("GHJourneySettings.Entries[%d] Id=%d 字段 Station=%d 设施无效或已停用"),
                    Source[Entry.Id], Entry.Id, Entry.FacilityId);
        }
        Candidate.Entries.RemoveAll([&Disabled](const auto& Entry){ return Disabled.Contains(Entry.Id); });
        Candidate.Entries.Sort([](const FGHJourneyDefinition& A, const FGHJourneyDefinition& B)
        {
            return A.SortOrder != B.SortOrder ? A.SortOrder < B.SortOrder : A.Id < B.Id;
        });
        // 仅用于识别过期目录。配置文件换行或重排不影响当前版本。
        Canonical.Sort();
        Candidate.Version = int32(FCrc::StrCrc32(*FString::Join(Canonical, TEXT("\n"))) & MAX_int32);
        if (Candidate.Version == 0) Candidate.Version = 1;
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHJourneyCatalog& Out)
    {
        const auto& Rows = GetDefault<UGHJourneySettings>()->Entries;
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer())
        {
            TArray<FString> Combined = Rows;
            struct FFixture { const TCHAR* Flag; const TCHAR* Path; };
            for (const FFixture& Data : {FFixture{TEXT("GHJourneyCatalogTest"), TEXT("Tests/JourneyCatalog.txt")},
                                        FFixture{TEXT("GHFacilityVariantTest"), TEXT("Tests/FacilityVariant.txt")}})
            {
                if (!FParse::Param(FCommandLine::Get(), Data.Flag)) continue;
                TArray<FString> Extra;
                if (!FFileHelper::LoadFileToStringArray(Extra, *(FPaths::ProjectDir() / Data.Path)))
                    return FString::Printf(TEXT("GHJourneySettings 测试配置 %s 读取失败"), Data.Path);
                Combined.Append(Extra);
            }
            return BuildCatalog(Combined, Out);
        }
#endif
        return BuildCatalog(Rows, Out);
    }
}
