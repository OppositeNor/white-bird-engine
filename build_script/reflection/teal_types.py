# Copyright 2025 OppositeNor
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
"""Describe reflected C++ types as Teal declarations in `wbe`, concrete render-task authoring interfaces and
constructors in the `task_types` module of `rend_graph_utils.task`, and the registered-resource constructors of
`rend_graph_utils.res`."""
import re
from typing import Any
from build_script.reflection.metadata_types import ClassMetadata, FieldMetadata, Metadata


def _strip(p_type: str) -> str:
    """Remove namespaces, cv-qualifiers, and references the declarations do not need."""
    result = p_type.strip()
    result = re.sub(r"\bconst\b", "", result)
    result = result.replace("&", "").strip()
    for prefix in ("::WhiteBirdEngine::", "WhiteBirdEngine::", "WBE::"):
        result = result.replace(prefix, "")
    return result.strip()


def _script_scope(metadata: Metadata, reflect_script: list[str]) -> dict[str, list[str]]:
    """The names the Teal type analysis can refer to."""
    script = set(reflect_script)
    return {
        "classes": [cpp_class.name for cpp_class in metadata.classes if script & set(cpp_class.attribute)],
        "enums": [cpp_enum.name for cpp_enum in metadata.enums if script & set(cpp_enum.attribute)],
        "reflected": [cpp_class.name for cpp_class in metadata.classes]
                     + [cpp_enum.name for cpp_enum in metadata.enums],
    }


_STRING_TYPES = {"std::string", "std::string_view", "const char *", "const char*"}
_BOOLEAN_TYPES = {"bool"}
_INTEGER_TYPES = {
    "int", "unsigned", "unsigned int", "short", "unsigned short", "long", "unsigned long", "long long", "unsigned long long",
    "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "size_t", "char", "unsigned char",
    "HashCode", "MemID",
}
_NUMBER_TYPES = {"float", "double"}
_GLM_TYPES = {"glm::vec2": "Vec2", "glm::vec3": "Vec3", "glm::vec4": "Vec4", "glm::quat": "Quat"}
_TEMPLATE_PATTERN = re.compile(r"^(?P<name>[\w:]+)\s*<(?P<argument>.*)>$")
_IDENTIFIER_PATTERN = re.compile(r"^[A-Za-z_]\w*$")
# Lua keywords, and the words Teal reads as declarations inside a record body.
_RESERVED_FIELD_NAMES = {
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in", "local", "nil", "not",
    "or", "repeat", "return", "then", "true", "until", "while", "global", "record", "interface", "enum", "type", "where",
    "is", "as", "userdata", "metamethod",
}


def teal_name(p_name: str) -> str:
    """The Teal name of a reflected class or enum inside the `wbe` record, e.g. `RendImageParamsVK`."""
    return _strip(p_name).replace("::", "_")


def teal_field_name(p_name: str) -> str:
    """A record field name, quoted when Teal would read it as a keyword."""
    if p_name in _RESERVED_FIELD_NAMES or not _IDENTIFIER_PATTERN.match(p_name):
        return f'["{p_name}"]'
    return p_name


