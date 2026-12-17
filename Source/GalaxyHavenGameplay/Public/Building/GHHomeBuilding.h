#pragma once

#include "CoreMinimal.h"
#include "Components/BoxComponent.h"
#include "GHHomeBuilding.generated.h"

class UGHBuildingBox;

namespace GH::Building
{
    enum class EPart : uint8 { Foundation, Wall, Post, Beam, Roof };

    struct FMotion
    {
        FTransform Pose;
        FVector Velocity = FVector::ZeroVector;
        FVector Spin = FVector::ZeroVector;
    };

    // 局部原点在地基上表面中心，+Z 朝向地表外侧，单位厘米。
    struct GALAXYHAVENGAMEPLAY_API FPiece
    {
        EPart Kind = EPart::Foundation;
        FTransform Floor = FTransform::Identity;
        int32 Slot = 0;
        double FoundationDepth = 40;
        // 地基下方的九个采样点。拆下、脱落的构件都不再提供连接。
        uint16 Contacts = 0x1ff;
        bool bRemoved = false;
        TSharedPtr<FMotion> Motion;
        TWeakObjectPtr<UGHBuildingBox> Body;
        bool Fixed() const { return !bRemoved && !Motion; }
        bool Supports(const FPiece& Upper) const;
        double MassKg() const;
        FVector Extent() const;
        FTransform Pose() const;
    };

    enum class EPlacement : uint8 { Ready, Miss, TooFar, Blocked, NeedFloor, NeedSupport, Uneven, Occupied, Overload };

    // 同一放置规则同时用于预览和提交，试放不会改变已建构件。
    GALAXYHAVENGAMEPLAY_API TArray<int32> Failures(const TArray<FPiece>& Pieces, const FTransform& Floor,
        const FPiece* Candidate = nullptr);

    GALAXYHAVENGAMEPLAY_API EPlacement Plan(const UWorld& World, FVector Center, const TArray<FPiece>& Pieces,
        const FHitResult& Hit, EPart Kind, int32 Turns, FPiece& Out);
}

// 由碰撞直接定位家园中的构件，预览不参与射线与物理查询。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHBuildingBox : public UBoxComponent
{
    GENERATED_BODY()
public:
    UGHBuildingBox();
    int32 PieceIndex = INDEX_NONE;
    void Bind(int32 Index, FVector Center);
    void StartFall(const GH::Building::FPiece& Piece);
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UFUNCTION()
    void Impact(UPrimitiveComponent* Self, AActor* OtherActor, UPrimitiveComponent* Other, FVector Impulse, const FHitResult& Hit);
    FVector Origin;
    FVector PendingImpulse = FVector::ZeroVector;
    TSharedPtr<GH::Building::FMotion> Motion;
};
