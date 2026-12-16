// TechRemap - how the screen's idea of "this control is driven by that input on
// this layer" maps onto HID Remapper's flat list of mappings. No DOM in here.
//
// A control is something on the device the PC sees (a button, a stick, a
// direction of a stick, a mouse movement). Each mapping in the config says
// "source -> target on these layers". The rules that make layers pleasant:
//
//  - An assignment made on layer 1 (index 0) is the base. It also applies on
//    the other layers, except where the same input was given another job.
//  - An assignment made on another layer applies there only, and on that layer
//    it replaces what the input does on the base.
//
// The mappings stay the source of truth; nothing here is stored separately,
// so the result can always be saved to, and read back from, the device.

export const NLAYERS = 4;
export const LAYER_HOLD_PAGE = 0xfff10000;   // active while held, or toggled when "sticky"
export const LAYER_GOTO_PAGE = 0xfffc0000;   // TechRemap firmware: go to a layer and stay

export const hex = n => '0x' + (n >>> 0).toString(16).padStart(8, '0');
// A source is a usage, or "port|usage" for an input of one particular device:
// the Bluetooth versions give every paired device its own port (1, 2, …), and
// a mapping with source_port 0 listens to all of them.
const uOf = s => { const i = s.indexOf('|'); return i < 0 ? s : s.slice(i + 1); };
export const usageOf = uOf;
export const portOf = s => { const i = s.indexOf('|'); return i < 0 ? 0 : (Number(s.slice(0, i)) || 0); };
export const srcKey = (usage, port = 0) => (port ? `${port}|${uOf(usage)}` : uOf(usage));
const mKey = m => srcKey(m.source_usage, m.source_port || 0);
const setSrc = (m, key) => { m.source_usage = uOf(key); m.source_port = portOf(key) & 15; };
const page = u => parseInt(uOf(u), 16) >>> 16;
const low = u => parseInt(uOf(u), 16) & 0xffff;
// Expressions read every device at once unless they select a port first
// ("N port"); the port is put back to 0 at the end for the expressions after it.
const PORT_WRAP = /^(?:(\d+) port )?(.*?)( 0 port)?$/;
function unwrapPort(text) {
    const m = PORT_WRAP.exec((text || '').trim().replace(/\s+/g, ' '));
    return { port: m[1] ? Number(m[1]) / 1000 : 0, body: m[2] };
}
const wrapPort = (port, body) => (port ? `${port * 1000} port ${body} 0 port` : body);

// ── inputs ───────────────────────────────────────────────────────────────────
const STICK_PAIRS = [['0x00010030', '0x00010031'], ['0x00010032', '0x00010035'], ['0x00010033', '0x00010034']];

export function isAnalog(usage) {
    const p = page(usage), l = low(usage);
    return (p === 0x0001 && l >= 0x30 && l <= 0x38) || (p === 0x0002 && (l === 0xc4 || l === 0xc5)) || p === 0xfff8;
}
// [x, y] of the stick this axis belongs to, or null
// Boards with their own analog inputs add pairs here: [x, y] (see setStickPairs).
let extraPairs = [];
// Raw ADC inputs are 12-bit and need centring, a dead zone and gain before they make a
// good stick (same recipe as HID Remapper's own ADC joystick example). `signs` gives the
// gain of the X and Y output; its sign says whether that axis is flipped.
let adcSigns = { x: 100, y: -100 };
export const setStickPairs = (pairs, signs) => { extraPairs = pairs || []; adcSigns = signs || { x: 100, y: -100 }; };
const pairOf = u => STICK_PAIRS.concat(extraPairs).find(p => p.includes(u)) || null;
// both axes of the stick this source belongs to (on the same device), or null
export const stickPair = src => { const p = pairOf(uOf(src)); return p ? p.map(u => srcKey(u, portOf(src))) : null; };

