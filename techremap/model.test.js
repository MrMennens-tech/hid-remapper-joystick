// Run with: node --test techremap/model.test.js
import test from 'node:test';
import assert from 'node:assert/strict';
import * as M from './model.js';

const cfg = () => ({ mappings: [], expressions: Array(8).fill(''), unmapped_passthrough_layers: [0, 1, 2, 3] });
const btn = u => ({ kind: 'button', targets: [{ u, d: 1000, a: 1000 }] });
const A = btn('0x00090005'), B = btn('0x00090006'), X = btn('0x0009000b'), Y = btn('0x0009000c');
const J1 = '0xfff40002', J2 = '0xfff40003', STAR = '0x00090001';
const layersOf = (c, source, target) => c.mappings.filter(m => m.source_usage === source && m.target_usage === target).map(m => m.layers);

test('a base assignment applies on every layer', () => {
    const c = cfg();
    M.assign(c, A, 0, J1);
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 2, 3]]);
    assert.deepEqual(M.chips(c, A), [{ layer: 0, source: J1, base: true }]);
    assert.equal(M.layerState(c, A, 2).state, 'same');
});

test('the same input can be X on layer 1 and Y on layer 2', () => {
    const c = cfg();
    M.assign(c, X, 0, STAR);
    M.assign(c, Y, 1, STAR);
    assert.deepEqual(layersOf(c, STAR, X.targets[0].u), [[0, 2, 3]]);
    assert.deepEqual(layersOf(c, STAR, Y.targets[0].u), [[1]]);
    const s = M.layerState(c, X, 1);
    assert.equal(s.state, 'moved');
    assert.equal(s.to, Y.targets[0].u);
    assert.deepEqual(M.chips(c, Y), [{ layer: 1, source: STAR, base: false }]);
});

test('order of assigning does not matter', () => {
    const c = cfg();
    M.assign(c, Y, 1, STAR);
    M.assign(c, X, 0, STAR);
    assert.deepEqual(layersOf(c, STAR, X.targets[0].u), [[0, 2, 3]]);
});

test('clearing the layer assignment gives the layer back to the base', () => {
    const c = cfg();
    M.assign(c, X, 0, STAR);
    M.assign(c, Y, 1, STAR);
    M.clear(c, Y, 1);
    assert.deepEqual(layersOf(c, STAR, X.targets[0].u), [[0, 1, 2, 3]]);
    assert.equal(c.mappings.length, 1);
});

test('a layer can be switched off and follow layer 1 again', () => {
    const c = cfg();
    M.assign(c, A, 0, J1);
    M.clear(c, A, 2);
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 3]]);
    assert.equal(M.layerState(c, A, 2).state, 'off');
    M.inherit(c, A, 2);
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 2, 3]]);
});

test('another input on a layer replaces the base input there', () => {
    const c = cfg();
    M.assign(c, B, 0, J2);
    M.assign(c, B, 2, J1);
    assert.deepEqual(layersOf(c, J2, B.targets[0].u), [[0, 1, 3]]);
    assert.deepEqual(layersOf(c, J1, B.targets[0].u), [[2]]);
    assert.deepEqual(M.chips(c, B), [{ layer: 0, source: J2, base: true }, { layer: 2, source: J1, base: false }]);
    M.assign(c, B, 0, STAR);   // new base keeps layer 3 (index 2) for the explicit input
    assert.deepEqual(layersOf(c, STAR, B.targets[0].u), [[0, 1, 3]]);
});

test('reassigning the base replaces it', () => {
    const c = cfg();
    M.assign(c, A, 0, J1);
    M.assign(c, A, 0, J2);
    assert.equal(c.mappings.length, 1);
    assert.equal(c.mappings[0].source_usage, J2);
});

test('a stick is mapped axis for axis and named by its X axis', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    const RS = { kind: 'stick', axes: ['0x00010032', '0x00010035'] };
    assert.equal(M.rejects(LS, J1), 'stick-needs-stick');
    M.assign(c, LS, 0, '0x00010031');           // moved the Y axis of the left stick
    M.assign(c, RS, 1, '0x00010030');
    assert.deepEqual(layersOf(c, '0x00010030', '0x00010030'), [[0, 2, 3]]);
    assert.deepEqual(layersOf(c, '0x00010031', '0x00010031'), [[0, 2, 3]]);
    assert.deepEqual(layersOf(c, '0x00010031', '0x00010035'), [[1]]);
    assert.deepEqual(M.chips(c, RS), [{ layer: 1, source: '0x00010030', base: false }]);
});

