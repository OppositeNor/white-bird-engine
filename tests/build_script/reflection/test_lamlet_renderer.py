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
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
from typing import Any
import unittest

from build_script.reflection.lamlet_renderer import LamletRenderer

_ROOT = Path(__file__).resolve().parents[3]
_TYPE_UUID_INPUT: dict[str, Any] = {
    "prefix": "tag",
    "classes": [
        {"name": "a", "in_header": "a.hh", "aliases": []},
        {"name": "b", "in_header": "b.hh", "aliases": ["B"]},
    ],
}


class LamletRendererTest(unittest.TestCase):
    def setUp(self) -> None:
        self._temporary = TemporaryDirectory()
        self.addCleanup(self._temporary.cleanup)
        self._templates = Path(self._temporary.name)
        shutil.copytree(_ROOT / "templates" / "common", self._templates / "common")

    def _write(self, p_name: str, p_source: str) -> None:
        path = self._templates / p_name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(p_source, encoding="utf-8")

    def _renderer(self) -> LamletRenderer:
        return LamletRenderer(self._templates)

    def _write_type_uuid_template(self) -> None:
        self._write(
            "values.lam",
            '''$[Import* std]
$[Import codegen_inputs]
$[# data [% {codegen_inputs::input_type_uuid}]]
// ${.prefix data}
${join "," {map {.classes data} .name}}
''',
        )

    def test_renders_nested_records_and_lists(self) -> None:
        self._write_type_uuid_template()
        output = self._renderer().render("values.lam", _TYPE_UUID_INPUT)
        self.assertEqual(output, "// tag\na,b\n")

    def test_shared_package_is_available_to_templates(self) -> None:
        self._write(
            "common/shared.lam",
            '''$[Import* std]
$[# {decorate value} {++ "[" {++ value "]"}}]
''',
        )
        self._write(
            "uses_shared.lam",
            '''$[Import* std]
$[Import codegen_inputs]
$[Import* shared]
$[# data [% {codegen_inputs::input_type_uuid}]]
${decorate {.prefix data}}
''',
        )
        self.assertEqual(self._renderer().render("uses_shared.lam", _TYPE_UUID_INPUT), "[tag]\n")

    def test_missing_template_fails(self) -> None:
        with self.assertRaises(FileNotFoundError):
            self._renderer().render("missing.lam", {})

    def test_invalid_input_type_fails(self) -> None:
        self._write_type_uuid_template()
        with self.assertRaises(RuntimeError):
            self._renderer().render("values.lam", {"prefix": "tag"})

    def test_compilation_diagnostics_name_the_template(self) -> None:
        self._write(
            "check.lam",
            '''$[Import codegen_inputs]
$[# data [% {codegen_inputs::input_type_uuid}]]
${missing_name}
''',
        )
        with self.assertRaises(RuntimeError) as context:
            self._renderer().render("check.lam", _TYPE_UUID_INPUT)
        message = str(context.exception)
        self.assertIn("check.lam", message)
        self.assertIn("missing_name", message)

    def test_runtime_diagnostics_name_the_template(self) -> None:
        self._write(
            "runtime.lam",
            '''$[Import* std]
$[Import codegen_inputs]
$[# data [% {codegen_inputs::input_type_uuid}]]
${error "boom"}
''',
        )
        with self.assertRaises(RuntimeError) as context:
            self._renderer().render("runtime.lam", _TYPE_UUID_INPUT)
        message = str(context.exception)
        self.assertIn("runtime.lam", message)
        self.assertIn("boom", message)

    def test_non_text_region_fails(self) -> None:
        self._write(
            "non_text.lam",
            """$[Import codegen_inputs]
$[# data [% {codegen_inputs::input_type_uuid}]]
${.classes data}
""",
        )
        with self.assertRaises(RuntimeError):
            self._renderer().render("non_text.lam", _TYPE_UUID_INPUT)

    def test_repeated_rendering_uses_different_compile_inputs(self) -> None:
        self._write_type_uuid_template()
        renderer = self._renderer()
        first = {"prefix": "first", "classes": _TYPE_UUID_INPUT["classes"]}
        second = {"prefix": "second", "classes": _TYPE_UUID_INPUT["classes"]}
        self.assertEqual(renderer.render("values.lam", first), "// first\na,b\n")
        self.assertEqual(renderer.render("values.lam", second), "// second\na,b\n")


if __name__ == "__main__":
    unittest.main()
