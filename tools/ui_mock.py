#!/usr/bin/env python3
"""
Mock of Ghost Relay's web API, for working on the web page without hardware.

Serves components/web_server/web_ui/ (the plain, not-gzipped files) and fakes
every /api/ endpoint the page uses, with a console sending a slow chase on the
output universe (lost for 5 s every 45 s).

    python3 tools/ui_mock.py                 # relay8-pico (8 relays), http://localhost:8090/
    python3 tools/ui_mock.py --setup         # first-run setup screen
    python3 tools/ui_mock.py --no-login      # sign-in turned off
    python3 tools/ui_mock.py --off sacn,ethernet

Restarting, factory reset and firmware updates take the mock "down" for a few
seconds like the real unit. No sign-in is asked for. Standard library only.
"""
import argparse
import json
import math
import os
import threading
import time
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler
from urllib.parse import urlparse

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'components', 'web_server', 'web_ui')


def project_version():
    """PROJECT_VER from CMakeLists.txt, so the mock shows the real version."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'CMakeLists.txt')
    try:
        with open(path) as f:
            for line in f:
                if line.startswith('set(PROJECT_VER'):
                    return line.split('"')[1]
    except OSError:
        pass
    return '0.0.0'
FEATURES = ['ethernet', 'sacn', 'rdm', 'web_log', 'mdns']

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--port', type=int, default=8090)
ap.add_argument('--outputs', type=int, default=8, help='relays (default 8, as relay8-pico)')
ap.add_argument('--off', default='', help='comma-separated features to leave out: ' + ','.join(FEATURES))
ap.add_argument('--setup', action='store_true', help='show the first-run setup')
ap.add_argument('--notice', default='', help='settings notice to show (as after a damaged settings file)')
ap.add_argument('--safe-mode', action='store_true', help='start in safe mode (DMX port off)')
ap.add_argument('--no-login', action='store_true', help='sign-in turned off')
ap.add_argument('--root', default=ROOT, help='folder with index.html and main.js')
args = ap.parse_args()
ROOT = args.root
NOUT = max(1, min(16, args.outputs))
FEAT = {f: True for f in FEATURES}
for f in filter(None, args.off.split(',')):
    FEAT[f.strip()] = False
# relay8-pico has no W5500
FEAT['ethernet'] = False
MODES_RECEIVE = (1 << 0) | (1 << 2) | (1 << 4)
lock = threading.RLock()
BOOT = time.time()


def default_config():
    return {
        'node_info': {'short_name': 'GhostRelay-FCFC', 'long_name': 'Ghost Relay DMX/Art-Net/sACN relay node',
                      'allow_ip_prog': True, 'led_brightness': 100},
        'network': {'mode': 0, 'ap_always': False, 'ap_ssid': 'GhostRelay-FCFC', 'ap_open': False, 'ap_channel': 1,
                    'ap_captive': True, 'wifi_profile_count': 1,
                    'wifi_profiles': [{'ssid': 'Studio', 'priority': 0, 'has_password': True, 'use_static_ip': False,
                                       'static_ip': '', 'gateway': '', 'netmask': ''}]},
        'port1': {'mode': 4},
        'merge': {'timeout_seconds': 10},
        'outputs': {
            'count': NOUT, 'surge_ms': 0,
            'universe': {'artnet': 0, 'sacn': 1, 'protocol_mode': 4, 'merge_mode': 0, 'from': 'both',
                         'wired_port': 1, 'precedence': 'highest'},
            'patch': {'mode': 'consecutive', 'start': 1, 'custom': [0] * NOUT},
            'channels': [{'name': '', 'kind': 'switch', 'loss': 'off', 'on_level': 128, 'off_level': 118,
                          'min_ms': 100, 'wide': False, 'range_min': 0, 'range_max': 65535, 'loss_value': 0}
                         for _ in range(NOUT)],
        },
    }


S = {
    'config': default_config(), 'setup': args.setup, 'login': not args.no_login, 'down_until': 0,
    'tests': {}, 'all_off_until': 0, 'values': [0] * NOUT, 'notice': args.notice, 'safe': args.safe_mode,
}


def restart(seconds=3.5):
    S['down_until'] = time.time() + seconds
    S['tests'] = {}
    S['all_off_until'] = 0


def merge(dst, src):
    for k, v in src.items():
        if isinstance(v, dict) and isinstance(dst.get(k), dict):
            merge(dst[k], v)
        else:
            dst[k] = v


def levels(now):
    """The console: channel n goes up and down, offset per channel; lost 40-45 s of every 45 s"""
    t = (now - BOOT) % 45
    if t > 40:
        return None
    return [int(127.5 + 127.5 * math.sin(now / 3 + c * 0.7)) for c in range(512)]


def patch():
    o = S['config']['outputs']
    if o['patch']['mode'] == 'custom':
        return list(o['patch']['custom'])
    return [o['patch']['start'] + i for i in range(NOUT)]


def outputs_status():
    now = time.time()
    cfg = S['config']
    lv = levels(now)
    p = patch()
    chans = []
    all_off = now < S['all_off_until']
    for i in range(NOUT):
        c = cfg['outputs']['channels'][i]
        addr = p[i] if 1 <= p[i] <= 512 else 0
        level = lv[addr - 1] if (lv and addr) else None
        test = S['tests'].get(i)
        if test and now > test[1]:
            S['tests'].pop(i)
            test = None
        prev = S['values'][i]
        if all_off:
            v, why = 0, 'all off'
        elif test:
            v, why = test[0], 'test'
        elif level is None:
            v, why = (0 if c['loss'] == 'off' else 1 if c['loss'] == 'on' else prev), ('loss' if lv is None else 'no data')
        else:
            v = 1 if level >= c['on_level'] else 0 if level <= c['off_level'] else prev
            why = 'data'
        S['values'][i] = v
        x = {'kind': 'switch', 'driver': 'gpio', 'kinds': ['switch'], 'value': v, 'target': v, 'why': why,
             'test': test[0] if test else -1, 'test_left_ms': int((test[1] - now) * 1000) if test else 0,
             'address': addr}
        if level is not None:
            x['level'] = level
        chans.append(x)
    return {'ok': True, 'count': NOUT, 'footprint': NOUT, 'update_hold': False,
            'data': 'live' if lv else 'lost', 'all_off': all_off, 'channels': chans}


def system_info():
    up = int(time.time() - BOOT)
    r = {'firmware_version': project_version(), 'project': 'ghost-relay', 'build_date': 'Nov 29 2026', 'build_time': '20:00:00',
         'hardware': 'relay8-pico', 'board': 'Ghost Relay 8 (ESP32-PICO-KIT)', 'board_id': 'relay8-pico',
         'chip': 'ESP32-PICO-D4', 'ports': 1, 'port_modes': [MODES_RECEIVE], 'outputs': NOUT,
         'features': FEAT, 'idf_version': 'v5.2.6', 'partition': 'ota_0', 'free_heap': 61234,
         'min_free_heap': 48211, 'uptime_sec': up, 'reset_reason': 'power-on'}
    if S['notice']:
        r['settings_notice'] = S['notice']
    if S['safe']:
        r['safe_mode'] = 'Safe mode after repeated crashes: the DMX port is off.'
    return r


class Err(Exception):
    def __init__(self, code, msg):
        super().__init__(msg)
        self.code = code


class H(SimpleHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def __init__(self, *a, **kw):
        super().__init__(*a, directory=ROOT, **kw)

    def log_message(self, fmt, *a):
        pass

    def end_headers(self):
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()

    def send_json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        self.route('GET')

    def do_POST(self):
        self.route('POST')

    def route(self, method):
        if time.time() < S['down_until']:
            self.send_response(503)
            self.send_header('Content-Length', '0')
            self.send_header('Connection', 'close')
            self.end_headers()
            self.close_connection = True
            return
        u = urlparse(self.path)
        p = u.path
        if not p.startswith('/api/'):
            return super().do_GET() if method == 'GET' else self.send_json({'error': 'not_found'}, 404)
        n = int(self.headers.get('Content-Length') or 0)
        raw = self.rfile.read(n) if n else b''
        try:
            b = {}
            if raw and self.headers.get('Content-Type', '').startswith('application/json'):
                try:
                    b = json.loads(raw)
                except ValueError:
                    raise Err(400, 'Invalid JSON')
            with lock:
                r = self.api(method, p, b if isinstance(b, dict) else {}, raw)
            if isinstance(r, tuple):
                ctype, data, name = r
                self.send_response(200)
                self.send_header('Content-Type', ctype)
                self.send_header('Content-Length', str(len(data)))
                self.send_header('Content-Disposition', f'attachment; filename="{name}"')
                self.end_headers()
                self.wfile.write(data)
            else:
                self.send_json(r)
        except Err as e:
            self.send_json({'error': 'error', 'message': str(e)}, e.code)

    def api(self, m, p, b, raw):
        cfg = S['config']
        if p == '/api/auth/status':
            return {'setup_required': S['setup'], 'login_required': S['login'] and not S['setup'],
                    'authenticated': True, 'locked': False, 'username': 'admin', 'ap_ssid': cfg['network']['ap_ssid']}
        if S['setup'] and p != '/api/setup':
            self.send_json({'error': 'setup_required', 'message': 'First-run setup required'}, 403)
            return None
        if p == '/api/setup':
            S['setup'] = False
            S['login'] = not b.get('no_password')
            restart(5)
            return {'status': 'ok'}
        if p == '/api/auth/password':
            if b.get('no_password'):
                S['login'] = False
            else:
                if len(b.get('new_password', '')) < 8:
                    raise Err(400, 'Password must be 8-63 characters')
                S['login'] = True
            return {'status': 'ok'}
        if p == '/api/system/info':
            return system_info()
        if p == '/api/system/restart':
            restart()
            return {'status': 'ok'}
        if p == '/api/system/factory-reset':
            S['config'] = default_config()
            S['setup'] = True
            restart(5)
            return {'status': 'ok'}
        if p == '/api/system/firmware-upload':
            if len(raw) < 1000:
                raise Err(400, 'Not a firmware image for this chip')
            restart(8)
            return {'status': 'ok'}
        if p == '/api/system/identify':
            return {'identify_left': int(b.get('seconds', 30))}
        if p == '/api/system/notice/clear':
            S['notice'] = ''
            return {'status': 'ok'}
        if p == '/api/system/safe-mode/leave':
            S['safe'] = False
            restart()
            return {'status': 'ok'}
        if p == '/api/config':
            if m == 'POST':
                ob = b.get('outputs', {})
                u = ob.get('universe', {})
                if 'merge_mode' in u and u['merge_mode'] not in (0, 1):
                    raise Err(400, 'Merge must be HTP (0) or LTP (1)')
                for k in [k for k in b if k.startswith('port')]:
                    if b[k].get('mode') not in (0, 2, 4):
                        raise Err(400, 'This DMX port can be off, a DMX input or an RDM responder')
                ap_pw = b.get('network', {}).get('ap_password')
                if ap_pw is not None and ap_pw != '' and not 8 <= len(ap_pw) <= 63:
                    raise Err(400, 'AP password must be 8-63 characters')
                chans = ob.pop('channels', None)
                profiles = b.get('network', {}).pop('wifi_profiles', None)
                b.get('network', {}).pop('ap_password', None)
                merge(cfg, b)
                if chans:
                    for i, c in enumerate(chans[:NOUT]):
                        cfg['outputs']['channels'][i].update(c)
                if profiles is not None:
                    old = {w['ssid']: w for w in cfg['network']['wifi_profiles']}
                    cfg['network']['wifi_profiles'] = [
                        {**{k: v for k, v in w.items() if k != 'password'},
                         'has_password': bool(w.get('password')) if 'password' in w else old.get(w['ssid'], {}).get('has_password', False)}
                        for w in profiles]
                    cfg['network']['wifi_profile_count'] = len(profiles)
                pt = cfg['outputs']['patch']
                pt['start'] = max(1, min(513 - NOUT, int(pt['start'])))
                return {'status': 'ok'}
            return cfg
        if p == '/api/outputs':
            return outputs_status()
        if p == '/api/outputs/test':
            ch = int(b.get('channel', 0))
            if not 1 <= ch <= NOUT:
                raise Err(400, 'No such output')
            if b.get('release'):
                S['tests'].pop(ch - 1, None)
            else:
                S['tests'][ch - 1] = (1 if b.get('value') else 0, time.time() + 30)
            return {'ok': True}
        if p == '/api/outputs/all-off':
            S['all_off_until'] = time.time() + 30 if b.get('on') else 0
            return {'ok': True}
        if p == '/api/network/status':
            return {'state': 2, 'mode': 'wifi', 'primary': 'wifi', 'connected': True, 'ip_address': '192.168.1.57',
                    'netmask': '255.255.255.0', 'gateway': '192.168.1.1', 'mac': 'd8:a0:1d:60:fc:fc', 'rssi': -58,
                    'net_mode': 'auto', 'ap_always': False, 'hostname': 'ghostrelay-fcfc'}
        if p == '/api/network/wifi-scan':
            return [{'ssid': 'Studio', 'rssi': -58, 'channel': 6, 'secure': True, 'saved': True, 'auth': 3},
                    {'ssid': 'Venue Guest', 'rssi': -71, 'channel': 1, 'secure': False, 'saved': False, 'auth': 0},
                    {'ssid': 'Office', 'rssi': -80, 'channel': 11, 'secure': True, 'saved': False, 'enterprise': True, 'auth': 5}]
        if p == '/api/network/wifi/connect':
            return {'status': 'connecting'}
        if p == '/api/ports/status':
            mode = cfg['port1']['mode']
            sig = mode != 0 and (time.time() - BOOT) % 30 < 20
            return [{'port': 1, 'active': mode != 0 and not S['safe'], 'mode': mode, 'frames_received': 1234,
                     'errors': 0, 'signal': sig, 'slots': 512 if sig else 0,
                     'rdm_start_address': cfg['outputs']['patch']['start'] if mode == 4 else 0, 'sources': []}]
        if p == '/api/diag/log.txt':
            return ('text/plain', b'I (123) main: Ghost Relay (mock)\n', 'ghost-relay-log.txt')
        raise Err(404, 'Not found')


if __name__ == '__main__':
    srv = ThreadingHTTPServer(('127.0.0.1', args.port), H)
    srv.daemon_threads = True
    print(f'Ghost Relay UI mock ({NOUT} relays) on http://localhost:{args.port}/  serving {os.path.normpath(ROOT)}', flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
