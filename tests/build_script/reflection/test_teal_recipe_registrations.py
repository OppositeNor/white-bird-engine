# Copyright 2026 OppositeNor
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import re
from tempfile import TemporaryDirectory
import unittest

from jinja2 import Environment, FileSystemLoader
import lupa.lua55

from build_script.reflection.metadata_types import ClassMetadata, FieldMetadata, Metadata
from build_script.reflection.teal_types import TEAL_FILTERS, teal_recipe_registrations
from build_script.resource.acp.acp_compiler_script import ACPCompilerScript

_ROOT = Path(__file__).resolve().parents[3]
_RESERVED = ["buffer", "storage_buffer", "image", "storage_image", "image_view", "clamp_to_edge_sampler", "import",
             "port", "registered_image", "shader_compute_pipeline"]


def _description(p_name: str, p_parameters: list[str] | None, p_script: bool = True) -> ClassMetadata:
    attributes = ["WBE_SERIALIZABLE_STATIC"] + (["WBE_REFLECT_SCRIPT"] if p_script else [])
    if p_parameters is not None:
        attributes.append("WBE_RECIPE_REGISTRATION")
    return ClassMetadata(name=p_name, attribute=attributes,
                            attribute_parameters={} if p_parameters is None else {"WBE_RECIPE_REGISTRATION": p_parameters},
                            fields=[FieldMetadata(name="shader", type="std::string", attribute=["WBE_REFLECT"])])


def _rend_objects() -> list[ClassMetadata]:
    return [ClassMetadata(name="WhiteBirdEngine::MeshResourcesVK", attribute=["WBE_REND_OBJECT"]),
            ClassMetadata(name="ROComputePipelineVK", attribute=["WBE_REND_OBJECT"]),
            ClassMetadata(name="RTParamsPlainVK", attribute=["WBE_REFLECT_SCRIPT"])]


def _describe(p_classes: list[ClassMetadata]) -> list[dict[str, str]]:
    return teal_recipe_registrations(Metadata(classes=_rend_objects() + p_classes), ["WBE_RECIPE_REGISTRATION"],
                                     ["WBE_REFLECT_SCRIPT"])


def _render(p_metadata: Metadata, p_template: str) -> str:
    environment = Environment(loader=FileSystemLoader(_ROOT / "templates"), trim_blocks=True, lstrip_blocks=True)
    environment.filters.update(TEAL_FILTERS)
    return environment.get_template(p_template).render(metadata=p_metadata,
                                                        recipe_registrations=["WBE_RECIPE_REGISTRATION"],
                                                        reflect_script=["WBE_REFLECT_SCRIPT"], _prefix="Test.")


