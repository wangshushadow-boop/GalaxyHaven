#include "Debug/GHDebug.h"
#include "Action/GHActions.h"
#include "Combat/GHRangedWeapons.h"
#include "Combat/GHTrainingRules.h"
#include "Data/GHDataTables.h"
#include "Data/GHBusinessDefaults.h"
#include "Data/GHOfferRules.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCatalog.h"
#include "Debug/GHBusinessValidation.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"

namespace GH::Debug
{
    static constexpr FDef Table[] = {
#define GH_CSV NullOpt
#define GH_PARAM(Id, ...) {P::Id, __VA_ARGS__},
#include "Debug/GHParams.inl"
#undef GH_PARAM
#undef GH_CSV
    };
    static_assert(UE_ARRAY_COUNT(Table) == uint16(P::FirstOffer));

    // 同一进程只构造一次。绑定数组在生成视图前排好序，之后不再修改，保证字符串指针有效。
    struct FParameterRegistry
    {
        TArray<FGHOfferBinding> Bindings;
        TArray<FDef> Items;
        FString Error;

        static bool ValidKey(const FString& Key)
        {
            if (Key.IsEmpty() || Key.Len() > 100 || !FChar::IsAlpha(Key[0])) return false;
            for (TCHAR Ch : Key)
                if (Ch > 127 || (!FChar::IsAlnum(Ch) && Ch != TEXT('_') && Ch != TEXT('.'))) return false;
            return true;
        }

        FParameterRegistry()
        {
            Items.Append(Table, UE_ARRAY_COUNT(Table));
            if (const auto* Home = GetDefault<UGHPlanetCatalog>()->StartSite({}, true))
            {
                auto& Size = Items[uint16(P::NewDiameter)];
                Size.Min = Home->MinDiameterM;
                Size.Max = Home->MaxDiameterM;
                Size.Setting = Home->DefaultDiameterM ? Home->DefaultDiameterM : Home->MinDiameterM;
            }
#if WITH_DEV_AUTOMATION_TESTS
            if (Data::UseItemFixture())
            {
                Error = Data::ReadFixture(TEXT("ItemVariant/OfferBindings"), Bindings);
                if (!Error.IsEmpty()) return;
            }
            else
#endif
                Bindings = GetDefault<UGHOfferTuning>()->Bindings;
            Bindings.Sort([](const auto& A, const auto& B){ return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0; });
            using F = EGHOfferField;
            for (const auto& Row : Bindings)
            {
                const F Field = Row.Field;
                const bool bTrade = Field == F::BuyPrice || Field == F::SellPrice || Field == F::BuyQuantity || Field == F::SellQuantity;
                const bool bPrice = Field == F::BuyPrice || Field == F::SellPrice;
                const bool bTime = Field == F::WorkDuration;
                if (Field == F::None || Field > F::FacilityInput || !ValidKey(Row.Key) || Row.Material.IsEmpty() ||
                    Row.Label.IsEmpty() || Items.Num() >= uint16(P::Invalid) ||
                    Items.ContainsByPredicate([&](const FDef& D){ return Row.Key.Equals(D.Key, ESearchCase::IgnoreCase); }))
                {
                    Error = FString::Printf(TEXT("GHOfferTuning 调参绑定无效或重复。%s"), *Row.Key);
                    return;
                }
                const auto Range = Offers::NumberRange(Field);
                Items.Add(FDef{P(Items.Num()), *Row.Key, *Row.Label,
                    bTrade ? TEXT("Economy") : Field == F::FacilityInput ? TEXT("Facility") : TEXT("Crafting"),
                    bPrice ? TEXT("星币") : bTime ? TEXT("ms") : TEXT("份"), NullOpt,
                    double(Range.Min), double(Range.Max), 1., true,
                    bTrade ? TEXT("下次交易") : TEXT("下次开工"), Field, *Row.Material});
            }
        }
    };

    static const FParameterRegistry& Registry()
    {
        static const FParameterRegistry Instance;
        return Instance;
    }

    TConstArrayView<FDef> Definitions() { return Registry().Items; }
    const FString& BindingError() { return Registry().Error; }

    const FDef* Find(const FString& Key)
    {
        for (const auto& Item : Definitions())
            if (Key.Equals(Item.Key, ESearchCase::CaseSensitive)) return &Item;
        return nullptr;
    }

    const FDef& Def(P Id)
    {
        check(Valid(Id));
        return Definitions()[uint16(Id)];
    }

