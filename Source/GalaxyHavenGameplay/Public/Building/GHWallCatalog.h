#pragma once

#include "CoreMinimal.h"
#include "GHWallCatalog.generated.h"

// 加固配方只影响扣料。建成后仍为同一种石墙，槽位、承重和蓝图格式不变。
USTRUCT()
struct FGHWallDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Label;
    UPROPERTY() TArray<int32> Costs;
    UPROPERTY(NotReplicated) bool bUseStonePrice = false;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWallCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() TArray<FGHWallDefinition> Entries;
    const FGHWallDefinition* Find(int32 Id) const;
    bool CaptureValues(const UWorld* World);
};

UCLASS(Config=Game)
class UGHWallSettings final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) TArray<FString> Entries;
};

namespace GH::Building
{
    inline constexpr int32 DefaultStoneWall = 9001;
    FString BuildWallCatalog(TConstArrayView<FString> Rows, FGHWallCatalog& Out, const UWorld* World = nullptr);
    FString LoadWallCatalog(FGHWallCatalog& Out, const UWorld* World);
}