test('stick directions from buttons use the low and high end of the axis', () => {
    const c = cfg();
    const left = { kind: 'dir', targets: [{ u: '0x00010030', d: 0 }] };
    const right = { kind: 'dir', targets: [{ u: '0x00010030', d: 255000 }] };
    assert.equal(M.rejects(left, '0x00010030'), 'needs-button');
    M.assign(c, left, 0, J1);
    M.assign(c, right, 0, J2);
    assert.deepEqual(c.mappings.map(m => m.scaling), [0, 255000]);
    assert.deepEqual(M.chips(c, left).map(x => x.source), [J1]);
    assert.deepEqual(M.chips(c, right).map(x => x.source), [J2]);
});

test('a trigger gets both its button and its axis', () => {
    const c = cfg();
    const L2 = { kind: 'button', targets: [{ u: '0x00090007', d: 1000, a: 1000 }, { u: '0x00010033', d: 255000, a: 1000 }] };
    M.assign(c, L2, 0, J1);
    assert.deepEqual(c.mappings.map(m => [m.target_usage, m.scaling]), [['0x00090007', 1000], ['0x00010033', 255000]]);
    M.clear(c, L2, 0);
    assert.equal(c.mappings.length, 0);
});

test('cursor directions are told apart by sign and share a speed', () => {
    const c = cfg();
    const left = { kind: 'rel', sign: -1, targets: [{ u: '0x00010030' }] };
    const right = { kind: 'rel', sign: 1, targets: [{ u: '0x00010030' }] };
    M.assign(c, left, 0, J1);
    M.assign(c, right, 0, J2);
    assert.deepEqual(c.mappings.map(m => m.scaling), [-500, 500]);
    M.setSpeed(c, left, 800);
    assert.deepEqual(c.mappings.map(m => m.scaling), [-800, 500]);
    assert.equal(M.speed(c, left), 800);
});

test('layer switches: stepping through layers with one button', () => {
    const c = cfg();
    M.assign(c, A, 0, J1);
    M.addSwitch(c, 'goto', 0, 1, J2);
    M.addSwitch(c, 'goto', 1, 2, J2);
    assert.deepEqual(M.strandedLayers(c), [1, 2]);
    M.addSwitch(c, 'goto', 2, 0, J2);
    assert.deepEqual(M.strandedLayers(c), []);
    const sw = M.switches(c);
    assert.deepEqual(sw.map(s => [s.type, s.from, s.to]), [['goto', [0], 1], ['goto', [1], 2], ['goto', [2], 0]]);
    assert.equal(sw[0].mapping.target_usage, '0xfffc0001');
    // the base assignment of another input is untouched
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 2, 3]]);
});

test('a hold layer is never a dead end, and its switch can be removed', () => {
    const c = cfg();
    M.assign(c, A, 0, J1);
    const m = M.addSwitch(c, 'hold', 0, 1, J2);
    assert.equal(m.target_usage, '0xfff10001');
    assert.deepEqual(M.strandedLayers(c), []);
    M.addSwitch(c, 'goto', 1, 0, J1);              // on layer 2, Jack 1 goes back instead of pressing A
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 2, 3]]);
    M.removeSwitch(c, c.mappings.find(x => x.target_usage === '0xfffc0000'));
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 2, 3]]);
});

test('normalize spells out "all layers" and drops layers the firmware lacks', () => {
    const c = { mappings: [{ source_usage: J1, target_usage: A.targets[0].u, layers: [] }, { source_usage: J2, target_usage: A.targets[0].u, layers: [1, 6] }], unmapped_passthrough_layers: [0, 1, 2, 3, 4, 5, 6, 7] };
    M.normalize(c);
    assert.deepEqual(c.mappings.map(m => m.layers), [[0, 1, 2, 3], [1]]);
    assert.deepEqual(c.unmapped_passthrough_layers, [0, 1, 2, 3]);
});

