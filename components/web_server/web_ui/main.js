/* Ghost Relay web page: one page, polled every second. */
'use strict';

const $ = (id) => document.getElementById(id);
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const MODE_NAMES = { 0: 'Off', 2: 'DMX input', 4: 'RDM responder' };
const LOSS_NAMES = { off: 'Switch off', stay: 'Stay as it is', on: 'Switch on' };
const WHY_TEXT = { 'no data': 'no data', data: 'DMX', loss: 'DMX lost', test: 'test', 'all off': 'all off' };

let cfg = null;        // GET /api/config
let info = null;       // GET /api/system/info
let outs = null;       // GET /api/outputs
let editing = false;   // a field has focus: don't redraw over it
let toastTimer = 0;

function toast(msg, error) {
    const t = $('toast');
    t.textContent = msg;
    t.className = 'show' + (error ? ' error' : '');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { t.className = ''; }, error ? 5000 : 2500);
}

async function api(url, opts = {}) {
    const r = await fetch(url, {
        cache: 'no-store',
        ...opts,
        headers: { 'Content-Type': 'application/json', 'X-Requested-With': 'XMLHttpRequest', ...(opts.headers || {}) },
    });
    if (r.status === 401) {
        window.location.reload();   // the browser asks for the password again
        throw new Error('Sign-in required');
    }
    const body = await r.json().catch(() => ({}));
    if (r.status === 403 && body.error === 'setup_required') {
        showSetup();
        throw new Error('Setup required');
    }
    if (!r.ok) throw new Error(body.message || body.error || `HTTP ${r.status}`);
    return body;
}
const post = (url, body) => api(url, { method: 'POST', body: body === undefined ? undefined : JSON.stringify(body) });

async function save(doc, what) {
    try {
        await post('/api/config', doc);
        cfg = await api('/api/config');
        toast(`${what} saved`);
        drawConfig(true);
        return true;
    } catch (e) {
        toast(e.message, true);
        return false;
    }
}

const num = (id) => parseInt($(id).value, 10);

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

function portAddress(a) {
    return `Net ${(a >> 8) & 0x7f}, Sub-Net ${(a >> 4) & 0xf}, Universe ${a & 0xf} (${(a >> 8) & 0x7f}:${(a >> 4) & 0xf}:${a & 0xf})`;
}

function footprint() {
    return outs ? outs.footprint : (cfg ? cfg.outputs.count : 0);
}

function drawAddressHints() {
    const a = num('artnet');
    $('artnetHint').textContent = Number.isFinite(a) && a >= 0 && a <= 32767 ? portAddress(a) : '0 to 32767';
    const s = num('start'), fp = footprint();
    const custom = cfg && cfg.outputs.patch.mode === 'custom';
    $('start').disabled = custom;
    if (custom) {
        $('startHint').textContent = 'Each relay has its own address (switching settings)';
    } else if (Number.isFinite(s) && fp) {
        const last = s + fp - 1;
        $('startHint').textContent = last > 512 ? `Too high: ${fp} relays need ${s}-${last}` : `Relays use addresses ${s}-${last}`;
    } else {
        $('startHint').textContent = '';
    }
}

