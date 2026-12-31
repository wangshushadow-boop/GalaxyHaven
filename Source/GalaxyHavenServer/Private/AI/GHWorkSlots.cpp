#include "AI/GHWorkSlots.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SmartObjectComponent.h"
#include "SmartObjectRequestTypes.h"
#include "SmartObjectSubsystem.h"

static const FVector3f WorkOffset(0, -150, 0);

FVector FGHWorkSlots::WorkPoint(const AGHFieldStation& Station)
{
    return Station.GetActorTransform().TransformPosition(FVector(WorkOffset));
}

FVector FGHWorkSlots::ApproachDelta(const AGHPlanetCharacter& Worker, FVector Goal)
{
    const auto Delta = FVector::VectorPlaneProject(Goal - Worker.GetActorLocation(),
        Worker.GetCharacterMovement()->GetGravityDirection());
    return Delta.SizeSquared() <= FMath::Square(Worker.GetCapsuleComponent()->GetScaledCapsuleRadius())
        ? FVector::ZeroVector : Delta;
}

bool FGHWorkSlots::Arrived(const AGHFieldStation& Station, const AGHPlanetCharacter& Worker)
{
    const auto* Move = Worker.GetCharacterMovement();
    const auto Goal = WorkPoint(Station);
    // 上下层的切向距离也可能为零，提交时复核脚底高度。
    const auto Height = (Goal - Worker.GetActorLocation()).Dot(Move->GetGravityDirection());
    return Move->IsMovingOnGround() && ApproachDelta(Worker, Goal).IsZero() &&
        FMath::Abs(Height - Worker.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) <= Move->MaxStepHeight;
}

AGHPlanetCharacter* FGHWorkSlots::SpawnWorker(AGHFieldStation& Station)
{
    auto* World = Station.GetWorld();
    if (!World || World->GetNetMode() != NM_DedicatedServer || !Station.IsAreaActive()) return nullptr;
    const auto Frame = GH::Planet::FrameFor(World);
    const auto Goal = WorkPoint(Station);
    // 公共工位只有最后几米的短途。复用地表逐米探地和角色胶囊扫掠，不占用工位等路。
    for (const FVector Side : {-Station.GetActorRightVector(), Station.GetActorForwardVector(), -Station.GetActorForwardVector()})
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(GHWorkerPathProbe);
        const FVector Route[] = {Frame.ToLocal(Goal + Side * 280.), Frame.ToLocal(Goal)};
        const auto Path = GH::Planet::SampleWalkablePath(*World, Route);
        if (Path.IsEmpty()) continue;
        const FVector Up = Frame.UpAt(Path[0]);
        const FVector Start = Path[0] + Up * GH::Planet::GroundClearanceCm;
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
        const auto Facing = FRotationMatrix::MakeFromZX(Up, -Side).Rotator();
        auto* Worker = World->SpawnActor<AGHPlanetCharacter>(Start, Facing, Params);
        if (!IsValid(Worker)) continue;
        auto* Move = Worker->GetCharacterMovement();
        Move->bRunPhysicsWithNoController = true;
        Move->SetMovementMode(MOVE_Falling);
        return Worker;
    }
    return nullptr;
}

// UE 的事件委托位于运行时工位表中。广播期间允许撤销、归还，禁止注册新组件，
// 已摘除的组件等最外层调用返回再销毁。销毁回调也可能继续摘除其他工位。
struct FGHWorkSlots::FOperation
{
    explicit FOperation(FGHWorkSlots& InSlots) : Slots(InSlots), Guard(Slots.bInOperation, true) {}
    ~FOperation()
    {
        if (Guard.GetOriginalValue()) return;
        while (!Slots.PendingDestroy.IsEmpty())
            if (auto* Component = Slots.PendingDestroy.Pop(EAllowShrinking::No).Get())
                Component->DestroyComponent();
    }

    FGHWorkSlots& Slots;
    TGuardValue<bool> Guard;
};

USmartObjectComponent* FGHWorkSlots::FindOrRegister(AGHFieldStation& Station)
{
    if (!Station.GetWorld() || !Station.HasAuthority() || Station.GetNetMode() != NM_DedicatedServer) return {};
    auto* System = Station.GetWorld()->GetSubsystem<USmartObjectSubsystem>();
    if (!System || (Subsystem.IsValid() && Subsystem.Get() != System)) return {};
    Subsystem = System;
    const FObjectKey Key(&Station);
    if (const auto* Existing = Stations.Find(Key); Existing && Existing->Component.IsValid())
        return Existing->Component.Get();

    // 只有工人实际到达的设施才需要交互位，各组件共享一份瞬态定义。
    if (!Definition.IsValid())
    {
        auto* Asset = NewObject<USmartObjectDefinition>(System, NAME_None, RF_Transient);
        auto& Position = Asset->DebugAddSlot();
        Position.Offset = WorkOffset;
        Position.Rotation = FRotator3f(0, 90, 0);
        Position.BehaviorDefinitions.Add(NewObject<UGHWorkSlotBehavior>(Asset));
        if (!Asset->Validate()) return {};
        Definition = Asset;
    }
    auto* Component = NewObject<USmartObjectComponent>(&Station, NAME_None, RF_Transient);
    Component->SetupAttachment(Station.GetRootComponent());
    Component->SetDefinition(Definition.Get());
    Stations.Add(Key, FSlot{Component, {}});
    Component->RegisterComponent();
    if (!Stations.Contains(Key)) return {};
    if (!IsValid(Component) || !Component->IsRegistered())
    {
        Unregister(Station);
        return {};
    }
    return Component;
}

