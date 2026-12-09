#!/usr/bin/env python3
# Offline configuration regression for this branch study entrypoints.
from pathlib import Path
import os, subprocess, tempfile, shutil, json
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='elixir-test-source-') as fixture:
    tree = Path(fixture)
    (tree / 'scripts/hr-study').mkdir(parents=True)
    shutil.copy2(repo / 'scripts/local-env.sh', tree / 'scripts/local-env.sh')
    for file in ('record.sh', 'recover.sh'):
        source = repo / 'scripts/hr-study' / file
        if source.exists():
            shutil.copy2(source, tree / 'scripts/hr-study' / file)
    with tempfile.TemporaryDirectory(prefix='elixir-local-env-') as d:
        tmp = Path(d)
        bindir = tmp / 'bin'
        bindir.mkdir()
        docker = bindir / 'docker'
        docker.write_text('#!/usr/bin/env python3\nimport os,json,sys\nwith open(os.environ["FAKE_DOCKER_LOG"],"a") as f:f.write(json.dumps(sys.argv[1:])+"\\n")\n')
        docker.chmod(448)
        env = {k: v for k, v in os.environ.items() if not k.startswith('ELIXIR_')}
        env['HOME'] = str(tmp / 'home')
        env['PATH'] = str(bindir) + ':' + env['PATH']
        env['FAKE_DOCKER_LOG'] = str(tmp / 'calls')
        out = tmp / 'private records'
        out.mkdir(mode=448)
        for script in tree.glob('scripts/hr-study/*.sh'):
            args = ['bash', str(script), '--label', 'test']
            if script.name == 'record.sh':
                args += ['--no-sync-time', '--duration', '1']
            settings = tree / '.env.local'
            if settings.exists():
                settings.unlink()
            result = subprocess.run(args, env=env, cwd='/tmp', capture_output=True, text=True)
            assert result.returncode != 0 and (not Path(env['FAKE_DOCKER_LOG']).exists()), (script.name, 'missing address touched Docker')
            settings.write_text('ELIXIR_HR_ADDRESS=AA:BB:CC:DD:EE:01\nELIXIR_HR_DATA_DIR="' + str(out) + '"\n')
            for mode in ('file', 'env', 'cli'):
                active = env.copy()
                expected = 'AA:BB:CC:DD:EE:01'
                call = args[:]
                if mode in ('env', 'cli'):
                    active['ELIXIR_HR_ADDRESS'] = 'AA:BB:CC:DD:EE:02'
                    expected = active['ELIXIR_HR_ADDRESS']
                if mode == 'cli':
                    call += ['--address', 'AA:BB:CC:DD:EE:03']
                    expected = call[-1]
                result = subprocess.run(call, env=active, cwd='/tmp', capture_output=True, text=True)
                assert result.returncode == 0, (script.name, mode, result.stderr)
                logs = [json.loads(line) for line in Path(env['FAKE_DOCKER_LOG']).read_text().splitlines()]
                run = next((l for l in reversed(logs) if l[0] == 'run'))
                assert run[run.index('--address') + 1] == expected
                assert 'type=bind,src=' + str(out) + ',dst=/out' in run
                Path(env['FAKE_DOCKER_LOG']).unlink()
            settings.unlink()
            print(script.name, 'missing-address, file, env, CLI and private-path tests passed')
