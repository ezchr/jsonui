import { observedProperties, observedEnums } from './catalog.js';

const types = [
    'screen', 'panel', 'stack_panel', 'grid', 'image', 'label', 'button', 'toggle',
    'slider', 'slider_box', 'scroll_view', 'scrollbar_box', 'edit_box', 'input_panel',
    'factory', 'custom', 'dropdown', 'selection_wheel', 'tab', 'collection_panel',
    'scroll_track', 'image_cycler', 'label_cycler', 'grid_page_indicator', 'tooltip_trigger', 'carousel_label'
];
const anchors = ['top_left', 'top_middle', 'top_right', 'left_middle', 'center',
    'right_middle', 'bottom_left', 'bottom_middle', 'bottom_right'];
const expression = { type: 'string' };
const dynamic = schema => ({ anyOf: [schema, expression] });
const enumeration = (values, description) => ({ description, anyOf: [{ enum: [...new Set(values)] }, expression] });
export const fontTypes = [...new Set(['default', 'unicode', 'rune', 'smooth', 'DefaultFont', 'RuneFont',
    'UIFont', 'UnicodeFont', 'SmoothFontLatin', 'SmoothSmall', 'MinecraftTen', 'MinecraftSeven',
    'MinecraftFive', ...observedEnums.font_type])];
const easings = ['linear', 'spring', ...['in', 'out', 'in_out'].flatMap(prefix =>
    ['sine', 'quad', 'cubic', 'quart', 'quint', 'expo', 'circ', 'back', 'elastic', 'bounce'].map(kind => `${prefix}_${kind}`))];
const bool = { anyOf: [{ type: 'boolean' }, expression] };
const number = { anyOf: [{ type: 'number' }, expression] };
const pair = { anyOf: [{ type: 'array', minItems: 2, maxItems: 2, items: number }, expression] };
const color = { anyOf: [{ type: 'array', minItems: 3, maxItems: 4, items: number }, expression] };
const ref = name => ({ $ref: `#/definitions/${name}` });
const arrayOf = name => dynamic({ type: 'array', items: ref(name) });
const openObject = { type: 'object', additionalProperties: true };