test('a joystick drives the cursor through expressions with a dead zone', () => {
    const c = cfg();
    const cursor = { kind: 'expr', speed: 12, dz: 15000, targets: [{ u: '0x00010030', ax: 0 }, { u: '0x00010031', ax: 1 }] };
    const scroll = { kind: 'expr', speed: 12, dz: 15000, targets: [{ u: '0x00010038', ax: 1, pre: -10 }] };
    assert.equal(M.rejects(cursor, J1, c), 'stick-needs-stick');
    assert.equal(M.rejects(cursor, '0x00010035', c), null);
    M.assign(c, cursor, 0, '0x00010035');         // moved the right stick
    assert.equal(c.expressions[0], '0x00010032 input_state -128000 add dup abs 15000 gt mul 12 mul');
    assert.equal(c.expressions[1], '0x00010035 input_state -128000 add dup abs 15000 gt mul 12 mul');
    assert.deepEqual(c.mappings.map(m => [m.source_usage, m.target_usage, m.scaling]),
        [['0xfff30001', '0x00010030', 1000], ['0xfff30002', '0x00010031', 1000]]);
    assert.deepEqual(M.chips(c, cursor), [{ layer: 0, source: '0x00010032', base: true }]);
    assert.deepEqual(M.chips(c, scroll), []);

    M.assign(c, scroll, 1, '0x00010035');         // on layer 2 the same stick scrolls instead
    assert.equal(c.expressions[2], '0x00010035 input_state -128000 add dup abs 15000 gt mul -10 mul 12 mul');
    assert.deepEqual(M.chips(c, scroll), [{ layer: 1, source: '0x00010032', base: false }]);
    // ...and the cursor stands still there, on both axes
    assert.deepEqual(c.mappings.filter(m => m.target_usage !== '0x00010038').map(m => m.layers), [[0, 2, 3], [0, 2, 3]]);
    assert.equal(M.layerState(c, cursor, 1).state, 'moved');

    M.setSpeed(c, cursor, 20);
    M.setDeadzone(c, cursor, 25000);
    assert.equal(M.speed(c, cursor), 20);
    assert.equal(M.deadzone(c, cursor), 25000);
    assert.equal(c.expressions.filter(e => e).length, 3);       // old texts were swept
    assert.ok(c.expressions.includes('0x00010032 input_state -128000 add dup abs 25000 gt mul 20 mul'));

    M.clear(c, cursor, 0);
    M.clear(c, scroll, 1);
    assert.deepEqual(c.expressions, Array(8).fill(''));
    assert.equal(c.mappings.length, 0);
});

test('a joystick mapping is refused when the expression slots are full', () => {
    const c = cfg();
    c.expressions = Array(8).fill('1000');
    const cursor = { kind: 'expr', speed: 12, dz: 15000, targets: [{ u: '0x00010030', ax: 0 }, { u: '0x00010031', ax: 1 }] };
    assert.equal(M.rejects(cursor, '0x00010030', c), 'no-slot');
});

test('cursor buttons and cursor joystick do not get mixed up', () => {
    const c = cfg();
    const right = { kind: 'rel', sign: 1, speed: 500, targets: [{ u: '0x00010030' }] };
    const cursor = { kind: 'expr', speed: 12, dz: 15000, targets: [{ u: '0x00010030', ax: 0 }, { u: '0x00010031', ax: 1 }] };
    M.assign(c, cursor, 0, '0x00010030');
    M.assign(c, right, 0, J1);
    assert.deepEqual(M.chips(c, right).map(x => x.source), [J1]);
    assert.deepEqual(M.chips(c, cursor).map(x => x.source), ['0x00010030']);
});

test('two inputs can drive the same control (co-pilot)', () => {
    const c = cfg();
    M.assign(c, A, 0, J1);
    M.assign(c, A, 0, STAR, true);
    M.assign(c, A, 0, STAR, true);                 // adding twice changes nothing
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 2, 3]]);
    assert.deepEqual(layersOf(c, STAR, A.targets[0].u), [[0, 1, 2, 3]]);
    assert.deepEqual(M.chips(c, A).map(x => x.source), [J1, STAR]);
    assert.deepEqual(M.layerState(c, A, 0).sources, [J1, STAR]);

    M.assign(c, B, 2, J1);                         // layer 3: jack 1 does B, the other input still does A
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 3]]);
    assert.deepEqual(layersOf(c, STAR, A.targets[0].u), [[0, 1, 2, 3]]);
    M.assign(c, B, 2, J2, true);                   // and a second input for B on that layer
    assert.deepEqual(M.layerState(c, B, 2).sources, [J1, J2]);
    M.removeSource(c, B, 2, J1);
    assert.deepEqual(M.layerState(c, B, 2).sources, [J2]);
    assert.deepEqual(layersOf(c, J1, A.targets[0].u), [[0, 1, 2, 3]]);   // jack 1 is A again on layer 3

    M.removeSource(c, A, 0, J1);
    assert.deepEqual(M.chips(c, A).map(x => x.source), [STAR]);
    M.assign(c, A, 0, J2);                         // "Change" still replaces everything
    assert.deepEqual(M.chips(c, A).map(x => x.source), [J2]);
});

