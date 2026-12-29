"""用 UE PythonScript 生成二段跳的踏空光环材质。"""

import unreal


shader = """
float t = saturate(Phase);
float2 p = TexCoord * 2.0 - 1.0;
float r = length(p);
float a = atan2(p.y, p.x);
float spread = 1.0 - (1.0 - t) * (1.0 - t);
float radius = 0.25 + 0.49 * spread;
float aa = clamp(fwidth(r), 0.008, 0.05);
float3 d = abs(r - radius * float3(0.69, 0.92, 1.04));
float3 lines = 1.0 - smoothstep(0.0, aa + float3(0.018, 0.009, 0.006), d);
float inner = smoothstep(-0.96, -0.76, cos(3.0 * a + t * 5.0));
float outer = smoothstep(-0.7, -0.46, cos(5.0 * a - t * 7.0));
float edge = dot(lines, float3(1.0, inner * 0.78, outer * 0.6));
float halo = exp2(-32.0 * d.x) + 0.4 * exp2(-26.0 * d.y);
float flash = (1.0 - smoothstep(0.0, 0.23, t)) * saturate(1.0 - r * 2.5);
float spark = saturate(1.0 - abs(r - 1.18 * radius) * 16.0 - abs(sin(a * 8.0)) * 5.0);
float3 light = float3(2.8, 1.12, 0.08) * (edge + 0.34 * halo + flash);
return (light + (spark + 0.32 * edge * edge) * float3(2.6, 1.75, 0.52)) *
    (1.0 - smoothstep(0.42, 1.0, t));
"""

name = "M_AirStep"
folder = "/Game/Characters/A6"
editor = unreal.MaterialEditingLibrary
assets = unreal.EditorAssetLibrary
if assets.does_asset_exist(f"{folder}/{name}"):
    mat = assets.load_asset(f"{folder}/{name}")
    editor.delete_all_material_expressions(mat)
else:
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, unreal.Material, unreal.MaterialFactoryNew())
mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
mat.set_editor_property("two_sided", True)
uv = editor.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -640, -160)
phase = editor.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -640, 80)
phase.set_editor_property("parameter_name", "Phase")
ring = editor.create_material_expression(mat, unreal.MaterialExpressionCustom, -300, 0)
ring.set_editor_property("code", shader)
ring.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
sources = {"TexCoord": uv, "Phase": phase}
pins = []
for key in sources:
    pin = unreal.CustomInput()
    pin.set_editor_property("input_name", key)
    pins.append(pin)
ring.set_editor_property("inputs", pins)
for key, source in sources.items():
    if not editor.connect_material_expressions(source, "", ring, key):
        raise RuntimeError(f"未连接光环输入 {key}")
if not editor.connect_material_property(ring, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
    raise RuntimeError("未连接光环自发光")
editor.recompile_material(mat)
if not assets.save_loaded_asset(mat):
    raise RuntimeError("保存踏空光环材质失败")