// ── joystick -> cursor/scroll ────────────────────────────────────────────────
// A stick rests at 128, so it cannot drive a relative output directly. The
// firmware needs an expression: centre the axis, ignore a dead zone, scale.
// (Same recipe as HID Remapper's "gamepad-to-mouse adapter" example. Numbers
// in expressions are thousandths: -128000 is -128.)
const EXPR_PAGE = 0xfff3;
const STICK_EXPR = /^(0x[0-9a-f]{8}) input_state -128000 add dup abs (\d+) gt mul (?:(-?\d+) mul )?(\d+) mul$/;
export function parseStickExpr(text) {
    const { port, body } = unwrapPort(text);
    const m = STICK_EXPR.exec(body);
    return m ? { axis: m[1], port, dz: Number(m[2]), pre: m[3] === undefined ? null : Number(m[3]), speed: Number(m[4]) } : null;
}
const stickExprText = (axis, dz, pre, speed, port = 0) =>
    wrapPort(port, `${uOf(axis)} input_state -128000 add dup abs ${dz} gt mul ${pre === null ? '' : pre + ' mul '}${speed} mul`);
const ADC_EXPR = /^(0xfff8[0-9a-f]{4}) input_state (\d+) sub dup sign swap abs (\d+) sub relu mul (-?\d+) mul 128000 add 0 255000 clamp$/;
const adcExprText = (axis, gain, dz = 50000, neutral = 2048000) => `${axis} input_state ${neutral} sub dup sign swap abs ${dz} sub relu mul ${gain} mul 128000 add 0 255000 clamp`;
function adcOf(cfg, usage) {
    const i = low(usage) - 1;
    const m = page(usage) === EXPR_PAGE && cfg.expressions && i >= 0 ? ADC_EXPR.exec((cfg.expressions[i] || '').trim().replace(/\s+/g, ' ')) : null;
    return m ? { axis: m[1], neutral: Number(m[2]), dz: Number(m[3]), gain: Number(m[4]) } : null;
}
// ── mouse -> joystick that holds its position ───────────────────────────────
// A mouse (or a head mouse like the Soullink glasses) reports a movement and
// then 0 again, so mapped straight onto a stick it springs back at once. This
// expression adds the movements up into a stick position that stays where it
// is, between -127 and 127, kept in a register. Optional: a button that puts
// it back in the middle, and a dead zone so "about in the middle" is still.
// The register is fixed per target axis (25-30), away from hand-made ones.
const HOLD_EXPR = /^(0x[0-9a-f]{8}) input_state (\d+) mul (\d+) recall add -127000 127000 clamp(?: (?:(\d+) port )?(0x[0-9a-f]{8}) input_state_binary not mul)? dup (\d+) store dup abs (\d+) gt mul 128000 add$/;
const HOLD_REG = { 0x30: 25, 0x31: 26, 0x32: 27, 0x35: 28, 0x33: 29, 0x34: 30 };
export const HOLD_DEFAULTS = { gain: 1000, dz: 30000, reset: null };
// `axis` and `reset` are sources: with a port, only that device counts.
function holdExprText(axis, target, { gain, dz, reset }) {
    const reg = (HOLD_REG[low(target)] || 31) * 1000, port = portOf(axis), rp = reset ? portOf(reset) : 0;
    const resetText = reset ? ` ${rp !== port ? rp * 1000 + ' port ' : ''}${uOf(reset)} input_state_binary not mul` : '';
    const body = `${uOf(axis)} input_state ${gain} mul ${reg} recall add -127000 127000 clamp${resetText} dup ${reg} store dup abs ${dz} gt mul 128000 add`;
    return (port ? `${port * 1000} port ` : '') + body + (port || rp ? ' 0 port' : '');
}
function holdOf(cfg, usage) {
    const i = low(usage) - 1;
    if (page(usage) !== EXPR_PAGE || !cfg.expressions || i < 0) return null;
    const { port, body } = unwrapPort(cfg.expressions[i]);
    const m = HOLD_EXPR.exec(body);
    if (!m || m[3] !== m[6]) return null;
    const rp = m[4] === undefined ? port : Number(m[4]) / 1000;
    return { axis: m[1], port, gain: Number(m[2]), reset: m[5] ? srcKey(m[5], rp) : null, dz: Number(m[7]) };
}