test('analog inputs of a board form a stick pair: one capture maps both axes', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    M.setStickPairs([['0xfff80002', '0xfff80000']], { x: -100, y: 100 });      // X on analog 3, Y on analog 1
    M.assign(c, LS, 0, '0xfff80000');                      // moved the Y input
    assert.deepEqual(c.mappings.map(m => m.target_usage), ['0x00010030', '0x00010031']);
    assert.match(c.expressions[0], /^0xfff80002 input_state 2048000 sub .* -100 mul 128000 add 0 255000 clamp$/);
    assert.match(c.expressions[1], /^0xfff80000 input_state 2048000 sub .* 100 mul 128000 add 0 255000 clamp$/);
    assert.deepEqual(M.chips(c, LS).map(x => x.source), ['0xfff80002']);
    M.removeSource(c, LS, 0, '0xfff80002');
    assert.equal(c.mappings.length, 0);
    assert.equal(c.expressions.filter(e => e).length, 0);
    M.setStickPairs([]);
});

test('a single analog input can drive one stick axis on its own', () => {
    const c = cfg();
    const AX = { kind: 'axis', targets: [{ u: '0x00010030' }] };
    const AY = { kind: 'axis', targets: [{ u: '0x00010031' }] };
    assert.equal(M.rejects(AX, J1), 'stick-needs-stick');
    M.assign(c, AX, 0, '0xfff80002');
    M.assign(c, AY, 0, '0xfff80000');
    assert.deepEqual(c.mappings.map(m => m.target_usage), ['0x00010030', '0x00010031']);
    assert.deepEqual(M.chips(c, AX).map(x => x.source), ['0xfff80002']);
    assert.deepEqual(M.chips(c, AY).map(x => x.source), ['0xfff80000']);
});

test('analog stick can be tuned and inverted per axis', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    M.setStickPairs([['0xfff80002', '0xfff80000']], { x: -100, y: 100 });
    M.assign(c, LS, 0, '0xfff80000');
    assert.equal(M.inverted(c, LS, 0), false);
    M.setInverted(c, LS, 0, true);
    assert.equal(M.inverted(c, LS, 0), true);
    assert.equal(M.inverted(c, LS, 1), false);
    assert.match(c.expressions.join('|'), /0xfff80002 input_state 2048000 sub .* 100 mul/);
    M.setAdcTuning(c, LS, { gain: 200, dz: 80000 });
    assert.deepEqual(M.adcTuning(c, LS), { gain: 200, dz: 80000 });
    assert.equal(M.inverted(c, LS, 0), true);
    assert.equal(c.expressions.filter(e => e).length, 2);
    M.setStickPairs([]);
});

test('centre of an analog stick can be set from its resting value', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    M.setStickPairs([['0xfff80002', '0xfff80000']], { x: -100, y: 100 });
    M.assign(c, LS, 0, '0xfff80000');
    assert.equal(M.setAdcNeutral(c, LS, { '0xfff80002': 2301, '0xfff80000': 1950 }), 2);
    assert.match(c.expressions.join('|'), /0xfff80002 input_state 2301000 sub/);
    assert.match(c.expressions.join('|'), /0xfff80000 input_state 1950000 sub/);
    assert.deepEqual(M.adcAxes(c, LS).sort(), ['0xfff80000', '0xfff80002']);
    M.setInverted(c, LS, 0, true);
    assert.match(c.expressions.join('|'), /2301000 sub/);
    M.setStickPairs([]);
});