function drawConfig(force) {
    if (!cfg || (editing && !force)) return;
    const u = cfg.outputs.universe, p = cfg.outputs.patch;
    $('nodeName').textContent = cfg.node_info.short_name || 'Ghost Relay';
    $('artnet').value = u.artnet;
    $('sacn').value = u.sacn;
    $('start').value = p.start;
    $('from').value = u.from;
    $('proto').value = String(u.protocol_mode === 2 || u.protocol_mode === 3 ? 4 : u.protocol_mode);
    $('surge').value = cfg.outputs.surge_ms;
    $('merge').value = String(u.merge_mode);
    $('prec').value = u.precedence;
    $('timeout').value = cfg.merge.timeout_seconds;
    $('patchMode').value = p.mode;
    drawAddressHints();

    // relay names (rows are built by drawOutputs)
    cfg.outputs.channels.forEach((c, i) => {
        const el = $(`name${i}`);
        if (el) el.value = c.name;
    });

    // switching table
    const custom = p.mode === 'custom';
    document.querySelectorAll('.customCol').forEach((el) => { el.hidden = !custom; });
    $('switchRows').innerHTML = cfg.outputs.channels.map((c, i) => `<tr>
        <td>${i + 1}</td>
        <td><input type="number" min="1" max="255" id="on${i}" value="${c.on_level}"></td>
        <td><input type="number" min="0" max="254" id="off${i}" value="${c.off_level}"></td>
        <td><input type="number" min="0" max="60000" id="min${i}" value="${c.min_ms}"></td>
        <td><select id="loss${i}">${Object.entries(LOSS_NAMES).map(([k, v]) =>
            `<option value="${k}"${c.loss === k ? ' selected' : ''}>${v}</option>`).join('')}</select></td>
        <td class="customCol"${custom ? '' : ' hidden'}><input type="number" min="0" max="512" id="addr${i}" value="${p.custom[i] || 0}"></td>
    </tr>`).join('');

    // DMX port(s)
    const modes = (info && info.port_modes) || [];
    let rows = '';
    for (let n = 1; n <= ((info && info.ports) || 0); n++) {
        const pc = cfg[`port${n}`] || { mode: 0 };
        const allowed = modes[n - 1] || 0x15;
        const opts = [0, 2, 4].filter((m) => allowed & (1 << m))
            .map((m) => `<option value="${m}"${pc.mode === m ? ' selected' : ''}>${MODE_NAMES[m]}</option>`).join('');
        rows += `<div class="grid"><label>Port ${n}<select id="pmode${n}">${opts}</select></label>
                 <label>Wired DMX<span id="psig${n}" class="hint">-</span></label></div>`;
    }
    $('portRows').innerHTML = rows;

    // network
    const net = cfg.network;
    $('netMode').value = String(net.mode);
    $('shortName').value = cfg.node_info.short_name;
    $('apSsid').value = net.ap_ssid;
    $('apChannel').value = net.ap_channel;
    $('apAlways').checked = net.ap_always;
    $('apCaptive').checked = net.ap_captive;
    $('ipProg').checked = cfg.node_info.allow_ip_prog;
    $('ledBright').value = cfg.node_info.led_brightness;
    drawLedPct();
    if ('eth_static_ip' in net) {
        $('ethStatic').checked = net.eth_use_static_ip;
        $('ethIp').value = net.eth_static_ip;
        $('ethMask').value = net.eth_netmask;
        $('ethGw').value = net.eth_gateway;
    }
    drawWifiList();
}

function drawWifiList() {
    const list = cfg.network.wifi_profiles || [];
    $('wifiList').innerHTML = list.length ? `<table>${list.map((w, i) => `<tr>
        <td>${esc(w.ssid)}</td><td class="num">${w.has_password ? 'password saved' : 'open'}${w.use_static_ip ? ', fixed ' + esc(w.static_ip) : ''}</td>
        <td class="btns"><button type="button" data-join="${i}">Connect now</button>
        <button type="button" class="danger" data-del="${i}">Remove</button></td></tr>`).join('')}</table>`
        : '<p class="hint">No Wi-Fi network saved: the unit runs its own access point.</p>';
}

function drawOutputs() {
    if (!outs) return;
    const chip = $('dataChip');
    const state = outs.update_hold ? 'update' : outs.data;
    chip.className = 'chip' + (state === 'live' ? ' live' : state === 'lost' ? ' lost' : '');
    chip.textContent = state === 'update' ? 'Updating' : state === 'live' ? 'DMX live' : state === 'lost' ? 'DMX lost' : 'No DMX';
    $('outputsProblem').hidden = outs.ok;
    $('outputsProblem').textContent = outs.ok ? '' : `Outputs off: ${outs.problem || 'driver problem'}`;
    $('allOffRelease').hidden = !outs.all_off;

    const tbody = $('relayRows');
    if (tbody.children.length !== outs.channels.length) {
        tbody.innerHTML = outs.channels.map((c, i) => `<tr>
            <td>${i + 1}</td>
            <td><input type="text" id="name${i}" maxlength="23" placeholder="Relay ${i + 1}"></td>
            <td class="num" id="addrCell${i}"></td>
            <td class="num" id="lvl${i}"></td>
            <td><span class="state" id="st${i}">OFF</span> <span class="why" id="why${i}"></span></td>
            <td class="btns"><button type="button" data-test="${i}" data-v="1">On</button>
                <button type="button" data-test="${i}" data-v="0">Off</button>
                <button type="button" data-test="${i}" data-v="-1" id="rel${i}" hidden>Release</button></td>
        </tr>`).join('');
        if (cfg) cfg.outputs.channels.forEach((c, i) => { $(`name${i}`).value = c.name; });
    }
    outs.channels.forEach((c, i) => {
        $(`addrCell${i}`).textContent = c.address || 'not patched';
        $(`lvl${i}`).textContent = c.level === undefined ? '-' : c.level;
        const on = c.value > 0;
        const st = $(`st${i}`);
        st.className = 'state' + (on ? ' on' : '');
        st.textContent = on ? 'ON' : 'OFF';
        const why = $(`why${i}`);
        why.textContent = (WHY_TEXT[c.why] || c.why) + (c.why === 'test' ? ` ${Math.ceil(c.test_left_ms / 1000)} s` : '') +
                          (c.target !== c.value ? ' (waiting)' : '');
        why.className = 'why' + (c.why === 'test' ? ' test' : c.why === 'all off' ? ' alloff' : '');
        $(`rel${i}`).hidden = c.why !== 'test';
    });
}

