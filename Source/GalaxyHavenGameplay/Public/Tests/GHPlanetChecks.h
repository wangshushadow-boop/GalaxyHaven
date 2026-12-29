#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Crc.h"
#include "Planet/GHHomeTerrain.h"

namespace GH::Planet::Checks
{
    // 服务器与各客户端按相同顺序核对每个修改点的坐标、密度和回填材料。
    inline uint32 EditDigest(const FHomeTerrain& Field)
    {
        TArray<FIntVector> Keys;
        Field.GetChanges().GenerateKeyArray(Keys);
        Keys.Sort([](const FIntVector& A, const FIntVector& B)
        {
            if (A.X != B.X) return A.X < B.X;
            return A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z;
        });
        uint32 CRC = 0;
        for (const auto& Key : Keys)
        {
            CRC = FCrc::MemCrc32(&Key, sizeof(Key), CRC);
            const float Value = Field.GetChanges().FindChecked(Key);
            CRC = FCrc::MemCrc32(&Value, sizeof(Value), CRC);
            const uint8 Material = Field.FillAt(Key);
            CRC = FCrc::MemCrc32(&Material, sizeof(Material), CRC);
        }
        return CRC;
    }

    // 从不可变的初始树表定位，重开后仍需找到已断根的树。
    inline const FTree* ReopenTree(const FHomeTerrain& Field)
    {
        const FVector Center = Field.Landmarks().Plateau;
        const FTree* Best = nullptr;
        for (const auto& Tree : Field.Trees())
            if (!Best || FVector::DistSquared(Tree.RootM, Center) < FVector::DistSquared(Best->RootM, Center))
                Best = &Tree;
        return Best;
    }

    inline FIntVector TunnelProbe(const FHomeTerrain& Field)
    {
        return FIntVector(Field.Landmarks().Plateau * .8);
    }
}
#endif