def teal_type(p_type: str, p_scope: dict[str, Any], p_qualifier: str = "") -> str:
    """The Teal type of a reflected C++ field type.

    Reflected enums are their Teal enum of canonical names and aliases: C++ hands scripts enum values by name, and scripts
    write them by name, although deserialization also accepts integer values.

    Args:
        p_type: The C++ type as reflection spells it.
        p_scope: The names the declarations can refer to: `classes` and `enums`, the script types they declare, and
            `reflected`, every reflected class and enum, whether visible to scripts or not.
        p_qualifier: The prefix of the declared names, such as `wbe.` outside the `wbe` record.

    Raises:
        ValueError: If the type is a reflected class or enum that is not visible to scripts.
    """
    stripped = _strip(p_type)
    match = _TEMPLATE_PATTERN.match(stripped)
    if match is not None:
        name = match.group("name")
        argument = match.group("argument")
        if name in ("std::vector", "Vector"):
            return f"{{{teal_type(argument.split(',')[0], p_scope, p_qualifier)}}}"
        if name == "std::optional":
            return teal_type(argument, p_scope, p_qualifier)
        if name == "Buffer":
            return "string"
    if stripped in _STRING_TYPES:
        return "string"
    if stripped in _BOOLEAN_TYPES:
        return "boolean"
    if stripped in _INTEGER_TYPES:
        return "integer"
    if stripped in _NUMBER_TYPES:
        return "number"
    if stripped in _GLM_TYPES:
        return p_qualifier + _GLM_TYPES[stripped]
    if stripped == "glm::mat4":
        return "{number}"
    if stripped == "DataValue":
        return "any"
    if stripped in p_scope["enums"]:
        return f"{p_qualifier}{teal_name(stripped)}"
    if stripped in p_scope["classes"]:
        return p_qualifier + teal_name(stripped)
    if stripped in p_scope["reflected"]:
        raise ValueError(f"The reflected type '{stripped}' reaches scripts but is not WBE_REFLECT_SCRIPT; mark it so it is declared.")
    return "any"


def teal_parent(p_parent: str, p_scope: dict[str, Any]) -> str:
    """The Teal name of the interface a script class derives from, or an empty string for a base that is not reflected,
    which scripts never see.

    Raises:
        ValueError: If the base is a reflected class that is not visible to scripts.
    """
    stripped = _strip(p_parent)
    if stripped in p_scope["classes"]:
        return teal_name(stripped)
    if stripped in p_scope["reflected"]:
        raise ValueError(f"The script class base '{stripped}' is not WBE_REFLECT_SCRIPT; mark it so it is declared.")
    return ""


_RECIPE_RESOURCE = "WBE_RECIPE_RESOURCE"
_REND_OBJECT = "WBE_REND_OBJECT"
# The task module's own functions. Teal lets them silently override a generated constructor of the same name, so
# generation rejects one.
_MODULE_MEMBERS = {"indirect_dispatch", "custom", "import", "multiplex"}
# The res module's hand-written functions, which a generated registered-resource constructor must not shadow.
_RES_MODULE_MEMBERS = {
    "buffer", "storage_buffer", "image", "storage_image", "image_view", "clamp_to_edge_sampler", "import",
    "registered_image", "compute_pipeline_of",
}


def _rend_object_type(p_classes: dict[str, ClassMetadata], p_name: str, p_context: str) -> str:
    """The canonical C++ type of a reflected render object named with or without its namespace.

    Args:
        p_classes: The reflected classes by name.
        p_name: The render object type as an annotation names it.
        p_context: What names it, such as "The registered resource field 'pipeline'", for the error.

    Raises:
        ValueError: If the name is not a reflected WBE_REND_OBJECT class.
    """
    target = _strip(p_name)
    rend_object = next((cpp_class for cpp_class in p_classes.values() if _strip(cpp_class.name) == target), None)
    if rend_object is None or _REND_OBJECT not in rend_object.attribute:
        raise ValueError(f"{p_context} names '{p_name}', which is not a reflected WBE_REND_OBJECT class.")
    return "WhiteBirdEngine::" + target


def _template_argument(p_type: str) -> tuple[str, str]:
    """The name and first argument of a template type, or two empty strings for another type."""
    match = _TEMPLATE_PATTERN.match(p_type)
    if match is None:
        return "", ""
    return match.group("name"), match.group("argument").split(",")[0]


