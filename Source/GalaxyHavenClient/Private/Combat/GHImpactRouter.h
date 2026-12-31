#pragma once

#include "Combat/GHImpactEvent.h"
#include "Subsystems/WorldSubsystem.h"
#include <utility>
#include "GHImpactRouter.generated.h"

namespace GH::HitFeedbackTests { struct FRun; }
class AGHPlanetCharacter;
class UAudioComponent;
class UDynamicMeshComponent;
class UPrimitiveComponent;
class UMaterialInterface;
class USoundAttenuation;
struct FGHActionView;
enum class EGHParam : uint16;
enum class EGHShotSurface : uint8 { Rock, Soil, Metal, Wood };

struct FGHImpactShake
{
    double Degrees = 0., Duration = 0., Side = 0.;
    bool bPlayed = false;
};

struct FGHTargetReaction
{
    FVector Normal;
    float Strength, Hold, Duration, Late;
    bool bLift, bRanged;
};

struct FGHImpactStats
{
    int32 Received = 0, Hits = 0, LocalHits = 0, Duplicates = 0, Shakes = 0, AttackShakes = 0;
    int32 Misses = 0, Expired = 0, Stale = 0, Reactions = 0, Bursts = 0, Numbers = 0, Sounds = 0;
};

// 只调整这一次上身采样。反击方向为本地分量，攻守同时发生时互不覆盖。
struct FGHImpactPose
{
    int64 Sequence = 0;
    float StopMs = 0, Back = 0, Side = 0;
    FName ReactionClip;
    float ReactionPhase = 0, ReactionWeight = 0;
};

UCLASS()
class UGHImpactRouter final : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual bool IsTickable() const override;
    virtual TStatId GetStatId() const override;

    FGHImpactPose Pose(AGHPlanetCharacter& Pawn, const FGHActionView& View, bool bStrike);
    static constexpr int32 ChargeFlashMs = 220;
    void Blade(AGHPlanetCharacter& Pawn, const FGHActionView& View, FVector Base, FVector Tip);
    void TraceContact(AGHPlanetCharacter& Pawn, const FGHActionView& View, FVector Start, FVector End);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnImpactShake, const AActor&, FGHImpactShake&);
    FOnImpactShake OnImpactShake;
    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTargetReaction, AActor&, const FGHTargetReaction&);
    FOnTargetReaction OnTargetReaction;
    float ComfortScale() const;
    FText CycleComfort();
    bool TakeArrow() { return std::exchange(bArrow,false); }
    bool TakeFirearm() { return std::exchange(bFirearm,false); }
    bool TakeTooFar() { return std::exchange(bTooFar,false); }
    FString Summary() const;
    const FGHImpactStats& Stats() const { return Counts; }

    struct FMark
    {
        TWeakObjectPtr<UDynamicMeshComponent> Mesh;
        TWeakObjectPtr<UPrimitiveComponent> Parent;
        EGHShotSurface Surface;
        FVector Point, Normal;
        double At;
    };
    struct FCue
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        TWeakObjectPtr<AActor> Other;
        FGHActionEpoch Epoch;
        int32 Encounter = 0, Lane = 0, Grade = 0;
        FVector LocalPoint = FVector::ZeroVector, Normal = FVector::ZeroVector;
        FVector Slash = FVector::ZeroVector;
        bool bIncoming = false, bSword = false, bGuard = false, bDowned = false, bHeavy = false;
        EGHImpactSource Source = EGHImpactSource::Melee;
        double Start = 0;
        float Burst = 0, Number = 0, Rise = 0, Size = 0;
        FString Label;
        bool IsCurrent() const;
    };
    struct FBlade
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        int32 Life, Instance;
        double At, Duration;
        FVector Base, Tip;
        bool bHeavy, bFinisher;
        int32 ChargePress = 0;
    };
    struct FContact
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        int32 Life, Press, OffsetMs;
        FVector Start, End;
    };
    struct FSample
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        TWeakObjectPtr<AActor> Other;
        int32 Life = 0, Encounter = 0, Press = 0, Instance = 0, Revision = 0, Applied = 0;
        int64 Sequence = 0, Server = 0, Age = 0;
        float Distance = 0, Angle = 0, Height = 0;
        FVector Point = FVector::ZeroVector, Origin = FVector::ZeroVector, Forward = FVector::ZeroVector;
        FVector Center = FVector::ZeroVector, Up = FVector::ZeroVector;
        float Reach = 0, Radius = 0, HalfAngle = 0;
        EGHImpactOutcome Outcome{};
        EGHMissReason Reason{};

        bool Matches(const FContact& Contact) const
        {
            return Pawn == Contact.Pawn && Life == Contact.Life && Press == Contact.Press;
        }
    };

    // 仅借用当前帧的反馈记录。生命周期、采样和过期清理仍由战斗子系统管理。
    struct FVisuals
    {
        TConstArrayView<FMark> Marks;
        TConstArrayView<FCue> Cues;
        TConstArrayView<FBlade> Blades;
        TConstArrayView<FContact> Contacts;
        const FSample* Debug;
    };
    FVisuals Visuals() const { return {Marks, Cues, Blades, Contacts, SelectedSample()}; }

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FGHHitRaceTest;
    friend struct GH::HitFeedbackTests::FRun;
#endif
    enum class EAudio : uint8 { Swing, Slash, Punch, Slice, Block, Break, Ranged, Rock, Soil, Metal, Wood };
    TArray<FMark> Marks;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> MarkMaterial;
    int32 TerrainRevision = INDEX_NONE;
    void HitSurface(AGHPlanetCharacter& Pawn, FVector Point, FVector Normal);
    void UpdateMarks(double Now);
    void ClearMarks();
    struct FVoice
    {
        TWeakObjectPtr<UAudioComponent> Component;
        EGHParam Volume;
        bool bOwner;
    };
    struct FSource
    {
        FGHActionEpoch Epoch;
        int64 Last = 0;
        uint64 Mask[2]{};
        bool Accept(int64 Sequence);

        int32 Swing = 0, Press = 0, Instance = 0;
        int64 Sequence = 0;
        double StopUntil = 0, ReactionAt = 0;
        float Duration = 0, Hold = 0;
        FVector2f Reaction = FVector2f::ZeroVector;
        FName ReactionClip;
    };
    struct FPending
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        TWeakObjectPtr<AActor> Other;
        FGHImpactEvent Event;
        double Until;
    };
    TMap<TWeakObjectPtr<AGHPlanetCharacter>, FSource> Sources;
    TArray<FPending> Pending;
    TArray<FCue> Cues;
    TArray<FBlade> Blades;
    TArray<FVoice> Voices;
    UPROPERTY(Transient) TObjectPtr<USoundAttenuation> Falloff;
    TArray<FContact> Contacts;
    TArray<FSample> Samples;
    void Record(AGHPlanetCharacter& Pawn, const FGHImpactEvent& Event);
    const FSample* SelectedSample() const;
    float ClosestGap(const FSample& Sample, int32& Offset) const;
    FGHImpactStats Counts;
    bool bArrow = false, bFirearm = false, bTooFar = false;
    int32 Comfort = 0;
    int64 LastSeq = 0, LastAge = 0;
    int32 LastDamage = 0;

    float Value(EGHParam Id) const;
    void Receive(AGHPlanetCharacter& Pawn, const FGHImpactEvent& Event);
    void Present(AGHPlanetCharacter& Pawn, const FGHImpactEvent& Event, FSource& Source);
    void Sound(EAudio Kind, FVector Point, int32 Grade, bool bOwner);
    void UpdateVoices();
};
