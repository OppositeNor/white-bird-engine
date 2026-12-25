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

"""Project reflection metadata into the small, explicit inputs of the Lamlet generation templates."""

from typing import Any, Callable

import lamlet

from build_script.reflection.metadata_types import ClassMetadata, FieldMetadata, Metadata
from build_script.reflection.teal_types import (
    teal_field_name,
    teal_name,
    teal_parent,
    teal_recipe_registrations,
    teal_rend_tasks,
    teal_type,
)


def _prefix(data: dict[str, Any]) -> str:
    """The generated-file prefix the generator adds to every input."""
    return str(data["_prefix"])


def _metadata(data: dict[str, Any]) -> Metadata:
    """The reflection metadata passed by the generator."""
    metadata = data["metadata"]
    if not isinstance(metadata, Metadata):
        raise TypeError(f"Template data 'metadata' must be Metadata, not {type(metadata).__name__}.")
    return metadata


def _selected(attributes: list[str], categories: list[str]) -> bool:
    """Whether an object belongs to one of the configured attribute categories."""
    return any(attribute in categories for attribute in attributes)


def _classes(metadata: Metadata, categories: list[str]) -> list[tuple[int, ClassMetadata]]:
    """The classes in an attribute category, with their index among all reflected classes."""
    return [(index, cpp_class) for index, cpp_class in enumerate(metadata.classes)
            if _selected(cpp_class.attribute, categories)]


def _class_input(cpp_class: ClassMetadata) -> dict[str, Any]:
    """The common projection of a reflected class."""
    return {
        "name": cpp_class.name,
        "in_header": cpp_class.in_header,
        "aliases": list(cpp_class.aliases),
    }


def _field_input(field: FieldMetadata) -> dict[str, Any]:
    """The common projection of a reflected field."""
    return {
        "name": field.name,
        "type": field.type,
        "aliases": list(field.aliases),
        "is_optional": "std::optional<" in field.type,
        "is_required": "WBE_REFLECT_REQUIRED" in field.attribute,
    }


def _headers(classes: list[dict[str, Any]]) -> list[str]:
    """The class headers in declaration order."""
    return [cpp_class["in_header"] for cpp_class in classes]