class _RendTaskDescriber:
    """Describes render-task constructors and the authoring interfaces of the params whose fields hold resource ids."""

    def __init__(self, p_metadata: Metadata, p_reflect_script: list[str]) -> None:
        self._classes = {cpp_class.name: cpp_class for cpp_class in p_metadata.classes}
        self._scope = _script_scope(p_metadata, p_reflect_script)
        self._resource_fields: dict[str, list[dict[str, Any]]] = {}
        self._visiting: set[str] = set()
        self.interfaces: dict[str, dict[str, Any]] = {}

    def constructor(self, p_task: ClassMetadata, p_method: str) -> dict[str, Any]:
        """Describe the constructor of a render task."""
        creates = [method for method in p_task.methods if method.method_name == "create" and method.is_static]
        # create(render data, params, graph context), or create(render data, render graph, params, graph context).
        if len(creates) != 1 or len(creates[0].type) not in (3, 4):
            raise ValueError(f"The render task {p_task.name} needs one reflected static create(render data, [render graph,] params, graph context).")
        params = _strip(creates[0].type[len(creates[0].type) - 2])
        if params not in self._scope["classes"]:
            raise ValueError(f"The params '{params}' of the render task {p_task.name} are not WBE_REFLECT_SCRIPT.")
        fields = self._resource_fields_of(params)
        return {
            "method": p_method,
            # Recipes name a task type by the first serialization alias of its class.
            "type": p_task.aliases[0] if p_task.aliases else p_task.name,
            "params_type": self._interface(params) if fields else "wbe." + teal_name(params),
            "fields": fields,
        }

    def _fields(self, p_class: ClassMetadata) -> list[FieldMetadata]:
        """The reflected fields of a class, the inherited ones first."""
        fields: list[FieldMetadata] = []
        for parent in p_class.extended_parents:
            parent_class = self._classes.get(_strip(str(parent)))
            if parent_class is not None:
                fields.extend(self._fields(parent_class))
        return fields + p_class.fields

    def _resource_scope(self, p_field: FieldMetadata) -> tuple[str, str] | None:
        """The scope and optional render-object type of a resource field, or None for an ordinary field."""
        if _RECIPE_RESOURCE not in p_field.attribute:
            return None
        parameters = p_field.attribute_parameters.get(_RECIPE_RESOURCE, [])
        if len(parameters) == 0:
            return "graph", ""
        if len(parameters) == 2 and parameters[0] == "registered":
            return "registered", _rend_object_type(self._classes, parameters[1], f"The registered resource field '{p_field.name}'")
        raise ValueError(f"The field '{p_field.name}' must be {_RECIPE_RESOURCE} or {_RECIPE_RESOURCE}(registered, RendObjectType).")

    def _value(self, p_type: str, p_scope: tuple[str, str] | None, p_field: str) -> tuple[dict[str, Any] | None, str]:
        """Describe the resource ids a field value holds, with its authoring Teal type; None and its declared type for a
        value without resource ids."""
        stripped = _strip(p_type)
        name, argument = _template_argument(stripped)
        if name == "std::optional":
            return self._value(argument, p_scope, p_field)
        if name in ("std::vector", "Vector"):
            element, element_type = self._value(argument, p_scope, p_field)
            if element is None:
                return None, teal_type(p_type, self._scope, "wbe.")
            return {"kind": "list", "element": element}, f"{{{element_type}}}"
        if p_scope is not None:
            scope, target = p_scope
            # Every resource field takes resource handles only.
            resource = {"kind": "resource", "scope": scope}
            resource_type = "Resource"
            if scope == "registered":
                resource["expected_type"] = target
            if stripped == "std::string":
                return resource, resource_type
            if stripped == "DataValue":
                return {"kind": "map", "element": resource}, f"{{string:{resource_type}}}"
            raise ValueError(f"The {_RECIPE_RESOURCE} field '{p_field}' must hold std::string ids or a DataValue map of them, not '{p_type}'.")
        if stripped in self._classes and self._resource_fields_of(stripped):
            return {"kind": "record", "fields": self._resource_fields_of(stripped)}, self._interface(stripped)
        return None, teal_type(p_type, self._scope, "wbe.")

    def _resource_fields_of(self, p_class: str) -> list[dict[str, Any]]:
        """Describe the fields of a params class that hold resource ids, in declaration order and once per name."""
        if p_class not in self._resource_fields:
            if p_class in self._visiting:
                raise ValueError(f"The params '{p_class}' contain themselves.")
            self._visiting.add(p_class)
            fields: list[dict[str, Any]] = []
            for field in self._fields(self._classes[p_class]):
                description, _ = self._value(field.type, self._resource_scope(field), field.name)
                if description is not None:
                    fields.extend({"name": name, **description} for name in [field.name] + field.aliases)
            self._visiting.remove(p_class)
            self._resource_fields[p_class] = fields
        return self._resource_fields[p_class]

    def _interface(self, p_class: str) -> str:
        """Declare the authoring interface of params with resource ids, and return its name."""
        if p_class not in self._scope["classes"]:
            raise ValueError(f"The params '{p_class}' hold resource ids but are not WBE_REFLECT_SCRIPT.")
        if p_class not in self.interfaces:
            fields: list[dict[str, str]] = []
            for field in self._fields(self._classes[p_class]):
                _, field_type = self._value(field.type, self._resource_scope(field), field.name)
                fields.extend({"name": teal_field_name(name), "type": field_type} for name in [field.name] + field.aliases)
            self.interfaces[p_class] = {"name": teal_name(p_class), "fields": fields}
        return teal_name(p_class)


