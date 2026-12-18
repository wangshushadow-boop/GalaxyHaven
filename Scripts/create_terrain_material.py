"""通过 UE 的 PythonScript 命令生成地表材质。运行时只加载生成的资产。"""

import unreal

EDITOR = unreal.MaterialEditingLibrary
NAME = "M_GHBrushGround"
FOLDER = "/Game/GalaxyHaven/Terrain"
PATH = FOLDER + "/" + NAME

# 只在地表自身的像素上计算到球刷或隧道轴线的距离，遮挡由场景深度测试处理。
SHADER = """
if (BrushRadius <= 0.0) return GroundColor.rgb;
float3 axis = EndCm.rgb - StartCm.rgb;
float3 delta = SurfaceCm.xyz - StartCm.rgb;
float t = saturate(dot(delta,axis) / max(dot(axis,axis), 0.0001));
float d = length(delta - t * axis);
float inset = BrushRadius - d;
float aa = clamp(fwidth(d), 0.24, 3.0);
float mask = smoothstep(-0.5 * aa, 0.5 * aa, inset);
float rim = 1.0 - smoothstep(1.5 * aa, 2.6 * aa, inset);
float keyline = 1.0 - smoothstep(3.0 * aa, 4.5 * aa, inset);
float falloff = saturate(inset / BrushRadius);
float3 tint = GroundColor.rgb * 0.78 + BrushTint.rgb * (0.10 + 0.20 * falloff * falloff);
float3 color = lerp(tint, GroundColor.rgb * 0.18, keyline);
color = lerp(color, BrushTint.rgb * 1.3 + 0.04, rim);
return lerp(GroundColor.rgb, color, mask);
"""


def make_material():
    if unreal.EditorAssetLibrary.does_asset_exist(PATH):
        mat = unreal.EditorAssetLibrary.load_asset(PATH)
        EDITOR.delete_all_material_expressions(mat)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    inputs = {
        "GroundColor": unreal.MaterialExpressionVertexColor,
        "SurfaceCm": unreal.MaterialExpressionWorldPosition,
        "StartCm": unreal.MaterialExpressionVectorParameter,
        "EndCm": unreal.MaterialExpressionVectorParameter,
        "BrushTint": unreal.MaterialExpressionVectorParameter,
        "BrushRadius": unreal.MaterialExpressionScalarParameter,
    }
    custom = EDITOR.create_material_expression(mat, unreal.MaterialExpressionCustom, -370, 0)
    custom.set_editor_property("description", "地形施工范围")
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("code", SHADER)
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    for i, (name, cls) in enumerate(inputs.items()):
        node = EDITOR.create_material_expression(mat, cls, -820, i * 205 - 360)
        if cls in (unreal.MaterialExpressionScalarParameter, unreal.MaterialExpressionVectorParameter):
            node.set_editor_property("parameter_name", name)
        if not EDITOR.connect_material_expressions(node, "", custom, name):
            raise RuntimeError(f"未连接材质输入 {name}")
    if not EDITOR.connect_material_property(custom, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError("未连接地表颜色")
    EDITOR.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("保存地表材质失败")
    unreal.log("GHBrushGround saved")


make_material()
