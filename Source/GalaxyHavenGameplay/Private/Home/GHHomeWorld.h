#pragma once

#include "Home/GHHomeStore.h"
#include "Serialization/MemoryWriter.h"

struct FGHPlanetGeneration;

namespace GH::Home
{
    // 扩容前检查剩余预算，失败时绝不把截断的世界交给存档层。
    class FWorldWriter final : public FMemoryWriter
    {
    public:
        explicit FWorldWriter(TArray<uint8>& Out) : FMemoryWriter(Out) { ArMaxSerializeSize = MaxWorldBytes; }
        void Serialize(void* Source, int64 Length) override
        {
            if (IsError()) return;
            if (Length < 0 || Tell() < 0 || Length > GetMaxSerializeSize() - Tell()) return SetError();
            FMemoryWriter::Serialize(Source, Length);
        }
    };

    bool ReadGeneration(TConstArrayView<uint8> Data, uint32 Seed, FGHPlanetGeneration& Out);
    // 只在天然星球初始化后、打开场景前调用。失败时不发布该世界。
    bool RestoreWorld(UWorld& World, TConstArrayView<uint8> Data);
}