def teal_rend_tasks(p_metadata: Metadata, p_rend_tasks: list[str], p_reflect_script: list[str]) -> dict[str, Any]:
    """Describe the task constructors of the task module, one for each render task annotated WBE_REND_TASK(<method>).

    A bare WBE_REND_TASK registers its task type without a constructor. Params fields annotated WBE_RECIPE_RESOURCE
    hold graph resource ids and take resource handles, which the build lowers to the graph id with an identity alias.
    WBE_RECIPE_RESOURCE(registered, T) requires a resource handle for a reflected render object T, whose canonical type
    is recorded for runtime validation.
    These are std::string fields, optional or in a vector, or a DataValue map of them. Params that hold such fields,
    directly or in nested params, get an authoring interface, which accepts resource handles in their place.

    Args:
        p_metadata: The reflection metadata.
        p_rend_tasks: The attributes that make a class a render task.
        p_reflect_script: The attributes that make a type visible to scripts.

    Returns:
        `constructors`, each with its `method` name, the task `type` it creates, its `params_type`, and the `fields` that
        hold resource ids; and `interfaces`, the authoring interfaces of params, each with its `name` and `fields`.

    Raises:
        ValueError: If a constructor is not named by one identifier that is not a Teal keyword, shadows a function of the task module, or
            is declared twice, or if the create() or params of its task do not fit a constructor.
    """
    describer = _RendTaskDescriber(p_metadata, p_reflect_script)
    constructors: dict[str, dict[str, Any]] = {}
    for task in p_metadata.classes:
        parameters = next((task.attribute_parameters[attribute] for attribute in p_rend_tasks
                           if attribute in task.attribute_parameters), None)
        if parameters is None:
            continue
        if len(parameters) != 1 or teal_field_name(parameters[0]) != parameters[0]:
            raise ValueError(f"The render task {task.name} must name its constructor with one identifier, as in WBE_REND_TASK(compute).")
        method = parameters[0]
        if method in _MODULE_MEMBERS:
            raise ValueError(f"The constructor '{method}' of {task.name} shadows a function of the task module.")
        if method in constructors:
            raise ValueError(f"The constructor '{method}' is declared by more than one render task.")
        constructors[method] = describer.constructor(task, method)
    return {
        "constructors": [constructors[method] for method in sorted(constructors)],
        "interfaces": [describer.interfaces[name] for name in sorted(describer.interfaces)],
    }


