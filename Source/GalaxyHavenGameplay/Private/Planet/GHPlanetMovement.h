#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHMovementRules.h"
#include "Planet/GHPlanetCharacter.h"
#include "GHPlanetMovement.generated.h"

struct FGHTravelStep
{
    EGHTraversal Action = EGHTraversal::None;
    FVector Direction = FVector::ZeroVector;
    int16 BackRollDegrees = 0;
    float Elapsed = 0;
    float Cooldown = 0;
    float Duration = 0;
    float BaseSpeed = 0;
    float Curve = 0;
    float MoveTime = 0;
    float FirstDelta = 0;
    void Start(EGHTraversal Type, const FGHMoveRules& Rules, float Stamp = 0.f, float Delta = 0.f);
    void Confirm(const FGHTraversalState& State);
    FVector ClimbDirection() const { return Action == EGHTraversal::Climb ? Direction : FVector::ZeroVector; }
    void SetClimb(const FVector& Inward);
    float Phase() const { return Duration > 0 ? FMath::Clamp(Elapsed / Duration, 0.f, 1.f) : 0.f; }
    float Speed() const;
    float Limit() const;
};

// 同一包可以同时携带新输入、待合并步和补发步，三者的控制期可能不同。
struct FGHNetworkMove final : FCharacterNetworkMoveData
{
    FGHActionEpoch Epoch;
    virtual void ClientFillNetworkMoveData(const FSavedMove_Character& Saved, ENetworkMoveType Type) override;
    virtual bool Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* Map, ENetworkMoveType Type) override;
};

struct FGHNetworkMoves final : FCharacterNetworkMoveDataContainer
{
    FGHNetworkMove Inputs[3];
    FGHNetworkMoves()
    {
        NewMoveData = &Inputs[0];
        PendingMoveData = &Inputs[1];
        OldMoveData = &Inputs[2];
    }
};

// 确认和校正都属于原移动步。攀附和自由落体共用 MOVE_Falling，校正另带朝墙方向。
struct FGHMoveResponse final : FCharacterMoveResponseDataContainer
{
    FGHActionEpoch Epoch;
    FVector_NetQuantizeNormal Inward = FVector::ZeroVector;
    void Capture(const FClientAdjustment& Pending, float TimeStamp, FGHActionEpoch Source, const FGHTravelStep& Step);
    virtual bool Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* Map) override;
};

// 每个预测、重放及服务端移动步都根据当前位置更新球形重力。
UCLASS()
class UGHPlanetMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()
public:
    UGHPlanetMovement();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    bool bSprinting = false;
    bool bAiming = false;
    bool bRoll = false;
    bool bClimbJump = false;
    FGHTravelStep Step;
    const FGHMoveRules& Rules() const;
    const TSharedPtr<const FGHMoveRules>& Snapshot() const { return Active; }
    void UseSnapshot(const TSharedPtr<const FGHMoveRules>& NewRules);
    void RefreshRules();
    virtual void ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData) override;
    virtual void MoveAutonomous(float TimeStamp, float Delta, uint8 Flags, const FVector& Accel) override;
    virtual void ServerMoveHandleClientError(float TimeStamp, float Delta, const FVector& Accel,
        const FVector& Location, FMovementBaseInterfaceData* Base, FName Bone, uint8 ClientMode) override;
    virtual void ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse) override;
    virtual void OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData, float TimeStamp,
        FVector Location, FVector NewVelocity, FMovementBaseInterfaceData* Base, FName Bone, bool bHasBase,
        bool bRelative, uint8 ServerMode, FVector Gravity) override;
    int32 Corrections = 0;
    double PeakErrorCm = 0;
    virtual FRotator ComputeOrientToMovementRotation(const FRotator& Current, float Delta, FRotator& DeltaRot) const override;
    virtual void CalcVelocity(float Delta, float Friction, bool bFluid, float Braking) override;
    virtual FVector NewFallVelocity(const FVector& InitialVelocity, const FVector& Gravity, float DeltaTime) const override;
    virtual bool ClientUpdatePositionAfterServerUpdate() override;
    virtual float GetMaxSpeed() const override;
    virtual bool CanCrouchInCurrentState() const override;
    virtual bool CanAttemptJump() const override;
    virtual void SetBase(FMovementBaseInterfaceData* Base, FName Bone, bool bNotifyActor) override;
    virtual void PerformMovement(float DeltaSeconds) override;
    virtual void UpdateFromCompressedFlags(uint8 Flags) override;
    virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;
    virtual void ResetPredictionData_Server() override;

private:
    friend class FGHDebugMovementTest;
    FGHNetworkMoves Moves;
    FGHActionEpoch ProcessingEpoch;
    FGHMoveResponse Response;
    void UpdateClimb(AGHPlanetCharacter& Pawn, bool bWasClimbing);
    bool EnsureSweep(FVector From, FVector To, double ExtraCm) const;
    virtual bool MoveUpdatedComponentImpl(const FVector& Delta, const FQuat& NewRotation, bool bSweep,
        FHitResult* OutHit, ETeleportType Teleport) override;
    FBox ReadyCenters{ForceInit};
    void ApplyRules();
    void OnTuned(EGHParam Id);
    TSharedPtr<const FGHMoveRules> Active;
    struct FPrevious
    {
        double Until;
        TSharedPtr<const FGHMoveRules> Snapshot;
    };
    TArray<FPrevious> Previous;
};
