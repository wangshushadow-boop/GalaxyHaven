#pragma once

#include "Building/GHBlueprintTypes.h"

// 本地设计编辑。编号均为当前设计内的 1 基编号，0 表示隐式根。
// 每次修改先在副本中验证，失败时保留原设计和输出参数。现场施工仍由专服复核。
namespace GH::Building::Assembly
{
    GALAXYHAVENGAMEPLAY_API int32 Owner(const FBlueprintDesign& Design, int32 PartId);
    GALAXYHAVENGAMEPLAY_API TArray<int32> Members(const FBlueprintDesign& Design, int32 GroupId);
    GALAXYHAVENGAMEPLAY_API EPlacement Group(FBlueprintDesign& Design, TConstArrayView<int32> Ids, int32& GroupId);
    GALAXYHAVENGAMEPLAY_API EPlacement Ungroup(FBlueprintDesign& Design, int32 GroupId);
    GALAXYHAVENGAMEPLAY_API EPlacement Transform(FBlueprintDesign& Design, int32 GroupId, FIntVector DeltaCm, int32 Quarters);
    GALAXYHAVENGAMEPLAY_API EPlacement Remove(FBlueprintDesign& Design, int32 GroupId);
    GALAXYHAVENGAMEPLAY_API EPlacement Replace(FBlueprintDesign& Design, int32 GroupId, const FBlueprintDesign& Child);
    GALAXYHAVENGAMEPLAY_API EPlacement Append(FBlueprintDesign& Design, const FBlueprintDesign& Child,
        int32& GroupId, int32 HostId = 0);
    GALAXYHAVENGAMEPLAY_API EPlacement Extract(const FBlueprintDesign& Design, int32 GroupId, FBlueprintDesign& Out);
    GALAXYHAVENGAMEPLAY_API EPlacement Subset(const FBlueprintDesign& Design, TConstArrayView<int32> Ids,
        int32 BaseId, FBlueprintDesign& Out);
}
