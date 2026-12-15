import test from 'node:test';
import assert from 'node:assert/strict';
import { schema, snippets, completionContext, matching, enumOptions, propertyOptions } from '../web/language.js';

const context = text => completionContext(text, text.length + 1);

test('texture, template and binding completion contexts', () => {
    assert.equal(context('  "texture": "textures/ui/but').kind, 'texture');
    assert.equal(context('  "texture": "textures/ui/but').prefix, 'textures/ui/but');
    assert.equal(context('  "label@common.').kind, 'template');
    assert.equal(context('  "label@common.').prefix, 'common.');
    assert.equal(context('  "text": "#capt').kind, 'binding');
    assert.equal(context('  "size": "$control').kind, 'binding');
    assert.equal(context('  "grid_item_template": "inventory.').kind, 'template');
    assert.equal(context('  "type": "label').kind, 'enum');
    assert.equal(context('  "font_type": "ru').property, 'font_type');
    assert.equal(context('  "backup_font_type": "').kind, 'enum');
    assert.equal(context('    ').kind, 'snippet');
    assert.equal(context('  \"font_ty').kind, 'property');
    assert.ok(propertyOptions.includes('property_bag_for_children'));
});

test('completions are deduplicated and bounded', () => {
    assert.deepEqual(matching(['a', 'B', 'b', 'B', 3], 'b'), ['B', 'b']);
    assert.equal(matching(Array.from({ length: 2000 }, (_, i) => `texture${i}`), '').length, 150);
});

test('schema describes controls, binding properties and extension points', () => {
    const control = schema.definitions.control;
    assert.equal(control.additionalProperties, true);
    assert.ok(control.properties.type.anyOf[0].enum.includes('slider'));
    assert.ok(control.properties.slider_box_control);
    assert.ok(control.properties.anchor_from.anyOf[0].enum.includes('center'));
    assert.ok(schema.definitions.binding.properties.binding_condition.anyOf[0].enum.includes('visibility_changed'));
    assert.ok(snippets.some(snippet => snippet[0] === 'label'));
});


test('font keywords, native slots, and live pack aliases are suggested', () => {
    for (const property of ['font_type', 'backup_font_type']) {
        const options = enumOptions(property, ['PackFace', 'RuneFont']);
        for (const name of ['default', 'rune', 'unicode', 'smooth', 'UIFont', 'RuneFont', 'MinecraftTen', 'MinecraftRegular', 'PackFace'])
            assert.ok(options.includes(name), `${property}: ${name}`);
        assert.equal(options.filter(name => name === 'RuneFont').length, 1);
        assert.deepEqual(matching(options, 'rune'), ['rune', 'RuneFont']);
    }
    assert.ok(enumOptions('font_size').includes('medium'));
    assert.ok(enumOptions('easing').includes('out_cubic'));
    assert.ok(enumOptions('renderer').includes('inventory_item_renderer'));
});

test('catalog includes every observed field and supports extensions', async () => {
    const { observedProperties, observedEnums } = await import('../web/catalog.js');
    for (const section of ['control', 'binding', 'mapping', 'modification']) {
        const fields = schema.definitions[section].properties;
        for (const names of Object.values(observedProperties[section]))
            for (const name of names.split(' ')) assert.ok(Object.hasOwn(fields, name), `${section}.${name}`);
    }
    assert.ok(Object.keys(schema.definitions.control.properties).length >= 293);
    for (const type of observedEnums.type) assert.ok(enumOptions('type').includes(type), type);
    assert.ok(enumOptions('type').includes('tooltip_trigger'));
    assert.ok(schema.definitions.control.properties.property_bag_for_children);
    assert.ok(schema.definitions.control.properties.controls.anyOf.some(s => s.type === 'string'));
});
