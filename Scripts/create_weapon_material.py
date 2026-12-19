"""用 UE PythonScript 生成武器材质。纹理由客户端换装时指定，材质不依赖本地素材包。"""
import unreal

EDITOR = unreal.MaterialEditingLibrary
NAME = "M_GHWeapon"
FOLDER = "/Game/GalaxyHaven/Weapons"
PATH = FOLDER + "/" + NAME


def make_material():
    if unreal.EditorAssetLibrary.does_asset_exist(PATH):
        mat = unreal.EditorAssetLibrary.load_asset(PATH)
        EDITOR.delete_all_material_expressions(mat)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, FOLDER, unreal.Material, unreal.MaterialFactoryNew())

    def node(cls, x, y, **props):
        expr = EDITOR.create_material_expression(mat, cls, x, y)
        for key, value in props.items():
            expr.set_editor_property(key, value)
        return expr

    # 在星球背光面保留弓臂纹理和剑刃轮廓，避免金属在无反射场景下变黑。
    color = node(unreal.MaterialExpressionTextureSampleParameter2D, -1000, 0,
                 parameter_name="WeaponColor", texture=unreal.load_asset("/Engine/EngineResources/DefaultTexture"))
    normal = node(unreal.MaterialExpressionTextureSampleParameter2D, -400, 520,
                  parameter_name="WeaponNormal", texture=unreal.load_asset("/Engine/EngineMaterials/DefaultNormal"),
                  sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    rim = node(unreal.MaterialExpressionFresnel, -950, 320, exponent=3.0)
    fill = node(unreal.MaterialExpressionCustom, -440, 140,
                description="星球背光补色", output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                code="""return pow(max(Albedo.rgb, 0.001), 0.70) * float3(0.48, 0.57, 0.66)
                    + Edge * float3(0.04, 0.30, 0.38);""")
    pins = []
    for name in ("Albedo", "Edge"):
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    fill.set_editor_property("inputs", pins)
    if not (EDITOR.connect_material_expressions(color, "RGB", fill, "Albedo")
            and EDITOR.connect_material_expressions(rim, "", fill, "Edge")
            and EDITOR.connect_material_property(color, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
            and EDITOR.connect_material_property(normal, "RGB", unreal.MaterialProperty.MP_NORMAL)
            and EDITOR.connect_material_property(fill, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)):
        raise RuntimeError("武器材质连接失败")
    EDITOR.recompile_material(mat)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("保存武器材质失败")
    unreal.log("GHWeapon saved")


make_material()
