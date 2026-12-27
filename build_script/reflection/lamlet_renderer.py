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

"""Render code-generation templates with Lamlet's Python bindings."""

from pathlib import Path
from typing import Any

import lamlet


class LamletRenderer:
    """Own the compiled Lamlet templates used by one code generator."""

    def __init__(self, template_dir: Path) -> None:
        """Load the shared Lamlet packages and prepare the template engine.

        Args:
            template_dir: The directory containing the generation templates.
        """
        self._template_dir = template_dir
        self._engine = lamlet.Engine()
        self._documents: dict[str, lamlet.Document] = {}
        common_dir = template_dir / "common"
        if common_dir.is_dir():
            for source_path in sorted(common_dir.glob("*.lam")):
                self._engine.add_package(
                    source_path.stem,
                    source_path.read_text(encoding="utf-8"),
                )

    def render(self, template: str, data: dict[str, Any]) -> str:
        """Render a template's ``render`` function with a converted input record.

        Args:
            template: The template path relative to the template directory.
            data: The generation data record passed to the template.

        Returns:
            The generated text.

        Raises:
            FileNotFoundError: If the template does not exist.
            RuntimeError: If Lamlet cannot compile or evaluate the template, or if the entry point does not return a
                string.
        """
        document = self._documents.get(template)
        if document is None:
            template_path = self._template_dir / template
            if not template_path.is_file():
                raise FileNotFoundError(f"Lamlet template not found: {template_path}")
            try:
                document = self._engine.compile(
                    template_path.read_text(encoding="utf-8"),
                    filename=str(template_path),
                )
            except lamlet.LamletError as error:
                raise RuntimeError(f"Failed to compile Lamlet template '{template}': {error}") from error
            self._documents[template] = document
        try:
            output = document.instance().call("render", data)
        except lamlet.LamletError as error:
            raise RuntimeError(f"Failed to render Lamlet template '{template}': {error}") from error
        if not isinstance(output, str):
            raise RuntimeError(
                f"Lamlet template '{template}' returned {type(output).__name__} from render(), expected str."
            )
        return output
