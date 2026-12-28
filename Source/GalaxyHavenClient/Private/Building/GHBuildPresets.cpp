#include "Building/GHBuildPresets.h"
#include "Building/GHPartShape.h"
#include "UI/Building/GHBuildText.h"
#include "Inventory/GHStock.h"

namespace GH::Building::BuildPresets
{
    FText Name(int32 Index)
    {
        if (Index == 0) return BuildText::Label(TEXT("平板"),TEXT("Panel"));
        if (Index == 1) return BuildText::Label(TEXT("门框"),TEXT("Frame"));
        return BuildText::Label(TEXT("台阶"),TEXT("Stairs"));
    }

    FBlueprintDesign Make(int32 Index, int32 MaterialIndex, int32 Rows, bool bVertical, int32 LengthCm)
    {
        if (MaterialIndex < 1 || MaterialIndex > Stock::MaterialCount) return {};
        if (Index == 0 && (Rows < 1 || Rows > 20 || LengthCm <= 0)) return {};
        const int32 Length = Index == 0 ? LengthCm : 200;
        const auto* StockSize = Module::Catalog().FindByPredicate([Length](const auto& Def){ return Def.Size.Z >= Length; });
        if (!StockSize) return {};

        // 坐标原点在首根底边，横杆沿 X 延伸。支撑与组实例编号由现场放置流程建立。
        constexpr int32 Pitch = Module::PitchCm;
        constexpr int32 Half = Pitch / 2;
        FBlueprintDesign Design;
        const auto Add = [&](FVector Center, bool bUpright = false)
        {
            auto& Part = Design.Parts.AddDefaulted_GetRef();
            Part.Id = Design.Parts.Num();
            Part.Kind = EPart::Module;
            Part.Spec.Material = uint8(MaterialIndex);
            Part.Spec.Shape = StockSize->Shape;
            if (Length != StockSize->Size.Z) Part.Spec.EndCm = Length;
            Part.Rotation = bUpright ? 0 : 2;
            Module::SetCenter(Part,Center);
        };

        switch (Index)
        {
        case 0:
            Design.Parts.Reserve(Rows);
            for (int32 I = 0; I < Rows; ++I)
                Add(FVector(Length * .5, bVertical ? 0 : I * Pitch, Half + (bVertical ? I * Pitch : 0)));
            break;
        case 1:
            Add(FVector(Half,0,Length * .5),true);
            Add(FVector(Length - Half,0,Length * .5),true);
            Add(FVector(Length * .5,0,Length + Half));
            break;
        case 2:
            Design.Parts.Reserve(15);
            for (int32 Step = 0; Step < 5; ++Step)
                for (int32 Layer = 0; Layer <= Step; ++Layer)
                    Add(FVector(Length * .5,Step * Pitch,Half + Layer * Pitch));
            break;
        }
        return Design;
    }

    bool ReadPlate(const FBlueprintDesign& Design, int32& Rows, bool& bVertical, int32& LengthCm)
    {
        const int32 NumParts = Design.Parts.Num();
        if (NumParts < 1 || NumParts > 20 || !Design.Groups.IsEmpty()) return false;
        const auto& First = Design.Parts[0].Spec;
        if (!Module::ValidSpec(First)) return false;
        const int32 Length = FMath::RoundToInt(Module::SpanCm(First));
        const bool bStacked = NumParts > 1 && Design.Parts[1].LocalCm.Y == 0;

        // 只接受与标准拼板完全一致的存档内容，避免重新生成时丢失用户的局部编辑或引用。
        TArray<uint8> Actual, Expected;
        if (!EncodeBlueprint(Make(0,First.Material,NumParts,bStacked,Length),Expected) ||
            !EncodeBlueprint(Design,Actual) || Actual != Expected) return false;
        Rows = NumParts;
        bVertical = bStacked;
        LengthCm = Length;
        return true;
    }

    bool Recolor(FBlueprintDesign& Design, int32 MaterialIndex)
    {
        if (MaterialIndex < 1 || MaterialIndex > Stock::MaterialCount || !Design.CanPlace()) return false;
        for (auto& Part : Design.Parts) Part.Spec.Material = uint8(MaterialIndex);
        return true;
    }
}