const control = {
    type: enumeration(types, 'The type of JSON UI control.'),
    size: pair, min_size: pair, max_size: pair, offset: pair,
    anchor_from: enumeration(anchors, 'Anchor on this control.'),
    anchor_to: enumeration(anchors, 'Anchor on the parent.'),
    layer: number, alpha: number, color, visible: bool, enabled: bool,
    clips_children: bool, allow_clipping: bool, propagate_alpha: bool,
    clip_direction: enumeration(['none', 'left', 'right', 'up', 'down', 'center', 'center_horizontal', 'center_vertical'], 'Image clip direction.'),
    clip_ratio: number, use_child_anchors: bool, use_anchored_offset: bool,
    orientation: enumeration(['horizontal', 'vertical'], 'Stack panel layout direction.'),
    controls: dynamic({ type: 'array', items: { type: 'object', additionalProperties: ref('control') } }),
    texture: { type: 'string', description: 'Path to a texture, without the extension.' },
    uv: pair, uv_size: pair, base_size: pair, tiled: dynamic({ type: 'boolean' }),
    tiled_scale: { anyOf: [pair, number] }, keep_ratio: bool, bilinear: bool, grayscale: bool, nineslice_size: { anyOf: [number, { type: 'array' }] },
    text: expression, localize: bool, shadow: bool, font_scale_factor: number,
    font_type: enumeration(fontTypes, 'Built-in font keyword or pack-defined face/alias.'),
    backup_font_type: enumeration(fontTypes, 'Fallback font keyword or pack-defined face/alias.'),
    line_padding: number, hide_hyphen: bool, ignore_color_codes: bool, ignore_formatting_codes: bool,
    show_formatting_symbol: bool, notify_on_ellipses: { anyOf: [bool, { type: 'array' }] }, enable_profanity_filter: bool,
    font_size: enumeration(['small', 'normal', 'medium', 'large', 'extra_large'], 'Text size.'),
    text_alignment: enumeration(['left', 'center', 'right'], 'Horizontal label alignment.'),
    text_vertical_alignment: enumeration(['top', 'center', 'bottom'], 'Vertical label alignment.'),
    text_box_name: expression, max_length: number, placeholder_text: expression,
    collection_name: expression, collection_index: number, collection_details: openObject,
    grid_dimensions: pair, grid_position: pair, grid_item_template: expression,
    grid_dimension_binding: { anyOf: [expression, pair] }, maximum_grid_items: number, factory: openObject,
    property_bag: dynamic(openObject), property_bag_for_children: dynamic(openObject), variables: { anyOf: [{ type: 'array', items: openObject }, openObject] },
    bindings: arrayOf('binding'), button_mappings: arrayOf('mapping'), modifications: arrayOf('modification'),
    focus_enabled: bool, default_focus_precedence: number, focus_identifier: expression,
    focus_change_left: expression, focus_change_right: expression, focus_change_up: expression, focus_change_down: expression,
    focus_container: bool, modal: bool, priority: number, use_priority: bool,
    default_control: expression, hover_control: expression, pressed_control: expression, locked_control: expression,
    unchecked_control: expression, checked_control: expression, toggle_name: expression, toggle_default_state: bool,
    toggle_group_name: expression, radio_toggle_group: bool, toggle_group_default_selected: number,
    slider_name: expression, slider_direction: enumeration(['horizontal', 'vertical'], 'Slider track direction.'),
    slider_steps: number, slider_value: number, slider_step: number, slider_box_control: expression,
    slider_background_control: expression, slider_progress_control: expression,
    slider_small_decrease: number, slider_small_increase: number,
    scroll_view_port: expression, scroll_content: expression, scroll_box: expression, scroll_track: expression,
    scroll_speed: number, scroll_bar_visible: bool, renderer: enumeration(observedEnums.renderer, 'Native custom renderer identifier; host support varies.'),
    grid_fill_direction: enumeration(['horizontal', 'vertical'], 'Grid population order.'),
    grid_rescaling_type: enumeration(['none', 'horizontal', 'vertical'], 'Grid rescaling axis.'),
    text_type: enumeration(observedEnums.text_type, 'Text input type; pack/host-defined values are accepted.'),
    animations: { anyOf: [{ type: 'array', items: { anyOf: [expression, ref('control')] } }, openObject, expression] },
    anims: { anyOf: [{ type: 'array', items: { anyOf: [expression, ref('control')] } }, openObject, expression] },
    anim_type: enumeration(['alpha', 'offset', 'size', 'uv', 'color', 'flip_book', 'wait', 'aseprite_flip_book'], 'Animation channel.'),
    duration: number, from: {}, to: {}, next: expression, easing: enumeration(easings, 'Animation easing curve.'),
    play_event: expression, reset_event: expression, start_event: expression, end_event: expression,
    destroy_at_end: bool, disable_anim_fast_forward: bool
};

const binding = {
    binding_type: enumeration(['global', 'view', 'collection', 'collection_details', 'none'], 'Binding source.'),
    binding_condition: enumeration(['none', 'always', 'always_when_visible', 'visible', 'once', 'visibility_changed'], 'When the binding updates.'),
    binding_name: expression, binding_name_override: expression, binding_collection_name: expression,
    source_control_name: expression, source_property_name: expression, target_property_name: expression,
    resolve_ancestor_scope: bool, resolve_sibling_scope: bool
};

// Keep observed keys available for completion without imposing undocumented restrictions.
// A union of observed literal shapes plus string expressions is deliberately permissive.
function addObserved(properties, kind) {
    for (const [shapes, names] of Object.entries(observedProperties[kind])) {
        const schemas = shapes.split('|').map(shape => ({ type: shape === 'bool' ? 'boolean' : shape }));
        if (!shapes.split('|').includes('string')) schemas.push(expression);
        for (const name of names.split(' ')) {
            if (!(name in properties)) properties[name] = {
                description: 'Observed in resource-pack UI definitions; runtime support depends on the engine.',
                anyOf: schemas
            };
        }
    }
    return properties;
}
const mapping = addObserved({
    from_button_id: expression, to_button_id: expression,
    mapping_type: enumeration(['global', 'focused', 'pressed', 'button', 'double_pressed'], 'Input mapping scope.')
}, 'mapping');
const modification = addObserved({
    array_name: expression,
    operation: enumeration(['insert_front', 'insert_back', 'insert_before', 'insert_after', 'remove', 'replace', 'move_front', 'move_back'], 'Resource-pack array modification.'),
    value: {}, where: {}, target: {}
}, 'modification');
addObserved(control, 'control');
for (const direction of ['left', 'right', 'up', 'down'])
    control[`focus_navigation_mode_${direction}`] = enumeration(['none', 'contained', 'stop', 'custom'], 'Directional focus navigation.');
addObserved(binding, 'binding');
const factory = addObserved({ control_name: expression, control_ids: openObject, factory_variables: openObject }, 'factory');
control.factory = dynamic({ type: 'object', properties: factory, additionalProperties: true });

