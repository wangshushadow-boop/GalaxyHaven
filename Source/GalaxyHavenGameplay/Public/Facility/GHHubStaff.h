#pragma once

#include "CoreMinimal.h"
#include "GHHubStaff.generated.h"

class AGHFieldStation;
class APawn;

UENUM()
enum class EGHHubService : uint8 { None, Guide, Quests, Skills, Shop, Flights, Homes };

// 静态服务角色随公共站点进出场。个人进度、商品与租约始终由原业务持有。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHAttendant
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHHubService Service = EGHHubService::None;
    UPROPERTY() FVector2D Offset = FVector2D::ZeroVector;
    UPROPERTY() FColor Uniform = FColor::White;

    FVector At(double Height) const { return FVector(Offset.X, Offset.Y, Height); }
    FBox Bounds() const { return FBox::BuildAABB(At(85.), FVector(40., 35., 95.)); }
    static const FGHAttendant* Nearest(TConstArrayView<FGHAttendant> Staff, FVector LocalPosition);
};

UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API UGHHubStaff final : public UObject
{
    GENERATED_BODY()
public:
    virtual void PostInitProperties() override;
    static TConstArrayView<FGHAttendant> At(const AGHFieldStation& Station);
    static const FGHAttendant* TalkTarget(const APawn& Actor);
    UPROPERTY(Config) TArray<FGHAttendant> Plaza;
    UPROPERTY(Config) TArray<FGHAttendant> Port;
};