// The physical input behind a source: an ADC conditioning expression counts as its raw
// ADC, a hold-the-position expression as the mouse axis it adds up.
// (an expression without a port of its own takes the port of the mapping that uses it)
const rawOf = (cfg, usage) => { const a = adcOf(cfg, usage) || holdOf(cfg, usage); return a ? srcKey(a.axis, a.port || portOf(usage)) : usage; };
const exprUsage = i => hex((EXPR_PAGE << 16) | (i + 1));
function exprOf(cfg, usage) {
    const i = low(usage) - 1;
    return page(usage) === EXPR_PAGE && cfg.expressions && i >= 0 && i < cfg.expressions.length ? parseStickExpr(cfg.expressions[i]) : null;
}
// Expression slot holding exactly this text; made if `create`. Returns its usage or null.
function exprSlot(cfg, text, create) {
    let i = cfg.expressions.findIndex(e => (e || '').trim() === text);
    if (i < 0 && create) {
        i = cfg.expressions.findIndex(e => !(e || '').trim());
        if (i >= 0) cfg.expressions[i] = text;
    }
    return i < 0 ? null : exprUsage(i);
}
// Drop joystick expressions nothing points at any more.
function sweepExpressions(cfg) {
    (cfg.expressions || []).forEach((e, i) => {
        if ((parseStickExpr(e) || adcOf(cfg, exprUsage(i)) || holdOf(cfg, exprUsage(i))) && !cfg.mappings.some(m => m.source_usage === exprUsage(i))) cfg.expressions[i] = '';
    });
}

// ── config housekeeping ──────────────────────────────────────────────────────
// The firmware treats an empty layer list as "all layers"; make that explicit.
export function normalize(cfg) {
    for (const m of cfg.mappings) {
        m.layers = (m.layers.length ? m.layers : [0, 1, 2, 3]).filter(l => l < NLAYERS).sort();
    }
    cfg.unmapped_passthrough_layers = cfg.unmapped_passthrough_layers.filter(l => l < NLAYERS);
    cfg.expressions = cfg.expressions || [];
    return cfg;
}
const newMapping = (source, target, scaling, layers) => ({
    source_usage: uOf(source), target_usage: target, scaling, layers: layers.slice().sort(),
    sticky: false, tap: false, hold: false, source_port: portOf(source) & 15, target_port: 0,
});
const isSwitch = m => [LAYER_HOLD_PAGE >>> 16, LAYER_GOTO_PAGE >>> 16].includes(page(m.target_usage));
const isBase = m => m.layers.includes(0);
function strip(cfg, m, layer) {
    m.layers = m.layers.filter(l => l !== layer);
    if (!m.layers.length) cfg.mappings.splice(cfg.mappings.indexOf(m), 1);
}
function addLayer(m, layer) {
    if (!m.layers.includes(layer)) m.layers = m.layers.concat(layer).sort();
}

// ── controls ─────────────────────────────────────────────────────────────────
// kind 'button': targets [{ u, d, a }]   d/a = scaling for a digital/analog input
// kind 'stick' : axes [x, y]             driven by a joystick, axis for axis
// kind 'axis'  : targets [{ u }]         one stick axis, driven by one analog input
// kind 'dir'   : targets [{ u, d }]      one direction of a stick, from a button
// kind 'rel'   : targets [{ u }], sign   one direction of cursor/scroll, from a button
// kind 'expr'  : targets [{ u, ax, pre }] cursor/scroll from a joystick, through an expression
const DIR_MID = 128000;

function entries(control) {
    return control.kind === 'stick' ? control.axes.map(u => ({ u })) : control.targets;
}
const isDigital = u => !isAnalog(u) && page(u) !== EXPR_PAGE;
function matches(cfg, control, i, m) {
    const e = entries(control)[i];
    if (m.target_usage !== e.u) return false;
    switch (control.kind) {
        case 'stick': case 'axis': return isAnalog(rawOf(cfg, mKey(m)));
        case 'dir': return isDigital(m.source_usage) && (m.scaling >= DIR_MID) === (e.d >= DIR_MID);
        case 'rel': return isDigital(m.source_usage) && Math.sign(m.scaling) === control.sign;
        case 'expr': { const x = exprOf(cfg, m.source_usage); return !!x && x.pre === (e.pre ?? null); }
        default: return true;
    }
}
const own = (cfg, control, i) => cfg.mappings.filter(m => matches(cfg, control, i, m));