export const propertyOptions = [...new Set([control, binding, mapping, modification, factory].flatMap(Object.keys))].sort();

export function enumOptions(property, faces = []) {
    if (property === 'font_type' || property === 'backup_font_type')
        return [...new Set([...fontTypes, ...faces])];
    for (const props of [control, binding, mapping, modification, factory]) {
        const choices = props[property]?.anyOf?.find(option => Array.isArray(option.enum));
        if (choices) return choices.enum;
    }
    return [];
}

export const schema = {
    type: 'object',
    properties: { namespace: { type: 'string', description: 'Namespace containing named control definitions.' } },
    additionalProperties: { anyOf: [ref('control'), expression, { type: 'array' }, { type: 'number' }, { type: 'boolean' }] },
    definitions: {
        control: { type: 'object', properties: control, additionalProperties: true },
        binding: { type: 'object', properties: binding, additionalProperties: true },
        mapping: { type: 'object', properties: mapping, additionalProperties: true },
        modification: { type: 'object', properties: modification, additionalProperties: true }
    }
};

export const snippets = [
    ['label', 'Text label', '"${1:title}": {\n\t"type": "label",\n\t"text": "${2:Hello, world!}",\n\t"size": [${3:160}, ${4:20}]\n}'],
    ['image', 'Texture-backed image', '"${1:image}": {\n\t"type": "image",\n\t"texture": "${2:textures/ui/button_default}",\n\t"size": [${3:100}, ${4:20}]\n}'],
    ['panel', 'Panel with nested controls', '"${1:panel}": {\n\t"type": "panel",\n\t"size": ["100%", "100%"],\n\t"controls": [\n\t\t{$0}\n\t]\n}'],
    ['button', 'Button with custom artwork', '"${1:button}": {\n\t"type": "button",\n\t"size": [100, 20],\n\t"default_control": "normal",\n\t"controls": [{\n\t\t"normal": { "type": "image", "texture": "textures/ui/button_default" }\n\t}]\n}'],
    ['slider', 'Stepped slider', '"${1:slider}": {\n\t"type": "slider",\n\t"slider_name": "${2:volume}",\n\t"slider_direction": "horizontal",\n\t"slider_steps": ${3:10},\n\t"size": [160, 20]\n}'],
    ['binding', 'Global binding', '{\n\t"binding_type": "global",\n\t"binding_name": "#${1:value}",\n\t"binding_name_override": "#${2:text}"\n}'],
    ['view binding', 'Property from another control', '{\n\t"binding_type": "view",\n\t"source_control_name": "${1:source}",\n\t"source_property_name": "#${2:value}",\n\t"target_property_name": "#${3:text}"\n}']
];

export function completionContext(line, column) {
    const before = line.slice(0, column - 1);
    const string = /"((?:\\.|[^"\\])*)$/.exec(before);
    if (!string)
        return { kind: 'snippet', prefix: '', start: column };
    const prefix = string[1];
    const leading = before.slice(0, string.index);
    const property = /"([^"\\]+)"\s*:\s*$/.exec(leading)?.[1];
    const start = column - prefix.length;
    if (property === 'texture')
        return { kind: 'texture', prefix, start };
    if (prefix.includes('@')) {
        const at = prefix.lastIndexOf('@') + 1;
        return { kind: 'template', prefix: prefix.slice(at), start: start + at };
    }
    if (prefix.startsWith('#') || prefix.startsWith('$') || /^(?:binding_name(?:_override)?|source_property_name|target_property_name)$/.test(property || ''))
        return { kind: 'binding', prefix, start };
    if (property && enumOptions(property).length)
        return { kind: 'enum', property, prefix, start };
    if (property && /(?:_template|_control|^next)$/.test(property))
        return { kind: 'template', prefix, start };
    // Also works for control fragments, where the root-level document schema is not applicable.
    if (!property && /(?:^|[,{])\s*$/.test(leading) && !prefix.startsWith('#') && !prefix.startsWith('$'))
        return { kind: 'property', prefix, start };
    return { kind: 'none', prefix, start };
}

export function matching(values, prefix, limit = 150) {
    const query = prefix.toLowerCase();
    const seen = new Set();
    const result = [];
    for (const value of values) {
        if (typeof value !== 'string' || seen.has(value) || !value.toLowerCase().includes(query))
            continue;
        seen.add(value);
        result.push(value);
        if (result.length >= limit)
            break;
    }
    return result;
}
