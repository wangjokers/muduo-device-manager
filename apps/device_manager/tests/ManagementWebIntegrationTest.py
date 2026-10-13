#!/usr/bin/env python3
"""Real Linux Agent -> DeviceServer -> HTTP, with optional actual-browser checks.
All artifacts persist in a fresh child of --output. No device data is mocked.
"""
import argparse
import hashlib
import http.client
import json
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import tempfile
import time


def wait_for(action, description, timeout=8):
    end = time.monotonic() + timeout
    last = None
    while time.monotonic() < end:
        try:
            result = action()
            if result:
                return result
        except (OSError, ValueError, http.client.HTTPException) as error:
            last = error
        time.sleep(.08)
    raise AssertionError(f"Timed out: {description}: {last}")


def free_port():
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        return sock.getsockname()[1]


def stop(process):
    if process is None or process.poll() is not None:
        return
    process.send_signal(signal.SIGINT)
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=3)


def baseline_text(device):
    c = device['config']
    rows = ['device_id=' + device['device_id'], 'default_route_dev=' + c['default_route_dev'],
            'default_route_via=' + c['default_route_via'], 'dns_count=' + str(len(c['dns']))]
    rows += [f'dns_{i}={value}' for i, value in enumerate(c['dns'])]
    rows += ['interface_count=' + str(len(c['interfaces']))]
    for i, interface in enumerate(c['interfaces']):
        rows += [f'interface_{i}_name={interface["name"]}',
                 f'interface_{i}_up={str(interface["up"]).lower()}']
        if interface['ipv4']:
            rows += [f'interface_{i}_ipv4={interface["ipv4"]}']
    return '\n'.join(rows) + '\n'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--server', required=True)
    parser.add_argument('--agent', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--browser', action='store_true')
    args = parser.parse_args()
    root = Path(args.output).resolve()
    root.mkdir(parents=True, exist_ok=True)
    evidence = Path(tempfile.mkdtemp(prefix='run-', dir=root))
    dp, wp = free_port(), free_port()
    while wp == dp:
        wp = free_port()
    host = f'127.0.0.1:{wp}'
    url = 'http://' + host
    device_id = 'pc-web-e2e-001'
    commands = []
    server = agent = browser = playwright = None
    handles = []
    checks = []

    def launch(command, log):
        commands.append(command)
        (evidence / 'commands.json').write_text(json.dumps(commands, indent=2))
        stream = open(evidence / log, 'w')
        handles.append(stream)
        return subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT)

    def api(method='GET', path='/api/devices', body=None, headers=None):
        connection = http.client.HTTPConnection('127.0.0.1', wp, timeout=3)
        try:
            connection.request(method, path, body=body, headers=headers or {})
            response = connection.getresponse()
            data = response.read()
            return response.status, json.loads(data) if 'application/json' in response.getheader('Content-Type', '') else data
        finally:
            connection.close()

    def devices():
        code, value = api()
        assert code == 200
        return value['devices']

    def current():
        values = devices()
        return next((d for d in values if d['device_id'] == device_id), None)

    def snapshot(name):
        value = current()
        (evidence / (name + '.json')).write_text(json.dumps(value, ensure_ascii=False, indent=2))
        return value

    def edit(dns, target=device_id, extra=None):
        headers = {'Origin': url, 'X-Management-Request': '1', 'Content-Type': 'text/plain; charset=utf-8'}
        if extra:
            headers.update(extra)
        return api('POST', '/api/expected-dns', (target + '\n' + '\n'.join(dns)).encode(), headers)

    def start_server(baseline=None, name='server.log'):
        command = [args.server, '--host', '127.0.0.1', '--port', str(dp), '--threads', '3',
                   '--web-port', str(wp), '--heartbeat-timeout-seconds', '10', '--heartbeat-scan-seconds', '1']
        if baseline:
            command += ['--baseline-dir', str(baseline)]
        process = launch(command, name)
        wait_for(lambda: api()[0] == 200, 'HTTP listener')
        return process

    def start_agent(name='agent.log'):
        return launch([args.agent, '--host', '127.0.0.1', '--port', str(dp), '--device-id', device_id,
                       '--heartbeat-interval-ms', '300', '--status-interval-ms', '300',
                       '--config-interval-ms', '500', '--reconnect-interval-ms', '500'], name)

    def raw(request):
        with socket.create_connection(('127.0.0.1', wp), timeout=3) as sock:
            sock.sendall(request)
            result = b''
            while True:
                part = sock.recv(65536)
                if not part:
                    break
                result += part
            return result

    try:
        server = start_server(name='capture-server.log')
        assert devices() == []
        agent = start_agent('capture-agent.log')
        wait_for(lambda: current() and current()['config'] and current()['status'], 'real Linux samples')
        first = snapshot('01-no-baseline')
        assert first['diagnosis'] == 'no_baseline'
        assert first['config']['hostname'] == socket.gethostname()
        checks.append('real Linux Agent reported hostname/status/network via TCP and structured HTTP')
        stop(agent)
        wait_for(lambda: current() and not current()['online'], 'capture Agent offline')
        stop(server)
        baseline = evidence / 'baselines'
        baseline.mkdir()
        baseline_file = baseline / 'pc-web.conf'
        baseline_file.write_text(baseline_text(first))
        digest = hashlib.sha256(baseline_file.read_bytes()).hexdigest()
        server = start_server(baseline)
        # Exercise registration-only state with the real protocol; no fake telemetry.
        with socket.create_connection(('127.0.0.1', dp)) as registered:
            body = f'type=register\ndevice_id={device_id}\ndevice_type=linux\nsoftware_version=test\n'.encode()
            registered.sendall(struct.pack('!I', len(body)) + body)
            registered.recv(4096)
            wait_for(lambda: current() and current()['diagnosis'] == 'waiting_snapshot', 'waiting snapshot')
            assert current()['status'] is None
            snapshot('02-waiting-snapshot')
        wait_for(lambda: current() and not current()['online'], 'registration-only offline')
        agent = start_agent()
        wait_for(lambda: current() and current()['diagnosis'] == 'consistent' and current()['status'], 'correct baseline')
        online = snapshot('03-online-consistent')
        actual_dns = online['config']['dns']
        checks += ['no baseline and waiting snapshot distinct', 'baseline derived from first real sample is consistent']
        for key in ['cpu', 'memory', 'disk']:
            assert 0 <= online['status'][key] <= 100
        assert online['status']['uptime_seconds'] > 0
        for path in ['/', '/app.css', '/app.js']:
            assert api(path=path)[0] == 200
        assert edit(['bad'])[0] == 422
        assert edit(['192.0.2.1'] * 9)[0] == 422
        assert edit(['127.0.0.1\x00suffix'])[0] == 400
        assert edit([], target='missing')[0] == 422
        assert edit(actual_dns, extra={'Origin': 'http://evil.invalid'})[0] == 403
        assert api(headers={'Host': 'evil.invalid'})[0] == 403
        assert current()['expected_dns'] == actual_dns
        for fragment, expected in [
            (b'Content-Length: 0\r\nContent-Length: 0\r\n', b'400'),
            (b'Transfer-Encoding: chunked\r\n', b'400'),
            (b'Content-Length: 99999\r\n', b'413'),
        ]:
            response = raw(b'GET /api/devices HTTP/1.1\r\nHost: ' + host.encode() + b'\r\n' + fragment + b'\r\n')
            assert expected in response.split(b'\r\n')[0]
        # Fragmented header/body accepted, and no writes from missing-origin requests.
        denied = raw(b'POST /api/expected-dns HTTP/1.1\r\nHost: ' + host.encode() + b'\r\nContent-Length: 0\r\n\r\n')
        assert b'403' in denied.split(b'\r\n')[0]
        with socket.create_connection(('127.0.0.1', wp), timeout=3) as fragmented:
            fragmented.sendall(b'GET /api/devices HTTP/1.1\r\nHo')
            time.sleep(.03)
            fragmented.sendall(b'st: ' + host.encode() + b'\r\n\r\n')
            assert b'200 OK' in fragmented.recv(4096)
        checks.append('HTTP bounds/fragmentation/Host/Origin/write header/invalid DNS reject without mutation')

        page = None
        page_errors = []
        if args.browser:
            from playwright.sync_api import sync_playwright
            playwright = sync_playwright().start()
            browser = playwright.chromium.launch(headless=True, args=['--no-sandbox'])
            page = browser.new_page(viewport={'width': 1440, 'height': 1120})
            page.on('pageerror', lambda error: page_errors.append(str(error)))
            page.goto(url)
            page.wait_for_selector('#dns')
            page.get_by_text('配置一致', exact=True).first.wait_for()
            page.locator('#search').fill('not-present')
            page.get_by_text('没有匹配的设备', exact=True).wait_for()
            page.locator('#search').fill('')
            page.screenshot(path=str(evidence / 'online.png'), full_page=True)
            # Read-only polling must not overwrite an in-progress edit.
            page.locator('#dns').fill('192.0.2.53')
            page.wait_for_timeout(2300)
            assert page.locator('#dns').input_value() == '192.0.2.53'
            page.locator('#save-dns').click()
            page.get_by_text('已在服务端内存生效，并按最新快照重新比较。', exact=True).wait_for()
        else:
            assert edit(['192.0.2.53'])[0] == 200
        drift = snapshot('04-dns-drift')
        assert drift['diagnosis'] == 'drift'
        assert [d['field'] for d in drift['differences']] == ['dns']
        assert drift['config']['dns'] == actual_dns
        wait_for(lambda: current()['config']['collected_at_epoch_seconds'] > online['config']['collected_at_epoch_seconds'], 'later real snapshot')
        assert current()['diagnosis'] == 'drift'
        if page:
            page.screenshot(path=str(evidence / 'dns-drift.png'), full_page=True)
            page.locator('#dns').fill('bad-address')
            page.locator('#save-dns').click()
            page.get_by_text('保存未确认：', exact=False).wait_for()
            assert '合法 IPv4 或 IPv6' in page.locator('#save-result').inner_text()
            page.screenshot(path=str(evidence / 'save-error.png'), full_page=True)
            page.locator('#dns').fill('\n'.join(actual_dns))
            page.locator('#save-dns').click()
            page.get_by_text('已在服务端内存生效，并按最新快照重新比较。', exact=True).wait_for()
        else:
            assert edit(actual_dns)[0] == 200
        assert snapshot('05-restored')['diagnosis'] == 'consistent'
        assert hashlib.sha256(baseline_file.read_bytes()).hexdigest() == digest
        checks.append('DNS edit immediately shows only DNS drift; later reports use edit; restoring DNS is consistent; file unchanged')
        stop(agent)
        wait_for(lambda: current() and not current()['online'], 'Agent offline')
        offline = snapshot('06-offline-last-data')
        assert offline['status'] and offline['config']
        if page:
            page.get_by_text('设备已离线：', exact=False).wait_for(timeout=6000)
            page.screenshot(path=str(evidence / 'offline.png'), full_page=True)
        checks.append('Agent stop releases online registration and retains last value-only HTTP snapshot')
        # Confirm file baseline reset, not just documentation.
        assert edit(['192.0.2.53'])[0] == 200
        stop(server)
        if page:
            page.locator('#error').wait_for(state='visible', timeout=9000)
            assert page.locator('#save-dns').is_disabled()
            page.screenshot(path=str(evidence / 'unreachable.png'), full_page=True)
            assert not page_errors, page_errors
            checks.append('actual Chromium: search/edit/poll draft/save error/offline/unreachable feedback; no JS errors')
        server = start_server(baseline, 'restart-server.log')
        agent = start_agent('restart-agent.log')
        wait_for(lambda: current() and current()['diagnosis'] == 'consistent', 'restart resets memory-only override')
        snapshot('07-restart-file-baseline')
        checks.append('restart reloads unchanged file baseline')
        result = {'passed': True, 'device_id': device_id, 'environment': 'PC real Linux Agent (not Raspberry Pi)',
                  'browser': bool(page), 'checks': checks, 'baseline_sha256': digest, 'http_url': url}
        (evidence / 'result.json').write_text(json.dumps(result, ensure_ascii=False, indent=2))
        print(json.dumps(result, ensure_ascii=False, indent=2))
        print('Evidence:', evidence)
    except Exception as error:
        (evidence / 'failure.txt').write_text(repr(error))
        raise
    finally:
        if browser:
            browser.close()
        if playwright:
            playwright.stop()
        stop(agent)
        stop(server)
        for stream in handles:
            stream.close()


if __name__ == '__main__':
    main()
