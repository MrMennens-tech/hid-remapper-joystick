// TechRemap - the screen. State lives in `S`; every change ends in render().

import * as Dev from './device.js?v=24';
import * as M from './model.js?v=24';
import { DEVICES, DEVICE_ORDER, PANEL_W, keyName } from './pads.js?v=24';
import { t, tKey, setLang, lang } from './i18n.js?v=24';

const CLASSIC_URL = 'https://www.remapper.org/config/';   // HID Remapper's own tool
const BOARD_NAMES = { 1: 'Waveshare RP2040-Zero', 2: 'Waveshare RP2350-USB-A', 3: 'HID Remapper-bord v1, v2, v5 of v6', 4: 'HID Remapper-bord v7', 5: 'HID Remapper-bord v8', 6: 'HID Remapper-bord v3 of v4', 7: 'HID Remapper-bord v8, 3 analoge ingangen', 8: 'Seeed XIAO nRF52840', 9: 'makerdiary nRF52840 MDK USB Dongle', 10: 'Pro Micro nRF52840', 11: 'Raspberry Pi Pico 2 W (Bluetooth)', 12: 'Raspberry Pi Pico W (Bluetooth)' };
const isBtBoard = () => !!(S.ext && S.ext.board >= 8);
// what is printed next to the pad on the board
const pinLabel = n => !S.ext ? `GPIO ${n}` : S.ext.board === 8 ? `D${n}` : S.ext.board === 9 ? `P0.${n}` : (S.ext.board === 11 || S.ext.board === 12) ? `GP${n}` : `GPIO ${n}`;
// boards with two chips: the second (B side) gets its firmware from the first
const DUAL_BOARDS = [3, 4];
const $ = id => document.getElementById(id);
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

const S = {
    cfg: null, ext: null, connected: false, demo: false, dirty: false, deviceName: '',
    bt: false,           // the Bluetooth version of the firmware
    btDevices: null,     // its paired devices, null if the firmware cannot list them
    btForget: null,      // address waiting for "Zeker weten?" ('*' = all)
    btEdit: null,        // address whose name is being typed
    tab: 'remap', shown: -1, selected: null,
    listen: null,        // { id, layer }: waiting for a press for this control
    listenSwitch: null,  // { type, from, to }: waiting for a press for a layer switch
    listenReset: null,   // control id: waiting for the button that centres a held stick
    pending: null,       // input pressed first, waiting for a click on a control
    pendingPort: 0,      // hub port of that input (0 = any / not a BT slot)
    last: null,          // { text, undo }: last change, for "Ongedaan maken"
    active: new Map(),   // inputs currently pressed -> time last seen
    rest: {},            // resting value of analog inputs
    values: new Map(),   // every input seen: usage -> { v, t, min, max } (for the Testen tab)
};
const device = () => DEVICES[S.cfg.our_descriptor_number] || DEVICES[0];
const layerNo = l => l + 1;

// ── names ────────────────────────────────────────────────────────────────────
// Inputs of one particular device ("port|usage") get its number: "Left stick · 2".
function sourceName(src, asStick = false) {
    const port = M.portOf(src);
    return baseSourceName(M.usageOf(src), asStick) + (port ? ' · ' + port : '');
}
// Does the input `src` (as a mapping uses it; no port = every device) cover `key`?
const covers = (src, key) => M.usageOf(src) === M.usageOf(key) && (!M.portOf(src) || M.portOf(src) === M.portOf(key));
const coversStick = (src, key, stick) => covers(src, key) || (stick && (M.stickPair(src) || []).some(a => covers(a, key)));
function baseSourceName(u, asStick = false) {
    const n = parseInt(u, 16), page = n >>> 16, low = n & 0xffff;
    if (page === 0xfff4) return (S.ext && S.ext.pinNames[low]) || pinLabel(low);
    if (page === 0x0009) return t('Knop {n}', { n: low });
    if (page === 0xfff9) return 'D-pad ' + ({ 1: '←', 2: '→', 3: '↑', 4: '↓' }[low] || low);
    if (page === 0x0007) return tKey(keyName(u) || `Toets ${low}`);
    if (page === 0x0001) {
        const axes = { 0x30: ['Linker stick', '↔'], 0x31: ['Linker stick', '↕'], 0x32: ['Rechter stick', '↔'], 0x35: ['Rechter stick', '↕'],
                       0x33: ['Derde stick', '↔'], 0x34: ['Derde stick', '↕'], 0x36: ['Schuif', ''], 0x38: ['Scrollwiel', ''] };
        if (axes[low]) return asStick ? t(axes[low][0]) : (t(axes[low][0]) + ' ' + axes[low][1]).trim();
    }
    if (page === 0x0002 && low === 0xc4) return t('Gaspedaal');
    if (page === 0x0002 && low === 0xc5) return t('Rempedaal');
    if (page === 0xfff3) return t('Expressie {n}', { n: low });
    if (page === 0xfff8) {
        if (asStick && M.stickPair(u)) return t('Joystick op de analoge ingangen');
        // Bluetooth boards number their analog inputs by pin; the RP2040 boards by ADC channel
        if (isBtBoard()) return (S.ext.pinNames[low] || t('Analoog {pin}', { pin: pinLabel(low) }));
        return t('Analoge ingang {n}', { n: low + 1 });
    }
    return u;
}
function targetName(u) {
    const c = Object.values(device().controls).find(x => (x.targets || []).some(t => t.u === u) || (x.axes || []).includes(u));
    if (c) return tKey(c.name);
    const n = parseInt(u, 16);
    if ((n >>> 16) === 0xfff1) return t('laag {n} (zolang ingedrukt)', { n: layerNo(n & 0xffff) });
    if ((n >>> 16) === 0xfffc) return t('ga naar laag {n}', { n: layerNo(n & 0xffff) });
    return t('een andere functie');
}
const REASONS = {
    'stick-needs-stick': 'Hier hoort een joystick bij. Beweeg een joystick, of gebruik de richtingen ← → ↑ ↓ voor losse knoppen.',
    'needs-button': 'Hier hoort een knop of jack bij, geen joystick.',
    'no-slot': 'Er is geen ruimte meer voor nog een joystick-koppeling. Verwijder eerst een andere, of een expressie in de originele HID Remapper-tool.',
};
const stickLike = c => c.kind === 'stick' || c.kind === 'expr';
// boards that have analog inputs of their own (HID Remapper v8 and the 3-input variant)
const ANALOG_BOARDS = [5, 7];
const hasAnalog = () => !!(S.ext && (ANALOG_BOARDS.includes(S.ext.board) || (S.ext.analogPins || []).length));
// on the 3-input variant the joystick is X on analog 3 (GPIO28) and Y on analog 1 (GPIO26)
const ANALOG_PAIRS = { 7: [['0xfff80002', '0xfff80000']] };
// Which analog inputs form a joystick. On the Bluetooth boards the pins you set to
// analog pair up in order: the first is X and the second Y, then the next two.
function analogPairs() {
    if (!S.ext) return [];
    if (ANALOG_PAIRS[S.ext.board]) return ANALOG_PAIRS[S.ext.board];
    const pins = (S.ext.analogPins || []).slice().sort((a, b) => a - b), pairs = [];
    for (let i = 0; i + 1 < pins.length; i += 2) pairs.push([M.hex(0xfff80000 | pins[i]), M.hex(0xfff80000 | pins[i + 1])]);
    return pairs;
}
const applyStickPairs = () => M.setStickPairs(analogPairs(), S.ext && S.ext.board === 7 ? { x: -100, y: 100 } : null);

// ── changing the config ──────────────────────────────────────────────────────
function change(text, fn) {
    const before = JSON.stringify(S.cfg.mappings);
    fn();
    S.dirty = true;
    S.last = text ? { text, undo: before } : null;
}
function undo() {
    if (!S.last) return;
    S.cfg.mappings = JSON.parse(S.last.undo);
    S.last = null;
}
function doAssign(id, layer, source, add = false, hubPort = 0) {
    const control = device().controls[id];
    source = M.srcKey(source, hubPort);
    const reason = M.rejects(control, source, S.cfg);
    if (reason) { toast(t(REASONS[reason]), true); return false; }
    const label = sourceName(source, stickLike(control));
    change(t(add ? '{source} bedient nu ook {control} op laag {n}.' : '{source} bedient nu {control} op laag {n}.', { source: label, control: tKey(control.name), n: layerNo(layer) }),
        () => M.assign(S.cfg, control, layer, source, add));
    const also = M.alsoDrives(S.cfg, control, source, layer).filter(m => (parseInt(m.target_usage, 16) >>> 16) < 0xfff0);
    if (also.length) S.last.text += t(' Let op: op deze laag bedient {source} ook {others}.', { source: label, others: [...new Set(also.map(m => targetName(m.target_usage)))].join(t(' en ')) });
    S.selected = id;
    return true;
}