    bool Enabled()
    {
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
        return false;
#else
        static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("GHDebugTools"));
        return bEnabled;
#endif
    }

    static uint32 Schema()
    {
        // 允许各端本地默认值不同，拒绝把同一编号套在另一项或另一个作用域上。
        static const uint32 Version = []
        {
            uint32 Hash = 0;
            for (const auto& Item : Definitions())
            {
                const FString Field = FString::Printf(TEXT("%s/%s/%d/%d/%d/%d/%s;"),
                    Item.Key, Item.Domain, Item.Local(), Item.Integer, Item.Business(), int32(Item.Field),
                    Item.Material ? Item.Material : TEXT(""));
                Hash = FCrc::StrCrc32(*Field, Hash);
            }
            return Hash;
        }();
        return Version;
    }

    double Read(const UWorld* World, P Id)
    {
        if (World)
            if (const auto* Store = World->GetSubsystem<UGHDebugTuning>()) return Store->Get(Id);
        const FDef& Item = Def(Id);
        return Item.Business() ? Data::ParameterDefaults()[uint16(Id)] : Item.Setting.GetValue();
    }
}

void UGHDebugTuning::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Defaults = GH::Data::ParameterDefaults();
    Values = Defaults;
    Revisions.Init(0, Values.Num());
    Overridden.Init(false, Values.Num());
    FromProject.Init(false, Values.Num());
    bPractice = UGHTrainingRules::PracticeEnabled();
    GH::Melee::SetBaselines(*this);
    if (const FString Error = LoadProject(); !Error.IsEmpty())
    {
        bLoadFailed = true;
        UE_LOG(LogTemp, Warning, TEXT("DefaultTuning.ini 无效，整份忽略。%s"), *Error);
    }
}

void UGHDebugTuning::SetBaseline(EGHParam Id, double Value)
{
    if (!GH::Debug::Valid(Id) || GH::Debug::Def(Id).Business() || !FMath::IsFinite(Value)) return;
    const int32 Index = uint16(Id);
    if (Defaults[Index] != Value)
    {
        // 建造输入撤回控制台覆盖时，恢复本局加载的 INI 来源。共享参数仍以专服快照为准。
        const bool bBuildInput = Id == EGHParam::BuildPixels || Id == EGHParam::BuildReply;
        const double* Config = bBuildInput ? Project.Find(Id) : nullptr;
        FromProject[Index] = Config && *Config == Value;
    }
    Defaults[Index] = Value;
    if (!Overridden[Index] && Values[Index] != Value)
    {
        Values[Index] = Value;
        Changed.Broadcast(Id);
    }
}

FString UGHDebugTuning::ValidateRules(TConstArrayView<double> Candidate, const TBitArray<>& Seen, UWorld* World) const
{
    using namespace GH::Debug;
    if (Candidate[uint16(P::SnapExit)] < Candidate[uint16(P::SnapEnter)])
        return TEXT("吸附退出距离不能小于进入距离");
    if (Candidate[uint16(P::SnapDepth)] < Candidate[uint16(P::FreeDepth)])
        return TEXT("拼接探深不能小于独立探深");
    if (Candidate[uint16(P::BaseFov)] <= Candidate[uint16(P::AimFov)])
        return TEXT("瞄准后的视野必须大于零");
    const auto V = [&](P Id) { return Candidate[uint16(Id)]; };
    if (V(P::FreshMs) >= V(P::ExpireMs))
        return TEXT("顿帧有效期必须早于反馈过期时间");
    if (V(P::AnimLegFadeStart) >= V(P::AnimLegFadeEnd))
        return TEXT("拾放腿部开始衰减速度须小于完全衰减速度");
    if (V(P::NetVariance) > V(P::NetDelay) && (Seen[uint16(P::NetDelay)] || Seen[uint16(P::NetVariance)]))
        return TEXT("发包延迟浮动不能大于延迟");
    if (Seen[uint16(P::FrameCap)] && V(P::FrameCap) > 0 && V(P::FrameCap) < 10 && V(P::FrameCap) != Baseline(P::FrameCap))
        return TEXT("帧率上限设为零或至少 10 FPS");
    if (V(P::WildDetection) > V(P::WildLose) || V(P::WildBite) > V(P::WildLose) ||
        V(P::WildLose) > V(P::WildLeash) || V(P::WildPatrol) > V(P::WildLeash))
        return TEXT("野兽须在丢失距离内发现和攻击，搜索和巡游不得越过领地");
    if (V(P::WildMin) > V(P::WildMax) || V(P::WildSpeedLow) > V(P::WildSpeedHigh))
        return TEXT("野兽数量或巡游速度下限高于上限");
    if (Seen[uint16(P::BowPoisonDurationMs)] || Seen[uint16(P::BowPoisonIntervalMs)] ||
        Seen[uint16(P::BowFireDurationMs)] || Seen[uint16(P::BowFireIntervalMs)])
    {
        const auto* Bow = GH::Pack::FindRanged(GH::Pack::EEntry::Bow);
        if (!Bow) return TEXT("未加载长弓参数");
        if (auto Error = Bow->ValidateEffects(V); !Error.IsEmpty()) return Error;
    }
    if (auto Error = GH::Melee::Validate(Candidate, Seen, World); !Error.IsEmpty()) return Error;
    return GH::Debug::ValidateBusiness(Candidate, Seen, World);
}