test('a mouse can drive a stick that holds its position', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    M.assign(c, LS, 0, '0x00010030');
    assert.equal(M.canHold(c, LS), true);
    assert.equal(M.holdTuning(c, LS), null);
    assert.equal(M.setHold(c, LS, true), true);
    assert.deepEqual(M.holdTuning(c, LS), { gain: 1000, dz: 30000, reset: null });
    assert.equal(c.expressions[0], '0x00010030 input_state 1000 mul 25000 recall add -127000 127000 clamp dup 25000 store dup abs 30000 gt mul 128000 add');
    assert.match(c.expressions[1], /^0x00010031 input_state .* 26000 store/);
    // the stick still shows the mouse as its input, and keeps it per layer
    assert.deepEqual(M.chips(c, LS).map(x => x.source), ['0x00010030']);
    M.setHold(c, LS, true, { reset: '0x00090002', gain: 2000, dz: 10000 });
    assert.deepEqual(M.holdTuning(c, LS), { gain: 2000, dz: 10000, reset: '0x00090002' });
    assert.match(c.expressions.join('|'), /clamp 0x00090002 input_state_binary not mul dup 25000 store/);
    assert.equal(c.expressions.filter(e => e).length, 2);
    M.setHold(c, LS, false);
    assert.equal(M.holdTuning(c, LS), null);
    assert.equal(c.expressions.filter(e => e).length, 0);
    assert.deepEqual(c.mappings.map(m => m.source_usage).sort(), ['0x00010030', '0x00010031']);
});

test('two devices with the same stick are told apart by port', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    const RS = { kind: 'stick', axes: ['0x00010032', '0x00010035'] };
    M.assign(c, LS, 0, '0x00010030', false, 1);          // the glasses (device 1)
    M.assign(c, RS, 0, '0x00010030', false, 2);          // the controller's left stick (device 2)
    assert.deepEqual(M.chips(c, LS).map(x => x.source), ['1|0x00010030']);
    assert.deepEqual(M.chips(c, RS).map(x => x.source), ['2|0x00010030']);
    assert.deepEqual(c.mappings.map(m => m.source_port).sort(), [1, 1, 2, 2]);
    // the same stick of another device can be added as a second input
    M.assign(c, LS, 0, '2|0x00010030', true);
    assert.deepEqual(M.chips(c, LS).map(x => x.source).sort(), ['1|0x00010030', '2|0x00010030']);
    M.removeSource(c, LS, 0, '2|0x00010030');
    assert.deepEqual(M.chips(c, LS).map(x => x.source), ['1|0x00010030']);
    assert.deepEqual(M.stickPair('2|0x00010031'), ['2|0x00010030', '2|0x00010031']);
});

test('holding the position only adds up the movements of its own device', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    M.assign(c, LS, 0, '0x00010030', false, 1);
    assert.equal(M.setHold(c, LS, true, { reset: '2|0x00090001' }), true);
    assert.equal(c.expressions[0], '1000 port 0x00010030 input_state 1000 mul 25000 recall add -127000 127000 clamp 2000 port 0x00090001 input_state_binary not mul dup 25000 store dup abs 30000 gt mul 128000 add 0 port');
    assert.deepEqual(M.holdTuning(c, LS), { gain: 1000, dz: 30000, reset: '2|0x00090001' });
    assert.deepEqual(M.chips(c, LS).map(x => x.source), ['1|0x00010030']);
    assert.ok(c.mappings.every(m => m.source_port === 0));
    M.setHold(c, LS, true, { reset: '1|0x00090001' });
    assert.match(c.expressions.join('|'), /clamp 0x00090001 input_state_binary not mul dup 25000 store .* 0 port/);
    M.setHold(c, LS, false);
    assert.deepEqual(c.mappings.map(m => m.source_usage + '@' + m.source_port).sort(), ['0x00010030@1', '0x00010031@1']);
});

test('an older held stick with the port on the mapping is read and repaired', () => {
    const c = cfg();
    const LS = { kind: 'stick', axes: ['0x00010030', '0x00010031'] };
    c.expressions[0] = '0x00010030 input_state 1000 mul 25000 recall add -127000 127000 clamp dup 25000 store dup abs 30000 gt mul 128000 add';
    c.expressions[1] = '0x00010031 input_state 1000 mul 26000 recall add -127000 127000 clamp dup 26000 store dup abs 30000 gt mul 128000 add';
    c.mappings.push({ source_usage: '0xfff30001', target_usage: '0x00010030', scaling: 1000, layers: [0, 1, 2, 3], sticky: false, tap: false, hold: false, source_port: 1, target_port: 0 });
    c.mappings.push({ source_usage: '0xfff30002', target_usage: '0x00010031', scaling: 1000, layers: [0, 1, 2, 3], sticky: false, tap: false, hold: false, source_port: 1, target_port: 0 });
    assert.deepEqual(M.chips(c, LS).map(x => x.source), ['1|0x00010030']);
    M.setHold(c, LS, true, { dz: 20000 });
    assert.match(c.expressions.join('|'), /^1000 port 0x00010030 input_state .* 0 port\|/);
    assert.ok(c.mappings.every(m => m.source_port === 0));
});