// ── hardware input (from the device's monitor, or simulated) ─────────────────
function inputKey(usage, hubPort) {
    const port = hubPort && hubPort < 255 ? hubPort : 0;
    return port ? (port + '|' + usage) : usage;
}
function onInput(usage, value, hubPort = 0) {
    const now = Date.now();
    let fired = false;
    const key = inputKey(usage, hubPort);
    const port = hubPort && hubPort < 255 ? hubPort : 0;
    const seenBefore = S.values.get(key);
    S.values.set(key, { v: value, t: now, usage, hubPort: port, min: Math.min(value, seenBefore ? seenBefore.min : value), max: Math.max(value, seenBefore ? seenBefore.max : value) });
    if (S.tab === 'test') scheduleTest();
    if (M.isAnalog(usage)) {
        if (!(key in S.rest)) { S.rest[key] = value; return; }
        // 8-bit axes report 0-255, scaled HID axes thousands, and the board's own analog
        // inputs (page 0xfff8) raw 12-bit values from 0 to 4095
        const adc = (parseInt(usage, 16) >>> 16) === 0xfff8;
        const rest = S.rest[key];
        const big = Math.abs(rest) > 1023 || Math.abs(value) > 1023;
        // Some sticks (switch interfaces, digital joysticks) only report -1, 0 and 1.
        const seen = S.values.get(key), tiny = seen.min >= -1 && seen.max <= 1 && Math.abs(rest) <= 1;
        const moved = Math.abs(value - rest) >= (adc ? 300 : big ? 8000 : tiny ? 1 : 40);
        // S.active is keyed per device, so two devices with the same stick do not mix
        fired = moved && !S.active.has(key);
        moved ? S.active.set(key, now) : S.active.delete(key);
    } else {
        const seen = S.active.get(key);
        fired = value !== 0 && (seen === undefined || now - seen > 700);
        value !== 0 ? S.active.set(key, now) : S.active.delete(key);
    }
    if (fired) captured(usage, hubPort && hubPort < 255 ? hubPort : 0);
    schedulePressed();
}
function captured(usage, hubPort = 0) {
    if (S.listenReset) {
        if (M.isAnalog(usage)) return;          // a button, not the movement itself
        const control = device().controls[S.listenReset];
        S.listenReset = null;
        const key = M.srcKey(usage, hubPort);
        if (control) { M.setHold(S.cfg, control, true, { reset: key }); S.dirty = true; S.last = null; }
        toast(t('{source} zet de stick terug naar het midden.', { source: sourceName(key) }));
    } else if (S.listenSwitch) {
        const { type, from, to } = S.listenSwitch;
        S.listenSwitch = null;
        const msg = type === 'goto' ? '{source} gaat naar laag {to} (op laag {from}).' : '{source} activeert laag {to} zolang ingedrukt (op laag {from}).';
        change(t(msg, { source: sourceName(usage), to: layerNo(to), from: layerNo(from) }), () => M.addSwitch(S.cfg, type, from, to, usage));
    } else if (S.listen) {
        const { id, layer, add } = S.listen;
        if (doAssign(id, layer, usage, add, hubPort)) S.listen = null;
    } else if (S.tab === 'remap') {
        S.pending = usage;
        S.pendingPort = hubPort;
        S.last = null;
    } else return;
    render();
}
let pressedFrame = 0;
function schedulePressed() {
    if (pressedFrame) return;
    pressedFrame = requestAnimationFrame(() => { pressedFrame = 0; paintPressed(); });
}
setInterval(() => {          // inputs that stopped reporting are no longer pressed
    const cutoff = Date.now() - 1500;
    let changed = false;
    for (const [u, t] of S.active) if (t < cutoff && !M.isAnalog(u)) { S.active.delete(u); changed = true; }
    if (changed) schedulePressed();
}, 500);

// Which controls does an input drive (on any layer)?
function drivenBy(usages) {
    const ids = new Set();
    if (!usages.size) return ids;
    const ctl = device().controls;
    for (const id in ctl) {
        if (M.chips(S.cfg, ctl[id]).some(c => [...usages].some(k => coversStick(c.source, k, stickLike(ctl[id]))))) ids.add(id);
    }
    return ids;
}
function paintPressed() {
    if (!S.cfg || S.tab !== 'remap') { paintPins(); return; }
    const ids = drivenBy(new Set(S.active.keys()));
    const stands = S.scene ? S.scene.stands : {};
    document.querySelectorAll('#page-remap [data-id]').forEach(el => {
        const id = el.dataset.id;
        el.classList.toggle('pressed', ids.has(id) || (el.classList.contains('pad-hit') && (stands[id] || []).some(x => ids.has(x))));
    });
}
function paintPins() {
    document.querySelectorAll('.pin[data-pin]').forEach(el =>
        el.classList.toggle('active', S.active.has(M.hex(0xfff40000 | Number(el.dataset.pin))) || S.active.has(M.hex(0xfff80000 | Number(el.dataset.pin)))));
}

// ── rendering: Knoppen ───────────────────────────────────────────────────────
const chip = (l, t, cls = '') => `<span class="chip ${cls}" data-l="${l}"><span class="dot d${l + 1}"></span><span class="t">${esc(t)}</span></span>`;
function chipsHTML(control) {
    const cs = M.chips(S.cfg, control);
    return cs.length ? cs.map(c => chip(c.layer, sourceName(c.source, stickLike(control)))).join('') : `<span class="muted">${esc(t('Niet toegewezen'))}</span>`;
}

function renderRemap() {
    const dev = device(), ctl = dev.controls, scene = dev.scene({ axisRows: hasAnalog() });
    S.scene = scene;
    if (!ctl[S.selected]) S.selected = Object.keys(ctl)[0];
    $('device-pill').innerHTML = `<label for="devtype">${esc(t('De pc ziet:'))}</label> ${devtypeSelect('devtype', S.cfg.our_descriptor_number)}`;
    $('device-wipe').innerHTML = wipeHTML();
    $('device-hint').hidden = !S.devChanged;

    const row = id => `<button type="button" class="row" data-id="${id}"><span class="glyph">${esc(ctl[id].g)}</span><span class="chips">${chipsHTML(ctl[id])}</span></button>`;
    let marks = '';
    for (const id in scene.markAt) {
        const layers = [...new Set((scene.stands[id] || [id]).flatMap(x => M.chips(S.cfg, ctl[x]).map(c => c.layer)))].sort();
        layers.forEach((l, i) => { marks += `<circle class="mark m${l + 1}" data-l="${l}" cx="${scene.markAt[id][0] + i * 9}" cy="${scene.markAt[id][1]}" r="5"/>`; });
    }
    const panels = scene.panels.map(p => `<foreignObject x="${p.x}" y="${p.y}" width="${PANEL_W}" height="${p.h}">` +
        `<div xmlns="http://www.w3.org/1999/xhtml" class="panel"><h2>${esc(t(p.title))}</h2>${p.ids.map(row).join('')}</div></foreignObject>`).join('');
    const stage = $('stage');
    stage.setAttribute('viewBox', `0 44 1180 ${scene.bottom + 14 - 44}`);
    stage.innerHTML = scene.drawing + scene.leaders + marks + panels;

    const notes = $('notes');
    notes.hidden = !dev.notes;
    if (dev.notes) notes.innerHTML = `<summary>${esc(t(dev.notes.title))}</summary><ul>${dev.notes.items.map(n => `<li>${esc(t(n))}</li>`).join('')}</ul>`;

    $('hub-note').innerHTML = `<summary>${esc(t('Samen spelen: meerdere apparaten tegelijk'))}</summary><ul>` +
        ['Met een USB-hub tussen het bordje en je apparaten sluit je er meerdere tegelijk aan, bijvoorbeeld een controller, losse knoppen, een muis en een toetsenbord.',
         'Alles komt samen in één apparaat voor de pc of console. Zo kan iemand meespelen als copiloot: de een gebruikt de controller, de ander een paar knoppen.',
         'Twee mensen dezelfde knop geven? Wijs de eerste toe, klik daarna op “Nog een” en druk op de tweede.',
         'Het bordje meldt zich altijd als één apparaat; twee aparte controllers als uitvoer kan niet.',
         'Dit staat zo in de handleiding van HID Remapper. Wij hebben het met een hub zelf nog niet getest.'].map(n => `<li>${esc(t(n))}</li>`).join('') + '</ul>';

    $('kbd-card').hidden = !dev.keyboard;
    $('kbd').innerHTML = !dev.keyboard ? '' : dev.keyboard.map(r => '<div class="kbd-row">' + r.map(k =>
        `<button type="button" class="kkey" data-id="${k.id}" style="flex-grow:${k.w}" aria-label="${esc(tKey(k.name))}">${esc(t(k.g))}` +
        `<span class="kd">${M.chips(S.cfg, ctl[k.id]).map(c => `<span class="dot d${c.layer + 1} mark" data-l="${c.layer}"></span>`).join('')}</span></button>`).join('') + '</div>').join('');

    renderDetail(ctl[S.selected]);
    renderSwitches();

    const banner = $('banner');
    banner.className = 'banner';
    banner.hidden = false;
    const cancel = `<button type="button" data-cancel>${esc(t('Annuleer'))}</button>`;
    if (S.listenSwitch) banner.innerHTML = `<span>${esc(t('Druk nu op de knop of jack die de laag moet wisselen.'))}</span>${cancel}`;
    else if (S.pending) banner.innerHTML = `<span>${esc(t('{source} ingedrukt. Klik op wat hij moet bedienen op laag {n}.', { source: sourceName(S.pending, true), n: layerNo(Math.max(S.shown, 0)) }))}</span>${cancel}`;
    else if (S.last) banner.innerHTML = `<span>${esc(S.last.text)}</span><button type="button" data-undo>${esc(t('Ongedaan maken'))}</button>`;
    else banner.hidden = true;

    const pendingKey = S.pending ? M.srcKey(S.pending, S.pendingPort || 0) : null;
    const live = pendingKey ? drivenBy(new Set([pendingKey, ...(M.stickPair(pendingKey) || [])])) : new Set();
    document.querySelectorAll('#page-remap [data-id]').forEach(el => {
        const id = el.dataset.id, group = el.classList.contains('pad-hit') ? (scene.stands[id] || [id]) : [id];
        el.classList.toggle('sel', group.includes(S.selected));
        el.classList.toggle('live', group.some(x => live.has(x)));
    });
    document.querySelectorAll('#page-remap .chip[data-l], #page-remap .mark').forEach(el =>
        el.classList.toggle('dim', S.shown >= 0 && Number(el.dataset.l) !== S.shown));
    document.querySelectorAll('#layers button').forEach(b => b.setAttribute('aria-pressed', String(Number(b.dataset.layer) === S.shown)));
    paintPressed();
}