FGHDebugReply UGHDebugTuning::Apply(const FGHDebugBatch& Batch, bool bLocal, bool bPreview)
{
    using namespace GH::Debug;
    FGHDebugReply Reply;
    Reply.Session = Batch.Session;
    Reply.Request = Batch.Request;
    const auto Reject = [&](const TCHAR* Status, FString Detail)
    {
        Reply.Status = Status;
        Reply.Detail = MoveTemp(Detail);
        return Reply;
    };
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return Reject(TEXT("Denied"), TEXT("此构建禁用调参"));
#else
    if (!Batch.Command.IsEmpty() || Batch.Changes.IsEmpty() || Batch.Changes.Num() > MaxBatchChanges ||
        !GH::Debug::Valid(Batch.Changes[0].Id()))
        return Reject(TEXT("Invalid"), TEXT("无效的参数批次"));

    const auto& First = Def(Batch.Changes[0].Id());
    Reply.Revision = Revision(First.Id);
    if (First.Local() != bLocal) return Reject(TEXT("Denied"), TEXT("参数作用域不符"));
    if (Batch.Base != Reply.Revision) return Reject(TEXT("Stale"), TEXT("参数已更新，请核对最新值"));

    // 先在副本上试算，允许同一批次同时上调吸附进入和退出距离。
    TArray<double> Candidate = Values;
    TBitArray<> Seen(false, Values.Num());
    TArray<P> Dirty;
    for (const auto& Change : Batch.Changes)
    {
        if (!GH::Debug::Valid(Change.Id()) || Seen[Change.Index])
            return Reject(TEXT("Invalid"), TEXT("未知或重复的参数"));
        Seen[Change.Index] = true;
        const auto& Item = Def(Change.Id());
        if (!First.SameGroup(Item))
            return Reject(TEXT("Invalid"), TEXT("一次只能提交同一领域和生效时机的参数"));
        const double Value = Change.Reset ? Defaults[Change.Index] : Change.Value;
        if (Change.Reset ? !FMath::IsFinite(Change.Value) : !Item.Accepts(Value))
            return Reject(TEXT("Invalid"), FString::Printf(TEXT("%s 的类型或范围不符"), Item.Key));
        Candidate[Change.Index] = Value;
        if (Value != Values[Change.Index] || (Change.Reset && Overridden[Change.Index]))
            Dirty.Add(Change.Id());
    }
    if (auto Error = ValidateRules(Candidate, Seen, GetWorld()); !Error.IsEmpty())
        return Reject(TEXT("Invalid"), MoveTemp(Error));
    const bool bLoadChanged = Dirty.Contains(P::CapacityScale);
    if (bLoadChanged || Dirty.Contains(P::WoodMaxHP) || Dirty.Contains(P::StoneMaxHP))
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State) return Reject(TEXT("Invalid"), TEXT("尚未取得建筑状态，无法复核"));
        TOptional<GH::Building::FLoadRules> Rules;
        if (bLoadChanged) Rules.Emplace(Candidate[uint16(P::CapacityScale)]);
        auto Error = State->Planet().Structures().CheckRules(Rules, Dirty.Contains(P::WoodMaxHP), Dirty.Contains(P::StoneMaxHP));
        if (!Error.IsEmpty()) return Reject(TEXT("Invalid"), MoveTemp(Error));
    }
    if (!Dirty.IsEmpty() && Reply.Revision == MAX_int32)
        return Reject(TEXT("Invalid"), TEXT("参数版本已用尽"));

    Reply.Status = Dirty.IsEmpty() ? TEXT("Unchanged") : TEXT("Applied");
    for (const auto& Change : Batch.Changes)
        Reply.Values.Emplace(Change.Id(), Candidate[Change.Index], Candidate[Change.Index] == Defaults[Change.Index]);
    if (bPreview || Dirty.IsEmpty()) return Reply;

    Values = MoveTemp(Candidate);
    for (const auto Id : Dirty) Overridden[uint16(Id)] = Get(Id) != Baseline(Id);
    PublishDomain(First, ++Reply.Revision, Dirty);
    return Reply;