function drawNotices() {
    const n = [];
    if (info && info.safe_mode) n.push(`<div class="notice bad">${esc(info.safe_mode)} <button type="button" id="leaveSafe">Start normally</button></div>`);
    if (info && info.settings_notice) n.push(`<div class="notice">${esc(info.settings_notice)} <button type="button" id="clearNotice">OK</button></div>`);
    $('notices').innerHTML = n.join('');
}

function drawInfo() {
    if (!info) return;
    $('nodeSub').textContent = `${info.board} · firmware ${info.firmware_version}`;
    $('sacnBox').hidden = $('protoBox').hidden = !(info.features && info.features.sacn);
    $('ethBox').hidden = !(info.features && info.features.ethernet);
    document.querySelectorAll('#netMode .eth').forEach((o) => { o.hidden = !(info.features && info.features.ethernet); });
    $('portBox').hidden = !info.ports;
    const up = info.uptime_sec || 0;
    $('sysInfo').textContent = `${info.board} (${info.chip || 'ESP32'}), firmware ${info.firmware_version} built ${info.build_date}, ` +
        `running from ${info.partition}, up ${Math.floor(up / 3600)} h ${Math.floor(up / 60) % 60} min, free memory ${Math.round(info.free_heap / 1024)} kB.`;
    drawNotices();
}

async function poll() {
    try {
        outs = await api('/api/outputs');
        drawOutputs();
    } catch (_) { /* shown next time */ }
    try {
        const ports = await api('/api/ports/status');
        ports.forEach((p) => {
            const el = $(`psig${p.port}`);
            if (el) el.textContent = !p.active ? 'port off' : p.signal ? `signal, ${p.slots} slots` : 'no signal';
        });
    } catch (_) { /* shown next time */ }
}

