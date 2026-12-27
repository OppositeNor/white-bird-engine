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

"""Convert generation data and reflection metadata into Lamlet values."""

from collections.abc import Mapping
from typing import Any

from pydantic import BaseModel

from build_script.reflection.metadata_types import Metadata
from build_script.reflection.teal_types import teal_model


def _convert(value: Any, mappings_as_maps: bool) -> Any:
    """Convert a host value to a Lamlet-friendly value.

    Reflection models and configuration tables are records. Mapping-typed model fields become sorted key/value
    pairs, because they hold arbitrary keys.
    """
    if isinstance(value, BaseModel):
        return {
            name: _convert(getattr(value, name), True)
            for name in type(value).model_fields
        }
    if isinstance(value, Mapping):
        if mappings_as_maps:
            return [{
                "first": key,
                "second": _convert(item, True),
            } for key, item in sorted(value.items(), key=lambda pair: str(pair[0]))]
        return {
            str(key): _convert(item, False)
            for key, item in value.items()
        }
    if isinstance(value, (list, tuple)):
        return [_convert(item, mappings_as_maps) for item in value]
    return value


def _teal_analysis(data: dict[str, Any]) -> dict[str, Any] | None:
    """The generic Teal view of the data, when the data supplies the Teal categories."""
    metadata = data.get("metadata")
    reflect_script = data.get("reflect_script")
    if not isinstance(metadata, Metadata) or reflect_script is None:
        return None
    return teal_model(
        metadata,
        reflect_script,
        data.get("rend_tasks"),
        data.get("recipe_registrations"),
    )


def prepare_generation_data(data: dict[str, Any]) -> dict[str, Any]:
    """Convert one generation entry's data into the record passed to its Lamlet template."""
    prepared = {
        key: _convert(value, False)
        for key, value in data.items()
    }
    analysis = _teal_analysis(data)
    if analysis is not None:
        prepared["_analysis"] = {"teal": _convert(analysis, False)}
    return prepared