// What kind of input a control takes. Returns null if `source` fits, else a reason.
export function rejects(control, source, cfg) {
    if (control.kind === 'axis' && page(source) === 0xfff8 && !cfg.expressions.some(e => !(e || '').trim())
        && !exprSlot(cfg, adcExprText(uOf(source), adcSigns.x), false) && !exprSlot(cfg, adcExprText(uOf(source), adcSigns.y), false)) return 'no-slot';
    if ((control.kind === 'stick' || control.kind === 'expr' || control.kind === 'axis') && !isAnalog(source)) return 'stick-needs-stick';
    if (control.kind === 'expr') {
        const texts = exprTexts(cfg, control, source);
        const missing = new Set(texts.filter(t => !exprSlot(cfg, t, false))).size;
        if (missing > cfg.expressions.filter(e => !(e || '').trim()).length) return 'no-slot';
    }
    if ((control.kind === 'dir' || control.kind === 'rel') && isAnalog(source)) return 'needs-button';
    return null;
}
function exprTexts(cfg, control, source) {
    const pair = stickPair(source) || [source, source];
    const sp = speed(cfg, control) ?? control.speed, dz = deadzone(cfg, control) ?? control.dz;
    return control.targets.map(e => stickExprText(pair[e.ax], dz, e.pre ?? null, sp, portOf(source)));
}
// The inputs that feed each target of the control when `source` is assigned.
function sourcesFor(cfg, control, source, create = true) {
    if (control.kind === 'expr') return exprTexts(cfg, control, source).map(t => exprSlot(cfg, t, create));
    if (control.kind === 'stick' && page(source) === 0xfff8) {
        const pair = stickPair(source) || [source];
        return pair.map((raw, i) => exprSlot(cfg, adcExprText(uOf(raw), i ? adcSigns.y : adcSigns.x), create));
    }
    if (control.kind === 'axis' && page(source) === 0xfff8)
        return [exprSlot(cfg, adcExprText(uOf(source), control.targets[0].u === '0x00010031' ? adcSigns.y : adcSigns.x), create)];
    if (control.kind !== 'stick') return entries(control).map(() => source);
    const pair = stickPair(source);
    return pair ? pair : [source];       // an odd axis only drives X
}
function scalingFor(control, i, source) {
    const e = entries(control)[i];
    if (control.kind === 'stick' || control.kind === 'expr' || control.kind === 'axis') return 1000;
    if (control.kind === 'rel') return control.sign * (control.speed || 500);
    if (control.kind === 'dir') return e.d;
    return isAnalog(source) ? (e.a ?? 1000) : (e.d ?? 1000);
}
// Label input for a mapping of this control: sticks are named by their X axis.
function canonical(cfg, control, m) {
    if (control.kind === 'axis') return rawOf(cfg, mKey(m));
    if (control.kind !== 'stick' && control.kind !== 'expr') return mKey(m);
    const x = control.kind === 'expr' ? exprOf(cfg, m.source_usage) : null;
    const axis = x ? srcKey(x.axis, x.port) : rawOf(cfg, mKey(m));
    const pair = stickPair(axis);
    return pair ? pair[0] : axis;
}

// Which physical input a source is. The two axes of a stick count as one input,
// also when they come in through a joystick expression, so a stick does one thing per layer.
function inputKey(cfg, src) {
    const x = exprOf(cfg, src), raw = x ? srcKey(x.axis, x.port) : rawOf(cfg, src), pair = stickPair(raw);
    return pair ? 'stick:' + pair[0] : raw;
}
const sameInput = (cfg, a, b) => a === b || inputKey(cfg, a) === inputKey(cfg, b);

// Has this input been given a job of its own on `layer` (not inherited from the base)?
const hasOwnJob = (cfg, source, layer) =>
    cfg.mappings.some(m => sameInput(cfg, mKey(m), source) && m.layers.includes(layer) && !isBase(m));