function renderDetail(control) {
    const asStick = stickLike(control);
    $('detail-title').textContent = tKey(control.name);
    $('detail-sub').textContent = t(asStick ? 'Klik op “Wijzig” en beweeg daarna de joystick die dit moet bedienen.' : 'Klik op “Wijzig” en druk daarna op je knop of jack.');
    const btn = (attr, label, cls = '') => `<button type="button"${cls ? ` class="${cls}"` : ''} ${attr}>${esc(t(label))}</button>`;
    let html = '';
    for (let l = 0; l < M.NLAYERS; l++) {
        const st = M.layerState(S.cfg, control, l);
        const on = S.listen && S.listen.id === S.selected && S.listen.layer === l;
        const names = (st.sources || []).map(s => sourceName(s, asStick)).join(t(' en '));
        // each input can be taken away on its own when there is more than one
        const several = st.state === 'set' && st.sources.length > 1 && !on;
        const text = st.state === 'set' ? names
            : st.state === 'same' ? t('Zelfde als laag 1 ({names})', { names })
            : st.state === 'moved' ? t('Niets. {source} doet hier: {what}.', { source: sourceName(st.source, asStick), what: targetName(st.to) })
            : st.state === 'off' ? t('Niets op deze laag') : t('Niet toegewezen');
        const acts = [];
        if (on) acts.push(btn('data-cancel', 'Annuleer', 'go'));
        else {
            acts.push(btn(`data-listen="${l}"`, 'Wijzig'));
            if (st.state === 'set') acts.push(btn(`data-add="${l}"`, 'Nog een'));
            if (l === 0 && st.state === 'set') acts.push(btn(`data-clear="${l}"`, 'Wis'));
            if (l > 0 && ['set', 'off', 'moved'].includes(st.state) && M.layerState(S.cfg, control, 0).state === 'set') acts.push(btn(`data-inherit="${l}"`, 'Zelfde als laag 1'));
            if (l > 0 && ['set', 'same'].includes(st.state)) acts.push(btn(`data-clear="${l}"`, 'Niets'));
        }
        html += `<div class="detail-row${on ? ' listening' : ''}"><span class="lname"><span class="dot d${l + 1}"></span>${esc(t('Laag {n}', { n: layerNo(l) }))}</span>` +
            `<span class="val${st.state === 'set' || on ? '' : ' same'}">${several
                ? st.sources.map(s => `<span class="src">${esc(sourceName(s, asStick))}<button type="button" data-remove="${l}~${s}" aria-label="${esc(t('Verwijder {source}', { source: sourceName(s, asStick) }))}">✕</button></span>`).join('')
                : esc(on ? t(asStick ? 'Beweeg nu de joystick…' : 'Druk nu op je knop of jack…') : text)}</span>` +
            `<span class="acts">${acts.join('')}</span></div>`;
    }
    const slider = (id, label, min, max, value, shown) => `<div class="detail-row"><span class="lname">${esc(t(label))}</span>` +
        `<span class="val"><input type="range" id="${id}" min="${min}" max="${max}" value="${value}" aria-label="${esc(t(label))}"></span><span class="acts" id="${id}-val">${shown}</span></div>`;
    if (control.range) { const v = M.speed(S.cfg, control) ?? control.speed; html += slider('speed', 'Snelheid', control.range[0], control.range[1], v, scalingText(v)); }
    if (control.kind === 'expr') { const v = Math.round((M.deadzone(S.cfg, control) ?? control.dz) / 1280); html += slider('deadzone', 'Dode zone', 0, 40, v, v + '%'); }
    // Only for joysticks on the board's own analog inputs: gain, dead zone and flipping.
    const adc = M.adcTuning(S.cfg, control);
    if (adc) {
        html += slider('adc-gain', 'Gevoeligheid', 20, 300, adc.gain, (adc.gain / 100).toLocaleString(lang) + '×');
        html += slider('adc-dz', 'Dode zone', 0, 400, adc.dz / 1000, String(adc.dz / 1000));
        const names = control.kind === 'axis' ? [control.targets[0].u === '0x00010031' ? 'Omkeren omhoog/omlaag' : 'Omkeren links/rechts']
            : ['Omkeren links/rechts', 'Omkeren omhoog/omlaag'];
        html += `<div class="detail-row"><span class="lname">${esc(t('Midden'))}</span><span class="val muted">${esc(t('Laat de stick los en klik. Dan wordt de rustpositie het midden.'))} <b>${esc(t('Nu:'))} ${M.adcCentres(S.cfg, control).map(c => `${sourceName(c.axis)} ${c.neutral}`).join(' · ')}</b></span><span class="acts"><button type="button" class="btn" data-center="1">${esc(t('Stel midden in'))}</button></span></div>`;
        names.forEach((n, i) => {
            html += `<div class="detail-row"><span class="lname">${esc(t(n))}</span><span class="val"><input type="checkbox" data-invert="${i}" ${M.inverted(S.cfg, control, i) ? 'checked' : ''} aria-label="${esc(t(n))}"></span><span class="acts"></span></div>`;
        });
    }
    // A mouse or head mouse (like the Soullink glasses) on a stick: keep the position.
    if (M.canHold(S.cfg, control)) {
        const h = M.holdTuning(S.cfg, control);
        html += `<div class="detail-row"><span class="lname">${esc(t('Positie vasthouden'))}</span><span class="val muted"><label class="hold-opt"><input type="checkbox" data-hold="1" ${h ? 'checked' : ''}> ${esc(t('Voor een muis of hoofdmuis (zoals een bril): de stick blijft staan waar je hem naartoe beweegt, in plaats van terug te springen.'))}</label></span><span class="acts"></span></div>`;
        if (h) {
            html += slider('hold-gain', 'Gevoeligheid', 2, 50, Math.round(h.gain / 100), scalingText(h.gain));
            html += slider('hold-dz', 'Dode zone', 0, 60, Math.round(h.dz / 1000), Math.round(h.dz / 1270) + '%');
            const listening = S.listenReset === S.selected;
            html += `<div class="detail-row${listening ? ' listening' : ''}"><span class="lname">${esc(t('Terug naar het midden'))}</span>` +
                `<span class="val${h.reset || listening ? '' : ' same'}">${esc(listening ? t('Druk nu op de knop die de stick terugzet…') : h.reset ? sourceName(h.reset) : t('Geen knop: kijk zelf terug naar het midden'))}</span>` +
                `<span class="acts">${listening ? btn('data-hold-reset="1"', 'Annuleer', 'go') : btn('data-hold-reset="1"', 'Kies knop') + (h.reset ? btn('data-hold-noreset="1"', 'Geen') : '')}</span></div>`;
        }
    }
    $('detail-rows').innerHTML = html;
}

// The same number HID Remapper's own tool calls "scaling" (1 = normal speed).
const scalingText = v => (v / 1000).toLocaleString(lang, { maximumFractionDigits: 3 }) + '×';

function renderSwitches() {
    const sw = M.switches(S.cfg);
    const text = s => t({ goto: 'Ga naar laag {n}', hold: '⇧ Laag {n} zolang ingedrukt', toggle: 'Laag {n} aan/uit' }[s.type], { n: layerNo(s.to) });
    $('switches').innerHTML = sw.length ? sw.map((s, i) =>
        `<div class="row" style="cursor:default"><span class="chips"><span class="chip key"><span class="t">${esc(text(s))}</span></span>` +
        s.from.map(l => chip(l, sourceName(s.source))).join('') + `</span><button type="button" class="xbtn" data-unswitch="${i}">${esc(t('Verwijder'))}</button></div>`).join('')
        : `<span class="muted" style="padding:4px 6px">${esc(t('Nog geen laagknoppen.'))}</span>`;
    const stranded = M.strandedLayers(S.cfg);
    $('switch-warn').hidden = !stranded.length;
    $('switch-warn').innerHTML = stranded.map(l => `<span><b>${esc(t('Let op.'))}</b> ${esc(t('Vanuit laag {n} kun je niet terug naar laag 1. Opnieuw insteken brengt je altijd terug.', { n: layerNo(l) }))}</span>`).join('');
    const canGoto = S.demo || !!S.ext;
    const type = $('sw-type'), keep = type.value;
    type.innerHTML = (canGoto ? `<option value="goto">${esc(t('ga naar'))}</option>` : '') + `<option value="hold">${esc(t('zolang ingedrukt naar'))}</option>`;
    if ([...type.options].some(o => o.value === keep)) type.value = keep;
    $('sw-add').textContent = t(S.listenSwitch ? 'Annuleer' : 'Kies knop of jack');
    for (const id of ['sw-from', 'sw-to']) [...$(id).options].forEach(o => { o.textContent = t('laag {n}', { n: Number(o.value) + 1 }); });
}

// ── rendering: other tabs ────────────────────────────────────────────────────
const needsExt = what => `<h3>${esc(t(what))}</h3><p class="sub">${esc(t('Dit bordje draait de officiële HID Remapper-firmware. Daarmee kun je knoppen en lagen instellen, maar dit onderdeel zit alleen in de TechRemap-firmware.'))}</p>`;

