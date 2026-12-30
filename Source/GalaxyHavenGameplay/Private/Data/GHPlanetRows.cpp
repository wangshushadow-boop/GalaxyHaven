#include "Data/GHPlanetRows.h"
#include "Data/GHDataTables.h"
#include "Planet/GHOreVeins.h"
#include "Planet/GHPlanetCatalog.h"

namespace GH::Data
{
    static constexpr TCHAR PlanetTemplatesPath[] = TEXT("World/PlanetTemplates");

    void RegisterPlanets(FRegistry& Registry)
    {
        Registry.Add<FGHPlanetTemplateRow>(PlanetTemplatesPath);
    }

    static FString ValidateTemplate(const FGHPlanetTemplateRow& Row)
    {
        if (!FMath::IsWithinInclusive(Row.ReliefM, 8, 18) || !FMath::IsWithinInclusive(Row.RegionScaleM, 24, 180))
            return TEXT("PlanetTemplates 的 ReliefM 须为 8–18 米，RegionScaleM 须为 24–180 米");
        if (!FMath::IsWithinInclusive(Row.RidgeHeightM, 7, Row.ReliefM) ||
            !FMath::IsWithinInclusive(Row.RidgeHalfWidthM, 9, 14))
            return TEXT("山脊高度须为 7 至 ReliefM 米，半宽须为 9–14 米");
        if (!FMath::IsWithinInclusive(Row.SoilDepthM, 1, 5))
            return TEXT("PlanetTemplates 的 SoilDepthM 须为 1–5 米");
        if (!FMath::IsWithinInclusive(Row.PlateauRadiusM, 6, 10) || !FMath::IsWithinInclusive(Row.CandidateLimit, 1, FGHPlanetTemplateRow::MaxCandidates))
            return TEXT("台地半径须为 6–10 米，候选上限须为 1–16");
        if (Row.Role == EGHPlanetRole::Hub)
        {
            if (Row.bResourceForest || Row.CaveRadiusM || Row.CaveDepthM || Row.PassOffsetM || Row.WallThicknessM ||
                Row.MinCopper || Row.MinStone || Row.CopperMaxGrade || Row.TreeWood)
                return TEXT("主星模板不得登记为资源林，洞道、山口、矿带及采集产出须为零");
        }
        else
        {
            if (!FMath::IsWithinInclusive(Row.CaveRadiusM, 3, 5) || !FMath::IsWithinInclusive(Row.CaveDepthM, 12, 24))
                return TEXT("洞道半径须为 3–5 米，洞深须为 12–24 米");
            if (!FMath::IsWithinInclusive(Row.PassOffsetM, 16, 24) || !FMath::IsWithinInclusive(Row.WallThicknessM, 3, 4))
                return TEXT("山口偏移须为 16–24 米，薄壁厚度须为 3–4 米");
            if (!FMath::IsWithinInclusive(Row.MinCopper, 1, 100) || !FMath::IsWithinInclusive(Row.MinStone, 1, 100))
                return TEXT("石材和铜矿下限各为 1–100 份");
            if (Row.CopperMaxGrade < -10000 || Row.CopperMaxGrade >= Planet::FOreVeins::IronMinGrade)
                return FString::Printf(TEXT("PlanetTemplates 的 CopperMaxGrade 须在 [-10000, %d) 内"), Planet::FOreVeins::IronMinGrade);
            if (!FMath::IsWithinInclusive(Row.TreeWood, 1, 50)) return TEXT("每棵产出 1～50 份木材");
        }

        if (!FMath::IsWithinInclusive(Row.BaseTemperatureC, -10, 45) ||
            !FMath::IsWithinInclusive(Row.RainfallMm, 0, 3000))
            return TEXT("基温须为 -10～45 摄氏度，年雨量须为 0～3000 毫米");
        if (Row.RunoffPercent || Row.RiverThresholdM3)
        {
            if (Row.RainfallMm < 500 || !FMath::IsWithinInclusive(Row.RunoffPercent, 1, 100) ||
                !FMath::IsWithinInclusive(Row.RiverThresholdM3, 1, 50000))
                return TEXT("湿润星球年雨量至少 500 毫米，径流比例为 1～100%，成河阈值为 1～50000 立方米");
        }
        else if (Row.bResourceForest)
            return TEXT("资源林模板须有径流和成河阈值，才能生成河岸采集路线");
        else if (Row.RainfallMm > 300)
            return TEXT("干旱模板年雨量最多 300 毫米，径流比例和成河阈值均须为零");
        if (!FMath::IsWithinInclusive(Row.TreeCoverPercent, 1, 100) || !FMath::IsWithinInclusive(Row.TreeSpacingM, 3, 15))
            return TEXT("树木候选比例须为 1～100%，间距为 3～15 米");
        return {};
    }

    FString ReadPlanetTemplates(TArray<FGHPlanetTemplateRow>& Rows)
    {
        if (auto Error = Read(PlanetTemplatesPath, Rows); !Error.IsEmpty()) return Error;
        const auto* Catalog = GetDefault<UGHPlanetCatalog>();
        TSet<FString> Names;
        for (auto& Row : Rows)
        {
            if (Row.TemplateId.IsEmpty() || Names.Contains(Row.TemplateId)) return TEXT("星球模板编号缺失或重复");
            Names.Add(Row.TemplateId);
            bool bUsed = false;
            for (const auto& Definition : Catalog->Planets)
            {
                if (!Definition.Templates.Contains(Row.TemplateId)) continue;
                if (bUsed && (Row.Role == EGHPlanetRole::Hub) != (Definition.Role == EGHPlanetRole::Hub))
                    return TEXT("主星须使用独立模板 ") + Row.TemplateId;
                Row.Role = Definition.Role;
                bUsed = true;
            }
            // 未登记的开发模板不参与正式世界的地貌约束。开发启动时由同一校验复核。
            if (!bUsed) continue;
            Row.bResourceForest = Catalog->ResourceForests.ContainsByPredicate([&](const FString& Name)
                { return Name.Equals(Row.TemplateId, ESearchCase::CaseSensitive); });
            if (auto Error = ValidateTemplate(Row); !Error.IsEmpty()) return Row.TemplateId + TEXT(" ") + Error;
        }
        return Catalog->Validate(Names);
    }

    FString ReadPlanetTemplate(const FString& TemplateId, FGHPlanetTemplateRow& Out)
    {
        TArray<FGHPlanetTemplateRow> Rows;
        if (auto Error = ReadPlanetTemplates(Rows); !Error.IsEmpty()) return Error;
        const auto* Selected = Rows.FindByPredicate([&](const auto& Row)
            { return TemplateId.Equals(Row.TemplateId, ESearchCase::CaseSensitive); });
        if (!Selected) return TEXT("未知星球模板 ") + TemplateId;
        Out = *Selected;
        return {};
    }
}
