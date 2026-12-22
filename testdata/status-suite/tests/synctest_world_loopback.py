"""Run with absolute paths to vimp-server and vimp-bot. No native GUI or rendering check."""
from contextlib import ExitStack
from pathlib import Path
import importlib.util
import re
import socket
import sys
import tempfile
import shutil

root = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('suite_smoke', root / 'synctest_loopback.py')
util = importlib.util.module_from_spec(spec)
assert spec.loader
spec.loader.exec_module(util)


def main(server, bot):
    server, bot = (str(Path(path).resolve(strict=True)) for path in (server, bot))
    with ExitStack() as stack:
        cwd = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix='vimp-w9-')))
        res = cwd / 'resources' / 'synctest'
        shutil.copytree(util.RESOURCE, res)
        cfg = res / 'config.lua'
        cfg.write_text(cfg.read_text().replace(
            'suiteWorld = nil', "suiteWorld = { time = '12:34', scale = 2000, weather = 'am_sunny', blend = 30 }"))
        settings = util.RESOURCE.parents[1] / 'server.cfg'
        (cwd / 'server.cfg').write_text(settings.read_text() + 'set vimp_world on\n')
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(('127.0.0.1', 0))
            addr = f'127.0.0.1:{sock.getsockname()[1]}'
        sv = util.process(stack, cwd, [server, '--cfg', 'server.cfg', '--bind', addr])
        util.until(sv, lambda line: 'started synctest' in line)
        obs = util.process(stack, cwd, [bot, '--server', addr, '--center', '-2860.3,-273.1,4.7', '--speed', '0',
                          '--radius', '0', '--names', 'test-observer', '--count', '1', '--seconds', '28'])
        observer = util.until(obs, lambda line: re.search(r'test-observer: welcome, id (\d+)', line)).group(1)
        sv[0].stdin.write(f'synctest_suite world loopback-w9 {observer}\n')
        sv[0].stdin.flush()
        begin = util.until(sv, util.stage('begin'))
        assert begin['run_id'] == 'loopback-w9' and begin['status_id'] == 'W9'
        phases = [util.until(sv, util.stage('world_target')), util.until(sv, util.stage('world_target'))]
        assert [(p['phase'],p['hour'],p['minute'],p['weather']) for p in phases] == [
            ('day',10,12,'am_sunny'), ('night',21,47,'am_rain')]
        assert all(p['expected_weather_hash'] for p in phases)
        util.until(sv, util.stage('world_restore'))
        finish = util.until(sv, util.stage('end'))
        assert finish['reason'] == 'duration_elapsed' and finish['samples'] >= 12
        util.until(sv, lambda line: 'world: vimp_weather am_sunny:' in line, seconds=3)
        for label in ('world: vimp_time 10:12:', 'world: vimp_weather am_sunny:', 'world: vimp_time 21:47:',
                      'world: vimp_weather am_rain:', 'world: vimp_time 12:34:', 'world: vimp_weather_blend 30:'):
            assert any(label in x for x in sv[2]), label
        assert not any('error:' in x for x in sv[2]), sv[2]
        print('W9 real loopback server: both time/weather convar transitions applied and explicit baseline restored.')
        print('No native client or recording involved; readback callbacks are separately covered by Lua mocks.')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
