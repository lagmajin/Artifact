"""Public Python wrappers for Artifact application APIs."""

import artifact
import json

# Project API
def _project_new(name="Untitled"):
    return artifact._native_project_new(name) == "OK"

def _project_open(path):
    """Open a project file"""
    return artifact._native_project_open(path) == "OK"

def _project_save(path=None):
    """Save current project"""
    args = [] if path is None else [path]
    return artifact._native_project_save(*args) == "OK"

def _project_info():
    """Get current project information"""
    return json.loads(artifact._native_project_info())

artifact.project_new = _project_new
artifact.project_open = _project_open
artifact.project_save = _project_save
artifact.project_info = _project_info
artifact.project_current_comp_id = lambda: artifact._native_current_comp_id()

# Layer API
def _get_layers():
    """Get all layer names in current composition"""
    return json.loads(artifact._native_get_layers())

def _get_selected_layers():
    """Get selected layer names"""
    return json.loads(artifact._native_get_selected_layers())

def _create_layer(name, layer_type="solid", source=None, geometry=None,
                  composition_id=None):
    """Create a layer. Source is a file path, or a composition ID for precomps."""
    return artifact._native_create_layer(
        name,
        layer_type,
        "" if source is None else str(source),
        "" if geometry is None else str(geometry),
        "" if composition_id is None else str(composition_id),
    ) == "OK"

def _delete_layer(name):
    """Delete a layer by name"""
    return artifact._native_delete_layer(name) == "OK"

def _duplicate_layer(name, new_name=None):
    """Duplicate a layer"""
    return artifact._native_duplicate_layer(name, "" if new_name is None else new_name) == "OK"

def _set_layer_property(layer_name, property_name, value):
    return artifact._native_set_layer_property(layer_name, property_name, str(value)) == "OK"

def _get_layer_property(layer_name, property_name):
    value = artifact._native_get_layer_property(layer_name, property_name)
    if value in ("true", "false"):
        return value == "true"
    try:
        parsed = json.loads(value)
        return parsed.get("value") if isinstance(parsed, dict) else parsed
    except Exception:
        return None

def _move_layer(layer_name, index):
    return artifact._native_move_layer(layer_name, index) == "OK"

def _clean_selected_layers(clear_parent=True, clear_effects=True, clear_markers=True,
                           clear_expressions=True, clear_labels=True,
                           preserve_locked_layers=True):
    return artifact._native_clean_selected_layers(clear_parent, clear_effects, clear_markers,
                                                  clear_expressions, clear_labels,
                                                  preserve_locked_layers)

def _rename_selected_layers(prefix="", base_name="Layer", suffix="", start_index=1, padding=0,
                           rename_selected_only=True):
    return artifact._native_rename_selected_layers(prefix, base_name, suffix, start_index, padding,
                                                   rename_selected_only)

def _trim_comp_to_content(trim_mode="selectedLayers", padding_frames=0, sync_work_area=True,
                          respect_locked_layers=True):
    return artifact._native_trim_comp_to_content(trim_mode, padding_frames, sync_work_area,
                                                 respect_locked_layers)

artifact.get_layers = _get_layers
artifact.get_selected_layers = _get_selected_layers
artifact.create_layer = _create_layer
artifact.delete_layer = _delete_layer
artifact.duplicate_layer = _duplicate_layer
artifact.set_layer_property = _set_layer_property
artifact.get_layer_property = _get_layer_property
artifact.move_layer = _move_layer
artifact.clean_selected_layers = _clean_selected_layers
artifact.rename_selected_layers = _rename_selected_layers
artifact.trim_comp_to_content = _trim_comp_to_content

# Effect API
def _add_effect(layer_name, effect_type):
    return artifact._native_add_effect(layer_name, effect_type) == "OK"

def _remove_effect(layer_name, effect_index):
    effects = _get_effects(layer_name)
    if not isinstance(effect_index, int) or effect_index < 0 or effect_index >= len(effects):
        return False
    return artifact._native_remove_effect(layer_name, effects[effect_index]["id"]) == "OK"

def _get_effects(layer_name):
    return json.loads(artifact._native_get_effects(layer_name))

def _set_effect_param(layer_name, effect_index, param_name, value):
    return artifact._native_set_effect_param(layer_name, effect_index, param_name, str(value)) == "OK"

def _get_effect_param(layer_name, effect_index, param_name):
    result = json.loads(artifact._native_get_effect_param(layer_name, effect_index, param_name))
    return result.get("value") if isinstance(result, dict) else None

def _get_available_effects():
    return json.loads(artifact._native_available_effects())

artifact.add_effect = _add_effect
artifact.remove_effect = _remove_effect
artifact.get_effects = _get_effects
artifact.set_effect_param = _set_effect_param
artifact.get_effect_param = _get_effect_param
artifact.get_available_effects = _get_available_effects

# Render API
_render_settings = {}

def _render(start=0, end=None, output_path=None, format="png"):
    start = _render_settings.get("start", start)
    end = _render_settings.get("end", end)
    output_path = _render_settings.get("output_path", output_path)
    format = _render_settings.get("format", format)
    args = [str(start), "" if end is None else str(end), "" if output_path is None else output_path, format]
    return artifact._native_render(*args) == "OK"

def _render_current_frame(output_path=None):
    frame = artifact.current_frame()
    path = "" if output_path is None else output_path
    format = "png"
    if path:
        suffix = path.lower().rsplit(".", 1)[-1] if "." in path else ""
        if suffix in ("exr", "jpg", "jpeg", "tif", "tiff", "bmp", "webp"):
            format = suffix
    return artifact._native_render(str(frame), str(frame + 1), path, format) == "OK"

def _set_render_settings(**kwargs):
    supported = ("start", "end", "output_path", "format")
    for key, value in kwargs.items():
        if key not in supported:
            return False
        _render_settings[key] = value
    return True

def _play():
    return artifact._native_play() == "OK"

def _pause():
    return artifact._native_pause() == "OK"

def _stop():
    return artifact._native_stop() == "OK"

def _current_frame():
    return int(artifact._native_current_frame())

def _set_current_frame(frame):
    return artifact._native_set_current_frame(frame) == "OK"

artifact.render = _render
artifact.render_current_frame = _render_current_frame
artifact.set_render_settings = _set_render_settings
artifact.play = _play
artifact.pause = _pause
artifact.stop = _stop
artifact.current_frame = _current_frame
artifact.set_current_frame = _set_current_frame

# Utility API
def _log(message, level="info"):
    prefix = {"info": "[INFO]", "warn": "[WARN]", "error": "[ERROR]", "debug": "[DEBUG]"}
    print(f"{prefix.get(level, '[LOG]')} {message}")

def _for_each_frame(start, end, callback):
    for frame in range(start, end + 1):
        if not artifact.set_current_frame(frame):
            return False
        callback(frame)
    return True

class _Environment:
    """Read-only access to ARTIFACT_* variables inherited by the application."""
    def get(self, name, default=None):
        if not isinstance(name, str) or not name.startswith("ARTIFACT_"):
            return default
        result = json.loads(artifact._native_environment_get(name))
        return result.get("value", default) if result.get("present") else default

    def has(self, name):
        if not isinstance(name, str) or not name.startswith("ARTIFACT_"):
            return False
        return bool(json.loads(artifact._native_environment_get(name)).get("present"))

    def names(self):
        return json.loads(artifact._native_environment_names())

artifact.environment = _Environment()

artifact.log = _log
artifact.for_each_frame = _for_each_frame