TOptional<FSmartObjectClaimHandle> FGHWorkSlots::TryOccupy(AGHFieldStation& Station, AGHPlanetCharacter& Worker)
{
    if (bInOperation || !IsValid(&Station) || Station.IsActorBeingDestroyed() || !IsValid(&Worker) ||
        Worker.IsActorBeingDestroyed() || Worker.Health() <= 0 || Worker.GetWorld() != Station.GetWorld() ||
        !Station.InReach(Worker)) return {};
    FOperation Operation(*this);
    const FObjectKey Key(&Station);
    auto* Component = FindOrRegister(Station);
    auto* System = Subsystem.Get();
    if (!System || !Component || !IsValid(&Worker) || Worker.IsActorBeingDestroyed()) return {};
    const auto Handle = Component->GetRegisteredHandle();
    if (!Handle.IsValid()) return {};

    // 同一范围内可能存在别人的锯木厂，必须按组件实例筛选，不能只匹配设施定义。
    FSmartObjectRequest Request;
    // 空间索引按槽位包围盒查询，子系统还会要求组件原点严格位于查询盒内。
    Request.QueryBox = (Component->GetSmartObjectBounds() + Station.GetActorLocation()).ExpandBy(1.);
    Request.Filter.Predicate = [Handle](FSmartObjectHandle Candidate) { return Candidate == Handle; };
    Request.Filter.BehaviorDefinitionClasses.Add(UGHWorkSlotBehavior::StaticClass());
    const FSmartObjectActorUserData User(&Worker);
    const auto Context = FConstStructView::Make(User);
    TArray<FSmartObjectRequestResult> Results;
    if (!System->FindSmartObjects(Request, Results, Context)) return {};
    const auto Claim = System->MarkSlotAsClaimed(Results[0].SlotHandle, Request.Filter.ClaimPriority, Context);
    if (!Claim.IsValid() || !System->IsSmartObjectSlotValid(Claim.SlotHandle)) return {};
    if (!Stations.Contains(Key) || !System->MarkSlotAsOccupied<UGHWorkSlotBehavior>(Claim))
    {
        if (System->IsSmartObjectSlotValid(Claim.SlotHandle) &&
            System->GetSlotState(Claim.SlotHandle) == ESmartObjectSlotState::Claimed)
            System->MarkSlotAsFree(Claim);
        return {};
    }
    auto* Slot = Stations.Find(Key);
    if (!Slot || Slot->Component.Get() != Component || Component->GetRegisteredHandle() != Handle)
    {
        if (System->IsSmartObjectSlotValid(Claim.SlotHandle)) System->MarkSlotAsFree(Claim);
        return {};
    }
    Slot->Claim = Claim;
    return Claim;
}

bool FGHWorkSlots::IsOccupied(const FSmartObjectClaimHandle& Claim, const AGHFieldStation& Station,
    const AGHPlanetCharacter& Worker) const
{
    const auto* Slot = Stations.Find(FObjectKey(&Station));
    const auto* System = Subsystem.Get();
    if (!Claim.IsValid() || !System || !Slot || Slot->Claim != Claim || !Slot->Component.IsValid() ||
        Slot->Component->GetRegisteredHandle() != Claim.SmartObjectHandle || !IsValid(&Station) || !IsValid(&Worker))
        return false;
    bool bHeld = false;
    System->ReadSlotData(Claim.SlotHandle, [&](FConstSmartObjectSlotView View)
    {
        const auto* User = View.GetUserData().GetPtr<const FSmartObjectActorUserData>();
        bHeld = View.IsEnabled() && View.GetState() == ESmartObjectSlotState::Occupied &&
            User && User->UserActor.Get() == &Worker;
    });
    return bHeld;
}

void FGHWorkSlots::Release(const FSmartObjectClaimHandle& Claim)
{
    auto* System = Subsystem.Get();
    if (!System || !Claim.IsValid() || !System->IsSmartObjectSlotValid(Claim.SlotHandle)) return;
    auto* Component = System->GetSmartObjectComponent(Claim);
    if (!Component) return;
    auto* Slot = Stations.Find(FObjectKey(Component->GetOwner()));
    // UE 释放时会移出占用者数据。先核对完整令牌，迟到的旧请求不能触碰新占用。
    if (!Slot || Slot->Claim != Claim || Slot->Component.Get() != Component) return;
    FOperation Operation(*this);
    const FSlot Held = *Slot;
    Slot->Claim.Invalidate();
    Held.FreeClaim(System);
}

void FGHWorkSlots::FSlot::FreeClaim(USmartObjectSubsystem* System) const
{
    if (System && Claim.IsValid() && System->IsSmartObjectSlotValid(Claim.SlotHandle) &&
        Component.IsValid() && System->GetSmartObjectComponent(Claim) == Component.Get() &&
        System->GetSlotState(Claim.SlotHandle) == ESmartObjectSlotState::Occupied)
        System->MarkSlotAsFree(Claim);
}

void FGHWorkSlots::Unregister(AGHFieldStation& Station)
{
    FSlot Detached;
    if (!Stations.RemoveAndCopyValue(FObjectKey(&Station), Detached)) return;
    FOperation Operation(*this);
    PendingDestroy.Add(Detached.Component);
    Detached.FreeClaim(Subsystem.Get());
}

void FGHWorkSlots::Reset()
{
    FOperation Operation(*this);
    auto Detached = MoveTemp(Stations);
    const auto PreviousSystem = Subsystem;
    Definition.Reset();
    Subsystem.Reset();
    for (auto& Entry : Detached)
    {
        PendingDestroy.Add(Entry.Value.Component);
        Entry.Value.FreeClaim(PreviousSystem.Get());
    }
}
