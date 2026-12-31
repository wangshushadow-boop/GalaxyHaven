#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "GameFramework/PlayerController.h"
#include "Players/GHPlayerSession.h"
#include "Planet/GHPlanetCharacter.h"

UGHDebugComponent::FAuthorize UGHDebugComponent::Authorize;
UGHDebugComponent::FDecide UGHDebugComponent::Decide;
UGHDebugComponent::FClosed UGHDebugComponent::Closed;

UGHDebugComponent::UGHDebugComponent()
{
    SetIsReplicatedByDefault(true);
}

UGHDebugTuning* UGHDebugComponent::Tuning() const
{
    return GetWorld() ? GetWorld()->GetSubsystem<UGHDebugTuning>() : nullptr;
}

void UGHDebugComponent::BeginPlay()
{
    Super::BeginPlay();
    if (GH::Debug::Enabled() && GetNetMode() == NM_Client &&
        CastChecked<APlayerController>(GetOwner())->IsLocalController())
    {
#if DO_ENABLE_NET_TEST && !UE_BUILD_TEST
        using P = EGHParam;
        auto* Store = Tuning();
        if (GEngine) Store->SetBaseline(P::FrameCap, GEngine->GetMaxFPS());
        if (const auto* Driver = GetWorld()->GetNetDriver())
        {
            const auto& S = Driver->PacketSimulationSettings;
            Store->SetBaseline(P::NetDelay, S.PktLag);
            Store->SetBaseline(P::NetVariance, S.PktLagVariance);
            Store->SetBaseline(P::NetLoss, S.PktLoss);
        }
        Store->Changed.AddWeakLambda(this, [this, Store](P Id)
        {
            if (Id == P::FrameCap && GEngine) GEngine->SetMaxFPS(float(Store->Get(Id)));
            if (Id != P::NetDelay && Id != P::NetVariance && Id != P::NetLoss) return;
            if (auto* Driver = GetWorld()->GetNetDriver())
            {
                auto S = Driver->PacketSimulationSettings;
                S.PktLag = int32(Store->Get(P::NetDelay));
                S.PktLagVariance = int32(Store->Get(P::NetVariance));
                S.PktLoss = int32(Store->Get(P::NetLoss));
                Driver->SetPacketSimulationSettings(S);
            }
        });
#endif
        ServerHello(FPlatformMisc::GetEnvironmentVariable(TEXT("GH_DEBUG_TICKET")));
    }
}

void UGHDebugComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Session && GetOwner()->HasAuthority()) Closed.ExecuteIfBound(*this);
    if (GH::Debug::Enabled() && GetNetMode() == NM_Client && Tuning())
    {
        Tuning()->Changed.RemoveAll(this);
        if (GEngine && Tuning()->HasOverride(EGHParam::FrameCap))
            GEngine->SetMaxFPS(float(Tuning()->Baseline(EGHParam::FrameCap)));
    }
    Selection = {};
    Session = 0;
    bWriter = false;
    Receipt.Clear();
    Super::EndPlay(Reason);
}

void UGHDebugComponent::ServerHello_Implementation(const FString& Ticket)
{
    if (!GH::Debug::Enabled() || GetNetMode() != NM_DedicatedServer || Ticket.Len() > 128 ||
        !Authorize.IsBound() || !Tuning() || Session) return;
    const auto* Player = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (!Player || !Player->IsBound()) return;
    Session = FMath::Max(1, int32(FGuid::NewGuid().A & MAX_int32));
    bWriter = Authorize.Execute(*this, Ticket);
    ClientSnapshot(Tuning()->Snapshot(Session), bWriter);
}

void UGHDebugComponent::ClientSnapshot_Implementation(const FGHDebugSnapshot& State, bool bWritable)
{
    if (!GH::Debug::Enabled() || (Session && State.Session != Session) || !Tuning()) return;
    if (!Tuning()->Receive(State)) return;
    bWriter = bWritable;
    Session = State.Session;
}

void UGHDebugComponent::ClientPatch_Implementation(int32 ExpectedSession, int32 Version,
    const TArray<FGHDebugChange>& Changes)
{
    if (GH::Debug::Enabled() && Session && Session == ExpectedSession && Tuning() &&
        !Tuning()->ReceivePatch(Version, Changes))
        ServerRefresh(Session);
}