function applyLayerColors() {
    const colors = S.ext ? S.ext.led.colors : ['#5b8def', '#4ade80', '#f87171', '#fbbf24'];
    const dark = (document.documentElement.dataset.theme || (matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark')) === 'dark';
    colors.forEach((c, i) => {
        // on a light page, pure LED colours wash out; darken them a little there
        const n = parseInt(c.slice(1), 16), f = dark ? 1 : 0.72;
        const rgb = [n >> 16, (n >> 8) & 255, n & 255].map(v => Math.round(v * f));
        document.documentElement.style.setProperty(`--l${i + 1}`, `rgb(${rgb.join(',')})`);
    });
}
function renderLed() {
    const card = $('led-card');
    if (!S.ext) { card.innerHTML = needsExt('Lampjes'); return; }
    const led = S.ext.led;
    const btInfo = isBtBoard() ? `<ul class="led-legend">
        <li><span class="sw" style="background:${led.colors[0]}"></span>${esc(t('Brandt in de laagkleur: er is een apparaat verbonden.'))}</li>
        <li><span class="sw blink" style="background:${led.colors[0]}"></span>${esc(t('Flitst één keer per seconde: nog niets verbonden, het bordje wacht op je apparaten.'))}</li>
        <li><span class="sw fast" style="background:#fff"></span>${esc(t('Knippert snel wit: het bordje zoekt een nieuw apparaat om te koppelen.'))}</li></ul>` : '';
    card.innerHTML = `<h3>${esc(t('Lampjes'))}</h3><p class="sub">${esc(t('De lamp op het bordje toont in welke laag je zit. Wijzigingen zie je meteen; ze blijven pas bewaard na “Opslaan op bordje”.'))}</p>` + btInfo +
        led.colors.map((c, i) => `<div class="field"><label for="col${i}">${esc(t('Kleur laag {n}', { n: i + 1 }))}</label><input type="color" id="col${i}" data-color="${i}" value="${c}"></div>`).join('') +
        `<div class="field"><label for="bright">${esc(t('Helderheid'))}</label><div class="inline"><input type="range" id="bright" min="0" max="255" value="${led.brightness}"><span id="bright-val">${Math.round(led.brightness / 2.55)}%</span></div></div>`;
}
function stripCurrent() {
    const led = S.ext.led;
    return Math.round(led.stripCount * 60 * led.brightness / 255);
}
function renderBoard() {
    const card = $('board-card'), strip = $('strip-card');
    if (!S.ext) { card.innerHTML = needsExt('Bord inrichten'); strip.hidden = true; return; }
    if (isBtBoard() && !S.ext.boardPins.length) { card.innerHTML = `<h3>${esc(t('Jacks en pinnen'))}</h3><p class="sub">${esc(t('Deze firmware leest geen pinnen uit.'))}</p>`; strip.hidden = true; return; }
    strip.hidden = isBtBoard();
    const e = S.ext, led = e.led;
    const T = x => esc(t(x));
    const capable = e.analogCapable || [], analog = e.analogPins || [];
    const pairs = analogPairs(), role = p => {
        const u = M.hex(0xfff80000 | p), pr = pairs.find(x => x.includes(u));
        return pr ? t(pr[0] === u ? 'joystick X' : 'joystick Y') : t('potmeter');
    };
    card.innerHTML = `<h3>${T('Jacks en pinnen')}</h3><p class="sub">${T('Geef elke pin waar je een jack of schakelaar aan hebt gesoldeerd een naam. Die naam zie je daarna overal in plaats van het pinnummer. Druk op een schakelaar om te zien welke pin het is.')} ${T('Een schakelaar of jack sluit je aan tussen de pin en GND; meerdere schakelaars mogen dezelfde GND delen.')}</p>` +
        (capable.length ? `<p class="sub">${T('Een joystick of potmeter kan op de pinnen met een keuzelijst: zet die pin op Analoog. Sluit de potmeter aan op 3V3 en GND, en de middelste poot (de loper) op de pin. Twee analoge pinnen samen vormen een joystick: de eerste is X, de tweede Y.')}</p>` : '') +
        `<div class="pins">` + e.boardPins.map(p => {
            const taken = p === e.activeStripPin || p === led.stripPin, isA = analog.includes(p);
            return `<div class="pin${taken ? ' taken' : ''}${isA ? ' analog' : ''}" data-pin="${p}"><span class="lamp"></span><span class="n">${esc(pinLabel(p))}</span>` +
                `<input type="text" data-pinname="${p}" maxlength="16" placeholder="${T(taken ? 'LED-strip' : isA ? 'bijv. Joystick' : 'bijv. Input Jack 1')}" value="${esc(e.pinNames[p] || '')}" aria-label="${esc(t('Naam voor {pin}', { pin: pinLabel(p) }))}">` +
                (capable.includes(p) ? `<select data-pinmode="${p}" aria-label="${esc(t('Soort invoer op {pin}', { pin: pinLabel(p) }))}"><option value="switch">${T('Schakelaar')}</option><option value="analog"${isA ? ' selected' : ''}>${T('Analoog')}</option></select>` +
                    (isA ? `<span class="pin-role">${esc(role(p))}</span>` : '') : '') +
                `</div>`;
        }).join('') + `</div>`;
    const mA = stripCurrent();
    strip.innerHTML = `<h3>${T('LED-strip of -ring')}</h3><p class="sub">${T('Een WS2812-strip of -ring die de laagkleur toont. Sluit de datalijn aan op de gekozen pin.')}</p>` +
        (e.maxStripLeds ? `
        <div class="field"><label for="strip-pin">${T('Pin')}</label><select id="strip-pin"><option value="">${T('Geen strip')}</option>${e.boardPins.map(p => `<option value="${p}"${p === led.stripPin ? ' selected' : ''}>GPIO ${p}${e.pinNames[p] ? ' · ' + esc(e.pinNames[p]) : ''}</option>`).join('')}</select>
            <span class="hint">${T('Een andere pin werkt pas nadat je hebt opgeslagen en het bordje opnieuw hebt ingestoken.')}${e.activeStripPin !== led.stripPin ? ` <b>${T('Nog niet actief.')}</b>` : ''}</span></div>
        <div class="field"><label for="strip-count">${T('Aantal LEDs')}</label><input type="number" id="strip-count" min="0" max="${e.maxStripLeds}" value="${led.stripCount}"></div>
        <div class="field"><label for="strip-order">${T('Kleurvolgorde')}</label><select id="strip-order"><option value="0"${led.stripOrder === 0 ? ' selected' : ''}>${T('GRB (meeste strips)')}</option><option value="1"${led.stripOrder === 1 ? ' selected' : ''}>RGB</option></select>
            <span class="hint">${T('Kloppen de kleuren niet (rood en groen verwisseld)? Kies dan de andere volgorde.')}</span></div>
        ${mA > 400 ? `<div class="warn"><span><b>${T('Let op.')}</b> ${esc(t('{count} LEDs op deze helderheid kunnen tot ongeveer {mA} mA trekken. Dat is meer dan een USB-poort veilig levert; verlaag de helderheid of voed de strip apart.', { count: led.stripCount, mA }))}</span></div>` : ''}`
        : `<p class="sub">${T('Deze firmware kan geen strip aansturen.')}</p>`);
    paintPins();
}
// Firmware offered for download (files live next to the app on the site).
const FIRMWARE = [
    { file: 'firmware/techremap_rp2040_zero.uf2', name: 'Waveshare RP2040-Zero', note: 'USB-poort zelf aansluiten: D+ op GP0, D- op GP1, 5V en GND.' },
    { file: 'firmware/techremap_rp2350_usb_a.uf2', name: 'Waveshare RP2350-USB-A', note: 'Voor betrouwbare herkenning: weerstand R13 verwijderen.' },
    { file: 'firmware/techremap_pico.uf2', name: 'Raspberry Pi Pico (RP2040)', note: 'USB-poort zelf aansluiten: D+ op GPIO0, D- op GPIO1, VBUS en GND.' },
    { file: 'firmware/techremap_board_v3_v4.uf2', name: 'HID Remapper-bord v3 (USB-stick) en v4', note: 'Het bord van jfedor2 in de vorm van een USB-stick, en de versie met jacks.' },
    { file: 'firmware/techremap_board_v1_v2_v5_v6.uf2', name: 'HID Remapper-bord v1, v2, v5 en v6', note: 'Bord met twee chips. Na het flashen: Instellingen → “Flash de tweede chip”.' },
    { file: 'firmware/techremap_board_v7.uf2', name: 'HID Remapper-bord v7', note: 'Bord met twee chips. Na het flashen: Instellingen → “Flash de tweede chip”.' },
    { file: 'firmware/techremap_board_v8.uf2', name: 'HID Remapper-bord v8', note: 'Bord met één jack voor analoge invoer.' },
    { file: 'firmware/techremap_ble_xiao_nrf52840.uf2', name: 'Seeed XIAO nRF52840 (Bluetooth)', note: 'Ontvangt Bluetooth-apparaten. Klik twee keer snel op de resetknop; er verschijnt een schijf (XIAO-SENSE). Sleep het bestand erop.' },
    { file: 'firmware/techremap_ble_mdk_dongle.uf2', name: 'makerdiary nRF52840 MDK USB Dongle (Bluetooth)', note: 'Ontvangt Bluetooth-apparaten. Druk twee keer snel op het knopje; er verschijnt een USB-schijf. Sleep het bestand erop. Alleen voor de dongle met UF2-bootloader (geleverd sinds 2023).' },
    { file: 'firmware/techremap_bt_pico2w.uf2', name: 'Raspberry Pi Pico 2 W (Bluetooth)', note: 'Ontvangt classic én BLE controllers (dual-mode). Houd BOOTSEL ingedrukt terwijl je steekt; er verschijnt een schijf RP2350. Sleep het bestand erop.' },
    { file: 'firmware/techremap_bt_picow.uf2', name: 'Raspberry Pi Pico W (Bluetooth)', note: 'Zelfde dual-mode Bluetooth-firmware als de Pico 2 W (classic + BLE), voor de originele Pico W (RP2040). Houd BOOTSEL ingedrukt; schijf RPI-RP2.' },
    { file: 'firmware/techremap_board_v8_3adc.uf2', name: 'HID Remapper-bord v8, 3 analoge ingangen', note: 'Aangepaste v8 met GPIO26, 27 en 28 als analoog en een NeoPixel (standaard op GP16, te wijzigen onder Bord inrichten).' },
];
function firmwareHTML() {
    const T = x => esc(t(x));
    return `<div class="fw-list">${FIRMWARE.map(f => `<div class="fw"><div><b>${T(f.name)}</b><span>${T(f.note)}</span></div>` +
        `<a class="btn" href="${f.file}" download>${T('Download')}</a></div>`).join('')}</div>
        <ol class="fw-steps"><li>${T('Houd de BOOT-knop op het bordje ingedrukt en steek het in je computer.')}</li>
        <li>${T('Er verschijnt een USB-schijf (RPI-RP2 of RP2350). Sleep het gedownloade bestand erop.')}</li>
        <li>${T('Het bordje start vanzelf opnieuw. Klik daarna op “Verbind bordje”.')}</li></ol>
        <p class="hint">${T('Andere borden en de originele firmware vind je bij')} <a href="https://github.com/jfedor2/hid-remapper/releases/latest" target="_blank" rel="noopener">HID Remapper</a>.</p>`;
}
const devtypeSelect = (id, cur) => `<select id="${id}" aria-label="${esc(t('De pc ziet het bordje als'))}">` +
    DEVICE_ORDER.map(n => `<option value="${n}"${n === cur ? ' selected' : ''}>${esc(t(DEVICES[n].label))}</option>`).join('') + '</select>';
const wipeHTML = () => S.offerWipe ? `<div class="warn"><span><b>${esc(t('Let op.'))}</b> ${esc(t('De toewijzingen die je al had zijn voor het vorige apparaat gemaakt en betekenen hier iets anders.'))} <button type="button" class="btn" id="wipe">${esc(t('Begin met een lege indeling'))}</button> <button type="button" class="btn" id="keep">${esc(t('Behoud ze toch'))}</button></span></div>` : '';

function renderSettings() {
    const c = S.cfg, pass = c.unmapped_passthrough_layers.length > 0, T = x => esc(t(x));
    const fw = S.demo ? t('Demo, geen bordje verbonden')
        : S.ext ? (BOARD_NAMES[S.ext.board] ? t('TechRemap-firmware op {board}', { board: t(BOARD_NAMES[S.ext.board]) }) : t('TechRemap-firmware')) : t('Officiële HID Remapper-firmware');
    $('settings-card').innerHTML = `<h3>${T('Instellingen')}</h3>
        <div class="field"><label for="pass">${T('Niet-toegewezen knoppen')}</label><div class="inline"><input type="checkbox" id="pass"${pass ? ' checked' : ''}><label for="pass">${T('gewoon doorgeven aan de pc')}</label></div>
            <span class="hint">${T('Handig als je een gewone controller insteekt en maar een paar knoppen wilt veranderen.')}</span></div>
        <div class="field"><label for="lang">${T('Taal')}</label><select id="lang"><option value="nl"${lang === 'nl' ? ' selected' : ''}>Nederlands</option><option value="en"${lang === 'en' ? ' selected' : ''}>English</option></select></div>
        <div class="field"><span class="flabel">${T('Reservekopie')}</span><div class="inline"><button type="button" class="btn" id="export">${T('Bewaar als bestand')}</button><button type="button" class="btn" id="import">${T('Laad uit bestand')}</button><input type="file" id="import-file" accept=".json,application/json" hidden></div></div>
        <div class="field"><span class="flabel">${T('Voor gevorderden')}</span><div class="inline"><a class="btn" href="${CLASSIC_URL}" target="_blank" rel="noopener">${T('Open de originele HID Remapper-tool')}</a></div>
            <span class="hint">${T('Macro’s, expressies en quirks stel je voorlopig daar in. Wat je hier instelt blijft daar zichtbaar, en andersom.')}</span></div>
        <div class="field"><span class="flabel">${T('Firmware')}</span><span>${esc(fw)}</span></div>
        <details class="field-details"${S.flashAsk ? ' open' : ''}><summary>${T('Firmware downloaden of bijwerken')}</summary>
            ${S.connected ? `<div class="flash">${S.flashAsk
                ? `<p>${T(S.dirty ? 'Je hebt wijzigingen die nog niet zijn opgeslagen. Die gaan verloren.' : 'Het bordje stopt even met werken en verschijnt als USB-schijf.')}</p>
                   <button type="button" class="btn primary" id="flash-go">${T('Ja, start de firmware-update')}</button> <button type="button" class="btn" id="flash-no">${T('Annuleer')}</button>`
                : `<button type="button" class="btn" id="flash">${T('Zet het bordje klaar voor een firmware-update')}</button>
                   <span class="hint">${T('Het bordje start opnieuw als USB-schijf, zonder dat je de BOOT-knop hoeft in te drukken. Sleep daarna het juiste bestand hieronder erop.')}</span>`}</div>` : ''}
            ${S.connected && S.ext && DUAL_BOARDS.includes(S.ext.board) ? `<div class="flash"><button type="button" class="btn" id="flash-b">${T('Flash de tweede chip')}</button>
                <span class="hint">${T('Dit bord heeft twee chips. Doe dit na elke firmware-update; het duurt ongeveer tien seconden.')}</span></div>` : ''}
            ${firmwareHTML()}</details>`;
}

// ── Bluetooth: paired devices ───────────────────────────────────────────────
function renderBt() {
    const T = x => esc(t(x));
    const list = Array.isArray(S.btDevices)
        ? S.btDevices.filter(d => {
            if (Array.isArray(d.addr)) return d.addr.some(b => b !== 0);
            return d.address !== '00:00:00:00:00:00';
        })
        : S.btDevices;
    let rows;
    if (!S.ext && !S.demo) rows = `<p class="sub">${T('Een lijst met apparaten zit alleen in de TechRemap-firmware voor Bluetooth. Koppelen en vergeten werkt wel.')}</p>`;
    else if (list === null) rows = `<p class="sub">${T('Lijst ophalen…')}</p>`;
    else if (!list.length) rows = `<p class="sub">${T('Nog geen apparaten gekoppeld. Klik op “Koppel een nieuw apparaat” en zet je apparaat in koppelmodus.')}</p>`;
    else rows = `<div class="bt-list">` + list.map(d => {
        const state = d.ready ? 'on' : d.connected ? 'busy' : 'off';
        const text = d.ready ? 'Verbonden' : d.connected ? (d.paired ? 'Bezig met verbinden…' : 'Bezig met koppelen…') : 'Niet verbonden';
        const ask = S.btForget === d.address;
        if (S.btEdit === d.address) return `<div class="bt-dev ${state}"><span class="lamp" aria-hidden="true"></span>
            <div class="bt-name"><input type="text" id="bt-name-input" maxlength="18" value="${esc(d.name)}" placeholder="${T('bijv. Knop links')}" aria-label="${T('Naam voor dit apparaat')}">
            <span>${T('Laat leeg om de eigen naam van het apparaat te gebruiken.')}</span></div>
            <span class="bt-ask"><button type="button" class="btn primary" data-bt-save="${esc(d.address)}">${T('Bewaar')}</button> <button type="button" class="btn" data-bt-cancel>${T('Annuleer')}</button></span></div>`;
        const ble = d.addrType === 0 || d.addrType === 1 || d.addrType === 2 || d.addrType === 3;
        const radio = (d.addrType === 0x10) ? ' · ' + T('classic') : ble ? ' · ' + T('BLE') : '';
        return `<div class="bt-dev ${state}"><span class="lamp" aria-hidden="true"></span>
            <div class="bt-name"><b>${d.port ? `<span class="bt-port" title="${esc(t('Apparaat {n}: in je koppelingen heet dit bijvoorbeeld “Linker stick · {n}”.', { n: d.port }))}">${d.port}</span>` : ''}${esc(d.name || t('Apparaat zonder naam'))}</b><span>${T(text)}${radio} · <span class="addr">${esc(d.address)}</span></span></div>
            ${S.ext || S.demo ? `<button type="button" class="xbtn" data-bt-edit="${esc(d.address)}">${T('Naam')}</button>` : ''}
            ${d.paired || d.connected ? (ask
                ? `<span class="bt-ask">${T('Zeker weten?')} <button type="button" class="btn danger" data-bt-forget="${esc(d.address)}">${T('Ja, vergeet')}</button> <button type="button" class="btn" data-bt-cancel>${T('Nee')}</button></span>`
                : `<button type="button" class="xbtn" data-bt-ask="${esc(d.address)}">${T('Vergeet')}</button>`) : ''}</div>`;
    }).join('') + `</div>`;
    const askAll = S.btForget === '*';
    $('bt-card').innerHTML = `<h3>${T('Bluetooth-apparaten')}</h3>
        <p class="sub">${T('Deze apparaten zijn aan het bordje gekoppeld. Classic Bluetooth en BLE maken vanzelf weer verbinding. “Koppel een nieuw apparaat” is alleen voor een apparaat dat het bordje nog niet kent.')}</p>
        ${rows}
        <div class="bt-actions"><button type="button" class="btn primary" id="bt-pair">${T('Koppel een nieuw apparaat')}</button>
        ${askAll ? `<span class="bt-ask">${T('Alle apparaten vergeten?')} <button type="button" class="btn danger" id="bt-forget-all">${T('Ja, vergeet alles')}</button> <button type="button" class="btn" data-bt-cancel>${T('Nee')}</button></span>`
            : `<button type="button" class="btn" id="bt-ask-all">${T('Vergeet alle apparaten')}</button>`}</div>
        ${(S.ext && (S.ext.board === 11 || S.ext.board === 12)) ? `<div id="bt-radio" class="bt-radio"></div>` : ''}
        <p class="hint">${T('Koppelen: zet je apparaat in koppelmodus en klik op “Koppel een nieuw apparaat”. Het bordje zoekt dan even naar nieuwe apparaten. De knop op het bordje doet hetzelfde: kort drukken is koppelen, drie seconden vasthouden is alles vergeten.')}</p>`;
    paintRadio();
}

// While the Bluetooth tab is open, ask the board for its list every two seconds.
let btTimer = 0, btLoading = false;
function syncBtPoll() {
    const want = S.connected && S.bt && !!S.ext && S.tab === 'bt' && document.visibilityState === 'visible';
    if (want && !btTimer) { refreshBt(); btTimer = setInterval(refreshBt, 3000); }
    if (!want && btTimer) { clearInterval(btTimer); btTimer = 0; }
}
const DISC_REASON = {
    0x05: 'authenticatie mislukt',
    0x08: 'verbinding verlopen (timeout)',
    0x13: 'de controller verbrak de verbinding',
    0x16: 'het bordje verbrak de verbinding',
    0x22: 'geen antwoord van de controller',
    0x3e: 'verbinding kwam niet tot stand',
};
function paintRadio() {
    const el = $('bt-radio');
    if (!el) return;
    const s = S.radio;
    if (!s) { el.textContent = t('Radio-log laden…'); return; }
    const r = S.radioRate;
    const rate = (n) => r ? String(n) : '…';
    const iv = s.interval ? (s.interval * 1.25).toFixed(2) + ' ms' : '—';
    const why = DISC_REASON[s.discReason] ? t(DISC_REASON[s.discReason]) : '';
    el.textContent = [
        t('Radio, totalen sinds opstarten. De /s is de laatste seconde.'),
        t('binnengekomen {n}/s · samengevoegd {c}/s · wachtrij vol {d}/s', {
            n: rate(r && r.notifies), c: rate(r && r.coalesced), d: rate(r && r.dropped),
        }),
        t('totaal {n} · afgekapt {t} · te vroeg {e} · BLE-links {b}', {
            n: s.notifies, t: s.truncated, e: s.notReady, b: s.bleLinks,
        }),
        t('interval {iv} · latency {lat} · laatste report {id} / {len} bytes', {
            iv, lat: s.latency, id: s.lastId.toString(16).padStart(2, '0'), len: s.lastLen,
        }),
        t('verbroken {n}×, laatste reden 0x{why}', {
            n: s.discCount, why: s.discReason.toString(16).padStart(2, '0') + (why ? ' ' + why : ''),
        }),
    ].join('\n');
}
let radioTimer = 0;
function syncRadio() {
    const want = S.connected && S.ext && (S.ext.board === 11 || S.ext.board === 12) && S.tab === 'bt' && document.visibilityState === 'visible';
    if (want && !radioTimer) { pollRadio(); radioTimer = setInterval(pollRadio, 1000); }
    if (!want && radioTimer) { clearInterval(radioTimer); radioTimer = 0; }
}
async function pollRadio() {
    let s;
    try { s = await Dev.loadBtStats(); } catch (e) { return; }
    if (!s) {
        S.radioMiss = (S.radioMiss || 0) + 1;
        if (S.radioMiss >= 2) {
            const el = $('bt-radio');
            if (el && !S.radio) el.textContent = t('Geen radio-log. Flash de nieuwe Pico-firmware en ververs de pagina (Ctrl+F5).');
        }
        return;
    }
    S.radioMiss = 0;
    const now = Date.now();
    if (S.radioPrev && now > S.radioPrev.at) {
        const dt = (now - S.radioPrev.at) / 1000;
        S.radioRate = {
            notifies: Math.max(0, Math.round((s.notifies - S.radioPrev.notifies) / dt)),
            coalesced: Math.max(0, Math.round((s.coalesced - S.radioPrev.coalesced) / dt)),
            dropped: Math.max(0, Math.round((s.dropped - S.radioPrev.dropped) / dt)),
        };
    }
    S.radioPrev = { notifies: s.notifies, coalesced: s.coalesced, dropped: s.dropped, at: now };
    S.radio = s;
    paintRadio();
}
async function refreshBt() {
    if (btLoading) return;
    btLoading = true;
    try {
        const list = await Dev.loadBtDevices();
        if (list === undefined) return;   // board busy, try again next time
        const was = JSON.stringify(S.btDevices);
        S.btDevices = list || [];
        if (S.tab === 'bt' && !S.btEdit && JSON.stringify(S.btDevices) !== was) renderBt();
    } finally { btLoading = false; }
}
function btAction(promise, ok) {
    S.btForget = null;
    promise.then(() => { if (ok) toast(ok); setTimeout(refreshBt, 500); }).catch(e => toast(String(e.message || e), true));
}
function saveBtName(address) {
    const d = (S.btDevices || []).find(x => x.address === address);
    const input = $('bt-name-input');
    if (!d || !input) return;
    const name = input.value.trim();
    S.btEdit = null;
    if (S.demo) { d.name = name; render(); return; }
    d.name = name || d.name;   // shown right away; the list refresh brings the stored name
    render();
    btAction(Dev.setBtName(d, name), name ? t('Naam bewaard.') : t('Het apparaat krijgt weer zijn eigen naam.'));
}
const DEMO_BT = [
    { name: 'Xbox Adaptive Joystick', address: 'C4:6A:12:9B:30:01', connected: true, paired: true, ready: true, port: 1 },
    { name: 'BT-knop', address: 'E8:11:42:07:AA:5C', connected: false, paired: true, ready: false, port: 2 },
];

function render() {
    const has = !!S.cfg;
    document.querySelectorAll('[data-t]').forEach(el => { el.textContent = t(el.dataset.t); });
    document.querySelectorAll('.ln[data-n]').forEach(el => { el.textContent = t('Laag {n}', { n: el.dataset.n }); });
    document.querySelectorAll('[data-t-label]').forEach(el => { el.setAttribute('aria-label', t(el.dataset.tLabel)); });
    document.querySelectorAll('#lang-pick button').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.langSet === lang)));
    $('welcome').hidden = has;
    if (!has) $('fw-welcome').innerHTML = firmwareHTML();
    $('app').hidden = !has;
    $('status').classList.toggle('on', S.connected);
    $('status-text').textContent = S.connected ? S.deviceName : t(S.demo ? 'Demo zonder bordje' : 'Geen bordje verbonden');
    $('connect').hidden = S.connected;
    $('save').disabled = !has || !S.dirty;
    $('save').textContent = t(S.dirty || !has ? 'Opslaan op bordje' : 'Opgeslagen');
    if (!has) return;
    applyLayerColors();
    document.querySelectorAll('#tabs button').forEach(b => b.setAttribute('aria-selected', String(b.dataset.tab === S.tab)));
    document.querySelector('#tabs [data-tab="bt"]').hidden = !S.bt;
    if (S.tab === 'bt' && !S.bt) S.tab = 'remap';
    for (const t of ['remap', 'led', 'board', 'test', 'bt', 'settings']) $('page-' + t).hidden = t !== S.tab;
    $('sim').hidden = !S.demo;
    if (S.demo) renderSim();
    if (S.tab === 'remap') renderRemap();
    if (S.tab === 'led') renderLed();
    if (S.tab === 'board') renderBoard();
    if (S.tab === 'settings') renderSettings();
    if (S.tab === 'test') renderTest();
    if (S.tab === 'bt') renderBt();
    syncMonitor();
    syncBtPoll();
    syncRadio();
}