#endif
}

void UGHDebugTuning::PublishDomain(const GH::Debug::FDef& First, int32 Version, TConstArrayView<EGHParam> Dirty)
{
    // 同一领域的不同生效时机共用版本。值和版本全部就位后再通知。
    for (const auto& Item : GH::Debug::Definitions())
        if (First.SameDomain(Item)) Revisions[uint16(Item.Id)] = Version;
    for (const auto Id : Dirty) Changed.Broadcast(Id);
}

FGHDebugSnapshot UGHDebugTuning::Snapshot(int32 Session) const
{
    FGHDebugSnapshot State;
    State.Schema = GH::Debug::Schema();
    State.Session = Session;
    State.bPractice = bPractice;
    State.Baselines.SetNumZeroed(Values.Num());
    State.Revisions.SetNumZeroed(Values.Num());
    for (const auto& Item : GH::Debug::Definitions())
    {
        if (Item.Local()) continue;
        const int32 Index = uint16(Item.Id);
        State.Baselines[Index] = Defaults[Index];
        State.Revisions[Index] = Revisions[Index];
        if (FromProject[Index]) State.ProjectKeys.Add(uint16(Index));
        State.Values.Emplace(Item.Id, Values[Index], !Overridden[Index]);
    }
    return State;
}

bool UGHDebugTuning::Receive(const FGHDebugSnapshot& State)
{
    if (State.Schema != GH::Debug::Schema() || State.Revisions.Num() != Values.Num() ||
        State.Baselines.Num() != Values.Num()) return false;
    TBitArray<> Seen(false, Values.Num());
    for (const auto& Entry : State.Values)
    {
        if (!GH::Debug::Valid(Entry.Id()) || Seen[Entry.Index] || GH::Debug::Def(Entry.Id()).Local() ||
            State.Revisions[Entry.Index] < 0 || !FMath::IsFinite(Entry.Value) ||
            !FMath::IsFinite(State.Baselines[Entry.Index])) return false;
        Seen[Entry.Index] = true;
    }
    for (const auto& Item : GH::Debug::Definitions())
        if (!Item.Local() && !Seen[uint16(Item.Id)]) return false;

    TBitArray<> Sources(false, Values.Num());
    for (const uint16 Index : State.ProjectKeys)
    {
        if (!Seen.IsValidIndex(Index) || !Seen[Index] || Sources[Index] ||
            !GH::Debug::Persistent(EGHParam(Index))) return false;
        Sources[Index] = true;
    }

    // 回执与全量同步的顺序不固定。先写入所有较新的领域，再通知观察者。
    bPractice = State.bPractice;
    TArray<EGHParam> Dirty;
    for (const auto& Entry : State.Values)
    {
        const int32 Index = Entry.Index;
        if (State.Revisions[Index] < Revisions[Index]) continue;
        if (Values[Index] != Entry.Value || Defaults[Index] != State.Baselines[Index])
            Dirty.Add(Entry.Id());
        Revisions[Index] = State.Revisions[Index];
        Defaults[Index] = State.Baselines[Index];
        FromProject[Index] = Sources[Index];
        Values[Index] = Entry.Value;
        Overridden[Index] = !Entry.Reset;
    }
    for (const auto Id : Dirty) Changed.Broadcast(Id);
    return true;
}

bool UGHDebugTuning::ReceivePatch(int32 Version, TConstArrayView<FGHDebugChange> Changes)
{
    using namespace GH::Debug;
    if (Changes.IsEmpty() || !GH::Debug::Valid(Changes[0].Id())) return false;
    const auto Id = Changes[0].Id();
    const int32 Previous = Revision(Id);
    if (Version <= Previous) return true;
    if (Version != Previous+1) return false;
    const auto& First = Def(Id);
    for (const auto& Entry : Changes)
    {
        if (!GH::Debug::Valid(Entry.Id()) || !FMath::IsFinite(Entry.Value)) return false;
        const auto& D = Def(Entry.Id());
        if (D.Local() || !First.SameDomain(D)) return false;
    }
    TArray<P> Dirty;
    for (const auto& Entry : Changes)
    {
        if (Values[Entry.Index] != Entry.Value) Dirty.Add(Entry.Id());
        Values[Entry.Index] = Entry.Value;
        Overridden[Entry.Index] = !Entry.Reset;
    }
    PublishDomain(First, Version, Dirty);
    return true;
}