def teal_recipe_registrations(p_metadata: Metadata, p_recipe_registrations: list[str],
                              p_reflect_script: list[str]) -> list[dict[str, str]]:
    """Describe the registered-resource constructors of the res module, one for each description struct annotated
    WBE_RECIPE_REGISTRATION(<method>, <RendObjectType>).

    Each constructor `res.<method>(key, description?)` makes a registered handle whose description is of the struct,
    whose reflected name selects the registrator, and whose object is of the render object type.

    Args:
        p_metadata: The reflection metadata.
        p_recipe_registrations: The attributes that give a description struct a constructor.
        p_reflect_script: The attributes that make a type visible to scripts.

    Returns:
        The constructors sorted by method, each with its `method`, the Teal name of its `description_type`, and the
        canonical C++ `object_type` of the registered object.

    Raises:
        ValueError: If an annotation does not name one non-keyword identifier and a render object, its method shadows a
            hand-written function of the res module or is declared twice, its object type is not a reflected
            WBE_REND_OBJECT class, or its struct is not WBE_REFLECT_SCRIPT.
    """
    classes = {cpp_class.name: cpp_class for cpp_class in p_metadata.classes}
    script = set(p_reflect_script)
    registrations: dict[str, dict[str, str]] = {}
    for description in p_metadata.classes:
        parameters = next((description.attribute_parameters[attribute] for attribute in p_recipe_registrations
                           if attribute in description.attribute_parameters), None)
        if parameters is None:
            continue
        if len(parameters) != 2 or teal_field_name(parameters[0]) != parameters[0]:
            raise ValueError(f"The description {description.name} must name its constructor and render object, as in WBE_RECIPE_REGISTRATION(mesh, MeshResourcesVK).")
        method = parameters[0]
        if method in _RES_MODULE_MEMBERS:
            raise ValueError(f"The constructor '{method}' of {description.name} shadows a function of the res module.")
        if method in registrations:
            raise ValueError(f"The constructor '{method}' is declared by more than one description.")
        object_type = _rend_object_type(classes, parameters[1], f"The description {description.name}")
        if not script & set(description.attribute):
            raise ValueError(f"The description {description.name} has a res constructor but is not WBE_REFLECT_SCRIPT.")
        registrations[method] = {
            "method": method,
            "description_type": teal_name(description.name),
            "object_type": object_type,
        }
    return [registrations[method] for method in sorted(registrations)]


def teal_declarations(metadata: Metadata, reflect_script: list[str]) -> dict[str, Any]:
    """The Teal declarations of all reflected script enums and interfaces."""
    scope = _script_scope(metadata, reflect_script)
    script = set(reflect_script)
    enums = []
    for enum in metadata.enums:
        if not script & set(enum.attribute):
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
        if not script & set(cpp_class.attribute):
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
    return {"enums": enums, "classes": classes}


def _flatten_resource_fields(fields: list[dict[str, Any]]) -> tuple[list[dict[str, Any]], list[int]]:
    """Represent a resource-field tree as a flat node list with child indices."""
    nodes: list[dict[str, Any]] = []
    roots: list[int] = []

    def add(description: dict[str, Any]) -> int:
        index = len(nodes)
        nodes.append({})
        kind = description["kind"]
        node: dict[str, Any] = {
            "kind": kind,
            "name": description.get("name", ""),
            "scope": description.get("scope", ""),
            "expected_type": description.get("expected_type", ""),
            "element": -1,
            "fields": [],
        }
        if kind in ("list", "map"):
            node["element"] = add(description["element"])
        elif kind == "record":
            node["fields"] = [add(child) for child in description["fields"]]
        elif kind != "resource":
            raise ValueError(f"Unknown resource field kind '{kind}'.")
        nodes[index] = node
        return index

    for field in fields:
        roots.append(add(field))
    return nodes, roots


def teal_model(metadata: Metadata, reflect_script: list[str],
               rend_tasks: list[str] | None = None,
               recipe_registrations: list[str] | None = None) -> dict[str, Any]:
    """The generic Teal view of the reflected types, render tasks, and registered resources."""
    model: dict[str, Any] = {"types": teal_declarations(metadata, reflect_script)}
    if rend_tasks is not None:
        tasks = teal_rend_tasks(metadata, rend_tasks, reflect_script)
        for constructor in tasks["constructors"]:
            constructor["nodes"], constructor["roots"] = _flatten_resource_fields(constructor["fields"])
        model["tasks"] = tasks
    if recipe_registrations is not None:
        model["registrations"] = teal_recipe_registrations(
            metadata,
            recipe_registrations,
            reflect_script,
        )
    return model