let toastTimer = 0;
function toast(text, err = false) {
    const box = $('toast');
    box.textContent = text; box.className = 'toast' + (err ? ' err' : ''); box.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { box.hidden = true; }, err ? 7000 : 3500);
}

// ── device ───────────────────────────────────────────────────────────────────
async function connect() {
    try {
        const info = await Dev.connectDevice();
        S.cfg = M.normalize(await Dev.loadConfig());
        S.ext = await Dev.loadExt();
        applyStickPairs();
        S.connected = true; S.demo = false; S.dirty = false;
        S.deviceName = info.name || 'HID Remapper';
        S.bt = !!info.isBluetoothVariant || isBtBoard();
        S.btDevices = null; S.btForget = null;
        S.selected = null; S.listen = S.pending = S.last = S.listenSwitch = S.listenReset = null;
        S.monitorOn = false;
        render();
    } catch (e) {
        if (e && e.name !== 'NotFoundError') toast(String(e.message || e), true);
    }
}
// The live input stream is only switched on where the page uses it, and off when
// the page is hidden or closed, so the board does no extra work in normal use.
const MONITOR_TABS = ['remap', 'board', 'test'];
function syncMonitor() {
    const want = S.connected && MONITOR_TABS.includes(S.tab) && document.visibilityState === 'visible';
    if (want === !!S.monitorOn) return;
    S.monitorOn = want;
    (want ? Dev.enableMonitor(r => onInput(r.usage, r.value, r.hubPort)) : Dev.disableMonitor()).catch(() => {});
}