// Give the input's base jobs back to `layer` once it no longer has a job of its own there.
function restoreBase(cfg, source, layer) {
    if (hasOwnJob(cfg, source, layer)) return;
    for (const m of cfg.mappings) {
        if (!sameInput(cfg, mKey(m), source) || !isBase(m) || isSwitch(m)) continue;
        const taken = cfg.mappings.some(o => o !== m && o.target_usage === m.target_usage && o.layers.includes(layer) && !isBase(o));
        if (!taken) addLayer(m, layer);
    }
}

// ── reading ──────────────────────────────────────────────────────────────────
// Inputs driving the control: [{ layer, source, base }]. A base assignment is
// reported once, on layer 0; other layers only list what was set there.
export function chips(cfg, control) {
    const out = [];
    for (const m of own(cfg, control, 0)) {
        const source = canonical(cfg, control, m);
        if (isBase(m)) out.push({ layer: 0, source, base: true });
        else for (const l of m.layers) out.push({ layer: l, source, base: false });
    }
    return out.sort((a, b) => a.layer - b.layer);
}

// What the control does on one layer, for the detail panel:
//   { state: 'set', sources }             assigned on this layer
//   { state: 'same', sources }            follows layer 1
//   { state: 'moved', source, to }        layer 1's input does something else here (to = target usage)
//   { state: 'off', source }              layer 1's input was switched off here
//   { state: 'empty' }                    nothing assigned at all
export function layerState(cfg, control, layer) {
    const mine = own(cfg, control, 0);
    const here = mine.filter(m => m.layers.includes(layer));
    const set = here.filter(m => layer === 0 || !isBase(m));
    if (set.length) return { state: 'set', sources: set.map(m => canonical(cfg, control, m)) };
    if (here.length) return { state: 'same', sources: here.map(m => canonical(cfg, control, m)) };
    const base = mine.find(isBase);
    if (!base || layer === 0) return { state: 'empty' };
    const other = cfg.mappings.find(m => sameInput(cfg, mKey(m), mKey(base)) && m.layers.includes(layer) && !isBase(m));
    return other ? { state: 'moved', source: canonical(cfg, control, base), to: other.target_usage, toMapping: other }
                 : { state: 'off', source: canonical(cfg, control, base) };
}

// Other targets this input also drives on the layer (to tell the user after assigning).
export function alsoDrives(cfg, control, source, layer) {
    const mineTargets = new Set(entries(control).map(e => e.u));
    if (control.kind === 'expr') return [];
    const srcs = new Set(sourcesFor(cfg, control, source, false));
    return cfg.mappings.filter(m => srcs.has(mKey(m)) && m.layers.includes(layer) && !mineTargets.has(m.target_usage));
}

// ── writing ──────────────────────────────────────────────────────────────────
// With `add`, the input joins the ones already driving the control on that layer
// (two people, or two switches, for the same button) instead of replacing them.
export function assign(cfg, control, layer, source, add = false, sourcePort = 0) {
    if (sourcePort && !portOf(source)) source = srcKey(source, sourcePort);
    const srcs = sourcesFor(cfg, control, source);
    srcs.forEach((src, i) => {
        if (i >= entries(control).length || src === null) return;
        const target = entries(control)[i].u;
        const mine = own(cfg, control, i);
        if (add && mine.some(m => mKey(m) === src && m.layers.includes(layer) && (layer > 0 || isBase(m)))) return;
        if (layer === 0) {
            if (!add) mine.filter(isBase).forEach(m => cfg.mappings.splice(cfg.mappings.indexOf(m), 1));
            const layers = [0];
            for (let l = 1; l < NLAYERS; l++) {
                const takenHere = own(cfg, control, i).some(m => m.layers.includes(l) && !isBase(m));
                if (!takenHere && !hasOwnJob(cfg, src, l)) layers.push(l);
            }
            cfg.mappings.push(newMapping(src, target, scalingFor(control, i, src), layers));
        } else {
            const replaced = add ? [] : mine.filter(m => m.layers.includes(layer) && !isBase(m)).map(mKey);
            if (!add) mine.filter(m => m.layers.includes(layer)).forEach(m => strip(cfg, m, layer));
            // on this layer the input now does this instead of its base jobs
            cfg.mappings.filter(m => sameInput(cfg, mKey(m), src) && isBase(m) && m.layers.includes(layer) && !isSwitch(m))
                .forEach(m => strip(cfg, m, layer));
            cfg.mappings.push(newMapping(src, target, scalingFor(control, i, src), [layer]));
            replaced.forEach(s => restoreBase(cfg, s, layer));
        }
    });
    sweepExpressions(cfg);
}

