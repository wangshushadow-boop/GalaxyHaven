#include "Journey/GHJourneyService.h"
#include "Journey/GHJourneyPlans.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Rewards/GHRewardDraw.h"
#include "TimerManager.h"

namespace
{
    AGHFieldStation* OpenCamp(AGHPlanetCharacter& Player)
    {
        UWorld* World = Player.GetWorld();
        for (auto* Station : TActorRange<AGHFieldStation>(World))
            if (!Station->FloorId) return Station;

        const FVector Up = Player.GetActorUpVector();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(CampGround), true, &Player);
        for (int32 I = 0; I < 8; ++I)
        {
            const FVector P = Player.GetActorLocation() + Player.GetActorRightVector().RotateAngleAxis(45 * I, Up) * 200;
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit, P + Up * 150, P - Up * 400, ECC_Visibility, Query) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Hit.ImpactNormal) < .8) continue;
            auto* Camp = World->SpawnActor<AGHFieldStation>(Hit.ImpactPoint, Player.GetActorRotation());
            if (!Camp) return nullptr;
            const FGuid Seed = FGuid::NewGuid();
            Camp->SessionSeed = (uint64(Seed.A) << 32) | Seed.B;
            return Camp;
        }
        return nullptr;
    }

    // 每块地基只允许一座机器。重查静态归属、坡面、占位和玩家距离。
    const GH::Building::FPiece* AvailableFloor(AGHPlanetCharacter& Player, const AGHGalaxyGameState& State)
    {
        const GH::Building::FPiece* Nearest = nullptr;
        double Distance = FMath::Square(GH::Debug::Read(Player.GetWorld(),EGHParam::MillReach));
        const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
        const auto* World = Player.GetWorld();
        FCollisionObjectQueryParams Objects;
        Objects.AddObjectTypesToQuery(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        for (const auto& Piece : State.GetHomePieces())
        {
            if (Piece.Kind != GH::Building::EPart::Foundation || !Piece.Fixed()) continue;
            const FVector P = Piece.Floor.GetLocation();
            const double D = FVector::DistSquared(Player.GetActorLocation(), P);
            if (D > Distance) continue;
            bool bTaken = false;
            for (auto* Station : TActorRange<AGHFieldStation>(Player.GetWorld()))
                if (Station->FloorId == Piece.Id) { bTaken = true; break; }
            if (bTaken) continue;
            const FVector Center = P + Piece.Floor.GetUnitAxis(EAxis::Z) * AGHFieldStation::WorkHeight;
            // 沿用构件的占地对象与球面角色视点，忽略仅用于可见性检测的体积。
            const bool bOccupied = World->OverlapAnyTestByObjectType(Center, Piece.Floor.GetRotation(),
                Objects, FCollisionShape::MakeBox(AGHFieldStation::WorkExtent()));
            const bool bBlocked = World->LineTraceTestByChannel(Eye, Center, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(ReachMill), true, &Player));
            if (bOccupied || bBlocked)
            {
                UE_LOG(LogTemp, Display, TEXT("Journey mill floor=%d occupied=%d blocked=%d distance=%.1f"),
                    Piece.Id, bOccupied, bBlocked, FMath::Sqrt(D));
                continue;
            }
            Nearest = &Piece;
            Distance = D;
        }
        return Nearest;
    }
}