// ── Testen tab ───────────────────────────────────────────────────────────────
let testFrame = 0;
function scheduleTest() {
    if (testFrame) return;
    testFrame = requestAnimationFrame(() => { testFrame = 0; renderTest(); });
}
function renderTest() {
    const list = $('test-list');
    if (!list) return;
    if (!S.values.size) {
        list.innerHTML = `<p class="muted test-empty">${esc(t(S.connected || S.demo ? 'Nog niets binnengekregen. Druk op een knop of beweeg een joystick.' : 'Verbind eerst een bordje.'))}</p>`;
        return;
    }
    const now = Date.now(), ctl = device().controls;
    // newest input on top, but each keeps its place once seen: sticks report all the
    // time, so ordering by "last changed" made the rows jump around
    const rows = [...S.values.entries()].reverse().map(([, x]) => {
        const u = x.usage || '';
        const port = x.hubPort || 0;
        const analog = M.isAnalog(u), range = x.max - x.min;
        const on = !analog && x.v !== 0;
        // most sticks report 0-255; for anything else, use the range seen so far
        const byte = x.min >= 0 && x.max <= 255;
        const pct = analog ? (byte ? Math.round(x.v / 255 * 100) : range > 0 ? Math.round((x.v - x.min) / range * 100) : 50) : (x.v ? 100 : 0);
        const targets = [];
        const rowKey = M.srcKey(u, port);
        for (const id in ctl) M.chips(S.cfg, ctl[id]).forEach(c => {
            if (!coversStick(c.source, rowKey, true)) return;
            targets.push({ l: c.layer, name: tKey(ctl[id].name) });
        });
        const meter = analog
            ? `<span class="mwrap"><span class="meter"><i style="left:${pct}%"></i></span><span class="num">${x.v}</span></span>`
            : `<span class="state${on ? ' on' : ''}">${esc(t(on ? 'ingedrukt' : 'los'))}</span>`;
        const label = sourceName(rowKey);
        return `<div class="test-row${on ? ' on' : ''}${now - x.t > 5000 ? ' stale' : ''}"><span class="tname">${esc(label)}</span>${meter}` +
            `<span class="arrow">→</span><span class="chips">${targets.length ? targets.map(x => chip(x.l, x.name)).join('') : `<span class="muted">${esc(t('Niet toegewezen'))}</span>`}</span></div>`;
    });
    list.innerHTML = rows.join('');
}