// Take one input away from the control on this layer, leaving the others.
export function removeSource(cfg, control, layer, source) {
    sourcesFor(cfg, control, source, false).forEach((src, i) => {
        if (i >= entries(control).length || src === null) return;
        const mine = own(cfg, control, i).filter(m => mKey(m) === src);
        if (layer === 0) mine.filter(isBase).forEach(m => cfg.mappings.splice(cfg.mappings.indexOf(m), 1));
        else {
            mine.filter(m => m.layers.includes(layer) && !isBase(m)).forEach(m => strip(cfg, m, layer));
            restoreBase(cfg, src, layer);
        }
    });
    sweepExpressions(cfg);
}

// Nothing drives the control on this layer. On layer 1 that removes the base assignment.
export function clear(cfg, control, layer) {
    entries(control).forEach((_, i) => {
        const mine = own(cfg, control, i);
        if (layer === 0) {
            mine.filter(isBase).forEach(m => cfg.mappings.splice(cfg.mappings.indexOf(m), 1));
        } else {
            const freed = mine.filter(m => m.layers.includes(layer) && !isBase(m)).map(mKey);
            mine.filter(m => m.layers.includes(layer)).forEach(m => strip(cfg, m, layer));
            freed.forEach(s => restoreBase(cfg, s, layer));
        }
    });
    sweepExpressions(cfg);
}

// The layer follows layer 1 again.
export function inherit(cfg, control, layer) {
    if (layer === 0) return;
    entries(control).forEach((_, i) => {
        const mine = own(cfg, control, i);
        const freed = mine.filter(m => m.layers.includes(layer) && !isBase(m)).map(mKey);
        mine.filter(m => m.layers.includes(layer) && !isBase(m)).forEach(m => strip(cfg, m, layer));
        freed.forEach(s => restoreBase(cfg, s, layer));
        own(cfg, control, i).filter(isBase).forEach(m => { if (!hasOwnJob(cfg, mKey(m), layer)) addLayer(m, layer); });
    });
}

// Cursor/scroll speed of a 'rel' or 'expr' control, or null if unassigned.
export function speed(cfg, control) {
    const m = own(cfg, control, 0)[0];
    if (!m) return null;
    return control.kind === 'expr' ? exprOf(cfg, m.source_usage).speed : Math.abs(m.scaling);
}

