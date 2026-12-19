"""Generate the two runtime WPO assets without modifying the static materials."""
import runpy
from pathlib import Path
import unreal as u

folder = Path(__file__).parent
ed = u.MaterialEditingLibrary
assets = u.EditorAssetLibrary

variant = globals().get("variant","Default")
for base in (("M_Flight","M_FlightRim") if variant=="Default" else ("M_Flight",)):
    name=base if variant=="Default" else base+"_"+variant
    mat = assets.load_asset("/MPGlass/"+name) if assets.does_asset_exist("/MPGlass/"+name) else None
    if not mat:
        mat = u.AssetToolsHelpers.get_asset_tools().create_asset(name, "/MPGlass", u.Material, u.MaterialFactoryNew())
    ed.delete_all_material_expressions(mat)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
    if base == "M_Flight":
        runpy.run_path(str(folder/"MakeGlass.py"),init_globals={"flight_material":mat,"variant":variant})
    else:
        color = ed.create_material_expression(mat,u.MaterialExpressionVertexColor,-350,-120)
        assert ed.connect_material_property(color,"",u.MaterialProperty.MP_EMISSIVE_COLOR)
    inputs = []
    def add(key, kind, output="", **props):
        e = ed.create_material_expression(mat,getattr(u,"MaterialExpression"+kind),-1650,1450+len(inputs)*170)
        for k, v in props.items():
            e.set_editor_property(k,v)
        item = u.CustomInput()
        item.set_editor_property("input_name",key)
        inputs.append((item,e,output,key))
    for i, key in enumerate(("LocalXZ","LocalYDelay","SpeedXY","SpeedZTime")):
        add(key,"TextureCoordinate",coordinate_index=i)
    add("GameSeconds","Time")
    add("Launch","ScalarParameter",parameter_name="FlightStart",use_custom_primitive_data=True,primitive_data_index=0)
    add("Qxyz","VectorParameter","RGB",parameter_name="FlightOrientation",use_custom_primitive_data=True,primitive_data_index=1)
    add("Qw","ScalarParameter",parameter_name="FlightW",use_custom_primitive_data=True,primitive_data_index=5)
    node = ed.create_material_expression(mat,u.MaterialExpressionCustom,-790,1650)
    node.set_editor_property("description","MPGlass | ballistic flight from rest pose")
    node.set_editor_property("inputs",[i[0] for i in inputs])
    node.set_editor_property("code",(folder/"Flight.hlsl").read_text(encoding="utf-8"))
    node.set_editor_property("output_type",u.CustomMaterialOutputType.CMOT_FLOAT3)
    for _, source, pin, key in inputs:
        assert ed.connect_material_expressions(source,pin,node,key),key
    assert ed.connect_material_property(node,"",u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    ed.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
    u.log("MPGlass flight saved "+name)