let previewTimer = 0;
function previewLed() {
    if (!S.connected) return;
    clearTimeout(previewTimer);
    previewTimer = setTimeout(() => Dev.previewLed(S.ext.led).catch(() => {}), 60);
}
async function save() {
    if (S.demo) { S.dirty = false; toast(t('Demo: er is geen bordje om op te slaan.')); render(); return; }
    $('save').disabled = true; $('save').textContent = t('Bezig…');
    try {
        await Dev.saveConfig(S.cfg, S.ext);
        S.dirty = false; S.last = null;
        toast(t('Opgeslagen op het bordje.'));
    } catch (e) {
        toast(t('Opslaan is niet gelukt: {why}', { why: e.message || e }), true);
    }
    render();
}
function startDemo() {
    S.cfg = M.normalize(Dev.makeDefaultConfig());
    S.cfg.our_descriptor_number = 5;
    S.ext = {
        version: 1, board: 1, nlayers: 4, onboardLedPin: 16, maxStripLeds: 64, activeStripPin: null,
        boardPins: [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 26, 27, 28, 29],
        usablePins: [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 26, 27, 28, 29],
        led: { brightness: 64, stripPin: null, stripCount: 0, stripOrder: 0, colors: ['#0000ff', '#00ff00', '#ff0000', '#ffff00'] },
        pinNames: { 2: 'Input Jack 1', 3: 'Input Jack 2', 4: 'Input Jack 3' },
    };
    S.demo = true; S.connected = false; S.dirty = false;
    // "#bt" in the address shows the demo as the Bluetooth version
    S.bt = location.hash === '#bt';
    if (S.bt) Object.assign(S.ext, { board: 8, onboardLedPin: null, maxStripLeds: 0, boardPins: [1, 2, 3, 4, 5, 8, 9, 10], usablePins: [1, 2, 3, 4, 5, 8, 9, 10], pinNames: { 1: 'Jack links' }, analogCapable: [1, 2, 3, 4, 5], analogPins: [2, 3] });
    applyStickPairs();
    S.btDevices = S.bt ? DEMO_BT.map(d => ({ ...d })) : null; S.btForget = null;
    const sims = [['0xfff40002', 0], ['0xfff40003', 0], ['0xfff40004', 0], ['0x00090001', 0], ['0xfff90003', 0], ['0x00010030', 1], ['0x00010032', 1]];
    S.sims = sims;
    sims.filter(s => s[1]).forEach(([u]) => onInput(u, 128));
    render();
}
function renderSim() {
    $('sim').innerHTML = `<span class="lbl">${esc(t('Demo: druk op je hardware'))}</span>` +
        S.sims.map(([u, a]) => `<button type="button" data-sim="${u}" data-analog="${a}">${esc(sourceName(u, true))}</button>`).join('');
}