// ── inverting and tuning analog (ADC) joystick axes ─────────────────────────
// Only for joysticks on the board's own analog inputs. Target i of the control
// is flipped relative to the board's normal direction for that axis.
const normalGain = (control, i) => (control.kind === 'axis' ? control.targets[0].u === '0x00010031' : i === 1) ? adcSigns.y : adcSigns.x;
export function inverted(cfg, control, i) {
    const m = own(cfg, control, i)[0], a = m && adcOf(cfg, m.source_usage);
    return !!a && Math.sign(a.gain) !== Math.sign(normalGain(control, i));
}
// true when the control is driven by an analog input (so the options apply)
export const isAdcControl = (cfg, control) => adcTuning(cfg, control) !== null;
export function setInverted(cfg, control, i, flag) {
    if (inverted(cfg, control, i) === flag) return;
    own(cfg, control, i).forEach(m => {
        const a = adcOf(cfg, m.source_usage);
        if (a) m.source_usage = exprSlot(cfg, adcExprText(a.axis, -a.gain, a.dz, a.neutral), true) || m.source_usage;
    });
    sweepExpressions(cfg);
}
// Gain (always positive) and dead zone of an ADC stick control, or null.
export function adcTuning(cfg, control) {
    for (let i = 0; i < entries(control).length; i++) {
        const m = own(cfg, control, i)[0], a = m && adcOf(cfg, m.source_usage);
        if (a) return { gain: Math.abs(a.gain), dz: a.dz };
    }
    return null;
}
// The centre each analog axis of the control currently uses: [{ axis, neutral }] (neutral in raw steps).
export function adcCentres(cfg, control) {
    return entries(control).flatMap((_, i) => own(cfg, control, i).map(m => adcOf(cfg, m.source_usage)).filter(Boolean))
        .map(a => ({ axis: a.axis, neutral: a.neutral / 1000 }));
}
// Take the stick's resting position as its middle. `raw` maps a raw ADC usage to its
// current 12-bit value. Returns how many axes were set.
export function setAdcNeutral(cfg, control, raw) {
    let n = 0;
    entries(control).forEach((_, i) => own(cfg, control, i).forEach(m => {
        const a = adcOf(cfg, m.source_usage), v = a && raw[a.axis];
        if (v === undefined || v === null) return;
        m.source_usage = exprSlot(cfg, adcExprText(a.axis, a.gain, a.dz, Math.round(v) * 1000), true) || m.source_usage;
        n++;
    }));
    sweepExpressions(cfg);
    return n;
}
// The raw ADC inputs behind a control (for reading their resting value).
export function adcAxes(cfg, control) {
    return entries(control).flatMap((_, i) => own(cfg, control, i).map(m => adcOf(cfg, m.source_usage)).filter(Boolean).map(a => a.axis));
}
export function setAdcTuning(cfg, control, change) {
    entries(control).forEach((_, i) => own(cfg, control, i).forEach(m => {
        const a = adcOf(cfg, m.source_usage);
        if (!a) return;
        const gain = (change.gain ?? Math.abs(a.gain)) * Math.sign(a.gain || 1);
        m.source_usage = exprSlot(cfg, adcExprText(a.axis, gain, change.dz ?? a.dz, a.neutral), true) || m.source_usage;
    }));
    sweepExpressions(cfg);
}
export function deadzone(cfg, control) {
    const m = control.kind === 'expr' ? own(cfg, control, 0)[0] : null;
    return m ? exprOf(cfg, m.source_usage).dz : null;
}
// Rewrite the control's joystick expressions with other numbers.
function retune(cfg, control, change) {
    entries(control).forEach((_, i) => own(cfg, control, i).forEach(m => {
        const x = { ...exprOf(cfg, m.source_usage), ...change };
        m.source_usage = exprSlot(cfg, stickExprText(x.axis, x.dz, x.pre, x.speed, x.port), true) || m.source_usage;
    }));
    sweepExpressions(cfg);
}
export function setSpeed(cfg, control, value) {
    control.speed = value;
    if (control.kind === 'expr') retune(cfg, control, { speed: value });
    else own(cfg, control, 0).forEach(m => { m.scaling = control.sign * value; });
}
export function setDeadzone(cfg, control, value) {
    control.dz = value;
    retune(cfg, control, { dz: value });
}