def prepare_type_uuid(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the type UUID template input."""
    metadata = _metadata(data)
    return {
        "prefix": _prefix(data),
        "classes": [_class_input(cpp_class) for cpp_class in metadata.classes],
    }


def prepare_label_manager(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the label manager template input."""
    metadata = _metadata(data)
    static_labels = [{"name": label.name} for label in metadata.labels
                     if _selected(label.attribute, data["static_labels"])]
    dynamic_labels = [{"name": label.name} for label in metadata.labels
                      if _selected(label.attribute, data["dynamic_labels"])]
    return {
        "prefix": _prefix(data),
        "static_labels": static_labels,
        "dynamic_labels": dynamic_labels,
    }


def prepare_cla_config(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the command-line configuration template input."""
    metadata = _metadata(data)
    classes = []
    for _, cpp_class in _classes(metadata, data["cla_configs"]):
        entry = _class_input(cpp_class)
        entry["fields"] = [{"name": field.name} for field in cpp_class.fields]
        classes.append(entry)
    return {
        "prefix": _prefix(data),
        "headers": _headers(classes),
        "classes": classes,
    }


def prepare_serializable_impl(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the serializable implementation template input."""
    metadata = _metadata(data)
    classes = [_class_input(cpp_class) for _, cpp_class in _classes(metadata, data["serializables"])]
    return {
        "prefix": _prefix(data),
        "headers": _headers(classes),
        "classes": classes,
    }


def prepare_serializable_factory(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the serializable factory template input, preserving the class indices used by the switch."""
    metadata = _metadata(data)
    classes = []
    for index, cpp_class in enumerate(metadata.classes):
        if not _selected(cpp_class.attribute, data["serializables"]) or cpp_class.name == "Serializable":
            continue
        entry = _class_input(cpp_class)
        entry["index"] = index
        classes.append(entry)
    all_serializables = [_class_input(cpp_class) for _, cpp_class in _classes(metadata, data["serializables"])]
    return {
        "prefix": _prefix(data),
        "headers": _headers(all_serializables),
        "classes": classes,
    }


def prepare_serializables_access(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the serializable field-accessor template input."""
    metadata = _metadata(data)
    classes = []
    for _, cpp_class in _classes(metadata, data["static_serializables"]):
        entry = _class_input(cpp_class)
        entry["fields"] = [{"name": field.name} for field in cpp_class.fields]
        classes.append(entry)
    return {
        "prefix": _prefix(data),
        "headers": _headers(classes),
        "classes": classes,
    }


def _known_keys(cpp_class: ClassMetadata, classes: dict[str, ClassMetadata], visiting: set[str]) -> list[str]:
    """Every field name and alias accepted by a class and its reflected bases, in the template's order."""
    if cpp_class.name in visiting:
        raise RuntimeError(f"The reflected base classes of {cpp_class.name} contain a cycle.")
    visiting.add(cpp_class.name)
    keys: list[str] = []
    for parent_name in cpp_class.extended_parents:
        parent = classes.get(str(parent_name))
        if parent is not None:
            keys.extend(_known_keys(parent, classes, visiting))
    for field in cpp_class.fields:
        keys.append(field.name)
        keys.extend(field.aliases)
    visiting.remove(cpp_class.name)
    return keys


def prepare_serializables_sd(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the static serializer/deserializer template input."""
    metadata = _metadata(data)
    all_classes = {cpp_class.name: cpp_class for cpp_class in metadata.classes}
    classes = []
    for _, cpp_class in _classes(metadata, data["static_serializables"]):
        entry = _class_input(cpp_class)
        entry["extended_parents"] = [str(parent) for parent in cpp_class.extended_parents]
        entry["fields"] = [_field_input(field) for field in cpp_class.fields]
        entry["strict"] = _selected(cpp_class.attribute, data["strict_deserializations"])
        entry["known_keys"] = _known_keys(cpp_class, all_classes, set())
        classes.append(entry)
    return {
        "prefix": _prefix(data),
        "headers": _headers(classes),
        "classes": classes,
    }


def prepare_enum_reflection(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the enum reflection template input, including the generated duplicate-name diagnostics."""
    metadata = _metadata(data)
    enums = []
    headers: list[str] = []
    for enum in metadata.enums:
        if not _selected(enum.attribute, data["reflected_enums"]):
            continue
        if enum.in_header not in headers:
            headers.append(enum.in_header)
        values = [value for value in enum.values if "WBE_REFLECT_ENUM_IGNORE" not in value.attribute]
        seen: list[str] = []
        duplicate_names: list[str] = []
        for value in values:
            for name in [value.name] + value.aliases:
                if name in seen:
                    duplicate_names.append(name)
                else:
                    seen.append(name)
        enums.append({
            "qualified_name": enum.qualified_name,
            "values": [{"name": value.name} for value in values],
            "names": [
                {"value": value.name, "name": name}
                for value in values
                for name in [value.name] + value.aliases
            ],
            "duplicate_names": duplicate_names,
        })
    return {
        "prefix": _prefix(data),
        "headers": headers,
        "enums": enums,
    }


def _has_static_create(cpp_class: ClassMetadata) -> bool:
    """Whether the class declares a reflected static create method."""
    return any(method.method_name == "create" and method.is_static for method in cpp_class.methods)


def prepare_rend_task_registry(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the render-task registry template input and the generated validation diagnostics."""
    metadata = _metadata(data)
    tasks = []
    errors: list[str] = []
    names: list[str] = []
    for _, cpp_class in _classes(metadata, data["rend_tasks"]):
        entry = _class_input(cpp_class)
        entry["all_names"] = [cpp_class.name] + list(cpp_class.aliases)
        entry["has_create"] = _has_static_create(cpp_class)
        tasks.append(entry)
        if not entry["has_create"]:
            errors.append(
                f"{cpp_class.name} is a WBE_REND_TASK but declares no static create() annotated with "
                "WBE_META(WBE_REFLECT)."
            )
        for name in entry["all_names"]:
            if name in names:
                errors.append(f"Render task type name '{name}' is registered by more than one WBE_REND_TASK.")
            else:
                names.append(name)
    return {
        "prefix": _prefix(data),
        "tasks": tasks,
        "names": names,
        "errors": errors,
    }


def _teal_scope(metadata: Metadata, reflect_script: list[str]) -> dict[str, list[str]]:
    """The names the Teal type analysis can refer to."""
    return {
        "classes": [cpp_class.name for cpp_class in metadata.classes
                    if _selected(cpp_class.attribute, reflect_script)],
        "enums": [cpp_enum.name for cpp_enum in metadata.enums
                  if _selected(cpp_enum.attribute, reflect_script)],
        "reflected": [cpp_class.name for cpp_class in metadata.classes]
                     + [cpp_enum.name for cpp_enum in metadata.enums],
    }


def prepare_teal_types(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the Teal declarations template input using the existing Python type analysis."""
    metadata = _metadata(data)
    reflect_script = data["reflect_script"]
    scope = _teal_scope(metadata, reflect_script)
    enums = []
    for enum in metadata.enums:
        if not _selected(enum.attribute, reflect_script):
            continue
        enums.append({
            "name": teal_name(enum.name),
            "names": [
                name
                for value in enum.values
                if "WBE_REFLECT_ENUM_IGNORE" not in value.attribute
                for name in [value.name] + value.aliases
            ],
        })
    classes = []
    for cpp_class in metadata.classes:
        if not _selected(cpp_class.attribute, reflect_script):
            continue
        parents = [parent_name for parent in cpp_class.extended_parents
                   if (parent_name := teal_parent(str(parent), scope))]
        fields = []
        for field in cpp_class.fields:
            field_type = teal_type(field.type, scope)
            for name in [field.name] + field.aliases:
                fields.append({"name": teal_field_name(name), "type": field_type})
        classes.append({
            "name": teal_name(cpp_class.name),
            "parents": parents,
            "fields": fields,
        })
    return {
        "prefix": _prefix(data),
        "enums": enums,
        "classes": classes,
    }


def _teal_api(data: dict[str, Any]) -> dict[str, Any]:
    """The render-task API description used by the task templates."""
    metadata = _metadata(data)
    return teal_rend_tasks(metadata, data["rend_tasks"], data["reflect_script"])


def prepare_teal_task_types(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the Teal render-task declaration template input."""
    api = _teal_api(data)
    dispatch_type = "wbe.RTParamsComputeDispatchVK"
    for interface in api["interfaces"]:
        if interface["name"] == "RTParamsComputeDispatchVK":
            dispatch_type = interface["name"]
    return {
        "prefix": _prefix(data),
        "interfaces": api["interfaces"],
        "constructors": [{
            "method": constructor["method"],
            "params_type": constructor["params_type"],
        } for constructor in api["constructors"]],
        "dispatch_type": dispatch_type,
    }


def _flatten_resource_field(description: dict[str, Any], nodes: list[dict[str, Any]]) -> int:
    """Append a resource field to a flat node list and return its index."""
    index = len(nodes)
    nodes.append({})
    kind = description["kind"]
    node = {
        "kind": lamlet.Variant(kind, None),
        "name": description.get("name", ""),
        "scope": description.get("scope", ""),
        "expected_type": description.get("expected_type", ""),
        "element": -1,
        "fields": [],
    }
    if kind in ("list", "map"):
        node["element"] = _flatten_resource_field(description["element"], nodes)
    elif kind == "record":
        node["fields"] = [_flatten_resource_field(child, nodes) for child in description["fields"]]
    elif kind != "resource":
        raise ValueError(f"Unknown resource field kind '{kind}'.")
    nodes[index] = node
    return index


def prepare_teal_rend_graph_tasks(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the Teal render-task installer input as flat nodes with child indices.

    Native signatures cannot contain recursive types, so the resource-field tree is flattened. Each constructor
    stores all nodes in its tree and the root field indices; the template formats the tree by index.
    """
    api = _teal_api(data)
    constructors = []
    for constructor in api["constructors"]:
        nodes: list[dict[str, Any]] = []
        roots = [_flatten_resource_field(field, nodes) for field in constructor["fields"]]
        constructors.append({
            "method": constructor["method"],
            "type": constructor["type"],
            "nodes": nodes,
            "roots": roots,
        })
    return {
        "prefix": _prefix(data),
        "constructors": constructors,
    }


def _recipe_registrations(data: dict[str, Any]) -> list[dict[str, str]]:
    """The registered-resource constructor descriptions used by the Teal resource templates."""
    metadata = _metadata(data)
    return teal_recipe_registrations(
        metadata,
        data["recipe_registrations"],
        data["reflect_script"],
    )


def prepare_teal_res_types(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the Teal resource declaration template input."""
    return {
        "prefix": _prefix(data),
        "registrations": _recipe_registrations(data),
    }


def prepare_teal_rend_graph_res(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the Teal registered-resource installer template input."""
    return {
        "prefix": _prefix(data),
        "registrations": _recipe_registrations(data),
    }


def prepare_tlconfig(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the Teal language-server configuration template input."""
    from build_script.reflection.code_gen import to_relative

    directories = list(dict.fromkeys(data["include_dirs"]))
    return {
        "prefix": _prefix(data),
        "include_dirs": [to_relative(directory) for directory in directories],
    }


def prepare_executable_test(data: dict[str, Any]) -> dict[str, Any]:
    """Prepare the executable test CMake template input."""
    return {
        "prefix": _prefix(data),
        "name": data["name"],
        "exes": [{
            "name": exe["name"],
            "sources": list(exe["sources"]),
        } for exe in data["exes"]],
    }


TEMPLATE_PREPARERS: dict[str, Callable[[dict[str, Any]], dict[str, Any]]] = {
    "cla_config.hh.lam": prepare_cla_config,
    "enum_reflection.hh.lam": prepare_enum_reflection,
    "executable_test.cmake.lam": prepare_executable_test,
    "label_manager.hh.lam": prepare_label_manager,
    "rend_task_registry.cpp.lam": prepare_rend_task_registry,
    "serializable_factory.hh.lam": prepare_serializable_factory,
    "serializable_impl.cpp.lam": prepare_serializable_impl,
    "serializables_access.hh.lam": prepare_serializables_access,
    "serializables_sd.hh.lam": prepare_serializables_sd,
    "teal_rend_graph_res.tl.lam": prepare_teal_rend_graph_res,
    "teal_rend_graph_tasks.tl.lam": prepare_teal_rend_graph_tasks,
    "teal_res_types.tl.lam": prepare_teal_res_types,
    "teal_task_types.tl.lam": prepare_teal_task_types,
    "teal_types.d.tl.lam": prepare_teal_types,
    "tlconfig.lua.lam": prepare_tlconfig,
    "type_uuid.hh.lam": prepare_type_uuid,
}


def prepare_template_data(template: str, data: dict[str, Any]) -> dict[str, Any]:
    """Project generator data for one template.

    Args:
        template: The Lamlet template path relative to the template directory.
        data: The data resolved by the generator for this generation entry.

    Returns:
        The template-specific input record.

    Raises:
        KeyError: If the template has no prepared input shape.
    """
    preparer = TEMPLATE_PREPARERS.get(template)
    if preparer is None:
        raise KeyError(f"No template data preparation is registered for '{template}'.")
    return preparer(data)
