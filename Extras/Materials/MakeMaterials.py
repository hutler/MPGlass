"""One-time editor utility. The generated assets ship with the sample."""
import unreal as u

tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary
assets = u.EditorAssetLibrary
for name, transparent in (("M_Pane", True), ("M_Solid", False)):
    folder = "/MPGlass"
    path = folder + "/" + name
    if assets.does_asset_exist(path):
        continue
    mat = tools.create_asset(name, folder, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
    if transparent:
        mat.set_editor_property("blend_mode", u.BlendMode.BLEND_TRANSLUCENT)
    color = edit.create_material_expression(mat, u.MaterialExpressionVertexColor, -650, -100)
    assert edit.connect_material_property(color, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    if transparent:
        # Keep the face clear head-on and brighten the silhouette at oblique angles.
        fresnel = edit.create_material_expression(mat, u.MaterialExpressionFresnel, -650, 200)
        add = edit.create_material_expression(mat, u.MaterialExpressionAdd, -280, 100)
        assert edit.connect_material_expressions(color, "A", add, "A")
        assert edit.connect_material_expressions(fresnel, "", add, "B")
        assert edit.connect_material_property(add, "", u.MaterialProperty.MP_OPACITY)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat, False)
    u.log("MPGlass created " + path)