EGHResult FGHJourneyService::Decide(UGHJourney& Session, const FGHJourneyRequest& Intent)
{
    using namespace GH::Journey;
    using namespace GH::Inventory;
    using A = EGHAction;
    using R = EGHResult;
    const auto Action = Intent.Action;
    auto* PC = Cast<APlayerController>(Session.GetOwner());
    auto* Player = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    UWorld* World = Session.GetWorld();
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    auto& J = Session.Journal;
    if (!Player || Player->GetController() != PC || !State || !State->GetHomeScene() ||
        !State->GetHomeScene()->IsReady() || !Inventory || !Player->HasAuthority() ||
        World->GetNetMode() != NM_DedicatedServer || Action > A::MultiHit) return R::Invalid;
    auto& Moves = Player->Actions();
    if (Action == A::Dismount)
        return Moves.Allows(EGHMotion::Dismount) && Player->Mount().TryDismount() ? R::Success : R::Blocked;
    if (Action == A::Attack) return R::Invalid; // 仅用于内部击败进度，禁止绕过按压计时。
    if (Action == A::CancelCharge)
        return Moves.CancelPress(Intent.ChargeId) ? R::Success : R::NotReady;
    // 松键即消费匹配的按压。即便版本或目标已失效，也不能让旧请求保留蓄力。
    const auto Reject = [&](R Reason)
    {
        if (Action == A::ReleaseCharge && Moves.AuthorityFrame().PressId == Intent.ChargeId)
            Moves.CancelPress(Intent.ChargeId);
        return Reason;
    };
    const auto& Current = Inventory->GetSnapshot();
    if (Intent.PriceVersion != QuoteVersion(Action,World) || J.Revision >= MAX_int32 - 2 ||
        Intent.Journal != J.Revision || Intent.Inventory != Current.Revision ||
        Intent.Layout != Current.Layout.Version) return Reject(R::Stale);
    if (Action == A::Open)
    {
        if (IsValid(J.Camp)) return R::Success;
        J.Camp = OpenCamp(*Player);
        if (!J.Camp) return R::NoFloor;
        ++J.Revision;
        return R::Success;
    }
    if (Action == A::Dash)
    {
        if (!J.bLearned) return R::NotReady;
        return Player->TryDash() ? R::Success : R::Cooldown;
    }
    if (Player->Hands().DrawingBow() && Action != A::Mount) return Reject(R::Blocked);
    AGHFieldStation* Camp = J.Camp;
    if (Action == A::Charge || Action == A::ReleaseCharge)
    {
        // 营地只授权它自己的训练兽。野怪在共享星球上独立存在，无需连接营地。
        AGHBeast* Target = Intent.WildTarget.Get();
        if (Intent.TrainingTarget)
        {
            if (Target || !IsValid(Camp) || Intent.TrainingTarget != Camp->Beast) return Reject(R::NoTarget);
            Target = Intent.TrainingTarget.Get();
        }
        // 空挥必须从按下起就没有目标和代次，过期或失效的目标不能变成空挥。
        if (Target && (!IsValid(Target) || !Target->Health())) return Reject(R::NoTarget);
        if (Intent.Encounter != (Target ? Target->Encounter() : 0) || Intent.Fighter != Player ||
            Intent.Life != Moves.Life()) return Reject(R::Stale);
        if (Action == A::Charge)
            return (!Target || Target->CanReach(*Player)) && Moves.Press(Intent.Id, Target) ? R::Success : R::Blocked;
        if (!Intent.ChargeId || Moves.AuthorityFrame().PressId != Intent.ChargeId) return R::NotReady;
        return Moves.Release(Intent.ChargeId, Intent.Encounter, Target) ? R::Success : R::Blocked;
    }
    if (!IsValid(Camp)) return Reject(R::NotReady);
    if (Action == A::Mount)
    {
        if (!Camp->InReach(*Player)) return R::TooFar;
        if (!Moves.Allows(EGHMotion::Mount) || Player->GetWinch().A.Id ||
            !Player->Mount().TryMount()) return R::Blocked;
        return R::Success;
    }
    if (Action == A::Guard || Action == A::MultiHit)
    {
        if (!UGHTrainingRules::PracticeEnabled()) return R::Invalid;
        if (!IsValid(Camp->Beast) || !Camp->Beast->Health()) return R::NoTarget;
        if (Intent.Fighter != Player || Intent.Life != Moves.Life() || Intent.TrainingTarget != Camp->Beast ||
            Intent.Encounter != Camp->Beast->Encounter()) return R::Stale;
        const auto Motion = Action == A::Guard ? EGHMotion::Guard : EGHMotion::MultiHit;
        return Moves.StartTraining(Motion, *Camp->Beast) ? R::Success : R::Blocked;
    }
    if (!Moves.Allows(Action == A::Wear || Action == A::Remove ? EGHMotion::Equip : EGHMotion::Interact))
        return R::Blocked;
    const bool bWorking = J.Order == EGHOrder::Running || J.Order == EGHOrder::Ready || J.Order == EGHOrder::Refund;
    const bool bAtMill = Action == A::Start ? IsValid(J.Mill) : Session.bAtMill;
    if (Action == A::Start || Action == A::Collect)
    {
        auto* Station = bAtMill ? J.Mill.Get() : Camp;
        if (!IsValid(Station) || !Station->InReach(*Player)) return R::TooFar;
        if (bAtMill && !Station->HasSupport()) return R::Stale;
    }
    else if (Action != A::Wear && Action != A::Remove && Action != A::Craft && Action != A::BuildMill &&
             !Camp->InReach(*Player)) return R::TooFar;

    if (Action == A::Hunt)
    {
        if (IsValid(Camp->Beast)) return R::Already;
        Camp->Beast = AGHTrainingBeast::SpawnNear(*Player);
        Camp->ForceNetUpdate();
        return Camp->Beast ? R::Success : R::NoTarget;
    }

    // 以下操作无异步间隙。仅在所有候选值有效后替换背包和个人进度。
    FGHJournal Next = J;
    auto Bag = Current;
    FAmounts Delta{};
    int32 Remaining = 0, Products = 0;
    R Result = R::Success;
    const GH::Building::FPiece* Floor = nullptr;
    switch (Action)
    {
    case A::Harvest:
    case A::Mine:
        if (Camp->Revision != Intent.Resource || Camp->Revision == MAX_int32) return R::Stale;
        Result = Harvest(Action == A::Harvest, Action == A::Harvest ? Camp->Wood : Camp->Metal, Bag, Remaining,World);
        break;
    case A::Start:
        if (bWorking || J.OrderId == MAX_int32) return R::Busy;
        Result = Recipe(false, Bag, Products,World);
        Next.Order = EGHOrder::Running;
        Next.OrderWood = Current.Quantity(Wood) - Bag.Quantity(Wood);
        Next.OrderPlanks = Products;
        Next.OrderDurationMs = int32(GH::Debug::Read(World,EGHParam::OrderDurationMs));
        Next.EndTime = State->GetServerWorldTimeSeconds() + Next.OrderDurationMs / 1000.;
        ++Next.OrderId;
        break;
    case A::Collect:
        if (J.Order == EGHOrder::Ready) Delta[Plank] = J.OrderPlanks;
        else if (J.Order == EGHOrder::Refund) Delta[Wood] = J.OrderWood;
        else return R::NotReady;
        if (!Bag.PlanMaterials(Delta)) return R::NoRoom;
        Next.Order = EGHOrder::Collected;
        Next.EndTime = 0;
        break;
    case A::Craft:
        Result = Recipe(true, Bag, Products,World);
        break;
    case A::Wear:
    case A::Remove:
        if (Bag.Layout.SurveyEquipped() == (Action == A::Wear)) return R::Already;
        if (!Bag.PlanSurveyPack(Action == A::Wear)) return Action == A::Wear ? R::Missing : R::NoRoom;
        break;
    case A::BuildMill:
        if (J.Mill) return R::Already;
        if (bWorking) return R::Busy;
        if (Intent.Building != State->GetBuildRevision()) return R::Stale;
        Floor = AvailableFloor(*Player, *State);
        if (!Floor) return R::NoFloor;
        Delta[Wood] = -int32(GH::Debug::Read(World,EGHParam::MillWood));
        if (!Bag.PlanMaterials(Delta)) return R::Missing;
        break;
    case A::Accept:
    case A::TurnIn:
        Result = Advance(Action, Next,World);
        break;
    case A::Loot:
        if (Session.Drops.IsEmpty()) return R::NotReady;
        Delta[Metal] = Session.Drops[0].Amount;
        if (!Bag.PlanMaterials(Delta)) return R::NoRoom;
        --Next.PendingLoot;
        Next.LootMetal = Next.PendingLoot ? Session.Drops[1].Amount : 0;
        break;
    case A::Learn:
        Result = Learn(Next,World);
        if (Result == R::Success && !Player->LearnDash()) return R::Blocked;
        break;
    default:
        Result = Exchange(Action, Bag, Next.Balance,World);
        break;
    }
    if (Result != R::Success) return Result;
    if (Floor)
    {
        auto* Mill = World->SpawnActor<AGHFieldStation>(Floor->Floor.GetLocation(), Floor->Floor.Rotator());
        if (!Mill) return R::Blocked;
        Mill->SetMillFloor(Floor->Id);
        Mill->Operator = &Session;
        Next.Mill = Mill;
    }
    if (Bag.Revision != Intent.Inventory && !Inventory->CommitSnapshot(MoveTemp(Bag), Intent.Inventory, Intent.Layout))
    {
        if (Floor) Next.Mill->Destroy();
        return R::Stale;
    }
    if (Action == A::Harvest || Action == A::Mine) Camp->Take(Action == A::Harvest, Remaining);
    if (Action == A::Start)
    {
        Session.bAtMill = bAtMill;
        World->GetTimerManager().SetTimer(Session.OrderTimer, &Session, &UGHJourney::FinishOrder, Next.OrderDurationMs / 1000.f);
    }
    if (Action == A::Loot) Session.Drops.RemoveAt(0);
    ++Next.Revision;
    J = Next;
    if (bAtMill && (Action == A::Start || Action == A::Collect))
    {
        J.Mill->bMillInUse = Action == A::Start;
        J.Mill->ForceNetUpdate();
    }

    // 只在首次完整提交之后发短手势。回执重放和失败回滚都不会走到这里。
    auto& Hands = Player->Hands();
    switch (Action)
    {
    case A::Harvest:
    case A::Mine:
    {
        const bool bWood = Action == A::Harvest;
        const FVector Point = Camp->GetActorTransform().TransformPosition(FVector(bWood ? -31. : 33., 0., 76.));
        Hands.ShowGesture(bWood ? EGHWorkGesture::Harvest : EGHWorkGesture::Mine, Point);
        break;
    }
    case A::Start:
        Session.SetOperating(true);
        [[fallthrough]];
    case A::Craft:
        Hands.ShowGesture(EGHWorkGesture::Operate);
        break;
    case A::BuildMill:
        Hands.ShowGesture(EGHWorkGesture::Place);
        break;
    case A::Collect:
        Hands.ShowGesture(EGHWorkGesture::Pickup);
        break;
    default: break;
    }
    return R::Success;
}

