#include "Planet/GHPlanetMovement.h"
#include "Planet/GHHomeScene.h"
#include "Building/GHHomeBuilding.h"
#include "GameFramework/Character.h"

namespace
{
    class FPlanetMove final : public FSavedMove_Character
    {
    public:
        virtual void SetMoveFor(ACharacter* Character, float Delta, const FVector& Accel,
            FNetworkPredictionData_Client_Character& Data) override
        {
            Super::SetMoveFor(Character, Delta, Accel, Data);
            bSprint = CastChecked<UGHPlanetMovement>(Character->GetCharacterMovement())->bSprinting;
        }

        virtual uint8 GetCompressedFlags() const override
        {
            return Super::GetCompressedFlags() | (bSprint ? FLAG_Custom_0 : 0);
        }

    private:
        using Super = FSavedMove_Character;
        bool bSprint = false;
    };

    class FPlanetPrediction final : public FNetworkPredictionData_Client_Character
    {
    public:
        using FNetworkPredictionData_Client_Character::FNetworkPredictionData_Client_Character;
        virtual FSavedMovePtr AllocateNewMove() override { return FSavedMovePtr(new FPlanetMove()); }
    };
}

FNetworkPredictionData_Client* UGHPlanetMovement::GetPredictionData_Client() const
{
    if (!ClientPredictionData)
        const_cast<UGHPlanetMovement*>(this)->ClientPredictionData = new FPlanetPrediction(*this);
    return ClientPredictionData;
}

void UGHPlanetMovement::UpdateFromCompressedFlags(uint8 Flags)
{
    Super::UpdateFromCompressedFlags(Flags);
    bSprinting = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
}

float UGHPlanetMovement::GetMaxSpeed() const
{
    if (bSprinting && (IsMovingOnGround() || IsFalling())) return 700.f;
    return Super::GetMaxSpeed();
}

void UGHPlanetMovement::SetBase(FMovementBaseInterfaceData* Base, FName Bone, bool bNotifyActor)
{
    // 静态地表只参与落脚检测，不将本地网格组件作为移动平台发给其他进程。
    if (Base && Base->IsValid() && Cast<AGHHomeScene>(Base->GetMovementBaseObjectOwner()))
    {
        const auto* Component = Cast<UPrimitiveComponent>(Base->GetMovementBaseObject());
        if (Component && (Component->ComponentHasTag(TEXT("HomeSurface")) ||
            Component->IsA<UGHBuildingBox>())) Base = nullptr;
    }
    Super::SetBase(Base, Bone, bNotifyActor);
}

void UGHPlanetMovement::PerformMovement(float DeltaSeconds)
{
    if (UpdatedComponent)
    {
        const FVector Down = (GH::Planet::HomeCenter - UpdatedComponent->GetComponentLocation()).GetSafeNormal();
        if (!Down.IsNearlyZero()) SetGravityDirection(Down);
    }
    Super::PerformMovement(DeltaSeconds);
}