async function pollSlow() {
    try {
        const n = await api('/api/network/status');
        $('netNow').textContent = `Now: ${n.primary === 'none' ? 'not connected' : n.primary}` +
            (n.ip_address ? `, ${n.ip_address}` : '') + (n.hostname ? `, http://${n.hostname}.local/` : '');
    } catch (_) { /* shown next time */ }
    try {
        info = await api('/api/system/info');
        drawInfo();
    } catch (_) { /* shown next time */ }
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

async function saveAddress() {
    const u = { artnet: num('artnet'), from: $('from').value };
    if (!$('sacnBox').hidden) { u.sacn = num('sacn'); u.protocol_mode = num('proto'); }
    if (!(u.artnet >= 0 && u.artnet <= 32767)) return toast('Art-Net universe: 0 to 32767', true);
    if (u.sacn !== undefined && !(u.sacn >= 1 && u.sacn <= 63999)) return toast('sACN universe: 1 to 63999', true);
    const doc = { outputs: { universe: u } };
    if (cfg.outputs.patch.mode !== 'custom') {
        const s = num('start');
        if (!(s >= 1 && s + footprint() - 1 <= 512)) return toast(`Start address: 1 to ${513 - footprint()}`, true);
        doc.outputs.patch = { start: s };
    }
    await save(doc, 'Address');
}

async function saveNames() {
    const channels = cfg.outputs.channels.map((c, i) => ({ name: $(`name${i}`).value.trim() }));
    await save({ outputs: { channels } }, 'Names');
}

async function saveSwitching() {
    const channels = cfg.outputs.channels.map((c, i) => ({
        on_level: num(`on${i}`), off_level: num(`off${i}`), min_ms: num(`min${i}`), loss: $(`loss${i}`).value,
    }));
    for (let i = 0; i < channels.length; i++) {
        const c = channels[i];
        if (!(c.on_level > c.off_level)) return toast(`Relay ${i + 1}: "On at" must be above "Off at"`, true);
    }
    const patch = { mode: $('patchMode').value };
    if (patch.mode === 'custom') patch.custom = cfg.outputs.channels.map((c, i) => num(`addr${i}`) || 0);
    await save({
        outputs: {
            surge_ms: num('surge'), channels, patch,
            universe: { merge_mode: num('merge'), precedence: $('prec').value },
        },
        merge: { timeout_seconds: num('timeout') },
    }, 'Switching settings');
}

async function savePorts() {
    const doc = {};
    for (let n = 1; n <= info.ports; n++) doc[`port${n}`] = { mode: num(`pmode${n}`) };
    await save(doc, 'DMX port');
}

function drawLedPct() {
    const v = num('ledBright');
    $('ledPct').textContent = v === 0 ? '(off)' : `(${v} %)`;
}

function netDoc() {
    const network = {
        mode: num('netMode'), ap_ssid: $('apSsid').value.trim(), ap_channel: num('apChannel'),
        ap_always: $('apAlways').checked, ap_captive: $('apCaptive').checked,
    };
    if ($('apPass').value) network.ap_password = $('apPass').value;
    if (!$('ethBox').hidden) {
        Object.assign(network, { eth_use_static_ip: $('ethStatic').checked, eth_static_ip: $('ethIp').value.trim(),
                                 eth_netmask: $('ethMask').value.trim(), eth_gateway: $('ethGw').value.trim() });
    }
    return { network, node_info: { short_name: $('shortName').value.trim(), allow_ip_prog: $('ipProg').checked } };
}

/* Wi-Fi profiles go as a whole list; one without "password" keeps the saved one */
function profilesDoc(list) {
    return list.map((w) => {
        const o = { ssid: w.ssid, priority: w.priority || 0, use_static_ip: !!w.use_static_ip,
                    static_ip: w.static_ip || '', gateway: w.gateway || '', netmask: w.netmask || '' };
        if (w.password !== undefined) o.password = w.password;
        return o;
    });
}

async function wifiAdd() {
    const ssid = $('wifiSsid').value.trim();
    if (!ssid) return toast('Type or pick a network name', true);
    const list = (cfg.network.wifi_profiles || []).filter((w) => w.ssid !== ssid);
    const entry = { ssid };
    if ($('wifiPass').value || !(cfg.network.wifi_profiles || []).some((w) => w.ssid === ssid)) entry.password = $('wifiPass').value;
    list.unshift(entry);
    if (list.length > 5) return toast('At most 5 Wi-Fi networks', true);
    if (await save({ network: { wifi_profiles: profilesDoc(list) } }, 'Wi-Fi network')) {
        $('wifiSsid').value = $('wifiPass').value = '';
        $('scanList').innerHTML = '';
        try { await post('/api/network/wifi/connect', { ssid }); toast(`Connecting to ${ssid}…`); } catch (_) { /* saved anyway */ }
    }
}

async function wifiScan() {
    const box = $('scanList');
    box.innerHTML = '<p class="hint">Scanning…</p>';
    try {
        const nets = (await api('/api/network/wifi-scan')).filter((n) => n.ssid).sort((a, b) => b.rssi - a.rssi);
        box.innerHTML = nets.length ? nets.map((n) => {
            const bad = n.enterprise ? 'enterprise (not supported)' : n.wep ? 'WEP (not supported)' : '';
            return `<button type="button" data-ssid="${esc(n.ssid)}"${bad ? ' disabled' : ''}><span>${esc(n.ssid)}</span>
                    <span class="hint">${bad || (n.secure ? '' : 'open ')}${n.saved ? 'saved ' : ''}${n.rssi} dBm</span></button>`;
        }).join('') : '<p class="hint">No 2.4 GHz networks found. You can still type the name.</p>';
    } catch (e) {
        box.innerHTML = `<p class="hint">Scan failed: ${esc(e.message)}</p>`;
    }
}

async function waitForRestart(title, text, delay = 4000) {
    $('busy').hidden = false;
    $('busyTitle').textContent = title;
    $('busyText').textContent = text;
    await sleep(delay);
    const t0 = Date.now();
    for (;;) {
        try {
            const r = await fetch('/api/auth/status', { cache: 'no-store' });
            if (r.ok) { window.location.reload(); return; }
        } catch (_) { /* still down */ }
        if (Date.now() - t0 > 60000) {
            $('busyText').textContent = 'The unit has not come back here yet. If its address changed, connect to it again and reload this page.';
        }
        await sleep(1500);
    }
}

function uploadFirmware() {
    const file = $('fwFile').files[0];
    if (!file) return toast('Choose the firmware file first', true);
    if (!file.name.endsWith('.bin')) return toast('Choose a .bin file', true);
    if (/factory|full|merged/i.test(file.name)) return toast('That looks like a full image for USB flashing: use the -ota.bin file', true);
    if (!confirm(`Install ${file.name}? The relays switch off and the unit restarts.`)) return;
    $('busy').hidden = false;
    $('busyTitle').textContent = 'Uploading firmware…';
    $('busyText').textContent = 'Keep this page open.';
    $('busyBarBox').hidden = false;
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/system/firmware-upload');
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    xhr.setRequestHeader('X-Requested-With', 'XMLHttpRequest');
    xhr.upload.onprogress = (e) => {
        if (!e.lengthComputable) return;
        const pct = Math.round(100 * e.loaded / e.total);
        $('busyBar').style.width = pct + '%';
        $('busyText').textContent = `${pct} %`;
    };
    xhr.onload = () => {
        if (xhr.status === 200) {
            $('busyBarBox').hidden = true;
            waitForRestart('Installing the new firmware…', 'The unit restarts with the new firmware.', 6000);
            return;
        }
        let msg = `HTTP ${xhr.status}`;
        try { const b = JSON.parse(xhr.responseText); msg = b.message || b.error || msg; } catch (_) { /* not JSON */ }
        $('busy').hidden = true;
        $('busyBarBox').hidden = true;
        toast('Firmware update failed: ' + msg, true);
    };
    xhr.onerror = () => { $('busy').hidden = true; toast('Network error during the upload', true); };
    xhr.send(file);
}

// ---------------------------------------------------------------------------
// Setup and start
// ---------------------------------------------------------------------------

function showSetup(auth) {
    $('setup').hidden = false;
    $('app').hidden = true;
    if (auth && auth.ap_ssid) $('setupSsid').textContent = `"${auth.ap_ssid}"`;
}

async function doSetup() {
    const noPw = $('setupNoPw').checked, pw = $('setupPw').value, ap = $('setupAp').value;
    const err = $('setupErr');
    if (!noPw && (pw.length < 8 || pw.length > 63)) { err.textContent = 'The page password needs 8 to 63 characters.'; return; }
    if (ap && (ap.length < 8 || ap.length > 63)) { err.textContent = 'The Wi-Fi password needs 8 to 63 characters, or leave it empty.'; return; }
    try {
        const r = await fetch('/api/setup', {
            method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Requested-With': 'XMLHttpRequest' },
            body: JSON.stringify(noPw ? { no_password: true, ap_password: ap } : { password: pw, ap_password: ap }),
        });
        const body = await r.json().catch(() => ({}));
        if (!r.ok) throw new Error(body.message || `HTTP ${r.status}`);
        $('setup').hidden = true;
        waitForRestart('Saved', 'The unit restarts. Join its Wi-Fi again with the new password' +
                       (noPw ? '.' : ', then sign in as "admin".'), 8000);
    } catch (e) {
        err.textContent = e.message;
    }
}

function wire() {
    document.addEventListener('focusin', (e) => { if (e.target.matches('input, select')) editing = true; });
    document.addEventListener('focusout', () => { editing = false; });
    ['artnet', 'start'].forEach((id) => $(id).addEventListener('input', drawAddressHints));
    $('saveAddress').onclick = saveAddress;
    $('ledBright').oninput = drawLedPct;
    $('ledBright').onchange = () => save({ node_info: { led_brightness: num('ledBright') } }, 'LED brightness');
    $('saveNames').onclick = saveNames;
    $('saveSwitching').onclick = saveSwitching;
    $('savePorts').onclick = savePorts;
    $('patchMode').onchange = () => {
        const custom = $('patchMode').value === 'custom';
        document.querySelectorAll('.customCol').forEach((el) => { el.hidden = !custom; });
    };
    $('allOff').onclick = () => post('/api/outputs/all-off', { on: true }).then(poll).catch((e) => toast(e.message, true));
    $('allOffRelease').onclick = () => post('/api/outputs/all-off', { on: false }).then(poll).catch((e) => toast(e.message, true));
    $('relayRows').onclick = (e) => {
        const b = e.target.closest('button[data-test]');
        if (!b) return;
        const ch = parseInt(b.dataset.test, 10) + 1, v = parseInt(b.dataset.v, 10);
        post('/api/outputs/test', v < 0 ? { channel: ch, release: true } : { channel: ch, value: v })
            .then(poll).catch((err) => toast(err.message, true));
    };
    $('identifyBtn').onclick = () => post('/api/system/identify', { seconds: 30 })
        .then(() => toast('The status LED flashes for 30 s')).catch((e) => toast(e.message, true));
    $('wifiScan').onclick = wifiScan;
    $('wifiAdd').onclick = wifiAdd;
    $('scanList').onclick = (e) => {
        const b = e.target.closest('button[data-ssid]');
        if (b) { $('wifiSsid').value = b.dataset.ssid; $('wifiPass').focus(); }
    };
    $('wifiList').onclick = async (e) => {
        const join = e.target.closest('button[data-join]'), del = e.target.closest('button[data-del]');
        const list = cfg.network.wifi_profiles || [];
        if (join) {
            const ssid = list[parseInt(join.dataset.join, 10)].ssid;
            post('/api/network/wifi/connect', { ssid }).then(() => toast(`Connecting to ${ssid}…`)).catch((err) => toast(err.message, true));
        } else if (del) {
            const i = parseInt(del.dataset.del, 10);
            if (!confirm(`Forget ${list[i].ssid}?`)) return;
            await save({ network: { wifi_profiles: profilesDoc(list.filter((_, k) => k !== i)) } }, 'Wi-Fi networks');
        }
    };
    $('saveNet').onclick = async () => {
        if (await save(netDoc(), 'Network settings')) $('apPass').value = '';
    };
    $('fwUpload').onclick = uploadFirmware;
    $('logBtn').onclick = () => { window.location.href = '/api/diag/log.txt'; };
    $('restart').onclick = async () => {
        if (!confirm('Restart the unit? The relays switch off while it starts.')) return;
        try { await post('/api/system/restart'); waitForRestart('Restarting…', ''); } catch (e) { toast(e.message, true); }
    };
    $('factory').onclick = async () => {
        if (!confirm('Erase every setting and restart? This cannot be undone.')) return;
        try {
            await post('/api/system/factory-reset');
            waitForRestart('Factory reset…', 'The unit restarts with factory settings: join its own Wi-Fi to set it up again.');
        } catch (e) { toast(e.message, true); }
    };
    $('pwSave').onclick = async () => {
        const body = { new_password: $('pwNew').value };
        if ($('pwCur').value) body.current_password = $('pwCur').value;
        try {
            await post('/api/auth/password', body);
            toast('Password changed: sign in again with the new one');
            setTimeout(() => window.location.reload(), 2000);
        } catch (e) { toast(e.message, true); }
    };
    $('pwOff').onclick = async () => {
        if (!confirm('Turn sign-in off? Anyone who can reach the unit can then change its settings.')) return;
        try {
            await post('/api/auth/password', { current_password: $('pwCur').value, no_password: true });
            toast('Sign-in is off');
        } catch (e) { toast(e.message, true); }
    };
    $('setupGo').onclick = doSetup;
    $('notices').onclick = (e) => {
        if (e.target.id === 'leaveSafe') post('/api/system/safe-mode/leave').then(() => waitForRestart('Restarting…', '')).catch((err) => toast(err.message, true));
        if (e.target.id === 'clearNotice') post('/api/system/notice/clear').then(pollSlow).catch(() => {});
    };
}

async function start() {
    wire();
    let auth = null;
    try { auth = await (await fetch('/api/auth/status', { cache: 'no-store' })).json(); } catch (_) { /* old firmware */ }
    if (auth && auth.setup_required) { showSetup(auth); return; }
    $('pwState').textContent = auth && auth.login_required ? 'Sign-in is on (user "admin").' : 'Sign-in is off.';
    $('pwOff').hidden = !(auth && auth.login_required);
    if (!(auth && auth.login_required)) {
        $('pwSave').textContent = 'Turn sign-in on';
        $('pwCur').closest('label').hidden = true;
    }
    try {
        [cfg, info] = await Promise.all([api('/api/config'), api('/api/system/info')]);
    } catch (e) {
        toast(e.message, true);
        return;
    }
    $('app').hidden = false;
    drawInfo();
    await poll();
    drawConfig(true);
    pollSlow();
    setInterval(() => { if (!document.hidden) poll(); }, 1000);
    setInterval(() => { if (!document.hidden) pollSlow(); }, 5000);
}

start();