void FGHJourneyService::Defeated(AGHTrainingBeast& Beast, const TArray<AGHPlanetCharacter*>& Players)
{
    using namespace GH::Journey;
    for (const auto* Player : Players)
    {
        auto* PC = Player->GetController();
        auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
        if (!Session || Session->LastDefeat >= Beast.Encounter()) continue;
        auto& J = Session->Journal;
        auto* Camp = J.Camp.Get();
        const auto* Identity = Player->GetPlayerState();
        if (!IsValid(Camp) || Camp->Beast != &Beast || J.Revision == MAX_int32 ||
            !Identity || J.PendingLoot == MAX_int32) continue;
        // 营地只维护一只训练兽。一次遭遇每人抽一次，交换出手、遍历或领取顺序不影响个人结果。
        const uint64 DrawId = GH::Rewards::MakeDrawId(Beast.Encounter(), Identity->GetPlayerId());
        const auto* World = Beast.GetWorld();
        const auto Ticket = GH::Rewards::Ticket(Camp->SessionSeed, DrawId, 1, TotalWeight(World));
        if (!Ticket) continue;
        const int32 Amount = Drop(*Ticket,World);
        if (!Amount) continue;
        Session->LastDefeat = Beast.Encounter();
        const auto* Tuning = World->GetSubsystem<UGHDebugTuning>();
        Session->Drops.Add(UGHJourney::FDrop{DrawId, Amount, Tuning ? Tuning->Revision(EGHParam::LootOne) : 0});
        J.PendingLoot = Session->Drops.Num();
        J.LootMetal = Session->Drops[0].Amount;
        // 同一营地接受委托即加入该场公开狩猎，只接收训练兽确认的有效参与者。
        if (J.Quest == EGHQuest::Active) Advance(EGHAction::Attack, J,World);
        ++J.Revision;
        PC->ForceNetUpdate();
    }
}