class TealRecipeRegistrationsTest(unittest.TestCase):
    def test_annotated_descriptions_are_described_by_method_with_canonical_object_types(self) -> None:
        registrations = _describe([
            _description("RDParamsPipelineVK", ["pipeline", "WhiteBirdEngine::ROComputePipelineVK"]),
            _description("RDParamsMeshVK", ["mesh", "MeshResourcesVK"]),
            _description("RDParamsImageVK", None),
        ])
        self.assertEqual(registrations, [
            {"method": "mesh", "description_type": "RDParamsMeshVK", "object_type": "WhiteBirdEngine::MeshResourcesVK"},
            {"method": "pipeline", "description_type": "RDParamsPipelineVK",
             "object_type": "WhiteBirdEngine::ROComputePipelineVK"},
        ])

    def test_invalid_annotations_fail_generation(self) -> None:
        for parameters in [["mesh"], ["mesh", "MeshResourcesVK", "extra"], ["end", "MeshResourcesVK"],
                           ["two words", "MeshResourcesVK"], ['"mesh"', "MeshResourcesVK"]]:
            with self.subTest(parameters=parameters), self.assertRaisesRegex(ValueError, "must name its constructor"):
                _describe([_description("RDParamsMeshVK", parameters)])
        for method in _RESERVED:
            with self.subTest(method=method), self.assertRaisesRegex(ValueError, "shadows"):
                _describe([_description("RDParamsMeshVK", [method, "MeshResourcesVK"])])
        with self.assertRaisesRegex(ValueError, "more than one"):
            _describe([_description("RDParamsFirstVK", ["mesh", "MeshResourcesVK"]),
                       _description("RDParamsSecondVK", ["mesh", "MeshResourcesVK"])])
        for target in ["MissingVK", "RTParamsPlainVK"]:
            with self.subTest(target=target), self.assertRaisesRegex(ValueError, "WBE_REND_OBJECT"):
                _describe([_description("RDParamsMeshVK", ["mesh", target])])
        with self.assertRaisesRegex(ValueError, "WBE_REFLECT_SCRIPT"):
            _describe([_description("RDParamsMeshVK", ["mesh", "MeshResourcesVK"], p_script=False)])

    def test_generated_modules_type_check_and_install_the_constructors(self) -> None:
        metadata = Metadata(classes=_rend_objects() + [_description("RDParamsMeshVK", ["mesh", "MeshResourcesVK"])])
        resource_types = _render(metadata, "teal_res_types.tl.jinja")
        installer = _render(metadata, "teal_rend_graph_res.tl.jinja")
        self.assertIn("    mesh: function(key: string, description?: wbe.RDParamsMeshVK): Resource\n", resource_types)
        self.assertNotIn("registered_resource", resource_types)
        self.assertIn('local type res_types = require("rend_graph_utils.res_types")', installer)
        with TemporaryDirectory() as temporary:
            generated = Path(temporary) / "generated"
            (generated / "rend_graph_utils").mkdir(parents=True)
            (generated / "rend_graph_utils/res_types.tl").write_text(resource_types)
            (generated / "rend_graph_utils/rend_graph_res.tl").write_text(installer)
            names = sorted(set(re.findall(r"\bwbe\.([A-Za-z_]\w*)", resource_types)) - {"RDParamsMeshVK"})
            (generated / "wbe.d.tl").write_text("local record wbe\n" + "".join(
                f"    interface {name}\n    end\n" for name in names)
                + "    interface RDParamsMeshVK\n        shader: string\n    end\nend\nreturn wbe\n")
            implementation = generated / "rend_graph_utils/res.tl"
            implementation.write_text('''local res = require("rend_graph_utils.res_types")
local rend_graph_res = require("rend_graph_utils.rend_graph_res")
rend_graph_res.install(res, function(key: string, description_type: string, object_type: string,
    description: any): res.Resource
    return { kind = "registered", key = key, resource_type = object_type,
        registered_description = description, registered_description_type = description_type }
end)
return res
''')
            compiler = ACPCompilerScript(_ROOT / "dependencies" / "tl", [generated], generated)
            installer_lua = compiler._compile_teal(generated / "rend_graph_utils/rend_graph_res.tl")
            self.assertIn('make_registered(key, "RDParamsMeshVK", "WhiteBirdEngine::MeshResourcesVK", description)',
                          installer_lua)
            # The installer requires the declarations as types only, so it loads nothing else at runtime.
            self.assertNotIn("require", installer_lua)
            (generated / "rend_graph_utils/rend_graph_res.lua").write_text(installer_lua)
            (generated / "rend_graph_utils/res_types.lua").write_text(
                compiler._compile_teal(generated / "rend_graph_utils/res_types.tl"))
            (generated / "rend_graph_utils/res.lua").write_text(compiler._compile_teal(implementation))
            consumer = Path(temporary) / "consumer.tl"
            consumer.write_text('''local res = require("rend_graph_utils.res")
local described = res.mesh("cube", { shader = "cube_mesh" })
local named = res.mesh("other")
assert(described.kind == "registered" and described.key == "cube")
assert(described.resource_type == "WhiteBirdEngine::MeshResourcesVK")
assert(described.registered_description_type == "RDParamsMeshVK")
assert((described.registered_description as {string:string}).shader == "cube_mesh")
assert(named.registered_description == nil and named.resource_type == "WhiteBirdEngine::MeshResourcesVK")
''')
            runtime = lupa.lua55.LuaRuntime(unpack_returned_tuples=True)
            runtime.execute("package.path = ...", (generated / "?.lua").as_posix())
            runtime.execute(compiler._compile_teal(consumer))
            # A description of the wrong Teal type fails the type check.
            wrong = Path(temporary) / "wrong.tl"
            wrong.write_text('local res = require("rend_graph_utils.res")\nres.mesh("cube", { shader = 5 })\n')
            with redirect_stdout(StringIO()), self.assertRaisesRegex(RuntimeError, "Failed to compile Teal script"):
                compiler._compile_teal(wrong)


if __name__ == "__main__":
    unittest.main()