// ── mouse as joystick (hold the position) ───────────────────────────────────
// Can the stick control use it? Only when a moving input that is not one of the
// board's own analog inputs drives it (those have their own conditioning).
export function canHold(cfg, control) {
    if (control.kind !== 'stick') return false;
    const ms = entries(control).flatMap((_, i) => own(cfg, control, i));
    return ms.length > 0 && ms.every(m => !adcOf(cfg, m.source_usage) && page(rawOf(cfg, mKey(m))) !== 0xfff8);
}
// { gain, dz, reset } when the control holds its position, else null.
export function holdTuning(cfg, control) {
    if (control.kind !== 'stick') return null;
    for (let i = 0; i < entries(control).length; i++) {
        const h = own(cfg, control, i).map(m => holdOf(cfg, m.source_usage)).find(Boolean);
        if (h) return { gain: h.gain, dz: h.dz, reset: h.reset };
    }
    return null;
}
// Turn holding on or off (with `tuning`, also change its numbers). Returns false
// when there are not enough free expression slots.
export function setHold(cfg, control, on, tuning = {}) {
    const current = holdTuning(cfg, control);
    const t = { ...HOLD_DEFAULTS, ...(current || {}), ...tuning };
    const ms = [];
    entries(control).forEach((e, i) => own(cfg, control, i).forEach(m => ms.push({ m, target: e.u })));
    if (on) {
        const texts = ms.map(({ m, target }) => holdExprText(rawOf(cfg, mKey(m)), target, t));
        // slots in use by this control get freed when it is rewritten
        const freed = new Set(ms.map(({ m }) => m.source_usage).filter(u => page(u) === EXPR_PAGE)).size;
        const missing = new Set(texts.filter(x => !exprSlot(cfg, x, false))).size;
        if (missing > cfg.expressions.filter(e => !(e || '').trim()).length + freed) return false;
        ms.forEach(({ m }) => setSrc(m, rawOf(cfg, mKey(m))));
        sweepExpressions(cfg);
        // the device is chosen inside the expression; the mapping itself listens to "all"
        ms.forEach(({ m }, i) => { const u = exprSlot(cfg, texts[i], true); if (u) setSrc(m, u); });
    } else {
        ms.forEach(({ m }) => setSrc(m, rawOf(cfg, mKey(m))));
    }
    sweepExpressions(cfg);
    return true;
}

// ── layer switching ──────────────────────────────────────────────────────────
// [{ type: 'hold' | 'toggle' | 'goto', to, from: [layers], source, mapping }]
export function switches(cfg) {
    return cfg.mappings.filter(isSwitch).map(m => ({
        type: page(m.target_usage) === (LAYER_GOTO_PAGE >>> 16) ? 'goto' : (m.sticky ? 'toggle' : 'hold'),
        to: low(m.target_usage), from: m.layers, source: mKey(m), mapping: m,
    })).filter(s => s.to < NLAYERS);
}
export function addSwitch(cfg, type, from, to, source) {
    const target = hex((type === 'goto' ? LAYER_GOTO_PAGE : LAYER_HOLD_PAGE) | to);
    const dup = cfg.mappings.find(m => m.target_usage === target && mKey(m) === source && m.layers.includes(from));
    if (dup) return dup;
    if (from > 0) {
        cfg.mappings.filter(m => sameInput(cfg, mKey(m), source) && isBase(m) && m.layers.includes(from) && !isSwitch(m))
            .forEach(m => strip(cfg, m, from));
    }
    const m = newMapping(source, target, 1000, [from]);
    m.sticky = type === 'toggle';
    cfg.mappings.push(m);
    return m;
}
export function removeSwitch(cfg, mapping) {
    const i = cfg.mappings.indexOf(mapping);
    if (i < 0) return;
    cfg.mappings.splice(i, 1);
    mapping.layers.filter(l => l > 0).forEach(l => restoreBase(cfg, mKey(mapping), l));
}

// Layers you can end up on with "go to" and cannot leave again: [layer, ...]
export function strandedLayers(cfg) {
    const sw = switches(cfg);
    // from a layer you stand on, the layers you can briefly be on by holding/toggling
    const around = l => {
        const seen = new Set([l]);
        let grew = true;
        while (grew) {
            grew = false;
            for (const s of sw) if (s.type !== 'goto' && s.from.some(f => seen.has(f)) && !seen.has(s.to)) { seen.add(s.to); grew = true; }
        }
        return seen;
    };
    const next = l => {
        const at = around(l);
        return new Set(sw.filter(s => s.type === 'goto' && s.from.some(f => at.has(f))).map(s => s.to));
    };
    const reach = start => {
        const seen = new Set([start]), todo = [start];
        while (todo.length) for (const n of next(todo.pop())) if (!seen.has(n)) { seen.add(n); todo.push(n); }
        return seen;
    };
    return [...reach(0)].filter(l => l !== 0 && !reach(l).has(0)).sort();
}
