#include "Building/GHBuildingState.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBuildingLoad.h"
#include "Combat/GHArrowTicks.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

// 专服进程只接受一个完整的正整数开关，避免把带后缀的错误参数当成地基编号。
static int32 FireFloor()
{
#if WITH_DEV_AUTOMATION_TESTS
    static const int32 Floor = []
    {
        TArray<FString> Tokens, Switches;
        FCommandLine::Parse(FCommandLine::Get(), Tokens, Switches);
        int32 Id = 0;
        for (auto& Arg : Switches)
        {
            if (!Arg.RemoveFromStart(TEXT("GHFireFloor="))) continue;
            if (Id || !LexTryParseString(Id, *Arg) || Id <= 0 || LexToString(Id) != Arg) return 0;
        }
        return Id;
    }();
    return Floor;
#else
    return 0;
#endif
}

static bool IsolatedFloor(const UGHBuildingState& State)
{
    TSet<int32> Roots{FireFloor()};
    Load::Members(Roots, State.Pieces(), State.Grid());
    return Roots.Num() == 1;
}

bool UGHBuildingState::CanBurn(const FPiece& Part, const FGHArrowSource& Shooter, int32 Power) const
{
    if (!FireFloor() || Part.FloorId != FireFloor() || !GH::Planet::CanBuild(*GetWorld())) return false;
    const auto* Player = Shooter.Get();
    const auto* Controller = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
    const auto* Scene = ActiveScene();
    if (GetNetMode() != NM_DedicatedServer || !GetOwner()->HasAuthority() || !IsReady() ||
        !Controller || Controller->GetPawn() != Player || Player->GetWorld() != GetWorld() ||
        !GH::Home::Allowed(*Player, EGHHomeRight::Dismantle) ||
        !Scene || !Scene->IsReady() || !Part.Fixed() || Part.Kind != EPart::Module ||
        !Part.Body.IsValid() || Part.Body->GetOwner() != Scene || !Block::IsWood(Part.Spec.Material) ||
        Power <= Block::DamageReduction(Part.Spec.Material) ||
        CheckDismantle(*GetWorld(), Part) != EPlacement::Ready) return false;
    return IsolatedFloor(*this);
}

void UGHBuildingState::RecheckBurns()
{
    // 一次跨地基连接就会撤销整组授权，即使下次跳伤前又拆掉了连接。
    if (IsolatedFloor(*this)) return;
    Burns.Reset();
    GetWorld()->GetTimerManager().ClearTimer(BurnTimer);
}

void UGHBuildingState::Ignite(const FHitResult& Hit, const FGHArrowSource& Shooter, const FGHArrowEffect& Effect)
{
    if (!GetOwner()->HasAuthority() || bCommitting || Effect.Kind != FGHArrowEffect::EKind::Fire ||
        !Effect.Valid() || !Hit.IsValidBlockingHit() || Hit.ImpactPoint.ContainsNaN() ||
        !Hit.ImpactNormal.IsNormalized()) return;

    // 先处理旧火。期间可能提交脱落，之后才从首个受击面取得当前构件。
    AdvanceBurns();
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box || !HomePieces.IsValidIndex(Box->PieceIndex)) return;
    const auto& Part = HomePieces[Box->PieceIndex];
    if (!Part.Owns(Box) || Part.Id <= 0 || !CanBurn(Part, Shooter, Effect.Power) ||
        !ActiveScene()->EnsureArea(Part.WorldBounds(), 1.)) return;
    const FVector Local = Box->GetComponentTransform().InverseTransformPosition(Hit.ImpactPoint);
    if (FMath::Abs((Local.GetAbs() - Box->GetUnscaledBoxExtent()).GetMax()) > 1.) return;

    auto* Fire = Burns.FindByPredicate([&](const FBurn& B) { return B.PieceId == Part.Id; });
    if (Fire && Fire->Body != Part.Body)
    {
        Extinguish(Part.Id);
        Fire = nullptr;
    }
    if (!Fire)
    {
        Fire = &Burns.AddDefaulted_GetRef();
        Fire->PieceId = Part.Id;
        Fire->Body = Part.Body;
    }
    Fire->Apply(Shooter, Effect, GH::Archery::TimeMs(*GetWorld()), BurnSerial);
    GH::Archery::Schedule(*this, BurnTimer, Burns, &UGHBuildingState::WakeBurns);
}

void UGHBuildingState::AdvanceBurns(const FGHArrowSource* Ending)
{
    if (Burns.IsEmpty() || bCommitting || bAdvancingBurns || !GetOwner()->HasAuthority()) return;
    const int64 Now = GH::Archery::TimeMs(*GetWorld());
    // 同一毫秒内的多批射线共用已补算的遮挡。来源失效只推进相关记录，仍需单独处理。
    if (!Ending)
    {
        if (Now == LastBurnAdvanceMs) return;
        LastBurnAdvanceMs = Now;
    }
    TGuardValue<bool> Advancing(bAdvancingBurns, true);
    GH::Archery::Advance(Burns, Now, Ending, [this](const FBurn& Fire)
    {
        using GH::Archery::ETickResult;
        const int32 Index = Algo::BinarySearchBy(HomePieces, Fire.PieceId, &FPiece::Id);
        if (Index == INDEX_NONE || !Fire.Body.IsValid() || HomePieces[Index].Body != Fire.Body ||
            !CanBurn(HomePieces[Index], Fire.Source, Fire.Rules.Power)) return ETickResult::Expired;
        // 单件战损按当前材质扣减，与方块枪共用支撑复核、原子提交和结构增量。
        const auto Result = HitModules(Index, HomePieces[Index].Pose().GetLocation(), Fire.Rules.Power, 0.,
            [Source = Fire.Source] { return Source.Get() != nullptr; });
        if (Result == EPlacement::Pending) return ETickResult::Pending;
        return Result == EPlacement::Ready ? ETickResult::Applied : ETickResult::Expired;
    });
    if (IsValid(this) && Burns.IsEmpty()) GetWorld()->GetTimerManager().ClearTimer(BurnTimer);
}

void UGHBuildingState::WakeBurns()
{
    // 射线和施工可提前结算，不必为每次查询重设定时器。
    AdvanceBurns();
    if (IsValid(this)) GH::Archery::Schedule(*this, BurnTimer, Burns, &UGHBuildingState::WakeBurns);
}

void UGHBuildingState::Extinguish(int32 PieceId)
{
    Burns.RemoveAll([PieceId](const FBurn& Fire) { return Fire.PieceId == PieceId; });
    if (Burns.IsEmpty()) GetWorld()->GetTimerManager().ClearTimer(BurnTimer);
}

void UGHBuildingState::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(BurnTimer);
    Burns.Reset();
    Super::EndPlay(Reason);
}