void UGHDebugComponent::ServerRefresh_Implementation(int32 ExpectedSession)
{
    if (!GH::Debug::Enabled() || !Session || Session != ExpectedSession || !Tuning()) return;
    const double Now = FPlatformTime::Seconds();
    if (Now < RefreshAfter) return;
    RefreshAfter = Now + 1.;
    ClientSnapshot(Tuning()->Snapshot(Session), bWriter);
}

int32 UGHDebugComponent::Submit(const TArray<FGHDebugChange>& Changes, int32 Base)
{
    if (!GH::Debug::Enabled() || Changes.IsEmpty() || Changes.Num() > GH::Debug::MaxBatchChanges ||
        !GH::Debug::Valid(Changes[0].Id()) || !Tuning() || Sequence == MAX_int32) return 0;
    const auto Id = Changes[0].Id();
    const bool bLocal = GH::Debug::Def(Id).Local();
    if (!bLocal && !CanWrite()) return 0;
    FGHDebugBatch Batch;
    Batch.Session = Session;
    Batch.Request = ++Sequence;
    Batch.Base = Base == INDEX_NONE ? Tuning()->Revision(Id) : Base;
    Batch.Changes = Changes;
    if (bLocal) ClientReply_Implementation(Tuning()->Apply(Batch, true));
    else ServerApply(Batch);
    return Batch.Request;
}

// 旁观者不复制控制代次。只在有写权限的调试窗口选中远端玩家时向专服取一次快照。
void UGHDebugComponent::Inspect(AGHPlanetCharacter& Pawn)
{
    Selection.Capture(Pawn);
    if (Pawn.IsLocallyControlled()) return;
    Selection.Control = 0;
    if (CanWrite()) ServerInspect(&Pawn);
}

void UGHDebugComponent::ServerInspect_Implementation(AGHPlanetCharacter* Pawn)
{
    if (!CanWrite() || !IsValid(Pawn) || Pawn->GetWorld() != GetWorld()) return;
    const auto Actor = FGHActorIntent::From(Pawn->GetController());
    if (Actor.Source.Get() == Pawn) ClientInspected(Actor);
}

void UGHDebugComponent::ClientInspected_Implementation(const FGHActorIntent& Actor)
{
    const auto* Pawn = Selection.Source.Get();
    if (CanWrite() && Pawn && !Pawn->IsLocallyControlled() && Actor.Source.Get() == Pawn && Actor.Life == Selection.Life)
        Selection = Actor;
}

int32 UGHDebugComponent::Command(const FString& Name, int32 Target, const FGHActorIntent& Actor, double Argument)
{
    if (!GH::Debug::Enabled() || !CanWrite() || Name.IsEmpty() || Name.Len() > 64 ||
        !FMath::IsFinite(Argument) || Sequence == MAX_int32) return 0;
    FGHDebugBatch Batch;
    Batch.Session = Session;
    Batch.Request = ++Sequence;
    Batch.Command = Name;
    Batch.Argument = Argument;
    Batch.Target = Target;
    Batch.Actor = Actor;
    ServerApply(Batch);
    return Batch.Request;
}

void UGHDebugComponent::ServerApply_Implementation(const FGHDebugBatch& Batch)
{
    if (!GH::Debug::Enabled() || GetNetMode() != NM_DedicatedServer) return;
    FGHDebugReply Reply;
    Reply.Status = TEXT("Denied");
    if (CanWrite() && Batch.Session == Session && Decide.IsBound())
        Reply = Decide.Execute(*this, Batch);
    Reply.Request = Batch.Request;
    Reply.Session = Session;
    // 日常只复制本批的生效值，初次连接及版本断档才发送完整快照。
    if (!Reply.bReplay && Reply.Status == TEXT("Applied") && Batch.Command.IsEmpty())
    {
        for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
            if (auto* PC = It->Get())
                if (auto* Peer = PC->FindComponentByClass<UGHDebugComponent>(); Peer && Peer->Session)
                    Peer->ClientPatch(Peer->Session, Reply.Revision, Reply.Values);
    }
    ClientReply(Reply);
}

void UGHDebugComponent::ClientReply_Implementation(const FGHDebugReply& Reply)
{
    if (Reply.Session != Session) return;
    if (Reply.Request >= LastReply.Request) LastReply = Reply;
    Receipt.Broadcast(Reply);
}
