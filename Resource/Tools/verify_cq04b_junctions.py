"""Validate the delivered road expansion GLBs against their Blender catalogue."""

import json
import math
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1]
catalog = json.loads((ROOT / "Documentation/cq04b_city_kit_v4.json").read_text(encoding="utf8"))
assets = {name: asset for name, asset in catalog["assets"].items()
          if asset.get("source") == "Source/CQ04B_Junctions.blend"}
assert len(assets) == 18
report = {}
for name, asset in assets.items():
    tiers = {}
    for tier, expected in asset["lods"].items():
        path = ROOT / "Export/CQ04B" / expected["file"]
        data = path.read_bytes()
        magic, version, total, length, kind = struct.unpack_from("<4sIIII", data)
        assert magic == b"glTF" and version == 2 and total == len(data) and kind == 0x4E4F534A, path
        gltf = json.loads(data[20:20 + length])
        accessors = gltf["accessors"]
        views = gltf["bufferViews"]
        bin_offset = 20 + length + 8
        image_sizes = []
        for image in gltf["images"]:
            assert image.get("bufferView") is not None, path
            view = views[image["bufferView"]]
            start = bin_offset + view.get("byteOffset", 0)
            assert data[start:start+8] == b"\x89PNG\r\n\x1a\n", (path, image.get("name"))
            width, height = struct.unpack_from(">II", data, start+16)
            assert 0 < width <= 1024 and 0 < height <= 1024, path
            image_sizes.append(max(width, height))
        for mat in gltf["materials"]:
            pbr = mat["pbrMetallicRoughness"]
            if "baseColorTexture" in pbr:
                assert "normalTexture" in mat and "metallicRoughnessTexture" in pbr, (path, mat["name"])
            else:
                assert "baseColorFactor" in pbr and "roughnessFactor" in pbr, (path, mat["name"])
        tris = 0
        for mesh in gltf["meshes"]:
            for primitive in mesh["primitives"]:
                assert primitive.get("mode", 4) == 4, path
                attrs = primitive["attributes"]
                assert all(attr in attrs for attr in ("POSITION", "NORMAL", "TEXCOORD_0", "TANGENT")), path
                indices = accessors[primitive["indices"]]
                assert indices["count"] % 3 == 0, path
                tris += indices["count"] // 3
                uv = accessors[attrs["TEXCOORD_0"]]
                vertex = accessors[attrs["POSITION"]]
                assert uv["count"] == vertex["count"] and uv["componentType"] == 5126 and uv["type"] == "VEC2", path
                view = views[uv["bufferView"]]
                start = bin_offset + view.get("byteOffset", 0) + uv.get("byteOffset", 0)
                values = [struct.unpack_from("<ff", data, start+i*view.get("byteStride", 8)) for i in range(uv["count"])]
                assert all(math.isfinite(x) and math.isfinite(y) for x, y in values), path
                assert len(set(values)) > 1, (path, mesh.get("name"))
        assert 0 < tris == expected["triangles"] <= asset["lod0_cap"], (path, tris, expected["triangles"])
        tiers[tier] = {"triangles": tris, "materials": len(gltf["materials"]), "embedded_images": len(gltf["images"]),
                       "max_texture_dimension": max(image_sizes, default=0)}
    assert set(tiers) == {"LOD0", "LOD1", "LOD2", "ShadowProxy"}
    report[name] = tiers
path = ROOT / "Validation/cq04b_junction_expansion.json"
path.write_text(json.dumps({"modules": len(report), "files": 4*len(report), "assets": report}, indent=2)+"\n", encoding="utf8")
print(f"Validated {len(report)} modules, {4*len(report)} GLBs, triangle budgets, UVs and PBR materials.")