// ── events ───────────────────────────────────────────────────────────────────
function onClick(e) {
    const tg = e.target, q = sel => tg.closest(sel);
    let el;
    if ((el = q('[data-lang-set]'))) { pickLang(el.dataset.langSet); return; }
    if ((el = q('[data-theme-set]'))) {
        document.documentElement.dataset.theme = el.dataset.themeSet;
        try { localStorage.setItem('techremap-theme', el.dataset.themeSet); } catch (_) {}
        showTheme();
        if (S.cfg) render();
        return;
    }
    if (q('#connect') || q('#connect2')) { connect(); return; }
    if (q('#demo')) { startDemo(); return; }
    if (q('#save')) { save(); return; }
    if (!S.cfg) return;
    if ((el = q('#tabs button'))) { S.tab = el.dataset.tab; S.listen = S.pending = S.listenSwitch = null; }
    else if ((el = q('[data-sim]'))) {
        const u = el.dataset.sim, analog = el.dataset.analog === '1';
        onInput(u, analog ? 255 : 1);
        setTimeout(() => onInput(u, analog ? 128 : 0), 250);
        return;
    }
    else if ((el = q('[data-listen]'))) { S.listen = { id: S.selected, layer: Number(el.dataset.listen) }; S.pending = S.last = S.listenSwitch = null; }
    else if ((el = q('[data-add]'))) { S.listen = { id: S.selected, layer: Number(el.dataset.add), add: true }; S.pending = S.last = S.listenSwitch = null; }
    else if ((el = q('[data-remove]'))) {
        const c = device().controls[S.selected], [l, src] = el.dataset.remove.split('~');
        change(t('{source} bedient {control} niet meer op laag {n}.', { source: sourceName(src, stickLike(c)), control: tKey(c.name), n: layerNo(Number(l)) }),
            () => M.removeSource(S.cfg, c, Number(l), src));
    }
    else if ((el = q('[data-clear]'))) {
        const c = device().controls[S.selected], l = Number(el.dataset.clear);
        change(t('{control} doet niets meer op laag {n}.', { control: tKey(c.name), n: layerNo(l) }), () => M.clear(S.cfg, c, l));
    }
    else if ((el = q('[data-inherit]'))) {
        const c = device().controls[S.selected], l = Number(el.dataset.inherit);
        change(t('{control} volgt op laag {n} weer laag 1.', { control: tKey(c.name), n: layerNo(l) }), () => M.inherit(S.cfg, c, l));
    }
    else if (q('[data-cancel]')) { S.listen = S.pending = S.listenSwitch = S.listenReset = null; }
    else if (q('[data-hold-reset]')) { S.listenReset = S.listenReset ? null : S.selected; S.listen = S.pending = S.listenSwitch = null; }
    else if (q('[data-hold-noreset]')) { M.setHold(S.cfg, device().controls[S.selected], true, { reset: null }); S.dirty = true; S.last = null; S.listenReset = null; }
    else if (q('[data-undo]')) { undo(); S.dirty = true; }
    else if ((el = q('[data-unswitch]'))) {
        const s = M.switches(S.cfg)[Number(el.dataset.unswitch)];
        if (s) change(t('Laagknop verwijderd.'), () => M.removeSwitch(S.cfg, s.mapping));
    }
    else if (q('#sw-add')) {
        if (S.listenSwitch) S.listenSwitch = null;
        else {
            const from = Number($('sw-from').value), to = Number($('sw-to').value), type = $('sw-type').value;
            if (from === to) { toast(t('Kies twee verschillende lagen.'), true); return; }
            if (type === 'hold' && to === 0) { toast(t('Laag 1 is de basis; “zolang ingedrukt” werkt alleen naar laag 2, 3 of 4.'), true); return; }
            S.listenSwitch = { type, from, to }; S.listen = S.pending = S.last = null;
        }
    }
    else if ((el = q('#layers button'))) { S.shown = Number(el.dataset.layer); }
    else if (q('#wipe')) {
        change(null, () => { S.cfg.mappings = S.cfg.mappings.filter(m => (parseInt(m.target_usage, 16) >>> 16) >= 0xfff0); });
        S.offerWipe = false;
    }
    else if (q('#keep')) { S.offerWipe = false; }
    else if (q('#test-clear')) { S.values.clear(); }
    else if (q('#bt-pair')) {
        if (S.demo) { toast(t('Het bordje zoekt nu naar nieuwe apparaten. Zet je apparaat in koppelmodus.')); return; }
        btAction(Dev.pairNewBtDevice(), t('Het bordje zoekt nu naar nieuwe apparaten. Zet je apparaat in koppelmodus.'));
    }
    else if ((el = q('[data-bt-ask]'))) { S.btForget = el.dataset.btAsk; }
    else if (q('#bt-ask-all')) { S.btForget = '*'; }
    else if (q('[data-bt-cancel]')) { S.btForget = null; S.btEdit = null; }
    else if ((el = q('[data-bt-edit]'))) {
        S.btEdit = el.dataset.btEdit; S.btForget = null;
        render();
        const input = $('bt-name-input'); if (input) { input.focus(); input.select(); }
        return;
    }
    else if ((el = q('[data-bt-save]'))) { saveBtName(el.dataset.btSave); return; }
    else if ((el = q('[data-bt-forget]'))) {
        const d = (S.btDevices || []).find(x => x.address === el.dataset.btForget);
        if (S.demo) { S.btDevices = S.btDevices.filter(x => x !== d); S.btForget = null; }
        else if (d) btAction(Dev.forgetBtDevice(d), t('{name} is vergeten.', { name: d.name || d.address }));
    }
    else if (q('#bt-forget-all')) {
        if (S.demo) { S.btDevices = []; S.btForget = null; }
        else btAction(Dev.forgetAllBtDevices(), t('Alle apparaten zijn vergeten.'));
    }
    else if (q('#flash-b')) {
        Dev.flashBSide().then(() => toast(t('De tweede chip wordt nu bijgewerkt. Wacht ongeveer tien seconden voordat je verder gaat.')))
            .catch(e => toast(String(e.message || e), true));
        return;
    }
    else if (q('#flash')) { S.flashAsk = true; }
    else if (q('#flash-no')) { S.flashAsk = false; }
    else if (q('#flash-go')) {
        S.flashAsk = false; S.flashing = true;
        Dev.rebootToBootloader().catch(e => { S.flashing = false; toast(String(e.message || e), true); });
        return;
    }
    else if (q('#export')) { exportFile(); return; }
    else if (q('#import')) { $('import-file').click(); return; }
    else if ((el = q('#page-remap [data-id]'))) {
        const id = el.dataset.id;
        S.listen = null;
        if (S.pending) {
            // pressing first and clicking a control that already has an input adds to it, so nothing is lost
            const src = S.pending, layer = Math.max(S.shown, 0), port = S.pendingPort || 0;
            S.pending = null; S.pendingPort = 0;
            doAssign(id, layer, src, M.layerState(S.cfg, device().controls[id], layer).state === 'set', port);
        }
        else S.selected = id;
    }
    else return;
    render();
}
function onInputEvent(e) {
    const tg = e.target;
    if (!S.cfg) return;
    const touched = () => { S.dirty = true; $('save').disabled = false; $('save').textContent = t('Opslaan op bordje'); };
    if (tg.id === 'speed') { M.setSpeed(S.cfg, device().controls[S.selected], Number(tg.value)); $('speed-val').textContent = scalingText(Number(tg.value)); touched(); return; }
    if (tg.id === 'adc-gain') { M.setAdcTuning(S.cfg, device().controls[S.selected], { gain: Number(tg.value) }); $('adc-gain-val').textContent = (tg.value / 100).toLocaleString(lang) + '×'; touched(); return; }
    if (tg.id === 'adc-dz') { M.setAdcTuning(S.cfg, device().controls[S.selected], { dz: Number(tg.value) * 1000 }); $('adc-dz-val').textContent = tg.value; touched(); return; }
    if (tg.dataset.hold !== undefined) {
        const control = device().controls[S.selected];
        if (!M.setHold(S.cfg, control, tg.checked)) { toast(t(REASONS['no-slot']), true); tg.checked = false; return; }
        S.listenReset = null; S.last = null; touched(); renderDetail(control); return;
    }
    if (tg.id === 'hold-gain') { const g = Number(tg.value) * 100; M.setHold(S.cfg, device().controls[S.selected], true, { gain: g }); $('hold-gain-val').textContent = scalingText(g); touched(); return; }
    if (tg.id === 'hold-dz') { const d = Number(tg.value) * 1000; M.setHold(S.cfg, device().controls[S.selected], true, { dz: d }); $('hold-dz-val').textContent = Math.round(d / 1270) + '%'; touched(); return; }
    if (tg.dataset.invert !== undefined) { M.setInverted(S.cfg, device().controls[S.selected], Number(tg.dataset.invert), tg.checked); touched(); return; }
    if (tg.id === 'deadzone') { M.setDeadzone(S.cfg, device().controls[S.selected], Number(tg.value) * 1280); $('deadzone-val').textContent = tg.value + '%'; touched(); return; }
    if (tg.dataset.color !== undefined) { S.ext.led.colors[Number(tg.dataset.color)] = tg.value; }
    else if (tg.id === 'bright') { S.ext.led.brightness = Number(tg.value); $('bright-val').textContent = Math.round(tg.value / 2.55) + '%'; }
    else if (tg.dataset.pinname !== undefined) { const p = Number(tg.dataset.pinname); tg.value ? S.ext.pinNames[p] = tg.value : delete S.ext.pinNames[p]; touched(); return; }
    else return;
    touched();
    applyLayerColors();
    previewLed();
}
function onCenterClick(e) {
    const b = e.target.closest && e.target.closest('[data-center]');
    if (!b || !S.cfg) return;
    const control = device().controls[S.selected], raw = {};
    for (const ax of M.adcAxes(S.cfg, control)) { const v = S.values.get(ax); if (v && Date.now() - v.t < 3000) raw[ax] = v.v; }
    // the monitor only reports changes, so a perfectly still axis may be missing: fall back to its last value
    for (const ax of M.adcAxes(S.cfg, control)) if (!(ax in raw)) { const v = S.values.get(ax); if (v) raw[ax] = v.v; }
    const n = M.setAdcNeutral(S.cfg, control, raw);
    if (!n) { toast(t('Nog geen waarde ontvangen. Beweeg de stick even en probeer het opnieuw.'), true); return; }
    S.dirty = true; $('save').disabled = false; $('save').textContent = t('Opslaan op bordje');
    toast(t('Midden ingesteld op {v}. Sla op op het bordje.', { v: Object.entries(raw).map(([u, v]) => sourceName(u) + ' ' + Math.round(v)).join(' · ') }));
    renderDetail(control);
}
function onChange(e) {
    const tg = e.target;
    if (!S.cfg) return;
    if (tg.id === 'devtype') {
        S.cfg.our_descriptor_number = Number(tg.value); S.selected = null;
        // usage codes mean different things on different devices, so old assignments rarely make sense
        S.offerWipe = S.cfg.mappings.some(m => (parseInt(m.target_usage, 16) >>> 16) < 0xfff0);
        S.devChanged = true;
    }
    else if (tg.id === 'pass') { S.cfg.unmapped_passthrough_layers = tg.checked ? [0, 1, 2, 3] : []; }
    else if (tg.dataset.pinmode !== undefined) {
        const p = Number(tg.dataset.pinmode), set = new Set(S.ext.analogPins || []);
        tg.value === 'analog' ? set.add(p) : set.delete(p);
        S.ext.analogPins = [...set].sort((a, b) => a - b);
        applyStickPairs();
        if (!S.demo) Dev.previewAnalog(S.ext).catch(() => {});
    }
    else if (tg.id === 'strip-pin') { S.ext.led.stripPin = tg.value === '' ? null : Number(tg.value); }
    else if (tg.id === 'strip-count') { S.ext.led.stripCount = Math.max(0, Math.min(S.ext.maxStripLeds, Number(tg.value) || 0)); previewLed(); }
    else if (tg.id === 'strip-order') { S.ext.led.stripOrder = Number(tg.value); previewLed(); }
    else if (tg.id === 'lang') { pickLang(tg.value); return; }
    else if (tg.id === 'import-file') { importFile(tg.files[0]); tg.value = ''; return; }
    else return;
    S.dirty = true;
    render();
}
function exportFile() {
    const data = JSON.stringify({ ...S.cfg, techremap: S.ext ? { led: S.ext.led, pinNames: S.ext.pinNames, analogPins: S.ext.analogPins || [] } : undefined }, null, 2);
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([data], { type: 'application/json' }));
    a.download = 'techremap-config.json';
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
async function importFile(file) {
    if (!file) return;
    try {
        const parsed = Dev.importConfigJSON(await file.text());
        const extra = parsed.techremap; delete parsed.techremap;
        S.cfg = M.normalize({ ...Dev.makeDefaultConfig(), ...parsed });
        if (extra && S.ext) { Object.assign(S.ext.led, extra.led || {}); S.ext.pinNames = extra.pinNames || {}; previewLed();
            if ((S.ext.analogCapable || []).length) { S.ext.analogPins = (extra.analogPins || []).filter(p => S.ext.analogCapable.includes(p)); applyStickPairs(); if (!S.demo) Dev.previewAnalog(S.ext).catch(() => {}); } }
        S.dirty = true; S.selected = null; S.last = null;
        toast(t('Bestand geladen. Klik op “Opslaan op bordje” om het te bewaren.'));
    } catch (e) {
        toast(t('Dit bestand kan ik niet lezen: {why}', { why: e.message || e }), true);
    }
    render();
}
function pickLang(l) {
    setLang(l);
    try { localStorage.setItem('techremap-lang', l); } catch (_) {}
    S.last = null;   // its text was written in the other language
    $('toast').hidden = true;
    render();
}
function showTheme() {
    const cur = document.documentElement.dataset.theme || (matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark');
    document.querySelectorAll('#themes button').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.themeSet === cur)));
}

export function init() {
    try { const th = localStorage.getItem('techremap-theme'); if (th) document.documentElement.dataset.theme = th; } catch (_) {}
    let l = (navigator.language || 'nl').toLowerCase().startsWith('nl') ? 'nl' : 'en';
    try { l = localStorage.getItem('techremap-lang') || l; } catch (_) {}
    setLang(l);
    showTheme();
    if (!('hid' in navigator)) { $('nohid').hidden = false; $('connect').disabled = true; $('connect2').disabled = true; }
    document.addEventListener('click', onClick);
    document.addEventListener('click', onCenterClick);
    document.addEventListener('input', onInputEvent);
    document.addEventListener('change', onChange);
    document.addEventListener('keydown', e => {
        if (e.target && e.target.id === 'bt-name-input') {
            if (e.key === 'Enter') { e.preventDefault(); saveBtName(S.btEdit); }
            if (e.key === 'Escape') { S.btEdit = null; render(); }
            return;
        }
        if ((e.key === 'Enter' || e.key === ' ') && e.target.matches && e.target.matches('.pad-hit')) { e.preventDefault(); e.target.dispatchEvent(new MouseEvent('click', { bubbles: true })); }
    });
    document.addEventListener('visibilitychange', () => { syncMonitor(); syncBtPoll(); syncRadio(); });
    window.addEventListener('pagehide', () => { if (S.monitorOn) Dev.disableMonitor().catch(() => {}); });
    window.addEventListener('beforeunload', e => { if (S.dirty && S.connected) { e.preventDefault(); e.returnValue = ''; } });
    Dev.onHIDDisconnect(() => {
        S.connected = false; S.cfg = null; S.ext = null; S.dirty = false; S.monitorOn = false; S.values.clear();
        S.bt = false; S.btDevices = null;
        if (S.flashing) {
            // the board went into update mode on purpose: show the downloads straight away
            S.flashing = false;
            toast(t('Het bordje is nu een USB-schijf. Sleep het firmwarebestand erop.'));
            setTimeout(() => { const d = document.querySelector('.fw-welcome'); if (d) d.open = true; }, 0);
        } else toast(t('Het bordje is losgekoppeld.'));
        render();
    });
    render();
}
